// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/member_changes.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "bedrock/equivalence/call_numbers.h"
#include "bedrock/equivalence/intrinsics.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/known_bits.h"
#include "bedrock/equivalence/term.h"

namespace bedrock {
namespace {

// source: C's char on every target of ours, 8 bits.
constexpr int kByte = 8;
// source: the bits of the masks of MemberChange, and its bytes.
constexpr int kWord = 64;
constexpr uint64_t kWordBytes = kWord / kByte;
constexpr std::string_view kClear = "clear";
constexpr uint64_t kAll = ~uint64_t{0};
constexpr uint64_t kLowByte = (1 << kByte) - 1;
constexpr uint64_t kEachByte = kAll / kLowByte;  // 1 in each byte

class Describer {
 public:
  Describer(const absl::btree_map<std::string, FunctionStores> &stores,
            uint64_t size)
      : stores_(stores), size_(size) {}

  absl::btree_set<MemberChange> Describe(std::string_view function) {
    const FunctionStores &stores = stores_.at(function);
    CallNumbers numbers(*stores.function, Unknown(*stores.function), terms_);
    for (const Instruction &start : stores.starts) {
      starts_.push_back(numbers.OfStep(start));
    }
    AddSites(stores, std::nullopt, numbers);
    return std::move(changes_);
  }

 private:
  using Site = FunctionStores::Site;

  // NOLINTBEGIN(misc-no-recursion): these go as deep as calls are in calls, and
  // open_ ends a function that calls itself.
  void AddSites(const FunctionStores &stores, std::optional<size_t> parameter,
                CallNumbers &numbers) {
    const absl::btree_set<Site> &sites = stores.sites.at(parameter);
    for (const auto &[instruction, operand] : sites) {
      const Value &callee = instruction->callee;
      auto known = stores_.find(callee.name);
      auto next = sites.upper_bound(Site(instruction, operand));
      if (operand.has_value() && known != stores_.end() &&
          known->second.sites.contains(operand)) {
        AddCall(*instruction, *operand, known->second, numbers);
      } else if (operand.has_value() || next == sites.end() ||
                 next->first != instruction ||
                 callee.kind == Value::Kind::kGlobal) {
        AddChange(*stores.function, *instruction, operand, numbers);
      }  // Else the operand that comes next says more.
    }
  }
  void AddCall(const Instruction &call, size_t operand,
               const FunctionStores &callee, CallNumbers &numbers) {
    const std::string &name = callee.function->name;
    bool is_first = open_.insert(name).second;
    // Each time it calls itself it may get something else. That is read once,
    // as if nothing were known of it.
    if (!is_first && !unknown_.emplace(name, operand).second) return;
    std::vector<TermRef> arguments = Unknown(*callee.function);
    if (is_first && IsCalledAsItIs(call, *callee.function)) {
      absl::c_transform(
          call.operands, arguments.begin(),
          [&](const Value &argument) { return numbers.Of(argument); });
    }
    CallNumbers inner(*callee.function, arguments, terms_);
    AddSites(callee, operand, inner);
    if (is_first) open_.erase(name);
  }
  // NOLINTEND(misc-no-recursion)
  // Another file may have declared it with other parameters.
  static bool IsCalledAsItIs(const Instruction &call,
                             const Function &function) {
    return absl::c_equal(call.operands, function.parameters,
                         [](const Value &given, const Value &parameter) {
                           return ArePassedAlike(Known(given.type),
                                                 Known(parameter.type));
                         });
  }
  std::vector<TermRef> Unknown(const Function &function) {
    std::vector<TermRef> arguments;
    arguments.reserve(function.parameters.size());
    for (const Value &parameter : function.parameters) {
      arguments.push_back(
          terms_.FreshSymbol(WidthOf(Known(parameter.type)), parameter.name));
    }
    return arguments;
  }

  // How far `address` is in the member, if that is known.
  std::optional<uint64_t> PlaceOf(TermRef address) {
    for (TermRef start : starts_) {
      TermRef distance = terms_.Subtract(address, start);
      if (IsConstant(distance) && distance->value < size_) {
        return distance->value;
      }
    }
    return std::nullopt;
  }

