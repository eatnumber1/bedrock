// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/debug_types.h"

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
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

constexpr std::string_view kAnonymous = "(anonymous namespace)";
constexpr std::string_view kElement = "[]";
// How the name of an Abseil hash table begins.
constexpr std::string_view kTable = "raw_hash_set<";

bool IsRecord(std::string_view tag) {
  return tag == "class_type" || tag == "structure_type" || tag == "union_type";
}

bool IsMember(std::string_view tag) {
  return tag == "member" || tag == "inheritance";
}

// One that only adds to another type.
bool IsTransparent(std::string_view tag) {
  return tag == "typedef" || tag == "const_type" || tag == "volatile_type" ||
         tag == "atomic_type";
}

// Whether its entry says something of a type.
bool IsOfTypes(std::string_view tag) {
  return IsRecord(tag) || IsMember(tag) || IsTransparent(tag) ||
         tag == "namespace" || tag == "array_type" || tag == "subrange_type" ||
         tag == "base_type" || tag == "enumeration_type" ||
         tag == "pointer_type" || tag == "reference_type" ||
         tag == "rvalue_reference_type" || tag == "ptr_to_member_type";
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

std::string WithoutTags(std::string_view name) {
  static const absl::NoDestructor<RE2> kTag(R"(\[abi:\w+\])");
  std::string plain(name);
  RE2::GlobalReplace(&plain, *kTag, "");
  return plain;
}

// The one spelling of all that are the same type.
std::string Spelling(std::string_view type) {
  static const absl::NoDestructor<RE2> kSuffix(R"((\b\d+)[uUlL]+)");
  std::string spelling = WithoutTags(type);
  RE2::GlobalReplace(&spelling, *kSuffix, R"(\1)");
  absl::RemoveExtraAsciiWhitespace(&spelling);
  auto is_word = [](char c) {
    return absl::ascii_isalnum(static_cast<unsigned char>(c));
  };
  std::string packed;
  for (size_t i = 0; i < spelling.size(); ++i) {
    // The one between two words stays. None is the first or the last.
    if (spelling[i] == ' ' &&
        !(is_word(spelling[i - 1]) && is_word(spelling[i + 1]))) {
      continue;
    }
    packed += spelling[i];
  }
  return packed;
}

bool IsLibrarys(std::string_view record) {
  return record.starts_with("std::") || record.starts_with("absl::") ||
         record.starts_with("__");
}

}  // namespace

std::string_view FirstTemplateArgument(std::string_view text) {
  size_t open = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    char c = text[i];
    if (open == 0 && (c == '>' || c == ',')) return text.substr(0, i);
    if (c == '<' || c == '(') ++open;
    if (c == '>' || c == ')') --open;
  }
  return text;
}

std::string FunctionName(std::string_view function) {
  std::string name = WithoutTags(function);
  size_t open = 0;
  for (size_t i = 0; i < name.size(); ++i) {
    char c = name[i];
    std::string_view rest = std::string_view(name).substr(i);
    if (open == 0 && c == '(') {
      if (!rest.starts_with(kAnonymous)) return name.substr(0, i);
      i += kAnonymous.size() - 1;
      continue;
    }
    if (c == '<') ++open;
    if (c == '>' && open > 0) --open;
  }
  return name;
}

std::string_view ScopeOf(std::string_view function_name) {
  size_t open = 0;
  size_t end = 0;
  for (size_t i = 0; i < function_name.size(); ++i) {
    char c = function_name[i];
    if (c == '<') ++open;
    if (c == '>' && open > 0) --open;
    if (open == 0 && function_name.substr(i).starts_with("::")) end = i;
  }
  return function_name.substr(0, end);
}

DebugTypes::DebugTypes(std::string_view dump) {
  for (std::string_view line : absl::StrSplit(dump, '\n')) ReadLine(line);
  // Two files have the same type at two places, mostly.
  absl::btree_map<std::string, uint64_t> as_written;
  for (const auto &[offset, entry] : entries_) {
    if (IsRecord(entry.tag) && !entry.is_declaration && !entry.name.empty()) {
      as_written.try_emplace(NameOf(entry), offset);
    }
  }
  for (const auto &[name, offset] : as_written) {
    by_name_.try_emplace(Spelling(name), offset);
  }
}

