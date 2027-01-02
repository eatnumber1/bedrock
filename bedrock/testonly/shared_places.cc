// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/shared_places.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "bedrock/testonly/debug_types.h"
#include "bedrock/testonly/shared_trace.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

// `shrink-only` is //grows:grows_tool's.
constexpr std::string_view kHeader =
    "# What two requests that run at once share: the memory that one writes "
    "and\n"
    "# the other uses (bedrock/testonly/shared_memory.h), by who owns it. The\n"
    "# test fails when there is more, and when there is less.\n"
    "# shrink-only: lines\n"
    "# PAIR OWNER\n";

// Of the word that the byte is in.
uint64_t WordOf(uint64_t offset) {
  return offset / sizeof(uint64_t) * sizeof(uint64_t);
}

// The addresses in `output` with the lines of each, which a blank line ends.
std::vector<std::pair<uint64_t, std::vector<std::string_view>>> Answers(
    std::string_view output) {
  std::vector<std::pair<uint64_t, std::vector<std::string_view>>> answers;
  bool is_open = false;
  for (std::string_view line : absl::StrSplit(output, '\n')) {
    uint64_t address = 0;
    if (line.empty()) {
      is_open = false;
    } else if (is_open) {
      answers.back().second.push_back(line);
    } else if (absl::SimpleHexAtoi(line, &address)) {
      answers.emplace_back(address, std::vector<std::string_view>());
      is_open = true;
    }
  }
  return answers;
}

// Whether the function that has this name hands memory on, or is a library's.
bool IsPassedOver(std::string_view name) {
  constexpr std::array<std::string_view, 20> kBegins = {
      "__", "VALGRIND_", "operator new",
      "std::", "absl::", "void* absl::", "decltype",
      // What llvm-symbolizer can't read: a call of a lambda that takes `auto`.
      "_Z", "bedrock::syscalls::",
      // SQLite's.
      "dbMallocRawFinish", "dbReallocFinish", "mallocWithAlarm",
      "sqlite3DbMalloc", "sqlite3DbRealloc", "sqlite3Malloc",
      "sqlite3MemMalloc", "sqlite3MemRealloc", "sqlite3Realloc",
      "sqlite3_malloc", "sqlite3_realloc"};
  return absl::c_any_of(
      kBegins, [&](std::string_view begin) { return name.starts_with(begin); });
}

// The type of a block that the function with that name gets for a caller who
// names the type: of std::allocator<TYPE>::allocate or
// std::make_unique<TYPE>, or of googletest for the test itself, which has its
// fixture's members.
std::optional<std::string> AllocatedType(std::string_view function) {
  constexpr std::string_view kAllocator = "std::__1::allocator<";
  constexpr std::array<std::string_view, 2> kOfAType = {
      "std::__1::make_unique<", "testing::internal::TestFactoryImpl<"};
  for (size_t at = function.find(kAllocator); at != std::string_view::npos;
       at = function.find(kAllocator, at + 1)) {
    std::string_view rest = function.substr(at + kAllocator.size());
    std::string_view type = FirstTemplateArgument(rest);
    if (rest.substr(type.size()).starts_with(">::allocate")) {
      return std::string(type);
    }
  }
  for (std::string_view name : kOfAType) {
    size_t made = function.find(name);
    if (made == std::string_view::npos) continue;
    std::string_view type =
        FirstTemplateArgument(function.substr(made + name.size()));
    if (absl::ConsumeSuffix(&type, "[]")) {
      // `T []`.
      type = absl::StripTrailingAsciiWhitespace(type);
    }
    return std::string(type);
  }
  return std::nullopt;
}

