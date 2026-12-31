// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "weakens/weakens_config.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_set.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "absl/types/span.h"
#include "bedrock/status.h"

namespace groundrules {
namespace {

constexpr std::string_view kSeparator = " | ";

// Why a line does not fit, and how to mend it.
absl::Status Refusal(std::string_view what, std::string_view fix) {
  return bedrock::InvalidArgumentErrorBuilder() << what << "; fix: " << fix;
}

// Whether `name` is only letters, digits and `_`, and is not empty.
bool IsName(std::string_view name) {
  return !name.empty() && absl::c_all_of(name, [](unsigned char c) {
    return absl::ascii_isalnum(c) || c == '_';
  });
}

absl::Status CheckName(std::string_view name) {
  if (IsName(name)) return absl::OkStatus();
  return Refusal(absl::StrCat("`", name, "` is not a name"),
                 "use letters, digits and `_`");
}

// The lines that say one thing: the words of its form, and what reads the
// fields after the first.
struct Kind {
  std::string_view form;
  absl::FunctionRef<absl::Status(absl::Span<const std::string_view> fields,
                                 WeakensConfig &config)>
      read;
};

absl::Status CheckPattern(std::string_view pattern) {
  if (!pattern.starts_with('/')) return absl::OkStatus();
  return Refusal(absl::StrCat("`", pattern, "` starts with a `/`"),
                 "write the path from the root of the repository");
}

absl::Status ReadTest(absl::Span<const std::string_view> fields,
                      WeakensConfig &config) {
  RETURN_IF_ERROR(CheckPattern(fields[0]));
  config.test_paths.emplace_back(fields[0]);
  return absl::OkStatus();
}

absl::Status ReadMacro(absl::Span<const std::string_view> fields,
                       WeakensConfig &config) {
  RETURN_IF_ERROR(CheckName(fields[0]));
  config.test_macros.emplace(fields[0]);
  return absl::OkStatus();
}

// Adds `field`, a MACRO.ATTRIBUTE, to `attributes`.
absl::Status AddAttribute(std::string_view field,
                          absl::flat_hash_set<std::string> &attributes) {
  std::vector<std::string_view> names = absl::StrSplit(field, '.');
  if (names.size() != 2 || !absl::c_all_of(names, IsName)) {
    return Refusal(absl::StrCat("`", field, "` is not `MACRO.ATTRIBUTE`"),
                   "name one macro and one attribute of it");
  }
  attributes.emplace(field);
  return absl::OkStatus();
}

absl::Status ReadExclusion(absl::Span<const std::string_view> fields,
                           WeakensConfig &config) {
  return AddAttribute(fields[0], config.exclusions);
}

absl::Status ReadList(absl::Span<const std::string_view> fields,
                      WeakensConfig &config) {
  return AddAttribute(fields[0], config.lists);
}

absl::Status ReadAssertion(absl::Span<const std::string_view> fields,
                           WeakensConfig &config) {
  RETURN_IF_ERROR(CheckPattern(fields[0]));
  if (std::string name = absl::StrReplaceAll(fields[1], {{"*", "x"}});
      !IsName(name)) {
    return CheckName(fields[1]);
  }
  config.assertions.push_back(
      {.path = std::string(fields[0]), .name = std::string(fields[1])});
  return absl::OkStatus();
}

absl::Status ReadInput(absl::Span<const std::string_view> fields,
                       WeakensConfig &config) {
  RETURN_IF_ERROR(CheckName(fields[0]));
  if (fields[1] != "grows" && fields[1] != "gains") {
    return Refusal(absl::StrCat("has the direction `", fields[1], "`"),
                   "use `grows` for a number that may become larger, `gains` "
                   "for a comma-separated list that may gain elements");
  }
  if (!config.input_keys
           .emplace(fields[0], fields[1] == "grows" ? InputDirection::kGrows
                                                    : InputDirection::kGains)
           .second) {
    return Refusal(absl::StrCat("gives `", fields[0], "` a second time"),
                   "keep one line for it");
  }
  return absl::OkStatus();
}

absl::Status ReadVacuous(absl::Span<const std::string_view> fields,
                         WeakensConfig &config) {
  for (std::string_view label : fields.first(2)) {
    if (label.starts_with("//") || label.starts_with('@')) continue;
    return Refusal(absl::StrCat("`", label, "` is not a label"),
                   "write it as the BUILD file does, `//PACKAGE:NAME`");
  }
  config.vacuous.push_back(
      {.label = std::string(fields[0]), .setting = std::string(fields[1])});
  return absl::OkStatus();
}

absl::Status ReadExpected(absl::Span<const std::string_view> fields,
                          WeakensConfig &config) {
  static constexpr std::pair<std::string_view, ExpectationKind> kKinds[] = {
      {"names", ExpectationKind::kNames}, {"rows", ExpectationKind::kRows},
      {"lines", ExpectationKind::kLines}, {"golden", ExpectationKind::kGolden},
      {"least", ExpectationKind::kLeast}, {"most", ExpectationKind::kMost}};
  RETURN_IF_ERROR(CheckPattern(fields[0]));
  for (const auto &[word, kind] : kKinds) {
    if (word != fields[1]) continue;
    config.expectations.push_back(
        {.path = std::string(fields[0]), .kind = kind});
    return absl::OkStatus();
  }
  return Refusal(absl::StrCat("has the kind `", fields[1], "`"),
                 "use `names`, `rows`, `lines`, `golden`, `least` or `most`");
}

absl::Status ReadLabels(absl::Span<const std::string_view> /*fields*/,
                        WeakensConfig &config) {
  config.asks_labels = true;
  return absl::OkStatus();
}

absl::Status ReadJudge(absl::Span<const std::string_view> fields,
                       WeakensConfig &config) {
  config.judge = std::string(fields[0]);
  return absl::OkStatus();
}

std::vector<Kind> Kinds() {
  return {
      {.form = "test | PATTERN | WHY", .read = ReadTest},
      {.form = "macro | NAME | WHY", .read = ReadMacro},
      {.form = "exclusion | MACRO.ATTRIBUTE | WHY", .read = ReadExclusion},
      {.form = "list | MACRO.ATTRIBUTE | WHY", .read = ReadList},
      {.form = "assertion | PATTERN | NAME | WHY", .read = ReadAssertion},
      {.form = "input | KEY | DIRECTION | WHY", .read = ReadInput},
      {.form = "expected | PATTERN | KIND | WHY", .read = ReadExpected},
      {.form = "vacuous | LABEL | SETTING | WHY", .read = ReadVacuous},
      {.form = "labels | WHY", .read = ReadLabels},
      {.form = "judge | WORDS", .read = ReadJudge},
  };
}

// Reads one line that is no comment.
absl::Status ReadLine(std::string_view line, WeakensConfig &config) {
  std::string_view first = line.substr(0, line.find(" |"));
  for (const Kind &kind : Kinds()) {
    std::vector<std::string_view> form = absl::StrSplit(kind.form, kSeparator);
    if (form.front() != first) continue;
    // The last field is prose, which may have the separator in it.
    std::vector<std::string_view> fields = absl::StrSplit(
        line, absl::MaxSplits(kSeparator, static_cast<int>(form.size()) - 1));
    if (fields.size() != form.size() ||
        absl::c_any_of(fields, [](std::string_view field) {
          return absl::StripAsciiWhitespace(field).empty();
        })) {
      return Refusal(absl::StrCat("is not `", kind.form, "`"),
                     "write each field, with ` | ` between them");
    }
    return kind.read(absl::MakeConstSpan(fields).subspan(1), config);
  }
  return Refusal(
      absl::StrCat("starts with `", first, "`"),
      "start it with `test`, `macro`, `exclusion`, `list`, "
      "`assertion`, `input`, `expected`, `vacuous`, `labels`, `judge` "
      "or `#`");
}

// Whether the whole of `text` fits `pattern`, whose `*` is any text without a
// `/`.
// NOLINTNEXTLINE(misc-no-recursion): one level for each star of a pattern.
bool Fits(std::string_view text, std::string_view pattern) {
  size_t star = pattern.find('*');
  if (star == std::string_view::npos) return text == pattern;
  if (!text.starts_with(pattern.substr(0, star))) return false;
  text.remove_prefix(star);
  pattern.remove_prefix(star + 1);
  size_t end = text.substr(0, text.find('/')).size();
  for (size_t taken = 0; taken <= end; ++taken) {
    if (Fits(text.substr(taken), pattern)) return true;
  }
  return false;
}

// The directory of `path` that is as deep as `pattern`, which ends in a `/`,
// with its `/`: empty when the path is not below one.
std::string_view DirectoryAsDeep(std::string_view path,
                                 std::string_view pattern) {
  size_t end = 0;
  for (auto left = absl::c_count(pattern, '/'); left > 0; --left) {
    size_t slash = path.find('/', end);
    if (slash == std::string_view::npos) return {};
    end = slash + 1;
  }
  return path.substr(0, end);
}

bool FitsPath(std::string_view path, std::string_view pattern) {
  return Fits(pattern.ends_with('/') ? DirectoryAsDeep(path, pattern) : path,
              pattern);
}

}  // namespace

absl::StatusOr<WeakensConfig> ParseWeakensConfig(std::string_view name,
                                                 std::string_view text) {
  WeakensConfig config;
  int number = 0;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    ++number;
    line = absl::StripAsciiWhitespace(line);
    if (line.empty() || line.starts_with('#')) continue;
    RETURN_IF_ERROR(ReadLine(line, config)).SetPrepend()
        << name << " line " << number << " ";
  }
  return config;
}

bool IsConfiguredTest(std::string_view path, const WeakensConfig &config) {
  return absl::c_any_of(config.test_paths,
                        [path](std::string_view pattern) {
                          return FitsPath(path, pattern);
                        }) ||
         !AssertionNames(path, config).empty();
}

std::optional<ExpectationKind> ExpectationKindOf(std::string_view path,
                                                 const WeakensConfig &config) {
  for (const ExpectationFiles &files : config.expectations) {
    if (FitsPath(path, files.path)) return files.kind;
  }
  return std::nullopt;
}

std::vector<std::string> AssertionNames(std::string_view path,
                                        const WeakensConfig &config) {
  std::vector<std::string> names;
  for (const AssertionName &assertion : config.assertions) {
    if (FitsPath(path, assertion.path)) names.push_back(assertion.name);
  }
  return names;
}

bool IsAssertionOf(std::string_view name, absl::Span<const std::string> names) {
  return absl::c_any_of(
      names, [name](std::string_view pattern) { return Fits(name, pattern); });
}

}  // namespace groundrules
