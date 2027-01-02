// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/coverage/moved_functions.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "re2/re2.h"
#include "tools/style/cxx_text.h"

namespace bedrock {
namespace {

// One side of a changed file.
struct Side {
  std::string name;
  std::vector<std::string_view> lines;
  // Of each line, whether the other side does not have it.
  std::vector<bool> changed;

  // The next line is `number`, from 1.
  void StartAt(size_t number) {
    lines.resize(std::max(number, size_t{1}) - 1);
    changed.resize(lines.size());
  }
  void Add(std::string_view line, bool is_changed) {
    lines.push_back(line);
    changed.push_back(is_changed);
  }
};

struct ChangedFile {
  Side before;
  Side after;
};

// The name in a line `--- a/NAME` or `+++ b/NAME`, after its first word.
std::string NameOf(std::string_view field) {
  return std::string(
      absl::StripSuffix(field.substr(field.find('/') + 1), "\t"));
}

// Takes a line that is not of a file's text.
void TakeHeader(std::string_view line, ChangedFile &file) {
  static const absl::NoDestructor<RE2> kHunk(
      R"(@@ -(\d+)(?:,\d+)? \+(\d+)(?:,\d+)? @@)");
  size_t before = 0;
  size_t after = 0;
  if (absl::ConsumePrefix(&line, "--- ")) {
    file.before.name = NameOf(line);
  } else if (absl::ConsumePrefix(&line, "+++ ")) {
    file.after.name = NameOf(line);
  } else if (RE2::PartialMatch(line, *kHunk, &before, &after)) {
    file.before.StartAt(before);
    file.after.StartAt(after);
  }
}

// A line of a file's text begins with a space, a `+` or a `-`, and no header
// after the first `@@` of a file does.
std::vector<ChangedFile> FilesOf(std::string_view diff) {
  std::vector<ChangedFile> files;
  bool in_text = false;
  for (std::string_view line : absl::StrSplit(diff, '\n')) {
    if (line.starts_with("diff --git ")) {
      files.emplace_back();
      in_text = false;
    }
    if (files.empty()) continue;
    ChangedFile &file = files.back();
    in_text = in_text || line.starts_with("@@ ");
    if (in_text && line.starts_with(' ')) {
      file.before.Add(line.substr(1), false);
      file.after.Add(line.substr(1), false);
    } else if (in_text && line.starts_with('-')) {
      file.before.Add(line.substr(1), true);
    } else if (in_text && line.starts_with('+')) {
      file.after.Add(line.substr(1), true);
    } else {
      TakeHeader(line, file);
    }
  }
  return files;
}

struct Function {
  std::string name;
  // The namespaces around it and its tokens.
  std::string text;
  size_t first_line = 0;  // from 1
  size_t last_line = 0;
};

// Reads the functions of a file.
class FunctionReader {
 public:
  explicit FunctionReader(std::string_view text)
      : code_(dcfs::CodeText(text)), text_(dcfs::WithoutComments(text)) {
    TakeDirectives();
  }

  std::vector<Function> Read() && {
    size_t at = 0;
    while (at < code_.size()) {
      if (code_[at] == '(') {
        // Braces in it, as in a default argument, are of no body.
        std::optional<size_t> close = dcfs::ClosingOffset(code_, at, '(', ')');
        at = close.value_or(code_.size()) + 1;
      } else if (code_[at] == '{') {
        at = TakeBlock(at);
      } else {
        bool closes = code_[at] == '}';
        if (closes && !namespaces_.empty()) namespaces_.pop_back();
        bool ends = closes || code_[at] == ';';
        ++at;
        if (ends) begin_ = at;
      }
    }
    return std::move(functions_);
  }

 private:
  // Blanks the lines of the preprocessor in code_, and keeps which lines one of
  // them is on or an `#if` is around. One that guards a header is around none.
  void TakeDirectives() {
    static const absl::NoDestructor<RE2> kGuard(R"(#\s*ifndef\s+\w+_H_\s*)");
    static const absl::NoDestructor<RE2> kIf(R"(#\s*if)");
    static const absl::NoDestructor<RE2> kEndif(R"(#\s*endif)");
    std::vector<bool> conditions;  // whether each is one, and no guard
    bool continues = false;
    for (size_t begin = 0; begin < code_.size();) {
      size_t end = std::min(code_.find('\n', begin), code_.size());
      std::string line(
          absl::StripAsciiWhitespace(code_.substr(begin, end - begin)));
      bool is_directive = continues || line.starts_with('#');
      if (is_directive) {
        if (RE2::PartialMatch(line, *kIf)) {
          conditions.push_back(!RE2::FullMatch(line, *kGuard));
        } else if (RE2::PartialMatch(line, *kEndif) && !conditions.empty()) {
          conditions.pop_back();
        }
        code_.replace(begin, end - begin, end - begin, ' ');
      }
      continues = is_directive && line.ends_with('\\');
      starts_.push_back(begin);
      conditional_.push_back(is_directive ||
                             absl::c_linear_search(conditions, true));
      begin = end + 1;
    }
  }