// Where the slots begin in an Abseil table's block of `size` bytes, each slot
// with `slot_size`. They are at its end, and before them are 8 bytes and a
// control byte for each slot of the capacity, which is one less than a power of
// two, and 16 more (absl/container/internal/raw_hash_set.h,
// Abseil 20260817). A table of one slot has nothing before it. Up to
// kMostBlocked slots may be left out at the end. So one capacity alone fits.
std::optional<uint64_t> SlotsOf(uint64_t size, uint64_t slot_size) {
  constexpr uint64_t kControlBesides = 16;
  constexpr uint64_t kBesides = sizeof(uint64_t) + kControlBesides;
  constexpr uint64_t kLeastCapacity = 3;
  constexpr uint64_t kMostBlocked = 7;
  if (size == slot_size) return 0;
  for (uint64_t capacity = kLeastCapacity; capacity + kBesides < size;
       capacity = (2 * capacity) + 1) {
    uint64_t slots = (size - capacity - kBesides) / slot_size;
    if (slots <= capacity && slots > capacity / 2 &&
        slots + kMostBlocked >= capacity) {
      return size - (slots * slot_size);
    }
  }
  return std::nullopt;
}

void AddUse(const ByteUse &byte, PlaceUse &use) {
  use.is_read = use.is_read || byte.is_read;
  use.is_written = use.is_written || byte.is_written;
}

// A line for each of the two requests.
std::string UsesOf(const SharedPlace &place) {
  auto verb = [](const PlaceUse &use) -> std::string_view {
    if (!use.is_written) return "reads";
    return use.is_read ? "reads and writes" : "writes";
  };
  return absl::StrCat("  the first ", verb(place.first), ": ",
                      place.first.place, "\n  the second ", verb(place.second),
                      ": ", place.second.place);
}

class Names {
 public:
  Names(const SourcePlaces &code, const DebugTypes &types)
      : code_(code), types_(types) {}

  // Who owns the byte `offset` of `block`.
  std::string OwnerIn(const HeapBlock &block, uint64_t offset) const {
    std::vector<std::string> functions;
    for (uint64_t address : block.stack) {
      auto places = code_.find(address);
      if (places == code_.end()) continue;
      for (const SourcePlace &place : places->second) {
        functions.push_back(FunctionName(place.function));
        // All until here is traced_malloc.cc's.
        if (functions.back().starts_with("__wrap_")) functions.clear();
      }
    }
    bool is_table = absl::c_any_of(functions, [](std::string_view function) {
      return absl::StrContains(function, "AllocateBackingArray");
    });
    return (is_table ? InTable(functions, block, offset)
                     : OfAType(functions, block, offset))
        .value_or(MemoryOf(functions, offset));
  }

  // Where the program itself, and not a library that it calls, is at the first
  // of `addresses`.
  std::string UseAt(const absl::btree_set<uint64_t> &addresses) const {
    auto places = code_.find(*addresses.begin());
    if (places == code_.end() || places->second.empty()) return "?";
    const SourcePlace *best = &places->second.front();
    for (const SourcePlace &place : places->second) {
      if (absl::StrContains(place.line, "/c++/v1/") ||
          absl::StrContains(place.line, "abseil-cpp")) {
        continue;
      }
      best = &place;
      break;
    }
    std::string_view line = best->line;
    absl::ConsumePrefix(&line, "/proc/self/cwd/");
    return absl::StrCat(FunctionName(best->function), " at ", line);
  }

 private:
  // Abseil gets a table's memory in a function that no longer knows the type.
  // So it is the table of the class that the stack comes to first, and nothing
  // if that is a function of no class with a table.
  std::optional<std::string> InTable(const std::vector<std::string> &functions,
                                     const HeapBlock &block,
                                     uint64_t offset) const {
    for (const std::string &function : functions) {
      if (IsPassedOver(function)) continue;
      std::optional<std::string> slot = types_.TableSlotOf(ScopeOf(function));
      if (!slot.has_value()) continue;
      std::optional<uint64_t> size = types_.SizeOfType(*slot);
      if (!size.has_value()) return std::nullopt;
      std::optional<uint64_t> slots = SlotsOf(block.size, *size);
      if (!slots.has_value()) return std::nullopt;
      if (offset < *slots) {
        return absl::StrCat("control bytes of the table of ", *slot);
      }
      return WithMember(absl::StrCat("table of ", *slot), *slot,
                        offset - *slots);
    }
    return std::nullopt;
  }