  void AddChange(const Function &function, const Instruction &instruction,
                 std::optional<size_t> operand, CallNumbers &numbers) {
    MemberChange change = {.where = function.name,
                           .how = HowOf(instruction, numbers),
                           .others = kAll};
    if (change.how == kClear) {
      KnownBits byte =
          KnownBitsOf(numbers.Of(instruction.operands[1]), nothing_);
      change.zeros = (byte.zeros & kLowByte) * kEachByte;
      change.ones = (byte.ones & kLowByte) * kEachByte;
      change.others = ~(change.zeros | change.ones);
    } else if (operand.has_value()) {
      TermRef address = numbers.Of(instruction.operands[*operand]);
      std::optional<uint64_t> place = PlaceOf(address);
      if (place.has_value() && instruction.code != Code::kCall) {
        SetBits(function, instruction, *place, numbers, change);
      } else if (place.has_value() && size_ <= kWordBytes &&
                 IsAssembly(instruction)) {
        // In a larger one it may go on from there, as `bts` does in a bitmap.
        change.at = 0;
      }
    }
    changes_.insert(std::move(change));
  }
  static bool IsAssembly(const Instruction &call) {
    return call.callee.kind == Value::Kind::kAssembly;
  }
  std::string HowOf(const Instruction &instruction, CallNumbers &numbers) {
    if (instruction.code == Code::kStore) return "store";
    if (instruction.code != Code::kCall) return "atomic";
    const std::string &name = instruction.callee.name;
    if (IsAssembly(instruction)) {
      return absl::StrCat(
          name, " (",
          absl::StrJoin(
              instruction.operands, ", ",
              [&](std::string *absl_nonnull out, const Value &operand) {
                absl::StrAppend(out, Given(numbers.Of(operand)));
              }),
          ")");
    }
    return IsFill(name) ? std::string(kClear) : "copy";
  }
  std::string Given(TermRef term) {
    if (IsConstant(term)) {
      return absl::StrCat(SignedBits(term->value, term->width));
    }
    std::optional<uint64_t> place = PlaceOf(term);
    return place.has_value() ? absl::StrCat("&", *place) : "?";
  }

  // A store, or an atomic operation, `place` bytes into the member.
  void SetBits(const Function &function, const Instruction &instruction,
               uint64_t place, CallNumbers &numbers, MemberChange &change) {
    bool is_store = instruction.code == Code::kStore;
    const Value &value =
        is_store ? instruction.operands[0] : instruction.operands.back();
    uint64_t size = SizeOf(Known(value.type));
    uint64_t begin = place % kWordBytes;
    if (!IsScalar(Known(value.type)) || begin + size > kWordBytes) return;
    change.at = place - begin;
    TermRef number = numbers.Of(value);
    KnownBits bits = KnownBitsOf(number, nothing_);
    // source: LLVM's language, "store": a number of fewer bits has zeros above.
    uint64_t all = MostOf(static_cast<int>(size) * kByte);
    bits.zeros |= all & ~MostOf(number->width);
    if (is_store) {
      bits.kept = KeptBits(function, instruction, number, numbers);
      change.name = NameOf(number);
    }
    bits = Written(instruction, bits, change.others);
    int by = static_cast<int>(begin) * kByte;
    change.zeros = bits.zeros << by;
    change.ones = bits.ones << by;
    change.kept = bits.kept << by;
    change.others = (change.others & all) << by;
  }
  // The variable or function whose address `number` is, or nothing.
  static std::string NameOf(TermRef number) {
    // What is not known is a symbol too, but FreshSymbol marks its name.
    bool is_known = number->op == Op::kSymbol && number->width == kWord &&
                    !absl::StrContains(number->name, '!');
    return is_known ? number->name : "";
  }
  // What becomes of the bits of the member if the operand has `bits`. Sets
  // `others`, whose bits above the operand mean nothing.
  static KnownBits Written(const Instruction &instruction,
                           const KnownBits &bits, uint64_t &others) {
    others = ~(bits.zeros | bits.ones | bits.kept);
    std::string_view word = instruction.word;
    if (instruction.code != Code::kAtomic || word == "xchg") return bits;
    if (word == "or") return {.ones = bits.ones};
    if (word == "and") return {.zeros = bits.zeros};
    others = word == "xor" ? ~bits.zeros : kAll;
    return {};
  }
  // The bits of `number`, which is what `store` stores, that `function` loaded
  // from there before, and that nothing may have changed since.
  uint64_t KeptBits(const Function &function, const Instruction &store,
                    TermRef number, CallNumbers &numbers) {
    TermRef address = numbers.Of(store.operands[1]);
    uint64_t kept = 0;
    for (const Block &block : function.blocks) {
      for (size_t i = 0; i < block.instructions.size(); ++i) {
        const Instruction &each = block.instructions[i];
        if (each.code != Code::kLoad ||
            numbers.Of(each.operands[0]) != address) {
          continue;
        }
        Value old = {.kind = Value::Kind::kRegister,
                     .type = each.type,
                     .name = each.result};
        uint64_t bits = KnownBitsOf(number, numbers.Of(old)).kept;
        if (bits == 0) continue;
        if (IsAsLoaded(function, {.block = &block, .next = i + 1}, store,
                       numbers)) {
          kept |= bits;
        }
      }
    }
    return kept;
  }

