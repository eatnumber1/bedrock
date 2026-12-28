// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/type_names/type_names.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

// An entry of the dump.
struct Entry {
  size_t depth = 0;
  std::string_view tag;
  std::string_view name = {};
  std::string_view file = {};
  uint64_t line = 0;
  std::optional<uint64_t> size = {};
  bool is_declaration = false;
  bool is_c = false;
  // The entry of the type that it has, or points to. 0 for none.
  uint64_t type = 0;
  // The entry that it is in. 0 for none.
  uint64_t within = 0;
  // The types of its template's arguments, or of a function type's parameters.
  std::vector<uint64_t> arguments = {};
};

bool IsType(std::string_view tag) {
  return tag == "class_type" || tag == "structure_type" ||
         tag == "union_type" || tag == "enumeration_type";
}

// What is declared in it is local to a function.
bool IsInFunction(std::string_view tag) {
  return tag == "subprogram" || tag == "lexical_block" ||
         tag == "inlined_subroutine";
}

// The text between the outermost quotes of `("text")`.
std::string_view Quoted(std::string_view value) {
  size_t first = value.find('"');
  size_t last = value.rfind('"');
  if (first == last) return {};
  return value.substr(first + 1, last - first - 1);
}

// Of `(0x1f)`, `(31)` or `(0x1f "name")`.
uint64_t Number(std::string_view value) {
  uint64_t number = 0;
  absl::ConsumePrefix(&value, "(");
  value = value.substr(0, value.find_first_of(" )"));
  if (value.starts_with("0x")) {
    return absl::SimpleHexAtoi(value, &number) ? number : 0;
  }
  return absl::SimpleAtoi(value, &number) ? number : 0;
}

// Without what stands for the directory of the build, and for the output
// directory of one configuration.
std::string_view PathInBuild(std::string_view path) {
  absl::ConsumePrefix(&path, "/proc/self/cwd/");
  absl::ConsumePrefix(&path, "./");
  if (path.starts_with("bazel-out/")) {
    constexpr std::string_view kBin = "/bin/";
    size_t bin = path.find(kBin);
    if (bin != std::string_view::npos) path.remove_prefix(bin + kBin.size());
  }
  return path;
}

class Reader {
 public:
  void Read(std::string_view line) {
    if (line.starts_with("0x")) {
      open_ = 0;
      ReadTag(line);
      return;
    }
    line = absl::StripLeadingAsciiWhitespace(line);
    if (open_ == 0 || !absl::ConsumePrefix(&line, "DW_AT_")) return;
    std::pair<std::string_view, std::string_view> attribute =
        absl::StrSplit(line, absl::MaxSplits('\t', 1));
    SetAttribute(attribute.first, attribute.second, entries_[open_]);
  }

  absl::btree_set<DefinedType> Types() && {
    for (const auto &[offset, entry] : entries_) {
      AddArgument(entry);
      NameByTypedef(entry);
    }
    absl::btree_set<uint64_t> hidden = Hidden();
    absl::btree_set<DefinedType> types;
    for (const auto &[offset, entry] : entries_) {
      if (IsType(entry.tag) && !entry.name.empty() && !entry.is_declaration &&
          entry.size.has_value() && !hidden.contains(offset)) {
        types.insert({.name = NameOf(entry),
                      .file = std::string(entry.file),
                      .line = entry.line,
                      .size = *entry.size});
      }
    }
    return types;
  }

 private:
  // Reads `0xOFFSET: TAG`, with the more spaces the deeper the entry is.
  void ReadTag(std::string_view line) {
    size_t colon = line.find(':');
    uint64_t offset = 0;
    if (colon == std::string_view::npos ||
        !absl::SimpleHexAtoi(line.substr(0, colon), &offset)) {
      return;
    }
    line.remove_prefix(colon + 1);
    size_t depth = line.find_first_not_of(' ');
    // Of NULL, which ends a list, there is nothing to know.
    if (depth == std::string_view::npos) return;
    line.remove_prefix(depth);
    if (!absl::ConsumePrefix(&line, "DW_TAG_")) return;
    while (!within_.empty() && entries_.at(within_.back()).depth >= depth) {
      within_.pop_back();
    }
    entries_[offset] = Entry{.depth = depth,
                             .tag = line,
                             .within = within_.empty() ? 0 : within_.back()};
    within_.push_back(offset);
    open_ = offset;
  }

  static void SetAttribute(std::string_view key, std::string_view value,
                           Entry &entry) {
    if (key == "name") {
      entry.name = Quoted(value);
    } else if (key == "decl_file") {
      entry.file = PathInBuild(Quoted(value));
    } else if (key == "decl_line") {
      entry.line = Number(value);
    } else if (key == "byte_size") {
      entry.size = Number(value);
    } else if (key == "declaration") {
      entry.is_declaration = true;
    } else if (key == "type") {
      entry.type = Number(value);
    } else if (key == "language") {
      entry.is_c = !absl::StrContains(value, "C_plus_plus");
    }
  }

