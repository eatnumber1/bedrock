// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/who_stores.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "absl/types/span.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/member_changes.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/equivalence/stand_ins.h"
#include "bedrock/equivalence/stores.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// source: C's char on every target of ours, 8 bits.
constexpr uint64_t kByte = 8;
// source: the bits of the masks of MemberChange.
constexpr uint64_t kWord = 64;
// source: the lines are `stores STRUCT MEMBER FUNCTION...`.
constexpr size_t kPlace = 2;
// source: the same line.
constexpr size_t kFunctions = 3;
constexpr std::string_view kStores = "stores";
constexpr std::string_view kKeeps = "keeps";
constexpr std::string_view kGives = "gives";
// source: the lines are `gives STRUCT MEMBER FUNCTION VALUE...`.
constexpr size_t kValues = 4;
// How a line says that no address is stored.
constexpr std::string_view kNone = "0";

// What a line is about.
struct Place {
  std::string type = {};
  size_t member = 0;
  std::optional<uint64_t> bit = {};  // or the whole member

  friend bool operator<(const Place &a, const Place &b) {
    return std::tie(a.type, a.member, a.bit) <
           std::tie(b.type, b.member, b.bit);
  }
};

std::string Name(const Place &place) {
  std::string name = absl::StrCat(place.type, " ", place.member);
  if (place.bit.has_value()) absl::StrAppend(&name, ":", *place.bit);
  return name;
}

// By the kind of a line, the functions that it has. By the beginning of a line
// that has a function, `gives FUNCTION`, the values.
using Lists = absl::btree_map<std::string, absl::btree_set<std::string>>;

std::string GivesOf(std::string_view function) {
  return absl::StrCat(kGives, " ", function);
}

absl::StatusOr<Place> ParsePlace(std::string_view type, std::string_view text) {
  std::pair<std::string_view, std::string_view> parts =
      absl::StrSplit(text, absl::MaxSplits(':', 1));
  Place place = {.type = std::string(type)};
  uint64_t bit = 0;
  bool has_bit = parts.first.size() != text.size();
  if (!absl::SimpleAtoi(parts.first, &place.member) ||
      (has_bit && !absl::SimpleAtoi(parts.second, &bit))) {
    return InvalidArgumentErrorBuilder()
           << "neither a member nor MEMBER:BIT: " << text;
  }
  if (has_bit) place.bit = bit;
  return place;
}

struct Line {
  Place place = {};
  std::string list = {};  // a key of Lists
  absl::btree_set<std::string> names = {};
};

absl::Status CheckKind(std::string_view kind, const Place &place) {
  if (kind == kKeeps && !place.bit.has_value()) {
    return InvalidArgumentErrorBuilder()
           << "what puts back a whole member stores it: keeps " << Name(place);
  }
  if (kind == kGives && place.bit.has_value()) {
    return InvalidArgumentErrorBuilder()
           << "a bit has no address: gives " << Name(place);
  }
  return absl::OkStatus();
}

absl::StatusOr<Line> ParseLine(absl::Span<const std::string> words) {
  const std::string &kind = words[0];
  bool is_gives = kind == kGives;
  bool is_known = is_gives || kind == kStores || kind == kKeeps;
  if (!is_known || words.size() <= (is_gives ? kValues : kPlace)) {
    return InvalidArgumentErrorBuilder()
           << "neither `stores STRUCT MEMBER` nor `keeps STRUCT MEMBER:BIT` "
              "nor `gives STRUCT MEMBER FUNCTION VALUE`: "
           << kind << " " << words[1];
  }
  ASSIGN_OR_RETURN(Place place, ParsePlace(words[1], words[kPlace]));
  RETURN_IF_ERROR(CheckKind(kind, place));
  absl::Span<const std::string> names =
      words.subspan(is_gives ? kValues : kFunctions);
  return Line{.place = std::move(place),
              .list = is_gives ? GivesOf(words[kFunctions]) : kind,
              .names = {names.begin(), names.end()}};
}

absl::StatusOr<absl::btree_map<Place, Lists>> ParseLines(
    std::string_view spec, std::string_view program) {
  ASSIGN_OR_RETURN(std::vector<std::vector<std::string>> lines,
                   SpecLines(spec, program));
  absl::btree_map<Place, Lists> places;
  for (const std::vector<std::string> &words : lines) {
    ASSIGN_OR_RETURN(Line line, ParseLine(words));
    if (!places[line.place].emplace(line.list, std::move(line.names)).second) {
      return InvalidArgumentErrorBuilder()
             << "two lines: " << line.list << " " << Name(line.place);
    }
  }
  if (places.empty()) return InvalidArgumentErrorBuilder() << "no line";
  return places;
}

// The kind of line that needs the function of `change`, or none if it does not
// write `bit`.
std::optional<std::string_view> KindOf(const MemberChange &change,
                                       std::optional<uint64_t> bit) {
  if (!bit.has_value() || !change.at.has_value()) return kStores;
  uint64_t begin = *change.at * kByte;
  if (*bit < begin || *bit - begin >= kWord) return std::nullopt;
  uint64_t mask = uint64_t{1} << (*bit - begin);
  if (((change.zeros | change.ones | change.others) & mask) != 0) {
    return kStores;
  }
  if ((change.kept & mask) != 0) return kKeeps;
  return std::nullopt;
}

absl::Status HasBit(const Module &module, const Place &place) {
  if (!place.bit.has_value()) return absl::OkStatus();
  // StoresOf() has found it.
  const Type &type = *module.structs.find(place.type)->second;
  uint64_t size = SizeOf(Known(type.members[place.member]));
  if (*place.bit / kByte < size) return absl::OkStatus();
  return InvalidArgumentErrorBuilder()
         << "no such bit: " << Name(place) << " has " << size << " bytes";
}

