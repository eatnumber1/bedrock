// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/spec.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"

namespace bedrock::equivalence {

namespace {

using Words = std::vector<std::string>;

absl::StatusOr<uint64_t> Number(std::string_view word) {
  int64_t negative = 0;
  uint64_t number = 0;
  if (absl::SimpleAtoi(word, &number)) return number;
  if (absl::SimpleAtoi(word, &negative)) return static_cast<uint64_t>(negative);
  return absl::InvalidArgumentError(absl::StrCat("no number: ", word));
}

absl::Status ParseLine(const Words &words, Spec &spec) {
  const std::string &kind = words[0];
  size_t count = words.size();
  if (kind == "entry" && count == 2) {
    spec.entries.push_back(words[1]);
    return absl::OkStatus();
  }
  if (kind == "renamed" && count == 3) {
    spec.old_names[words[2]] = words[1];
    return absl::OkStatus();
  }
  if (kind == "inline" && count == 2) {
    spec.inlined[words[1]] = {};
    return absl::OkStatus();
  }
  if (kind == "inline" && count > 3 && words[2] == "in") {
    spec.inlined[words[1]].insert(words.begin() + 3, words.end());
    return absl::OkStatus();
  }
  if (kind == "field" && count >= 3) {
    ASSIGN_OR_RETURN(size_t member, Number(words[2]));
    Field field = {.type = words[1], .member = member};
    if (count > 5 && words[3] == "unless") {
      ASSIGN_OR_RETURN(field.guard, Number(words[4]));
      for (const std::string &word : std::span(words).subspan(5)) {
        ASSIGN_OR_RETURN(uint64_t value, Number(word));
        field.guard_values.push_back(value);
      }
      spec.fields.push_back(std::move(field));
      return absl::OkStatus();
    }
    if (count == 6 && words[3] == "range") {
      std::pair<int64_t, int64_t> range;
      if (!absl::SimpleAtoi(words[4], &range.first) ||
          !absl::SimpleAtoi(words[5], &range.second) || range.first > 0 ||
          range.second < 0) {
        return absl::InvalidArgumentError("a range has to have 0 in it");
      }
      field.range = range;
      spec.fields.push_back(std::move(field));
      return absl::OkStatus();
    }
    if (count == 5 && words[3] == "extent") {
      ASSIGN_OR_RETURN(field.extent, Number(words[4]));
      spec.fields.push_back(std::move(field));
      return absl::OkStatus();
    }
    for (const std::string &pair : std::span(words).subspan(3)) {
      std::pair<std::string_view, std::string_view> values =
          absl::StrSplit(pair, absl::MaxSplits(':', 1));
      ASSIGN_OR_RETURN(uint64_t before, Number(values.first));
      ASSIGN_OR_RETURN(uint64_t now, Number(values.second));
      field.values.emplace_back(before, now);
    }
    spec.fields.push_back(std::move(field));
    return absl::OkStatus();
  }
  if (kind == "new_member" && count == 3) {
    ASSIGN_OR_RETURN(size_t member, Number(words[2]));
    spec.new_members[words[1]].push_back(member);
    return absl::OkStatus();
  }
  if (kind == "differs" &&
      (count == 4 || (count == 6 && words[4] == "same_in") ||
       (count > 7 && words[4] == "same_in" && words[6] == "unless"))) {
    ASSIGN_OR_RETURN(size_t member, Number(words[3]));
    Difference difference = {.type = words[2], .member = member};
    if (count > 4) {
      ASSIGN_OR_RETURN(difference.same_in, Number(words[5]));
    }
    if (count > 6) {
      for (const std::string &word : std::span(words).subspan(7)) {
        ASSIGN_OR_RETURN(uint64_t result, Number(word));
        difference.except_results.push_back(result);
      }
    }
    spec.differences[words[1]].push_back(std::move(difference));
    return absl::OkStatus();
  }
  if (kind == "allocator" && count >= 4) {
    ASSIGN_OR_RETURN(size_t member, Number(words[2]));
    Allocator allocator = {.type = words[1], .member = member};
    for (const std::string &word : std::span(words).subspan(3)) {
      ASSIGN_OR_RETURN(size_t parameter, Number(word));
      allocator.sizes.push_back(parameter);
    }
    spec.allocators.push_back(std::move(allocator));
    return absl::OkStatus();
  }
  if (kind == "releaser" && count == 3) {
    ASSIGN_OR_RETURN(size_t member, Number(words[2]));
    spec.releasers.push_back({.type = words[1], .member = member});
    return absl::OkStatus();
  }
  if (kind == "case" && count >= 4) {
    Case of_case;
    size_t i = 2;
    for (; i + 1 < count && words[i] != "each"; i += 2) {
      ASSIGN_OR_RETURN(size_t parameter, Number(words[i]));
      ASSIGN_OR_RETURN(uint64_t value, Number(words[i + 1]));
      of_case.values.emplace_back(parameter, value);
    }
    if (i < count && words[i] != "each") {
      return absl::InvalidArgumentError("a case without a value");
    }
    for (++i; i < count; ++i) of_case.each.push_back(words[i]);
    spec.cases[words[1]].push_back(std::move(of_case));
    return absl::OkStatus();
  }
  if (kind == "requires" && count == 3) {
    spec.required[words[1]].push_back(words[2]);
    return absl::OkStatus();
  }
  if ((kind == "holds" || kind == "follows") && count >= 4) {
    auto &of_kind = kind == "holds" ? spec.held : spec.following;
    for (const std::string &block : std::span(words).subspan(3)) {
      of_kind[{words[1], block}].push_back(words[2]);
    }
    return absl::OkStatus();
  }
  if (kind == "apart" && count >= 3) {
    for (const std::string &block : std::span(words).subspan(2)) {
      spec.apart.emplace(words[1], block);
    }
    return absl::OkStatus();
  }
  return absl::InvalidArgumentError(
      absl::StrCat("an unknown line of the specification: ", kind));
}

}  // namespace

absl::StatusOr<Spec> ParseSpec(std::string_view text) {
  Spec spec;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    line = line.substr(0, line.find('#'));
    Words words = absl::StrSplit(line, ' ', absl::SkipWhitespace());
    if (!words.empty()) RETURN_IF_ERROR(ParseLine(words, spec));
  }
  return spec;
}

}  // namespace bedrock::equivalence