  // Takes what the brace at `open` begins, and gives the offset behind it, or
  // behind the brace alone where that is of a namespace.
  size_t TakeBlock(size_t open) {
    static const absl::NoDestructor<RE2> kNamespace(
        R"((?:inline\s+)?namespace\b([\w\s:]*)|extern)");
    std::string head(
        absl::StripAsciiWhitespace(code_.substr(begin_, open - begin_)));
    std::string name;
    if (RE2::FullMatch(head, *kNamespace, &name)) {
      namespaces_.emplace_back(absl::StripAsciiWhitespace(name));
      begin_ = open + 1;
      return begin_;
    }
    std::optional<size_t> close = dcfs::ClosingOffset(code_, open, '{', '}');
    if (!close) return code_.size();
    // `: a_{1}, b_{2} {`: what follows is still of the function.
    size_t next = code_.find_first_not_of(" \t\r\n", *close + 1);
    bool goes_on =
        next != std::string::npos && (code_[next] == ',' || code_[next] == '{');
    std::optional<std::string> function = FunctionOf(head);
    if (function && !goes_on) {
      AddFunction(*std::move(function), *close + 1);
      begin_ = *close + 1;
    }
    return *close + 1;
  }

  // The name of the function that `head`, what stands before a brace, declares,
  // if it does.
  static std::optional<std::string> FunctionOf(std::string_view head) {
    static const absl::NoDestructor<RE2> kName(
        R"((?s)([^=]*?)(operator\s*[^\w\s]+|[\w:~]+)\s*)");
    // `class ALIGNED(8) Name {`
    static const absl::NoDestructor<RE2> kType(
        R"((?:class|struct|union|enum)\s+)");
    size_t arguments = head.find('(');
    std::string before;
    std::string name;
    if (arguments == std::string_view::npos ||
        !RE2::FullMatch(head.substr(0, arguments), *kName, &before, &name) ||
        RE2::FullMatch(before, *kType)) {
      return std::nullopt;
    }
    return name;
  }

  void AddFunction(std::string name, size_t end) {
    size_t begin = code_.find_first_not_of(" \t\r\n", begin_);
    size_t first = LineOf(begin);
    size_t last = LineOf(end - 1);
    for (size_t line = first; line <= last; ++line) {
      if (conditional_[line - 1]) return;
    }
    std::vector<std::string> tokens =
        dcfs::CxxTokens(std::string_view(code_).substr(begin, end - begin),
                        std::string_view(text_).substr(begin, end - begin));
    functions_.push_back(
        {.name = std::move(name),
         .text = absl::StrCat(absl::StrJoin(namespaces_, "::"), "\n",
                              absl::StrJoin(tokens, "\n")),
         .first_line = first,
         .last_line = last});
  }

  // The number, from 1, of the line that `offset` is on.
  size_t LineOf(size_t offset) const {
    return static_cast<size_t>(absl::c_upper_bound(starts_, offset) -
                               starts_.begin());
  }

  std::string code_;  // dcfs::CodeText, without the preprocessor's lines
  std::string text_;  // dcfs::WithoutComments
  std::vector<size_t> starts_;     // where each line starts
  std::vector<bool> conditional_;  // TakeDirectives
  std::vector<std::string> namespaces_;
  size_t begin_ = 0;  // where the declaration that is read begins
  std::vector<Function> functions_;
};

// A function of one side of a changed file.
struct Place {
  std::string file;
  Function function;
  size_t changed = 0;  // how many of its lines the other side does not have
};

std::vector<Place> PlacesOf(const Side &side) {
  std::vector<Place> places;
  for (Function &function :
       FunctionReader(absl::StrJoin(side.lines, "\n")).Read()) {
    size_t changed = 0;
    for (size_t line = function.first_line; line <= function.last_line;
         ++line) {
      if (side.changed[line - 1]) ++changed;
    }
    places.push_back({.file = side.name,
                      .function = std::move(function),
                      .changed = changed});
  }
  return places;
}

// The places of one text.
struct Places {
  std::vector<Place> before;
  std::vector<Place> after;
};

// Adds those of `places` that moved.
void AddMoved(Places places, std::vector<MovedFunction> &moved) {
  // The functions that kept each line are where they were.
  auto stayed = static_cast<size_t>(absl::c_count_if(
      places.after, [](const Place &place) { return place.changed == 0; }));
  std::erase_if(places.after,
                [](const Place &place) { return place.changed == 0; });
  absl::c_stable_sort(places.after, [](const Place &a, const Place &b) {
    return a.changed < b.changed;
  });
  absl::c_stable_sort(places.before, [](const Place &a, const Place &b) {
    return a.changed > b.changed;
  });
  for (size_t i = 0;
       i < places.after.size() && i + stayed < places.before.size(); ++i) {
    const Place &from = places.before[i];
    const Place &to = places.after[i];
    moved.push_back({.name = to.function.name,
                     .old_file = from.file,
                     .old_line = static_cast<int>(from.function.first_line),
                     .file = to.file,
                     .first_line = static_cast<int>(to.function.first_line),
                     .last_line = static_cast<int>(to.function.last_line)});
  }
}

}  // namespace

std::vector<MovedFunction> MovedFunctionsOf(std::string_view diff) {
  absl::btree_map<std::string, Places> by_text;
  for (const ChangedFile &file : FilesOf(diff)) {
    for (Place &place : PlacesOf(file.before)) {
      by_text[place.function.text].before.push_back(std::move(place));
    }
    for (Place &place : PlacesOf(file.after)) {
      by_text[place.function.text].after.push_back(std::move(place));
    }
  }
  std::vector<MovedFunction> moved;
  for (auto &[text, places] : by_text) AddMoved(std::move(places), moved);
  absl::c_sort(moved, [](const MovedFunction &a, const MovedFunction &b) {
    return std::pair(a.file, a.first_line) < std::pair(b.file, b.first_line);
  });
  return moved;
}

}  // namespace bedrock