// By the kind of line that each needs, those who change `place`. Adds to
// `report` how.
Lists FindLists(const Place &place, const MemberStores &stores,
                WhoStores &report) {
  Lists found;
  for (const auto &[function, changes] : stores.by) {
    for (const MemberChange &change : changes) {
      std::optional<std::string_view> kind = KindOf(change, place.bit);
      if (!kind.has_value()) continue;
      found[*kind].insert(function);
      report.changes.push_back(absl::StrCat(
          *kind, " ", Name(place), " ", CxxName(function), ": ", Text(change)));
    }
  }
  return found;
}

// Adds to `report` what is in one of the two alone, by `name`, which a line may
// have. `line` is how the line begins.
void CompareLists(const absl::btree_set<std::string> &found,
                  absl::btree_set<std::string> listed, std::string_view line,
                  absl::FunctionRef<std::string(std::string_view)> name,
                  WhoStores &report) {
  for (const std::string &each : found) {
    if (listed.erase(each) != 0) continue;
    report.failures.push_back(absl::StrCat("in no line: ", line, name(each)));
  }
  for (const std::string &each : listed) {
    report.failures.push_back(
        absl::StrCat("not so, delete it: ", line, name(each)));
  }
}

// What `change` stores, as a line has it, or none if that is not known.
std::optional<std::string> ValueOf(const MemberChange &change,
                                   const Module &module) {
  const std::string &name = change.name;
  if (!name.empty()) {
    // What has no name has its number in the text for one, such as `0`. And
    // what is weak may be nowhere: then its address is null.
    bool is_known = !absl::c_all_of(name, absl::ascii_isdigit) &&
                    !module.weak.contains(name);
    return is_known ? std::optional(name) : std::nullopt;
  }
  // A "clear" may reach only some of the bytes, so it has no place.
  bool is_none = change.at.has_value() && change.zeros == ~uint64_t{0};
  return is_none ? std::optional<std::string>(kNone) : std::nullopt;
}

// Whether the functions that have a line `gives` store only what it says.
void CheckValues(const Module &module, const Place &place, const Lists &lists,
                 const MemberStores &stores, WhoStores &report) {
  for (const auto &[list, values] : lists) {
    std::string_view function = list;
    if (!absl::ConsumePrefix(&function, GivesOf(""))) continue;
    std::string line =
        absl::StrCat(kGives, " ", Name(place), " ", CxxName(function), " ");
    absl::btree_set<std::string> found;
    auto changes = stores.by.find(function);
    if (changes != stores.by.end()) {
      for (const MemberChange &change : changes->second) {
        std::optional<std::string> value = ValueOf(change, module);
        if (value.has_value()) {
          found.insert(*std::move(value));
        } else {
          report.failures.push_back(
              absl::StrCat("not known: ", line, Text(change)));
        }
      }
    }
    // A line has a variable by its symbol.
    CompareLists(
        found, values, line,
        [](std::string_view symbol) { return std::string(symbol); }, report);
  }
}

void CheckPlace(const Module &module, const Place &place, Lists lists,
                const MemberStores &stores, WhoStores &report) {
  Lists found = FindLists(place, stores, report);
  for (std::string_view kind : {kStores, kKeeps}) {
    CompareLists(found[kind], lists[kind],
                 absl::StrCat(kind, " ", Name(place), " "), CxxName, report);
  }
  CheckValues(module, place, lists, stores, report);
  for (const std::string &function : found[kKeeps]) {
    report.pairs.insert(
        absl::StrCat(kKeeps, " ", Name(place), " ", CxxName(function)));
  }
}

// `assumed` of MemberStores, with a function by its C++ name.
std::string PairOf(std::string_view assumed) {
  std::pair<std::string_view, std::string_view> parts =
      absl::StrSplit(assumed, absl::MaxSplits(' ', 1));
  if (parts.second.empty()) return std::string(assumed);
  return absl::StrCat(parts.first, " ", CxxName(parts.second));
}

}  // namespace

absl::StatusOr<AddressRange> ParseRange(std::string_view text) {
  std::pair<std::string_view, std::string_view> ends =
      absl::StrSplit(text, absl::MaxSplits('-', 1));
  AddressRange range;
  if (!absl::SimpleHexAtoi(ends.first, &range.low) ||
      !absl::SimpleHexAtoi(ends.second, &range.high) ||
      range.low > range.high) {
    return InvalidArgumentErrorBuilder() << "not LOW-HIGH: " << text;
  }
  return range;
}

absl::StatusOr<WhoStores> FindWhoStores(
    std::string_view program, std::string_view spec,
    std::span<const AddressRange> no_objects,
    std::span<const std::string> distances) {
  ASSIGN_OR_RETURN(auto places, ParseLines(spec, program));
  ASSIGN_OR_RETURN(Module module, ParseProgram(program));
  RETURN_IF_ERROR(UseStandIns(module));
  WhoStores report;
  // One reading of the program does for all bits of a member.
  absl::btree_map<std::pair<std::string, size_t>, MemberStores> members;
  for (const auto &[place, lists] : places) {
    std::pair member(place.type, place.member);
    auto found = members.find(member);
    if (found == members.end()) {
      ASSIGN_OR_RETURN(
          MemberStores stores,
          StoresOf(module, place.type, place.member, no_objects, distances));
      for (const std::string &assumed : stores.assumed) {
        report.pairs.insert(PairOf(assumed));
      }
      found = members.emplace(std::move(member), std::move(stores)).first;
    }
    RETURN_IF_ERROR(HasBit(module, place));
    CheckPlace(module, place, lists, found->second, report);
  }
  return report;
}

}  // namespace bedrock
