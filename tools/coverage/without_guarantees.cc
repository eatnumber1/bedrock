// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/coverage/without_guarantees.h"

#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "re2/re2.h"
#include "tools/style/plugin_facts.h"

namespace bedrock {
namespace {

// The first and the last line of a function.
using Lines = std::pair<int, int>;
using LinesOfFiles = absl::flat_hash_map<std::string, std::vector<Lines>>;

// Adds the lines of a function with `facts`, if they are left out.
absl::Status AddLines(const absl::btree_set<std::string> &facts,
                      LinesOfFiles &files) {
  static const absl::NoDestructor<RE2> kPlace(R"(at (.+):\d+)");
  static const absl::NoDestructor<RE2> kLines(R"(guarantee lines (\d+)-(\d+))");
  std::string file;
  for (std::string_view fact : facts) RE2::FullMatch(fact, *kPlace, &file);
  for (std::string_view fact : facts) {
    if (!fact.starts_with("guarantee")) continue;
    Lines lines;
    if (file.empty() ||
        !RE2::FullMatch(fact, *kLines, &lines.first, &lines.second)) {
      return InvalidArgumentErrorBuilder()
             << "not `guarantee lines FIRST-LAST` of a file: " << fact;
    }
    files[file].push_back(lines);
  }
  return absl::OkStatus();
}

// Whether `record` is a total of its file, or of a line in `left_out`.
bool IsLeftOut(std::string_view record, std::span<const Lines> left_out) {
  static const absl::NoDestructor<RE2> kTotal("(?:LF|LH|BRF|BRH):.*");
  // source: geninfo(1), "FILES": DA:LINE,COUNT is a line, and
  // BRDA:LINE,BLOCK,BRANCH,COUNT a branch.
  static const absl::NoDestructor<RE2> kOfLine(R"((?:DA|BRDA):(\d+),.*)");
  if (RE2::FullMatch(record, *kTotal)) return true;
  int line = 0;
  return RE2::FullMatch(record, *kOfLine, &line) &&
         absl::c_any_of(left_out, [&](const Lines &lines) {
           return lines.first <= line && line <= lines.second;
         });
}

}  // namespace

absl::StatusOr<std::string> WithoutGuarantees(
    std::string_view lcov, std::span<const std::string> functions) {
  LinesOfFiles files;
  for (std::string_view list : functions) {
    PluginFacts facts;
    AddPluginFacts(list, facts);
    if (!facts.refused.empty()) {
      return InvalidArgumentErrorBuilder()
             << "not a list of functions: " << facts.refused.front();
    }
    for (const auto &[function, known] : facts.records) {
      RETURN_IF_ERROR(AddLines(known, files)) << "of " << function;
    }
  }
  std::string without;
  std::span<const Lines> left_out;
  for (std::string_view record :
       absl::StrSplit(lcov, '\n', absl::SkipEmpty())) {
    std::string_view path = record;
    if (absl::ConsumePrefix(&path, "SF:")) {
      auto file = files.find(path);
      left_out = file == files.end() ? std::span<const Lines>() : file->second;
    }
    if (!left_out.empty() && IsLeftOut(record, left_out)) continue;
    absl::StrAppend(&without, record, "\n");
  }
  return without;
}

}  // namespace bedrock