  // If a function of the stack was asked for some of a type that it names.
  std::optional<std::string> OfAType(const std::vector<std::string> &functions,
                                     const HeapBlock &block,
                                     uint64_t offset) const {
    for (const std::string &function : functions) {
      std::optional<std::string> type = AllocatedType(function);
      if (!type.has_value()) continue;
      std::optional<uint64_t> size = types_.SizeOfType(*type);
      if (!size.has_value()) return std::nullopt;
      // `new T[]` has the number of them first if T has a destructor. Where it
      // leaves no rest it is as long as some T, and moves no member.
      uint64_t number = block.size % *size;
      if (offset < number) return absl::StrCat("number of ", *type, "[]");
      return WithMember(*type, *type, offset - number);
    }
    return std::nullopt;
  }

  // `owner` with the member at the byte `offset` of an array of `type`.
  std::optional<std::string> WithMember(std::string_view owner,
                                        std::string_view type,
                                        uint64_t offset) const {
    std::optional<std::string> member = types_.MemberAt(type, offset);
    if (!member.has_value()) return std::nullopt;
    return absl::StrCat(owner, *member);
  }

  static std::string MemoryOf(const std::vector<std::string> &functions,
                              uint64_t offset) {
    auto own = absl::c_find_if_not(functions, IsPassedOver);
    return absl::StrCat("memory of ", own == functions.end() ? "?" : *own, "+",
                        WordOf(offset));
  }

  const SourcePlaces &code_;
  const DebugTypes &types_;
};

// The row that stands for all words of the memory that `row` is a word of, and
// nothing if it is no such word.
std::optional<std::string> RowOfAllWords(std::string_view row) {
  static const absl::NoDestructor<RE2> kWord(
      R"((\S+ memory of .+)\+\d+(?: \(if the \w+ is before\))?)");
  std::string all;
  if (!RE2::FullMatch(row, *kWord, &all)) return std::nullopt;
  return all;
}

// What a list has wrong.
struct Differences {
  // The rows that it lacks.
  absl::btree_set<std::string> added;
  // Those of it that nothing is shared of.
  absl::btree_set<std::string> gone;
  // Those of it that another one stands for.
  absl::btree_set<std::string> covered;
};

Differences DifferencesOf(
    const absl::btree_set<std::string> &list,
    const absl::btree_map<std::string, std::string> &rows) {
  Differences differences = {.added = {}, .gone = list, .covered = {}};
  for (const auto &[row, use] : rows) {
    bool is_listed = list.contains(row);
    differences.gone.erase(row);
    std::optional<std::string> all = RowOfAllWords(row);
    if (all.has_value() && list.contains(*all)) {
      differences.gone.erase(*all);
      if (is_listed) differences.covered.insert(row);
    } else if (!is_listed) {
      differences.added.insert(row);
    }
  }
  return differences;
}

}  // namespace

SourcePlaces ParseSourcePlaces(std::string_view output) {
  SourcePlaces places;
  for (const auto &[address, lines] : Answers(output)) {
    std::vector<SourcePlace> &of_address = places[address];
    // A function and then its line.
    for (size_t i = 0; i + 1 < lines.size(); i += 2) {
      of_address.push_back({.function = std::string(lines[i]),
                            .line = std::string(lines[i + 1])});
    }
  }
  return places;
}

absl::StatusOr<absl::btree_map<uint64_t, std::string>> ParseVariables(
    std::string_view output) {
  absl::btree_map<uint64_t, std::string> variables;
  for (const auto &[address, lines] : Answers(output)) {
    // The name, then `ADDRESS SIZE`.
    uint64_t start = 0;
    if (lines.size() < 2 ||
        !absl::SimpleAtoi(lines[1].substr(0, lines[1].find(' ')), &start)) {
      return InternalErrorBuilder()
             << "llvm-symbolizer said no variable of " << absl::Hex(address);
    }
    // 0 if there is none.
    if (start == 0) continue;
    variables[address] = absl::StrCat(lines[0], "+", WordOf(address - start));
  }
  return variables;
}