  // Of an argument, tells the template or the function type.
  void AddArgument(const Entry &entry) {
    if (entry.type == 0 || (entry.tag != "template_type_parameter" &&
                            entry.tag != "template_value_parameter" &&
                            entry.tag != "formal_parameter")) {
      return;
    }
    uint64_t owner = entry.within;
    if (entries_.at(owner).tag == "GNU_template_parameter_pack") {
      owner = entries_.at(owner).within;
    }
    entries_.at(owner).arguments.push_back(entry.type);
  }

  // `typedef struct {} Name;` names the struct for the linker too. A typedef in
  // another place, such as the value_type of a container, does not.
  void NameByTypedef(const Entry &entry) {
    if (entry.tag != "typedef") return;
    auto named = entries_.find(entry.type);
    if (named != entries_.end() && IsType(named->second.tag) &&
        named->second.name.empty() && named->second.within == entry.within) {
      named->second.name = entry.name;
    }
  }

  // Whether no other file can name what `entry` is, for what it is itself.
  bool IsHiddenByItself(const Entry &entry) const {
    if (entry.is_c || IsInFunction(entry.tag)) return true;
    if (entry.tag == "namespace" && entry.name.empty()) return true;
    // The one that it is in has no name. A type without a name is not hidden by
    // itself: what a typedef names may have no entry for the typedef, and is an
    // argument by that name.
    if (entry.within != 0) {
      const Entry &around = entries_.at(entry.within);
      if (IsType(around.tag) && around.name.empty()) return true;
    }
    if (!IsType(entry.tag)) return false;
    // Of a template that is only declared, clang does not tell the arguments,
    // so nobody can say.
    return absl::StrContains(entry.name, "(anonymous") ||
           absl::StrContains(entry.name, "(unnamed") ||
           absl::StrContains(entry.name, "(lambda") ||
           (entry.is_declaration && entry.arguments.empty() &&
            absl::StrContains(entry.name, "<"));
  }

  // The entries that no other file can name: one that is hidden by itself, one
  // that is in a hidden one, one that a hidden one is an argument of, and a
  // pointer, a typedef or the like to a hidden one.
  absl::btree_set<uint64_t> Hidden() const {
    absl::btree_map<uint64_t, std::vector<uint64_t>> hidden_with;
    std::vector<uint64_t> found;
    for (const auto &[offset, entry] : entries_) {
      if (IsHiddenByItself(entry)) found.push_back(offset);
      hidden_with[entry.within].push_back(offset);
      for (uint64_t argument : entry.arguments) {
        hidden_with[argument].push_back(offset);
      }
      if (!IsType(entry.tag)) hidden_with[entry.type].push_back(offset);
    }
    absl::btree_set<uint64_t> hidden;
    while (!found.empty()) {
      uint64_t offset = found.back();
      found.pop_back();
      if (!hidden.insert(offset).second) continue;
      absl::c_copy(hidden_with[offset], std::back_inserter(found));
    }
    return hidden;
  }

  std::string NameOf(const Entry &entry) const {
    std::string name(entry.name);
    for (uint64_t offset = entry.within; offset != 0;) {
      const Entry &around = entries_.at(offset);
      if (around.tag != "compile_unit") {
        name = absl::StrCat(around.name, "::", name);
      }
      offset = around.within;
    }
    return name;
  }

  // By their offsets, of which none is 0.
  absl::btree_map<uint64_t, Entry> entries_;
  // Those that the next one may be in.
  std::vector<uint64_t> within_;
  // The one whose attributes come, or 0.
  uint64_t open_ = 0;
};

}  // namespace

absl::btree_set<DefinedType> TypesOf(std::string_view dump) {
  Reader reader;
  for (std::string_view line : absl::StrSplit(dump, '\n')) reader.Read(line);
  return std::move(reader).Types();
}

std::vector<std::string> SharedNames(
    const absl::btree_set<DefinedType> &types) {
  std::vector<std::string> found;
  const DefinedType *absl_nullable before = nullptr;
  // They are in the order of their names.
  for (const DefinedType &type : types) {
    if (before != nullptr && before->name == type.name) {
      found.push_back(
          absl::StrFormat("%s has %d bytes at %s:%d and %d bytes at %s:%d",
                          type.name, before->size, before->file, before->line,
                          type.size, type.file, type.line));
    }
    before = &type;
  }
  return found;
}

std::string FormatTypes(const absl::btree_set<DefinedType> &types) {
  std::string lines;
  for (const DefinedType &type : types) {
    absl::StrAppend(&lines, type.name, "\t", type.file, "\t", type.line, "\t",
                    type.size, "\n");
  }
  return lines;
}

absl::StatusOr<absl::btree_set<DefinedType>> ParseTypes(
    std::string_view lines) {
  static const absl::NoDestructor<RE2> kLine(
      R"(([^\t]+)\t([^\t]*)\t(\d+)\t(\d+))");
  absl::btree_set<DefinedType> types;
  for (std::string_view line : absl::StrSplit(lines, '\n', absl::SkipEmpty())) {
    DefinedType type;
    if (!RE2::FullMatch(line, *kLine, &type.name, &type.file, &type.line,
                        &type.size)) {
      return InvalidArgumentErrorBuilder()
             << "not a name, a file, a line and a size: " << line;
    }
    types.insert(std::move(type));
  }
  return types;
}

}  // namespace bedrock