void DebugTypes::ReadLine(std::string_view line) {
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
  // The entry of a dimension says how many the array has.
  const Entry &entry = entries_[open_];
  if (entry.tag == "subrange_type" && entry.count != 0) {
    entries_[entry.within].count = entry.count;
  }
}

// Reads `0xOFFSET: TAG`, with the more spaces the deeper the entry is.
void DebugTypes::ReadTag(std::string_view line) {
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
  while (!within_.empty() && within_.back().first >= depth) within_.pop_back();
  uint64_t within = within_.empty() ? 0 : within_.back().second;
  if (!IsOfTypes(line)) {
    within_.emplace_back(depth, within);
    return;
  }
  entries_[offset] = Entry{.tag = line, .within = within};
  if (IsMember(line)) entries_[within].members.push_back(offset);
  within_.emplace_back(depth, offset);
  open_ = offset;
}

void DebugTypes::SetAttribute(std::string_view key, std::string_view value,
                              Entry &entry) {
  if (key == "name") {
    entry.name = Quoted(value);
  } else if (key == "byte_size") {
    entry.size = Number(value);
  } else if (key == "data_member_location") {
    entry.at = Number(value);
  } else if (key == "count") {
    entry.count = Number(value);
  } else if (key == "upper_bound") {
    entry.count = Number(value) + 1;
  } else if (key == "declaration") {
    entry.is_declaration = true;
  } else if (key == "external") {
    entry.is_static = true;
  } else if (key == "type") {
    entry.type = Number(value);
  }
}

const DebugTypes::Entry *absl_nullable DebugTypes::Find(uint64_t offset) const {
  auto found = entries_.find(offset);
  return found == entries_.end() ? nullptr : &found->second;
}

const DebugTypes::Entry *absl_nullable DebugTypes::Plain(
    uint64_t offset) const {
  const Entry *entry = Find(offset);
  while (entry != nullptr && IsTransparent(entry->tag)) {
    entry = Find(entry->type);
  }
  return entry;
}

uint64_t DebugTypes::SizeOf(uint64_t offset) const {
  uint64_t times = 1;
  const Entry *type = Plain(offset);
  while (type != nullptr && !type->size.has_value() &&
         type->tag == "array_type") {
    times *= type->count;
    type = Plain(type->type);
  }
  if (type == nullptr) return 0;
  // A pointer has no size in some dumps.
  return times * type->size.value_or(sizeof(void *));
}

std::string DebugTypes::NameOf(const Entry &entry) const {
  std::string name(entry.name);
  for (const Entry *around = Find(entry.within); around != nullptr;
       around = Find(around->within)) {
    bool is_anonymous = around->tag == "namespace" && around->name.empty();
    name = absl::StrCat(is_anonymous ? kAnonymous : around->name, "::", name);
  }
  return name;
}

const DebugTypes::Entry *absl_nullable DebugTypes::Named(
    std::string_view type) const {
  auto found = by_name_.find(Spelling(type));
  return found == by_name_.end() ? nullptr : Find(found->second);
}

const DebugTypes::Entry *absl_nullable DebugTypes::MemberOf(
    const Entry &record, uint64_t offset) const {
  const Entry *best = nullptr;
  uint64_t best_size = 0;
  for (uint64_t each : record.members) {
    const Entry &member = entries_.at(each);
    if (member.is_static || member.is_declaration || offset < member.at) {
      continue;
    }
    // Of those of a union, the largest.
    uint64_t size = SizeOf(member.type);
    if (offset - member.at < size && size > best_size) {
      best = &member;
      best_size = size;
    }
  }
  return best;
}