void AddAddresses(const SharedBytes &shared, AskedAddresses &asked) {
  for (const SharedByte &byte : shared.bytes) {
    asked.code.insert(*byte.first.places.begin());
    asked.code.insert(*byte.second.places.begin());
    if (byte.block.has_value()) {
      const std::vector<uint64_t> &stack = shared.blocks[*byte.block].stack;
      asked.code.insert(stack.begin(), stack.end());
    } else if (!byte.is_mallocs) {
      asked.data.insert(byte.offset);
    }
  }
}

absl::StatusOr<SharedPlaces> PlacesOf(
    const SharedBytes &shared, const SourcePlaces &code,
    const absl::btree_map<uint64_t, std::string> &variables,
    const DebugTypes &types) {
  static const absl::NoDestructor<RE2> kVersion("absl::lts_[0-9]+::");
  Names names(code, types);
  SharedPlaces places;
  for (const SharedByte &byte : shared.bytes) {
    SharedPlace place = {.first = {.place = names.UseAt(byte.first.places)},
                         .second = {.place = names.UseAt(byte.second.places)}};
    std::string owner;
    if (byte.block.has_value()) {
      owner = names.OwnerIn(shared.blocks[*byte.block], byte.offset);
    } else if (byte.is_mallocs) {
      owner = "malloc";
    } else {
      auto variable = variables.find(byte.offset);
      if (variable == variables.end()) {
        return InternalErrorBuilder()
               << "nobody knows whose 0x" << absl::Hex(byte.offset)
               << " is, such as of a stack:\n"
               << UsesOf(place);
      }
      owner = variable->second;
    }
    RE2::GlobalReplace(&owner, *kVersion, "absl::");
    // The places of the first of its bytes stand for all.
    SharedPlace &all =
        places.try_emplace(std::move(owner), std::move(place)).first->second;
    AddUse(byte.first, all.first);
    AddUse(byte.second, all.second);
  }
  return places;
}

absl::btree_map<std::string, std::string> RowsOf(
    std::string_view pair, const SharedPlaces &first_before,
    const SharedPlaces &second_before) {
  absl::btree_map<std::string, std::string> rows;
  for (const auto &[owner, place] : first_before) {
    std::string_view order =
        second_before.contains(owner) ? "" : " (if the first is before)";
    rows[absl::StrCat(pair, " ", owner, order)] = UsesOf(place);
  }
  for (const auto &[owner, place] : second_before) {
    if (first_before.contains(owner)) continue;
    rows[absl::StrCat(pair, " ", owner, " (if the second is before)")] =
        UsesOf(place);
  }
  return rows;
}

absl::btree_set<std::string> ParseSharedList(std::string_view text) {
  absl::btree_set<std::string> rows;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    if (line.empty() || line.front() == '#') continue;
    rows.emplace(line);
  }
  return rows;
}

std::string RenderSharedList(
    std::string_view text,
    const absl::btree_map<std::string, std::string> &rows) {
  Differences differences = DifferencesOf(ParseSharedList(text), rows);
  std::string right(text.empty() ? kHeader : "");
  for (std::string_view line :
       absl::StrSplit(absl::StripSuffix(text, "\n"), '\n')) {
    if (text.empty() || differences.gone.contains(line) ||
        differences.covered.contains(line)) {
      continue;
    }
    absl::StrAppend(&right, line, "\n");
  }
  for (const std::string &row : differences.added) {
    absl::StrAppend(&right, row, "\n");
  }
  return right;
}

std::vector<std::string> CompareSharedList(
    const absl::btree_set<std::string> &list,
    const absl::btree_map<std::string, std::string> &rows) {
  Differences differences = DifferencesOf(list, rows);
  std::vector<std::string> failures;
  for (const std::string &row : differences.added) {
    failures.push_back(
        absl::StrCat("not in the list: ", row, "\n", rows.at(row)));
  }
  for (const std::string &row : differences.gone) {
    failures.push_back(absl::StrCat("no longer shared: ", row));
  }
  for (const std::string &row : differences.covered) {
    failures.push_back(
        absl::StrCat("in the list twice, as that without a word is: ", row));
  }
  return failures;
}

}  // namespace bedrock