  // A way through a function: what comes next, and whether something before may
  // have changed what is asked for.
  struct Way {
    const Block *absl_nonnull block;
    size_t next = 0;
    bool is_changed = false;
  };
  // Whether nothing may have changed what `store` stores to on any way to it
  // from the load before `start`.
  bool IsAsLoaded(const Function &function, const Way &start,
                  const Instruction &store, CallNumbers &numbers) {
    const Instruction &load = start.block->instructions[start.next - 1];
    absl::flat_hash_set<std::pair<size_t, bool>> seen;
    std::vector<Way> ways = {start};
    while (!ways.empty()) {
      Way way = ways.back();
      ways.pop_back();
      const Instruction *absl_nullable end = Follow(way, load, store, numbers);
      if (end == &store) return false;
      if (end == &load) continue;
      for (const std::string &label : way.block->instructions.back().labels) {
        size_t block = function.block_index.at(label);
        if (!seen.emplace(block, way.is_changed).second) continue;
        ways.push_back(
            {.block = &function.blocks[block], .is_changed = way.is_changed});
      }
    }
    return true;
  }
  // Goes to the end of the block, or to what it gives: `load`, which starts
  // again, or `store` behind a change.
  const Instruction *absl_nullable Follow(Way &way, const Instruction &load,
                                          const Instruction &store,
                                          CallNumbers &numbers) {
    for (; way.next < way.block->instructions.size(); ++way.next) {
      const Instruction &each = way.block->instructions[way.next];
      if (&each == &load || (&each == &store && way.is_changed)) return &each;
      way.is_changed = way.is_changed || MayChange(each, store, numbers);
    }
    return nullptr;
  }
  // Whether `each` may change what `store` stores to.
  bool MayChange(const Instruction &each, const Instruction &store,
                 CallNumbers &numbers) {
    if (each.code == Code::kCall) return !ChangesNoMemory(each.callee.name);
    if (each.code == Code::kAtomic || each.code == Code::kExchange) return true;
    if (each.code != Code::kStore || numbers.IsOfAVariable(each.operands[1])) {
      return false;
    }
    TermRef distance = terms_.Subtract(numbers.Of(each.operands[1]),
                                       numbers.Of(store.operands[1]));
    // Where it is before the other, the distance is a large number.
    return !IsConstant(distance) ||
           distance->value < SizeOf(Known(store.operands[0].type)) ||
           -distance->value < SizeOf(Known(each.operands[0].type));
  }

  const absl::btree_map<std::string, FunctionStores> &stores_;
  uint64_t size_;
  Terms terms_;
  TermRef nothing_ = terms_.Symbol(1, "nothing");  // no number has its bits
  std::vector<TermRef> starts_;
  absl::btree_set<std::string> open_;  // the calls that are being read
  // What calls itself, with the parameter that the address is in.
  absl::btree_set<std::pair<std::string, size_t>> unknown_;
  absl::btree_set<MemberChange> changes_;
};

}  // namespace

std::string Text(const MemberChange &change) {
  std::string text = absl::StrCat(change.where, ": ", change.how);
  if (change.at.has_value()) absl::StrAppend(&text, " at ", *change.at);
  for (auto [name, bits] :
       std::initializer_list<std::pair<std::string_view, uint64_t>>{
           {"ones", change.ones},
           {"zeros", change.zeros},
           {"kept", change.kept},
           {"others", change.others}}) {
    if (bits != 0) absl::StrAppend(&text, " ", name, " ", absl::Hex(bits));
  }
  if (!change.name.empty()) absl::StrAppend(&text, " address ", change.name);
  return text;
}

absl::btree_set<MemberChange> ChangesBy(
    const absl::btree_map<std::string, FunctionStores> &stores,
    std::string_view function, uint64_t size) {
  return Describer(stores, size).Describe(function);
}

}  // namespace bedrock