std::vector<DebugTypes::Step> DebugTypes::StepsTo(const Entry &type,
                                                  uint64_t offset) const {
  std::vector<Step> steps;
  const Entry *at = &type;
  while (at != nullptr) {
    if (at->tag == "array_type") {
      uint64_t size = SizeOf(at->type);
      if (size == 0) break;
      offset %= size;
      steps.push_back({.record = "", .member = kElement});
      at = Plain(at->type);
      continue;
    }
    if (!IsRecord(at->tag)) break;
    const Entry *member = MemberOf(*at, offset);
    if (member == nullptr) break;
    // A base has no name.
    steps.push_back({.record = NameOf(*at), .member = member->name});
    offset -= member->at;
    at = Plain(member->type);
  }
  return steps;
}

std::optional<uint64_t> DebugTypes::SizeOfType(std::string_view type) const {
  const Entry *entry = Named(type);
  if (entry == nullptr || entry->size == 0) return std::nullopt;
  return entry->size;
}

std::optional<std::string> DebugTypes::MemberAt(std::string_view type,
                                                uint64_t offset) const {
  const Entry *entry = Named(type);
  std::optional<uint64_t> size = SizeOfType(type);
  if (entry == nullptr || !size.has_value()) return std::nullopt;
  return PathOf(StepsTo(*entry, offset % *size));
}

std::string DebugTypes::PathOf(const std::vector<Step> &steps) {
  auto is_own = [](const Step &step) {
    return step.member != kElement && !IsLibrarys(step.record);
  };
  size_t own = steps.size();
  while (own > 0 && !is_own(steps[own - 1])) --own;
  std::string path;
  for (size_t i = 0; i < steps.size(); ++i) {
    const Step &step = steps[i];
    if (own > 0 ? i >= own : !path.empty()) break;
    if (step.member == kElement) {
      absl::StrAppend(&path, kElement);
    } else if (!step.member.empty() && (own == 0 || is_own(step))) {
      absl::StrAppend(&path, ".", step.member);
    }
  }
  return path;
}

std::optional<std::string> DebugTypes::SlotOf(const Entry &table) const {
  constexpr std::string_view kMapPolicy = "FlatHashMapPolicy<";
  constexpr std::string_view kSetPolicy = "FlatHashSetPolicy<";
  // clang has a space between two `>`.
  std::string_view policy = absl::StripTrailingAsciiWhitespace(
      FirstTemplateArgument(table.name.substr(kTable.size())));
  size_t map = policy.find(kMapPolicy);
  if (map != std::string_view::npos) {
    // `<KEY, VALUE>` is the same for both.
    policy.remove_prefix(map + kMapPolicy.size() - 1);
    std::string name = NameOf(table);
    return absl::StrCat(ScopeOf(name), "::map_slot_type", policy);
  }
  size_t set = policy.find(kSetPolicy);
  if (set == std::string_view::npos) return std::nullopt;
  policy.remove_prefix(set + kSetPolicy.size());
  return std::string(FirstTemplateArgument(policy));
}

std::vector<const DebugTypes::Entry *absl_nullable> DebugTypes::PartsOf(
    const Entry &type) const {
  if (type.tag == "array_type") return {Plain(type.type)};
  std::vector<const Entry *absl_nullable> parts;
  if (!IsRecord(type.tag)) return parts;
  for (uint64_t each : type.members) {
    const Entry &member = entries_.at(each);
    if (!member.is_static) parts.push_back(Plain(member.type));
  }
  return parts;
}

std::optional<std::string> DebugTypes::TableSlotOf(
    std::string_view type) const {
  absl::btree_set<std::string> slots;
  std::vector<const Entry *absl_nullable> left = {Named(type)};
  while (!left.empty()) {
    const Entry *at = left.back();
    left.pop_back();
    if (at == nullptr) continue;
    if (at->name.starts_with(kTable)) {
      if (std::optional<std::string> slot = SlotOf(*at)) slots.insert(*slot);
      continue;
    }
    absl::c_copy(PartsOf(*at), std::back_inserter(left));
  }
  if (slots.size() != 1) return std::nullopt;
  return *slots.begin();
}

}  // namespace bedrock
