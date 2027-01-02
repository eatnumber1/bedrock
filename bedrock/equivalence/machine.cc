// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/machine.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/fixed_array.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/program.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/term.h"
#include "bedrock/status.h"

namespace bedrock {

bool IsIntrinsic(std::string_view name) {
  static const absl::NoDestructor<absl::btree_set<std::string_view>> kCalled(
      {"llvm.trap", "llvm.x86.avx.vzeroupper", "llvm.va_start.p0",
       "llvm.va_copy.p0", "llvm.va_end.p0"});
  return name.starts_with("llvm.") && !kCalled->contains(name);
}

namespace {

// source: C's char on every target of ours, 8 bits.
constexpr int kByte = 8;
// source: the System V ABI of x86-64: an address has 64 bits.
constexpr int kAddress = 64;
constexpr std::string_view kConstantAddress =
    "a use of memory at a constant address";
// chosen: enough of a name to know it by.
constexpr size_t kMostShown = 60;
// chosen: after so many blocks, the solver is asked whether an input takes the
// way at all, which could be a loop without an end otherwise.
constexpr int kBlocksUntilAsked = 32;
// chosen: more blocks than a loop of a constant length has in what was
// compared so far. A way that goes on beyond it is in a loop that the two
// versions do not share.
constexpr int kMostBlocks = 1000;
// chosen: for a call that goes around once or twice. Each turn more multiplies
// the ways where a case is looked for, and where there is none all are gone.
constexpr int kMostTurns = 2;
// chosen: far more than one takes that has two nested loops.
constexpr int kMostBlocksOfPredicate = 1'000'000;

// That LLVM keeps such a number in as many bytes as SizeOf has. A bit-field of
// three bytes is not what a number of four is. One bit is a byte of 0 or 1.
absl::Status IsWhole(int bits) {
  if (bits == 1) return absl::OkStatus();
  if (bits >= kByte && std::has_single_bit(static_cast<unsigned>(bits))) {
    return absl::OkStatus();
  }
  return UnimplementedErrorBuilder()
         << "an integer of " << bits << " bits in memory";
}

// A number that `term` is a multiple of, if none of its sums wraps.
// NOLINTBEGIN(misc-no-recursion): it goes as deep as terms are in terms.
uint64_t FactorOf(TermRef term) {
  if (IsConstant(term)) return term->value;
  if (term->op == Op::kZeroExtend) return FactorOf(term->arguments[0]);
  uint64_t factor = 1;
  if (term->op == Op::kMultiply) {
    for (TermRef part : term->arguments) factor *= FactorOf(part);
  } else if (term->op == Op::kLinear) {
    factor = term->value;
    for (size_t i = 0; i < term->arguments.size(); ++i) {
      factor = std::gcd(factor,
                        term->coefficients[i] * FactorOf(term->arguments[i]));
    }
  }
  return factor;
}

// Of a promise such as `align 8` or `dereferenceable(8)`.
uint64_t NumberIn(std::string_view promise) {
  // source: LLVM's language has decimal numbers.
  constexpr uint64_t kBase = 10;
  uint64_t number = 0;
  for (char digit : promise) {
    if (absl::ascii_isdigit(static_cast<unsigned char>(digit))) {
      number = (number * kBase) + static_cast<uint64_t>(digit - '0');
    }
  }
  return number;
}

// Whether what a variable or a memory holds was set, by its name.
Unset UnsetOf(TermRef any) {
  if (any->name.starts_with(kUndefined)) return Unset::kYes;
  return any->name.starts_with(kPerhapsUndefined) ? Unset::kPerhaps
                                                  : Unset::kNo;
}

// Goes back through the writes to a memory, past the calls that left one. Of
// what such a call found and is said to set, the writes before it are left out.
class WritesBack {
 public:
  WritesBack(const Terms &terms ABSL_ATTRIBUTE_LIFETIME_BOUND, TermRef memory)
      : terms_(terms), memory_(memory) {}

  // The last one that is left, or null.
  const Term *absl_nullable Next() {
    for (;;) {
      if (memory_->arguments.empty()) {
        if (!PassCall()) return nullptr;
        continue;
      }
      TermRef write = memory_;
      memory_ = write->arguments[0];
      const Term *variable = VariableOf(write->arguments[1]);
      if (variable == nullptr || !found_.contains(Known(variable))) {
        return write;
      }
    }
  }
  // After the last: what was there first.
  TermRef memory() const { return memory_; }
  // Whether one of the calls found `variable`, and is not said to set it.
  bool MayLeaveUnset(TermRef variable) const {
    return may_leave_any_unset_ || left_unset_.contains(variable);
  }

 private:
  // Goes to what was there before a call, if one left the memory. False if none
  // did, or one that set all of it.
  bool PassCall() {
    const Terms::LeftByCall *left = terms_.FindLeft(memory_);
    if (left == nullptr || (left->sets && !left->found.has_value())) {
      return false;
    }
    if (left->sets) {
      found_.insert(left->found->begin(), left->found->end());
    } else if (left->found.has_value()) {
      left_unset_.insert(left->found->begin(), left->found->end());
    } else {
      may_leave_any_unset_ = true;
    }
    memory_ = left->before;
    return true;
  }

  const Terms &terms_;
  TermRef memory_;
  absl::flat_hash_set<TermRef> found_;
  absl::flat_hash_set<TermRef> left_unset_;
  bool may_leave_any_unset_ = false;
};

// The part of a variable that a write is to, or a copy is from: its begin, if
// that is known.
std::optional<uint64_t> OffsetIn(TermRef address) {
  if (address->op != Op::kLinear) return 0;
  if (address->arguments.size() > 1) return std::nullopt;
  return address->value;
}

// Whether `load` is of a place in a variable that was unset before a call, and
// that the call is not said to set.
bool IsLeftUnset(Terms &terms, TermRef load) {
  TermRef memory = load->arguments[0];
  const Term *variable = VariableOf(load->arguments[1]);
  if (variable == nullptr) return false;
  std::optional<uint64_t> offset = OffsetIn(load->arguments[1]);
  if (!offset.has_value()) return false;
  WritesBack writes(terms, memory);
  while (writes.Next() != nullptr) {
  }
  if (!writes.MayLeaveUnset(Known(variable))) return false;
  std::vector<bool> is_unset = UnsetBytes(terms, memory, Known(variable));
  uint64_t size = static_cast<uint64_t>(load->width) / kByte;
  for (uint64_t i = *offset; i < is_unset.size() && i - *offset < size; ++i) {
    if (is_unset[i]) return true;
  }
  return false;
}

// Finds what of a term nothing has set.
class UnsetFinder {
 public:
  explicit UnsetFinder(Terms &terms ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : terms_(terms) {}

  Unset Find(TermRef term) {
    Look(term);
    if (found_ == Unset::kNo && part_ != nullptr) found_ = part_->found_;
    return found_;
  }

 private:
  void Look(TermRef term) {
    if (found_ == Unset::kYes || !seen_.insert(term).second) return;
    if (term->op == Op::kSymbol || term->op == Op::kAnyMemory) {
      Add(UnsetOf(term));
    }
    std::span<const TermRef> parts = term->arguments;
    if (term->op == Op::kLoad && (parts[0]->op != Op::kAnyMemory ||
                                  terms_.FindLeft(parts[0]) != nullptr)) {
      if (IsLeftUnset(terms_, term)) Add(Unset::kYes);
      LookIn(parts[0], parts[1]);
      parts = parts.subspan(1);
    }
    for (TermRef part : parts) Look(part);
  }

  // Of a memory where some was written, and that is read at `address` or beside
  // it. What of it is read is not known, so what is not set there is so
  // perhaps.
  void LookIn(TermRef memory, TermRef address) {
    if (!is_part_) {
      if (part_ == nullptr) part_ = std::make_unique<UnsetFinder>(Part(terms_));
      part_->LookIn(memory, address);
      return;
    }
    const Term *variable = VariableOf(address);
    TermRef place = variable == nullptr ? address : variable;
    if (!looked_in_.emplace(memory, place).second) return;
    WritesBack writes(terms_, memory);
    while (const Term *write = writes.Next()) {
      if (terms_.IsElsewhere(address, write->arguments[1])) continue;
      if (write->op == Op::kCopy) {
        LookIn(write->arguments[kReadMemory], write->arguments[kReadAddress]);
      } else {
        Look(write->arguments.back());
      }
    }
    Add(UnsetOf(writes.memory()));
  }

  void Add(Unset unset) {
    if (is_part_) unset = std::min(unset, Unset::kPerhaps);
    found_ = std::max(found_, unset);
  }
  static UnsetFinder Part(Terms &terms ABSL_ATTRIBUTE_LIFETIME_BOUND) {
    UnsetFinder part(terms);
    part.is_part_ = true;
    return part;
  }

  Terms &terms_;
  Unset found_ = Unset::kNo;
  bool is_part_ = false;
  // Finds what is so perhaps.
  absl_nullable std::unique_ptr<UnsetFinder> part_;
  absl::flat_hash_set<TermRef> seen_;
  absl::flat_hash_set<std::pair<TermRef, TermRef>> looked_in_;
};
// NOLINTEND(misc-no-recursion)

}  // namespace

Oracle::~Oracle() = default;

absl::StatusOr<bool> Oracle::Proves(const Path &path, TermRef goal) {
  ASSIGN_OR_RETURN(Answer answer, AnswerTo(path, goal));
  return answer == Answer::kHolds;
}

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as copies of copies.
Unset FindUnset(Terms &terms, TermRef term) {
  return UnsetFinder(terms).Find(term);
}

namespace {

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as copies of copies.
Unset UnsetOfWrite(Terms &terms, TermRef write) {
  return write->op == Op::kCopy
             ? UnsetOfMemory(terms, write->arguments[kReadMemory])
             : FindUnset(terms, write->arguments.back());
}

}  // namespace

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as copies of copies.
Unset UnsetOfMemory(Terms &terms, TermRef memory) {
  WritesBack writes(terms, memory);
  while (const Term *write = writes.Next()) {
    if (UnsetOfWrite(terms, Known(write)) != Unset::kNo) return Unset::kPerhaps;
  }
  return UnsetOf(writes.memory());
}

bool MayGiveUnset(Terms &terms, TermRef memory) {
  WritesBack writes(terms, memory);
  while (const Term *write = writes.Next()) {
    if (VariableOf(write->arguments[1]) == nullptr &&
        UnsetOfWrite(terms, Known(write)) != Unset::kNo) {
      return true;
    }
  }
  return UnsetOf(writes.memory()) != Unset::kNo;
}

namespace {

std::optional<uint64_t> SizeOfWrite(TermRef write) {
  if (write->op == Op::kStore) {
    return static_cast<uint64_t>(write->arguments.back()->width / kByte);
  }
  TermRef size = write->arguments[write->op == Op::kFill ? 2 : kReadSize];
  if (!IsConstant(size)) return std::nullopt;
  return size->value;
}

TermRef LengthOf(Terms &terms, TermRef write) {
  if (write->op == Op::kStore) {
    return terms.Constant(kAddress, SizeOfWrite(write).value_or(0));
  }
  return write->arguments[write->op == Op::kFill ? 2 : kReadSize];
}

// Whether what is read of `memory` from `address` on may be unset.
// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as copies of copies.
bool MayReadUnset(Terms &terms, TermRef memory, TermRef address) {
  WritesBack writes(terms, memory);
  while (const Term *write = writes.Next()) {
    if (!terms.IsElsewhere(address, write->arguments[1]) &&
        UnsetOfWrite(terms, Known(write)) != Unset::kNo) {
      return true;
    }
  }
  return UnsetOf(writes.memory()) != Unset::kNo;
}

// Of each byte that `write` writes, whether it may be unset. The last answer
// goes for all that come after it.
// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as copies of copies.
std::vector<bool> UnsetIn(Terms &terms, TermRef write) {
  bool is_unset = UnsetOfWrite(terms, write) != Unset::kNo;
  if (!is_unset || write->op != Op::kCopy) return {is_unset};
  TermRef from = write->arguments[kReadAddress];
  const Term *variable = VariableOf(from);
  if (variable == nullptr) {
    return {MayReadUnset(terms, write->arguments[kReadMemory], from)};
  }
  std::optional<uint64_t> offset = OffsetIn(from);
  if (!offset.has_value()) return {true};
  std::vector<bool> bytes =
      UnsetBytes(terms, write->arguments[kReadMemory], variable);
  bytes.erase(bytes.begin(),
              bytes.begin() + static_cast<ptrdiff_t>(
                                  std::min<uint64_t>(*offset, bytes.size())));
  bytes.push_back(false);
  return bytes;
}

// The bytes that one write may write, and whether it writes each of them.
struct Written {
  uint64_t begin = 0;
  uint64_t end = 0;
  bool is_certain = false;
  std::vector<bool> is_unset = {};  // as UnsetIn gives it
};

// Of a variable of `size` bytes, to which `write` goes.
// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as copies of copies.
Written WrittenBy(Terms &terms, TermRef write, uint64_t size) {
  std::vector<bool> is_unset = UnsetIn(terms, write);
  std::optional<uint64_t> begin = OffsetIn(write->arguments[1]);
  std::optional<uint64_t> length = SizeOfWrite(write);
  if (begin.has_value() && length.has_value()) {
    return {.begin = *begin,
            .end = std::min(*begin + *length, size),
            .is_certain = true,
            .is_unset = std::move(is_unset)};
  }
  return {.end = size, .is_unset = {absl::c_linear_search(is_unset, true)}};
}

// What `facts` tell of objects, on all ways or on some.
std::vector<TermRef> ToldIn(std::span<const TermRef> facts) {
  std::vector<TermRef> told;
  absl::flat_hash_set<TermRef> seen;
  std::vector<TermRef> open(facts.begin(), facts.end());
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    // What is read from a memory tells of none.
    if (at->op == Op::kLoad || !seen.insert(at).second) continue;
    if (at->op == Op::kApply &&
        (at->name == kHasObject || at->name == kIsObject ||
         at->name.starts_with(kIsSet))) {
      told.push_back(at);
      continue;
    }
    open.insert(open.end(), at->arguments.begin(), at->arguments.end());
  }
  return told;
}

// The objects that `facts` tell of.
std::vector<TermRef> ObjectsIn(std::span<const TermRef> facts) {
  std::vector<TermRef> objects = ToldIn(facts);
  std::erase_if(objects, [](TermRef at) { return at->name != kHasObject; });
  return objects;
}

// The bytes that `facts` tell to be set, each in one memory.
std::vector<TermRef> SetIn(std::span<const TermRef> facts) {
  std::vector<TermRef> bytes = ToldIn(facts);
  std::erase_if(bytes,
                [](TermRef at) { return !at->name.starts_with(kIsSet); });
  return bytes;
}

// What a fact is called that bytes are set in `memory`.
std::string SetInMemory(TermRef memory) {
  return absl::StrCat(kIsSet, " in ", memory->id);
}

// Whether `write` is of bytes that are as set as what was there before. The
// program may write such a byte elsewhere, and then it has read it.
bool LeavesSet(TermRef write) {
  const Term *memory = nullptr;
  const Term *from = nullptr;
  if (write->op == Op::kCopy) {
    memory = write->arguments[kReadMemory];
    from = write->arguments[kReadAddress];
  } else if (TermRef value = write->arguments.back();
             write->op == Op::kStore && value->op == Op::kLoad) {
    memory = value->arguments[0];
    from = value->arguments[1];
  }
  return memory != nullptr && memory->name.starts_with(kLeftSet) &&
         from == write->arguments[1];
}

// Whether both are sums that have a number in common, or are one.
bool SharesPart(TermRef a, TermRef b) {
  auto parts_of = [](const TermRef &term) {
    return term->op == Op::kLinear ? std::span<const TermRef>(term->arguments)
                                   : std::span(&term, 1);
  };
  return absl::c_any_of(parts_of(a), [&](TermRef part) {
    return absl::c_linear_search(parts_of(b), part);
  });
}

// What a proof checks while it is in the function that is declared so.
bool IsFollowed(std::string_view attribute) {
  return attribute == "willreturn" || attribute == "memory(none)";
}

}  // namespace

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as copies of copies.
std::vector<bool> UnsetBytes(Terms &terms, TermRef memory, TermRef variable) {
  uint64_t size = ExtentOf(variable).value_or(Extent{}).size;
  std::vector<bool> is_unset;
  is_unset.resize(size);
  // Whether a later write set it.
  absl::FixedArray<bool> is_done(size, false);
  WritesBack writes(terms, memory);
  while (const Term *write = writes.Next()) {
    // MayGiveUnset() tells what is written by another address.
    if (VariableOf(write->arguments[1]) != variable) continue;
    Written written = WrittenBy(terms, Known(write), size);
    size_t last = written.is_unset.size() - 1;
    for (uint64_t i = written.begin; i < written.end; ++i) {
      if (is_done[i]) continue;
      if (written.is_unset[std::min(i - written.begin, last)]) {
        is_unset[i] = true;
      }
      is_done[i] = written.is_certain;
    }
  }
  return is_unset;
}

bool MayBeUnsetAt(Terms &terms, TermRef memory, TermRef address) {
  if (MayGiveUnset(terms, memory)) return true;
  auto has_unset = [&](TermRef variable) {
    return absl::c_linear_search(UnsetBytes(terms, memory, variable), true);
  };
  if (const Term *variable = VariableOf(address)) {
    return has_unset(Known(variable));
  }
  // What nothing has set yet is written there as such.
  absl::flat_hash_set<TermRef> seen;
  WritesBack writes(terms, memory);
  while (const Term *write = writes.Next()) {
    const Term *variable = VariableOf(write->arguments[1]);
    if (variable == nullptr || !seen.insert(Known(variable)).second) continue;
    if (terms.IsElsewhere(address, Known(variable))) continue;
    if (has_unset(Known(variable))) return true;
  }
  return false;
}

TermRef Runner::BeforeCalls(TermRef memory, TermRef address) {
  if (!HasProperties()) return memory;
  const Term *variable = VariableOf(address);
  const Term *global = terms_.GlobalOf(address);
  bool is_constant =
      global != nullptr &&
      Known(Known(program_.FindAddress(kBefore, global->name))->global)
          ->is_constant;
  if (variable == nullptr && !is_constant) return memory;
  for (;;) {
    if (const Terms::LeftByCall *left = terms_.FindLeft(memory)) {
      if (!is_constant && (!left->found.has_value() ||
                           left->found->contains(Known(variable)))) {
        return memory;
      }
      memory = left->before;
    } else if (!memory->arguments.empty() &&
               terms_.IsElsewhere(address, memory->arguments[1])) {
      memory = memory->arguments[0];
    } else {
      return memory;
    }
  }
}

TermRef Runner::LoadBeforeCalls(TermRef memory, TermRef address, int width) {
  for (;;) {
    TermRef loaded = terms_.Load(BeforeCalls(memory, address), address, width);
    if (loaded->op != Op::kLoad) return loaded;
    memory = loaded->arguments[0];
    address = loaded->arguments[1];
    if (BeforeCalls(memory, address) == memory) return loaded;
  }
}

// The solver is slow with a load from memory that was written often, at places
// that no number tells apart. With what the way knows, most writes are
// elsewhere or give all of it, and each is a small question.
absl::StatusOr<TermRef> Runner::LoadPast(const Path &path, TermRef memory,
                                         TermRef address, int width) {
  TermRef loaded = LoadBeforeCalls(memory, address, width);
  if (!HasProperties()) return loaded;
  auto less = [&](TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND,
                  TermRef b ABSL_ATTRIBUTE_LIFETIME_BOUND) {
    return terms_.Less(Op::kUnsignedLess, a, b);
  };
  uint64_t bytes = static_cast<uint64_t>(width) / kByte;
  TermRef size = terms_.Constant(kAddress, bytes);
  while (loaded->op == Op::kLoad) {
    memory = loaded->arguments[0];
    address = loaded->arguments[1];
    if (memory->arguments.empty()) break;
    TermRef to = memory->arguments[1];
    TermRef length = LengthOf(terms_, memory);
    TermRef after = terms_.Subtract(address, to);
    TermRef is_elsewhere = terms_.Either(
        terms_.Equal(length, terms_.Constant(kAddress, 0)),
        terms_.Both(terms_.Not(less(after, length)),
                    terms_.Not(less(terms_.Subtract(to, address), size))));
    ASSIGN_OR_RETURN(bool holds, oracle_.Proves(path, is_elsewhere));
    if (holds) {
      loaded = LoadBeforeCalls(memory->arguments[0], address, width);
      continue;
    }
    if (memory->op != Op::kCopy) break;
    ASSIGN_OR_RETURN(
        holds,
        oracle_.Proves(
            path, terms_.Both(
                      less(after, length),
                      terms_.Not(less(terms_.Subtract(length, after), size)))));
    if (!holds) break;
    TermRef from = memory->arguments[kReadAddress];
    TermRef read = terms_.Add(from, after);
    terms_.Derive(read, from);
    loaded = LoadBeforeCalls(memory->arguments[kReadMemory], read, width);
  }
  return loaded;
}

std::string Runner::LocalName(size_t frame, std::string_view name) {
  return absl::StrCat("&", frame, ":", name);
}

void Runner::KeepLive(Frame &frame) {
  const std::vector<Instruction> &here =
      frame.function->blocks[frame.block].instructions;
  absl::btree_set<std::string> live;
  for (const std::string &label : here.back().labels) {
    size_t next = frame.function->block_index.at(label);
    const absl::btree_set<std::string> &of_next = Live(*frame.function, next);
    live.insert(of_next.begin(), of_next.end());
    const std::vector<Instruction> &there =
        frame.function->blocks[next].instructions;
    for (size_t i = 0; there[i].code == Code::kPhi; ++i) {
      for (const Value &value : there[i].operands) live.insert(value.name);
    }
  }
  for (size_t i = here.size(); i-- > frame.next;) {
    live.erase(here[i].result);
    for (const Value &value : here[i].operands) live.insert(value.name);
    live.insert(here[i].callee.name);
  }
  for (const Value &parameter : frame.function->parameters) {
    live.insert(parameter.name);
  }
  absl::erase_if(frame.registers, [&](const auto &entry) {
    return !live.contains(entry.first) &&
           !frame.variables.contains(entry.first) &&
           !program_.Escaping(*frame.function).contains(entry.first);
  });
}

Machine Runner::Enter(Version version, const Function &function,
                      std::span<const TermRef> arguments, TermRef memory,
                      std::vector<TermRef> fields) {
  Machine machine = {.version = version,
                     .frames = {{.function = &function}},
                     .memory = memory,
                     .fields = std::move(fields)};
  for (size_t i = 0; i < arguments.size(); ++i) {
    machine.frames[0].registers.insert_or_assign(function.parameters[i].name,
                                                 arguments[i]);
  }
  return machine;
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as terms are in terms.
bool Runner::TellsOfObject(TermRef condition) {
  auto [found, is_new] = tells_of_object_.try_emplace(condition, false);
  if (is_new) found->second = !ToldIn(std::span(&condition, 1)).empty();
  return found->second;
}

void Runner::AddFact(Path &path, TermRef condition, bool value) {
  TermRef fact = value ? condition : terms_.Not(condition);
  if (TellsOfObject(condition)) {
    path.objects.push_back(fact);
    AddWhole(path, fact);
    return;
  }
  path.facts.push_back(fact);
  if (condition->op == Op::kEqual && value &&
      IsConstant(condition->arguments[1])) {
    path.numbers.emplace(condition->arguments[0], condition->arguments[1]);
  }
}

std::optional<Runner::Whole> Runner::WholeIn(TermRef fact) {
  const Term *object = fact->name == kIsObject ? fact : nullptr;
  std::optional<TermRef> unless;
  for (size_t i = 0; i < 2 && fact->op == Op::kOr; ++i) {
    if (fact->arguments[i]->name != kIsObject) continue;
    object = fact->arguments[i];
    unless = fact->arguments[1 - i];
  }
  // Of what is there if another object is, only facts of objects would follow.
  if (object == nullptr || (unless.has_value() && TellsOfObject(*unless))) {
    return std::nullopt;
  }
  return Whole{.address = object->arguments[0],
               .size = object->arguments[1],
               .unless = unless,
               .made_by = object->arguments[2]->value};
}

std::optional<Runner::Whole> Runner::WholeOfGlobal(TermRef address) {
  if (!terms_.IsAlone(address)) return std::nullopt;
  const GlobalPlace *place =
      Known(program_.FindAddress(kBefore, address->name));
  return Whole{.address = address,
               .size = terms_.Constant(
                   kAddress, SizeOf(Known(Known(place->global)->type)))};
}

void Runner::AddWhole(Path &path, TermRef fact) {
  std::optional<Whole> whole = WholeIn(fact);
  if (!whole.has_value()) return;
  TermRef is_there = IsObject(whole->address, whole->size, whole->made_by);
  if (whole->unless.has_value()) {
    is_there = terms_.Either(*whole->unless, is_there);
  }
  Assume(path, is_there, true);
  AddPairs(path, *whole);
}

void Runner::AddPairs(Path &path, const Whole &whole) {
  // What is added is no fact of objects.
  for (TermRef fact : path.objects) {
    std::optional<Whole> other = WholeIn(fact);
    if (other.has_value()) AddPair(path, whole, *other);
  }
}

void Runner::AddPair(Path &path, const Whole &one, const Whole &other) {
  TermRef is_one = terms_.Both(terms_.Equal(one.address, other.address),
                               terms_.Equal(one.size, other.size));
  // How far each is after the other. If it is before it, that is more than the
  // size of any object.
  TermRef after = terms_.Subtract(one.address, other.address);
  TermRef before = terms_.Subtract(other.address, one.address);
  TermRef meets =
      terms_.Either(terms_.Less(Op::kUnsignedLess, after, other.size),
                    terms_.Less(Op::kUnsignedLess, before, one.size));
  TermRef follows = terms_.Either(is_one, terms_.Not(meets));
  for (std::optional<TermRef> unless : {one.unless, other.unless}) {
    if (unless.has_value()) follows = terms_.Either(*unless, follows);
  }
  Assume(path, follows, true);
}

void Runner::Assume(Path &path, TermRef condition, bool value) {
  if (IsConstant(condition)) {
    if ((condition->value != 0) != value) {
      path.facts.push_back(terms_.Bool(false));
    }
    return;
  }
  if (condition->op == Op::kXor && IsTrue(condition->arguments[1])) {
    Assume(path, condition->arguments[0], !value);
    return;
  }
  if ((condition->op == Op::kAnd && value) ||
      (condition->op == Op::kOr && !value)) {
    Assume(path, condition->arguments[0], value);
    Assume(path, condition->arguments[1], value);
    return;
  }
  if (auto [known, is_new] = path.known.emplace(condition, value); !is_new) {
    // Nothing goes a way against what is known.
    if (known->second != value) path.facts.push_back(terms_.Bool(false));
    return;
  }
  AddFact(path, condition, value);
}
// NOLINTEND(misc-no-recursion)

// NOLINTBEGIN(misc-no-recursion): it goes as deep as terms are in terms.
std::optional<bool> Runner::DecideByParts(const Path &path,
                                          TermRef condition) const {
  // The part that decides alone.
  bool decides = condition->op == Op::kOr;
  bool is_known = true;
  for (TermRef part : condition->arguments) {
    std::optional<bool> value = Decide(path, part);
    if (value == decides) return decides;
    is_known = is_known && value.has_value();
  }
  return is_known ? std::optional(!decides) : std::nullopt;
}

std::optional<bool> Runner::Decide(const Path &path, TermRef condition) const {
  if (IsConstant(condition)) return condition->value != 0;
  if (auto found = path.known.find(condition); found != path.known.end()) {
    return found->second;
  }
  if (condition->op == Op::kXor && IsTrue(condition->arguments[1])) {
    std::optional<bool> inner = Decide(path, condition->arguments[0]);
    if (inner.has_value()) return !*inner;
    return std::nullopt;
  }
  if (condition->op == Op::kAnd || condition->op == Op::kOr) {
    return DecideByParts(path, condition);
  }
  if (condition->op == Op::kEqual && IsConstant(condition->arguments[1])) {
    auto found = path.numbers.find(condition->arguments[0]);
    if (found != path.numbers.end()) {
      return found->second == condition->arguments[1];
    }
  }
  return std::nullopt;
}
// NOLINTEND(misc-no-recursion)

std::string Runner::CallsOf(const Machine &machine) {
  std::string calls;
  for (const Frame &frame :
       std::span(machine.frames).first(machine.frames.size() - 1)) {
    absl::StrAppend(&calls, frame.function->name, "/",
                    frame.function->blocks[frame.block].name, "#", frame.next,
                    " > ");
  }
  return calls;
}

std::string Runner::Place(const Machine &machine) {
  const Frame &frame = machine.frames.back();
  return absl::StrCat(CallsOf(machine), frame.function->name, "/",
                      frame.function->blocks[frame.block].name);
}

const absl::btree_set<std::string> &Runner::Live(const Function &function,
                                                 size_t block) {
  std::vector<absl::btree_set<std::string>> &live = live_[&function];
  if (!live.empty()) return live[block];
  size_t count = function.blocks.size();
  live.resize(count);
  absl::FixedArray<absl::btree_set<std::string>> sets(count);
  // What a block reads for the phis of the next one.
  absl::FixedArray<absl::btree_set<std::string>> passed(count);
  auto end_of = [&](size_t i) -> const Instruction & {
    return function.blocks[i].instructions.back();
  };
  for (size_t i = 0; i < count; ++i) {
    for (const Instruction &instruction : function.blocks[i].instructions) {
      for (size_t j = 0; j < instruction.operands.size(); ++j) {
        const Value &operand = instruction.operands[j];
        if (operand.kind != Value::Kind::kRegister) continue;
        if (instruction.code == Code::kPhi) {
          passed[function.block_index.at(instruction.labels[j])].insert(
              operand.name);
        } else if (!sets[i].contains(operand.name)) {
          live[i].insert(operand.name);
        }
      }
      if (instruction.callee.kind == Value::Kind::kRegister &&
          !sets[i].contains(instruction.callee.name)) {
        live[i].insert(instruction.callee.name);
      }
      if (!instruction.result.empty()) sets[i].insert(instruction.result);
    }
  }
  bool changed = true;
  while (changed) {
    changed = false;
    for (size_t i = count; i-- > 0;) {
      absl::btree_set<std::string> after = passed[i];
      const Instruction &end = end_of(i);
      if (end.code == Code::kBranch || end.code == Code::kSwitch) {
        for (const std::string &label : end.labels) {
          const auto &of_next = live[function.block_index.at(label)];
          after.insert(of_next.begin(), of_next.end());
        }
      }
      for (const std::string &name : after) {
        if (!sets[i].contains(name) && live[i].insert(name).second) {
          changed = true;
        }
      }
    }
  }
  return live[block];
}

std::optional<Runner::Local> Runner::FindLocal(TermRef address) const {
  if (auto found = locals_.find(address); found != locals_.end()) {
    return Local{.frame = found->second.first,
                 .name = found->second.second,
                 .offset = terms_.Constant(kAddress, 0)};
  }
  if (address->op != Op::kLinear) return std::nullopt;
  for (size_t i = 0; i < address->arguments.size(); ++i) {
    auto found = locals_.find(address->arguments[i]);
    if (found == locals_.end()) continue;
    return Local{.frame = found->second.first,
                 .name = found->second.second,
                 .offset = terms_.Subtract(address, address->arguments[i])};
  }
  return std::nullopt;
}

bool Runner::IsClosed(TermRef term) const {
  absl::flat_hash_set<TermRef> seen;
  std::vector<TermRef> open = {term};
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    // A memory may be named after the variable that it is the contents of.
    bool is_address = at->op == Op::kSymbol &&
                      (at->name.starts_with('&') || at->name.starts_with('@'));
    if (!seen.insert(at).second || IsConstant(at) || at->op == Op::kTable ||
        is_address || terms_.IsGiven(at)) {
      continue;
    }
    // A volatile load is a kApply, and another number each time. Of what was
    // in the memory only a constant is known without a question.
    bool is_any = at->op == Op::kSymbol || at->op == Op::kAnyMemory ||
                  at->op == Op::kApply ||
                  (at->op == Op::kLoad && at->arguments[0]->op != Op::kTable);
    bool is_sum = at->op == Op::kLinear || at->op == Op::kLoad;
    if (is_any || (!is_sum && !HasProperties())) return false;
    open.insert(open.end(), at->arguments.begin(), at->arguments.end());
  }
  return true;
}

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as the value is made.
TermRef Runner::Evaluate(const Machine &machine, const Value &value) {
  if (value.kind == Value::Kind::kRegister) {
    return machine.frames.back().registers.at(value.name);
  }
  if (value.kind == Value::Kind::kNumber) {
    if (value.type->bits > kAddress) {
      std::array halves = {
          terms_.Constant(kAddress, value.number),
          terms_.Constant(value.type->bits - kAddress, value.high)};
      return terms_.Concat(halves);
    }
    return terms_.Constant(value.type->bits, value.number);
  }
  if (value.kind == Value::Kind::kElements) {
    return terms_.Concat(EvaluateAll(machine, value.elements));
  }
  if (value.kind == Value::Kind::kGlobal) {
    const GlobalPlace *place = program_.FindGlobal(machine.version, value.name);
    TermRef address = terms_.Symbol(kAddress, Known(place)->address);
    terms_.Give(address);
    if (HasProperties() && place->global != nullptr) {
      // Two constants without an address of their own may share bytes. One of
      // another file may have any address (`jiffies` of Linux has that of
      // `jiffies_64`).
      const Global &global = *place->global;
      terms_.PlaceGlobal(address, global.is_defined && !(global.is_constant &&
                                                         global.is_unnamed));
    }
    return terms_.AddConstant(address, value.number);
  }
  return terms_.FreshSymbol(WidthOf(Known(value.type)), kUndefined);
}

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as the values are made.
std::vector<TermRef> Runner::EvaluateAll(const Machine &machine,
                                         std::span<const Value> values) {
  std::vector<TermRef> all;
  all.reserve(values.size());
  for (const Value &value : values) all.push_back(Evaluate(machine, value));
  return all;
}

bool Runner::HasProperties() const { return !program_.spec().proved.empty(); }

bool Runner::IsProved(const Machine &machine) const {
  return HasProperties() && machine.version == kBefore && !IsPredicate(machine);
}

absl::Status Runner::MustBe(const Machine &machine, Path &path,
                            std::string_view what,
                            const Term *absl_nullable condition) {
  // The other is the same program.
  if (!IsProved(machine)) return absl::OkStatus();
  if (condition == nullptr) {
    oracle_.TakesForGranted(machine, what);
    return absl::OkStatus();
  }
  ASSIGN_OR_RETURN(Answer answer, oracle_.AnswerTo(path, Known(condition)));
  if (answer != Answer::kHolds) {
    oracle_.Fails(machine, absl::StrCat("may be undefined: ", what), answer);
    // Said once, and not of all that comes after it.
    Assume(path, Known(condition), true);
  }
  return absl::OkStatus();
}

absl::Status Runner::MustNotBe(const Machine &machine, Path &path,
                               std::string_view what) {
  if (IsProved(machine)) {
    return MustBe(machine, path, what, terms_.Bool(false));
  }
  Assume(path, terms_.Bool(false), true);
  return absl::OkStatus();
}

std::optional<Runner::InVariable> Runner::FindVariable(TermRef address) {
  std::span<const TermRef> parts = address->arguments;
  if (address->op != Op::kLinear) parts = std::span(&address, 1);
  for (TermRef part : parts) {
    if (std::optional<Extent> extent = ExtentOf(part)) {
      return InVariable{.name = part->name,
                        .address = part,
                        .offset = terms_.Subtract(address, part),
                        .size = extent->size,
                        .alignment = extent->alignment};
    }
  }
  return std::nullopt;
}

TermRef Runner::IsObject(TermRef address, TermRef size, uint64_t made_by) {
  return terms_.Apply(1, kHasObject,
                      {address, size, terms_.Constant(kAddress, made_by)});
}

TermRef Runner::WholeAfter(TermRef address, TermRef size, uint64_t made_by) {
  return terms_.Apply(1, kIsObject,
                      {address, size, terms_.Constant(kAddress, made_by)});
}

void Runner::KeepWholes(Path &path, uint64_t made_by) {
  if (made_by == 0) return;
  // A copy, as what is added is such a fact too.
  std::vector<TermRef> objects(path.objects.begin(), path.objects.end());
  absl::flat_hash_set<TermRef> kept;
  for (TermRef fact : objects) {
    std::optional<Whole> whole = WholeIn(fact);
    if (!whole.has_value()) continue;
    TermRef still = WholeAfter(whole->address, whole->size, made_by);
    if (whole->unless.has_value()) {
      still = terms_.Either(*whole->unless, still);
    }
    if (kept.insert(still).second) Assume(path, still, true);
  }
}

bool Runner::GiveBlock(const Machine &machine, Path &path, const Event &event,
                       TermRef result) {
  for (const std::string &attribute : Known(event.call)->attributes) {
    std::string_view size = attribute;
    // That of two parameters is their product.
    if (!absl::ConsumePrefix(&size, "allocsize(") ||
        absl::StrContains(size, ',')) {
      continue;
    }
    uint64_t parameter = NumberIn(size);
    if (parameter >= event.arguments.size() || result->width != kAddress ||
        event.arguments[parameter]->width != kAddress) {
      continue;
    }
    Assume(path,
           terms_.Either(
               terms_.Equal(result, terms_.Constant(kAddress, 0)),
               IsObject(result, event.arguments[parameter], machine.made_by)),
           true);
    return true;
  }
  return false;
}

void Runner::GiveObject(Path &path, TermRef argument,
                        std::span<const std::string> promises) {
  if (!HasProperties()) return;
  for (const std::string &promise : promises) {
    if (promise.starts_with("dereferenceable(")) {
      TermRef size = terms_.Constant(kAddress, NumberIn(promise));
      Assume(path, IsObject(argument, size, 0), true);
    } else if (promise.starts_with("align ")) {
      TermRef rest = terms_.Both(
          argument, terms_.Constant(kAddress, NumberIn(promise) - 1));
      Assume(path, terms_.Equal(rest, terms_.Constant(kAddress, 0)), true);
    }
  }
}

TermRef Runner::IsInside(TermRef offset, TermRef size, TermRef all) {
  return terms_.Not(terms_.Either(
      terms_.Less(Op::kUnsignedLess, all, offset),
      terms_.Less(Op::kUnsignedLess, terms_.Subtract(all, offset), size)));
}

TermRef Runner::AreInside(TermRef object, TermRef all, TermRef address,
                          TermRef size, const Term *absl_nullable base) {
  TermRef is_inside = IsInside(terms_.Subtract(address, object), size, all);
  if (base == nullptr) return is_inside;
  return terms_.Both(is_inside, IsInside(terms_.Subtract(Known(base), object),
                                         terms_.Constant(kAddress, 0), all));
}

const Term *absl_nullable Runner::IsInGlobal(TermRef address, TermRef size,
                                             const Term *absl_nullable base) {
  const Term *global = terms_.GlobalOf(address);
  if (global == nullptr) return nullptr;
  const GlobalPlace *place = program_.FindAddress(kBefore, global->name);
  TermRef is_inside = AreInside(
      Known(global),
      terms_.Constant(kAddress, SizeOf(Known(Known(place)->global->type))),
      address, size, base);
  if (!program_.MayBeNull(global->name)) return is_inside;
  return terms_.Both(is_inside, IsNotNull(Known(global)));
}

absl::StatusOr<bool> Runner::StaysInObject(const Machine &machine,
                                           const Path &path, TermRef address,
                                           TermRef size,
                                           const Term *absl_nullable base) {
  const Term *in_global = IsInGlobal(address, size, base);
  // It is in no other object then, whatever the facts say of the number:
  // IsElsewhere (term.h) rests on that.
  if (in_global != nullptr) return oracle_.Proves(path, Known(in_global));
  // The facts may say that it is an address in a variable.
  TermRef replaced = terms_.Replace(path.facts, address);
  const Term *replaced_base =
      base == nullptr ? nullptr : &*terms_.Replace(path.facts, Known(base));
  if (std::optional<InVariable> variable = FindVariable(replaced);
      variable.has_value() && !machine.gone.contains(variable->address)) {
    ASSIGN_OR_RETURN(
        bool is_proven,
        oracle_.Proves(
            path, AreInside(variable->address,
                            terms_.Constant(kAddress, variable->size), replaced,
                            size, replaced_base)));
    if (is_proven) return true;
  }
  if (machine.may_have_freed) return false;
  return StaysInKnownObject(path, address, size, base);
}

absl::StatusOr<bool> Runner::StaysInKnownObject(
    const Path &path, TermRef address, TermRef size,
    const Term *absl_nullable base) {
  if (path.objects.empty()) return false;
  Path known = path;
  known.facts.insert(known.facts.end(), path.objects.begin(),
                     path.objects.end());
  // It may be in one of several.
  TermRef is_in_any = terms_.Bool(false);
  for (TermRef object : ObjectsIn(path.objects)) {
    TermRef is_in = terms_.Both(
        object, AreInside(object->arguments[0], object->arguments[1], address,
                          size, base));
    if (IsFalse(is_in)) continue;
    is_in_any = terms_.Either(is_in_any, is_in);
    if (!SharesPart(address, object->arguments[0])) continue;
    ASSIGN_OR_RETURN(bool is_proven, oracle_.Proves(known, is_in));
    if (is_proven) return true;
  }
  if (IsFalse(is_in_any)) return false;
  ASSIGN_OR_RETURN(Answer answer, oracle_.AnswerTo(known, is_in_any));
  return answer == Answer::kHolds;
}

absl::StatusOr<TermRef> Runner::HasObject(const Machine &machine,
                                          const Path &path, TermRef address,
                                          TermRef size) {
  if (std::optional<InVariable> variable = FindVariable(address)) {
    if (machine.gone.contains(variable->address)) return terms_.Bool(false);
    return IsInside(variable->offset, size,
                    terms_.Constant(kAddress, variable->size));
  }
  ASSIGN_OR_RETURN(bool is_known, StaysInObject(machine, path, address, size));
  if (is_known) return terms_.Bool(true);
  // What the path knows of the object is from before it may have ended.
  if (machine.may_have_freed) return terms_.FreshSymbol(1, kHasObject);
  return IsObject(address, size, machine.made_by);
}

TermRef Runner::IsObject(const Machine &machine, TermRef address,
                         TermRef size) {
  if (std::optional<InVariable> variable = FindVariable(address)) {
    if (machine.gone.contains(variable->address)) return terms_.Bool(false);
    return terms_.Both(
        terms_.Equal(variable->offset, terms_.Constant(kAddress, 0)),
        terms_.Equal(size, terms_.Constant(kAddress, variable->size)));
  }
  if (const Term *in_global = terms_.GlobalOf(address)) {
    std::optional<Whole> global = WholeOfGlobal(Known(in_global));
    if (global.has_value()) {
      return terms_.Both(terms_.Equal(address, global->address),
                         terms_.Equal(size, global->size));
    }
  }
  if (machine.may_have_freed) return terms_.FreshSymbol(1, kIsObject);
  return WholeAfter(address, size, machine.made_by);
}

absl::StatusOr<const Term *absl_nullable> Runner::IsMultiple(
    const Machine &machine, const Path &path, TermRef address,
    uint64_t number) {
  const Term *is_multiple = MultipleOf(address, number);
  if (std::optional<Local> local = FindLocal(address);
      local.has_value() && IsProved(machine)) {
    return MultipleIn(
        local->offset,
        machine.frames[local->frame].variables.at(local->name).alignment,
        number);
  }
  if (is_multiple != nullptr || !IsProved(machine)) return is_multiple;
  // It is a power of two, as each alignment is.
  TermRef rest = terms_.Both(address, terms_.Constant(kAddress, number - 1));
  ASSIGN_OR_RETURN(
      bool is_proven,
      oracle_.Proves(path, terms_.Equal(rest, terms_.Constant(kAddress, 0))));
  return is_proven ? &*terms_.Bool(true) : nullptr;
}

absl::Status Runner::StaysInVariable(const Machine &machine, Path &path,
                                     std::string_view what, TermRef address,
                                     TermRef size,
                                     const Term *absl_nullable base) {
  if (IsConstant(address)) {
    return MustBe(machine, path, absl::StrCat(what, " at a constant address"),
                  terms_.Equal(size, terms_.Constant(kAddress, 0)));
  }
  std::optional<InVariable> variable = FindVariable(address);
  if (!variable.has_value()) {
    const Term *in_global = terms_.GlobalOf(address);
    if (in_global != nullptr) {
      std::optional<Whole> global = WholeOfGlobal(Known(in_global));
      if (global.has_value()) AddPairs(path, *global);
    }
    if (!IsProved(machine)) return absl::OkStatus();
    if (in_global != nullptr && program_.MayBeNull(in_global->name)) {
      // The program itself can ask whether it is there.
      RETURN_IF_ERROR(MustBe(machine, path, what, IsNotNull(Known(in_global))));
    }
    ASSIGN_OR_RETURN(bool is_inside,
                     StaysInObject(machine, path, address, size, base));
    if (is_inside) return absl::OkStatus();
    return MustBe(machine, path, what, nullptr);
  }
  if (machine.gone.contains(variable->address)) {
    return MustBe(
        machine, path,
        absl::StrCat(what, " in ", variable->address->name, ", which is gone"),
        terms_.Bool(false));
  }
  return MustBe(
      machine, path, absl::StrCat(what, " in ", variable->address->name),
      AreInside(variable->address, terms_.Constant(kAddress, variable->size),
                address, size, base));
}

std::optional<size_t> Runner::StandInOf(const Machine &machine,
                                        const Event &event) const {
  // What each is given at least.
  static constexpr std::array<std::pair<std::string_view, size_t>, 5> kCalls = {
      {{kAssume, 1},
       {kAssert, 1},
       {kAnyBytes, 2},
       {kAnyByte, 0},
       {kAnyNumber, 0}}};
  if (absl::c_none_of(kCalls, [&](const auto &call) {
        return event.callee == call.first &&
               event.arguments.size() >= call.second;
      })) {
    return std::nullopt;
  }
  for (size_t i = machine.frames.size(); i-- > 0;) {
    if (program_.spec().stand_ins.contains(machine.frames[i].function->name)) {
      return i;
    }
  }
  return std::nullopt;
}

absl::Status Runner::OfStandIn(const Machine &machine, Path &path,
                               const Event &event) {
  std::span<const TermRef> given = event.arguments;
  if (event.callee == kAssume || event.callee == kAssert) {
    return AreSet(machine, path, "what a stand-in says", given.first(1));
  }
  if (event.callee != kAnyBytes) return absl::OkStatus();
  RETURN_IF_ERROR(AreSet(machine, path, "what a stand-in writes", given));
  return StaysInVariable(machine, path, "a write", given[0], given[1]);
}

absl::Status Runner::IsRead(const Machine &machine,
                            const std::string &callee) const {
  const auto &unread = program_.ModuleOf(machine.version).unread;
  auto found = unread.find(callee);
  if (found == unread.end() || program_.spec().trusted.contains(callee)) {
    return absl::OkStatus();
  }
  return UnimplementedErrorBuilder()
         << Place(machine) << " calls " << callee
         << ", which can't be read: " << found->second;
}

absl::Status Runner::AreSet(const Machine &machine, Path &path,
                            std::string_view what,
                            std::span<const TermRef> values) {
  if (!IsProved(machine)) return absl::OkStatus();
  Unset unset = Unset::kNo;
  for (TermRef value : values) {
    unset = std::max(unset, FindUnset(terms_, value));
  }
  if (unset == Unset::kNo) return absl::OkStatus();
  bool is_certain = unset == Unset::kYes;
  return MustBe(
      machine, path,
      absl::StrCat(what, is_certain ? " that depends on what nothing set"
                                    : " that depends on what may be unset"),
      is_certain ? &*terms_.Bool(false) : nullptr);
}

bool Runner::IsSettled(const Machine &machine,
                       const Term *absl_nullable condition) {
  return IsPredicate(machine) ||
         (condition != nullptr && IsTrue(Known(condition)));
}

absl::Status Runner::Defined(Machine &machine, Path &path, std::string what,
                             std::vector<TermRef> operands,
                             const Term *absl_nullable condition) {
  if (IsSettled(machine, condition)) return absl::OkStatus();
  if (HasProperties()) return MustBe(machine, path, what, condition);
  if (machine.version == kBefore) {
    std::vector<std::vector<TermRef>> &done = path.done[what];
    if (!absl::c_linear_search(done, operands)) {
      done.push_back(std::move(operands));
    }
    if (condition != nullptr) Assume(path, Known(condition), true);
    return absl::OkStatus();
  }
  auto found = path.done.find(what);
  std::span<const std::vector<TermRef>> done;
  if (found != path.done.end()) done = found->second;
  if (absl::c_linear_search(done, operands)) return absl::OkStatus();
  Answer answer = Answer::kFails;
  if (condition != nullptr) {
    ASSIGN_OR_RETURN(answer, oracle_.AnswerTo(path, Known(condition)));
    if (answer == Answer::kHolds) return absl::OkStatus();
  }
  // The same as something that the old version did, if not written the same.
  for (const std::vector<TermRef> &others : done) {
    TermRef same = terms_.Bool(true);
    for (size_t i = 0; i < operands.size(); ++i) {
      if (others[i]->width != operands[i]->width) {
        same = terms_.Bool(false);
        break;
      }
      same = terms_.Both(same, terms_.Equal(others[i], operands[i]));
    }
    if (IsFalse(same)) continue;
    ASSIGN_OR_RETURN(Answer is_same, oracle_.AnswerTo(path, same));
    answer = IfBothFail(answer, is_same);
    if (answer == Answer::kHolds) return absl::OkStatus();
  }
  // Or on a way that no input takes.
  ASSIGN_OR_RETURN(Answer never, oracle_.AnswerTo(path, terms_.Bool(false)));
  answer = IfBothFail(answer, never);
  if (answer == Answer::kHolds) return absl::OkStatus();
  for (TermRef operand : operands) {
    absl::StrAppend(&what, " ", Text(operand));
  }
  oracle_.Owes(machine, what, answer);
  return absl::OkStatus();
}

TermRef Runner::WideProduct(TermRef a, TermRef b) {
  TermRef x = terms_.Extract(a, 0, kAddress);
  TermRef y = terms_.Extract(b, 0, kAddress);
  TermRef first = x->id < y->id ? x : y;
  TermRef second = first == x ? y : x;
  // The solver knows no more of it than that it is always the same.
  TermRef upper =
      terms_.Apply(kAddress, "the high half of a product", {first, second});
  upper = terms_.Add(upper,
                     terms_.Multiply(x, terms_.Extract(b, kAddress, kAddress)));
  upper = terms_.Add(upper,
                     terms_.Multiply(terms_.Extract(a, kAddress, kAddress), y));
  std::array halves = {terms_.Multiply(x, y), upper};
  return terms_.Concat(halves);
}

TermRef Runner::SumOf(TermRef a, TermRef b, bool subtracts) {
  auto sum_of = [&](TermRef x, TermRef y) {
    return subtracts ? terms_.Subtract(x, y) : terms_.Add(x, y);
  };
  if (a->width <= kAddress) return sum_of(a, b);
  int rest = a->width - kAddress;
  TermRef low_a = terms_.Extract(a, 0, kAddress);
  TermRef low_b = terms_.Extract(b, 0, kAddress);
  TermRef low = sum_of(low_a, low_b);
  TermRef carries = subtracts ? terms_.Less(Op::kUnsignedLess, low_a, low_b)
                              : terms_.Less(Op::kUnsignedLess, low, low_a);
  TermRef high = sum_of(terms_.Extract(a, kAddress, rest),
                        terms_.Extract(b, kAddress, rest));
  std::array halves = {low, sum_of(high, terms_.ZeroExtend(carries, rest))};
  return terms_.Concat(halves);
}

std::optional<TermRef> Runner::WithOverflow(std::string_view name,
                                            std::span<const TermRef> operands) {
  // Whether it is signed, and whether it subtracts.
  static constexpr std::pair<std::string_view, std::pair<bool, bool>> kKinds[] =
      {{"llvm.sadd.with.overflow.i", {true, false}},
       {"llvm.uadd.with.overflow.i", {false, false}},
       {"llvm.ssub.with.overflow.i", {true, true}},
       {"llvm.usub.with.overflow.i", {false, true}}};
  const auto *kind = absl::c_find_if(
      kKinds, [&](const auto &each) { return name.starts_with(each.first); });
  if (kind == std::end(kKinds)) return std::nullopt;
  auto [is_signed, subtracts] = kind->second;
  TermRef a = operands[0];
  TermRef b = operands[1];
  TermRef sum = SumOf(a, b, subtracts);
  TermRef wraps = subtracts ? terms_.Less(Op::kUnsignedLess, a, b)
                            : terms_.Less(Op::kUnsignedLess, sum, a);
  if (is_signed) {
    // The sign is not that of `a`, though `b` can't have changed it.
    TermRef all = terms_.Both(terms_.Binary(Op::kXor, a, sum),
                              terms_.Binary(Op::kXor, b, subtracts ? a : sum));
    wraps = terms_.Extract(all, a->width - 1, 1);
  }
  std::array members = {sum, wraps};
  return terms_.Concat(members);
}

TermRef Runner::WideShift(std::string_view word, TermRef a, TermRef by) {
  int width = a->width;
  by = terms_.Extract(by, 0, kAddress);
  if (!IsConstant(by) || std::cmp_greater_equal(by->value, width)) {
    return terms_.Apply(width, word, {a, by});
  }
  int count = static_cast<int>(by->value);
  if (count == 0) return a;
  if (word == "shl") {
    std::array parts = {terms_.Constant(count, 0),
                        terms_.Extract(a, 0, width - count)};
    return terms_.Concat(parts);
  }
  TermRef rest = terms_.Extract(a, count, width - count);
  return word == "lshr" ? terms_.ZeroExtend(rest, width)
                        : terms_.SignExtend(rest, width);
}

absl::StatusOr<TermRef> Runner::WideArithmetic(Machine &machine, Path &path,
                                               const Instruction &instruction,
                                               TermRef a, TermRef b) {
  int width = a->width;
  const std::string &word = instruction.word;
  auto flag = [&](std::string_view name, const Term *absl_nullable condition) {
    return Defined(machine, path, absl::StrCat(word, " ", name), {a, b},
                   condition);
  };
  if (instruction.no_signed_wrap) RETURN_IF_ERROR(flag("nsw", nullptr));
  if (instruction.no_unsigned_wrap) RETURN_IF_ERROR(flag("nuw", nullptr));
  if (instruction.is_exact) RETURN_IF_ERROR(flag("exact", nullptr));
  if (word == "and") return terms_.Binary(Op::kAnd, a, b);
  if (word == "or") return terms_.Binary(Op::kOr, a, b);
  if (word == "xor") return terms_.Binary(Op::kXor, a, b);
  if (word == "mul") {
    if (width != 2 * kAddress) {
      return UnimplementedErrorBuilder() << "a product of " << width << " bits";
    }
    return WideProduct(a, b);
  }
  if (word == "add" || word == "sub") return SumOf(a, b, word == "sub");
  if (word == "shl" || word == "lshr" || word == "ashr") {
    TermRef all = terms_.Constant(width, static_cast<uint64_t>(width));
    RETURN_IF_ERROR(flag("shift", terms_.Less(Op::kUnsignedLess, b, all)));
    return WideShift(word, a, b);
  }
  RETURN_IF_ERROR(flag("division", nullptr));
  return terms_.Apply(width, word, {a, b});
}

absl::StatusOr<TermRef> Runner::OfEach(const Instruction &instruction,
                                       std::span<const TermRef> operands,
                                       OfElement make) {
  TypeRef type = Known(instruction.type);
  if (type->kind != Type::Kind::kVector) return make(type, operands);
  std::vector<TermRef> made;
  for (uint64_t i = 0; i < type->count; ++i) {
    std::vector<TermRef> given;
    for (TermRef operand : operands) {
      int width = operand->width / static_cast<int>(type->count);
      given.push_back(
          terms_.Extract(operand, static_cast<int>(i) * width, width));
    }
    ASSIGN_OR_RETURN(TermRef one, make(type->members[0], given));
    made.push_back(one);
  }
  return terms_.Concat(made);
}

TermRef Runner::ElementOf(std::span<const TermRef> two, int index, int count) {
  int width = two[0]->width / count;
  if (index < 0) return terms_.FreshSymbol(width, kUndefined);
  return terms_.Extract(two[index < count ? 0 : 1], index % count * width,
                        width);
}

absl::StatusOr<TermRef> Runner::OfElements(const Machine &machine,
                                           const Instruction &instruction) {
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  TypeRef type = Known(instruction.operands[0].type);
  TermRef whole = operands[0];
  if (instruction.code == Code::kExtractValue ||
      instruction.code == Code::kInsertValue) {
    auto member = static_cast<size_t>(instruction.indices[0]);
    int begin = BitOf(type, member);
    int end = BitOf(type, member + 1);
    if (instruction.code == Code::kExtractValue) {
      return terms_.Extract(whole, begin, end - begin);
    }
    return With(whole, begin, operands[1]);
  }
  auto count = static_cast<int>(type->count);
  int width = whole->width / count;
  if (instruction.code == Code::kShuffle) {
    std::vector<TermRef> parts;
    parts.reserve(instruction.indices.size());
    for (int64_t index : instruction.indices) {
      parts.push_back(ElementOf(operands, static_cast<int>(index), count));
    }
    return terms_.Concat(parts);
  }
  TermRef index = operands.back();
  if (!IsConstant(index) || std::cmp_greater_equal(index->value, count)) {
    return UnimplementedErrorBuilder() << "an unknown element of a vector";
  }
  int begin = static_cast<int>(index->value) * width;
  if (instruction.code == Code::kExtractElement) {
    return terms_.Extract(whole, begin, width);
  }
  return With(whole, begin, operands[1]);
}

TermRef Runner::Flagged(const Instruction &instruction, TermRef value) {
  if (!absl::StrContains(instruction.word, ' ')) return value;
  return terms_.Apply(value->width, instruction.word, {value});
}

TermRef Runner::With(TermRef whole, int begin, TermRef part) {
  std::vector<TermRef> parts;
  int end = begin + part->width;
  if (begin > 0) parts.push_back(terms_.Extract(whole, 0, begin));
  parts.push_back(part);
  if (end < whole->width) {
    parts.push_back(terms_.Extract(whole, end, whole->width - end));
  }
  return terms_.Concat(parts);
}

absl::StatusOr<TermRef> Runner::LoadAny(Machine &machine, Path &path,
                                        TermRef address, TypeRef type,
                                        uint64_t alignment) {
  if (IsScalar(type) && type->bits <= kAddress) {
    return Load(machine, path, address, type, alignment);
  }
  ASSIGN_OR_RETURN(std::vector<Piece> pieces,
                   PiecesOf(machine, path, address, type, alignment));
  std::vector<TermRef> parts;
  for (const Piece &piece : pieces) {
    ASSIGN_OR_RETURN(
        TermRef part,
        Load(machine, path, terms_.Within(address, piece.offset), &piece.type,
             std::min(alignment, SizeOf(&piece.type))));
    parts.push_back(part);
  }
  return terms_.Concat(parts);
}

absl::Status Runner::StoreAny(Machine &machine, Path &path, TermRef address,
                              TermRef value, TypeRef type, uint64_t alignment) {
  if (IsScalar(type) && type->bits <= kAddress) {
    return Store(machine, path, address, value, alignment);
  }
  ASSIGN_OR_RETURN(std::vector<Piece> pieces,
                   PiecesOf(machine, path, address, type, alignment));
  int bit = 0;
  for (const Piece &piece : pieces) {
    RETURN_IF_ERROR(Store(machine, path, terms_.Within(address, piece.offset),
                          terms_.Extract(value, bit, piece.type.bits),
                          std::min(alignment, SizeOf(&piece.type))));
    bit += piece.type.bits;
  }
  return absl::OkStatus();
}

absl::StatusOr<std::vector<Runner::Piece>> Runner::PiecesOf(
    Machine &machine, Path &path, TermRef address, TypeRef type,
    uint64_t alignment) {
  std::vector<Piece> pieces;
  if (type->kind == Type::Kind::kStruct) {
    if (program_.HoldsField(type) ||
        !absl::c_all_of(type->members, [](TypeRef member) {
          return IsScalar(member) && member->bits <= kAddress;
        })) {
      return UnimplementedErrorBuilder() << "a load or a store of a struct";
    }
    for (size_t i = 0; i < type->members.size(); ++i) {
      pieces.push_back(
          {.offset = OffsetOf(type, i), .type = *type->members[i]});
    }
  } else {
    RETURN_IF_ERROR(IsWhole(WidthOf(type)));
    int width = std::min(WidthOf(type), kAddress);
    for (int bit = 0; bit < WidthOf(type); bit += width) {
      pieces.push_back({.offset = static_cast<uint64_t>(bit / kByte),
                        .type = {.kind = Type::Kind::kInteger, .bits = width}});
    }
  }
  // The pieces ask for less.
  ASSIGN_OR_RETURN(const Term *is_multiple,
                   IsMultiple(machine, path, address, alignment));
  RETURN_IF_ERROR(Defined(machine, path,
                          absl::StrCat("a use at a multiple of ", alignment),
                          {address}, is_multiple));
  return pieces;
}

absl::Status Runner::Atomic(Machine &machine, Path &path,
                            const Instruction &instruction) {
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  TypeRef type = Known(instruction.operands[1].type);
  uint64_t alignment =
      instruction.alignment == 0 ? SizeOf(type) : instruction.alignment;
  ASSIGN_OR_RETURN(TermRef old,
                   LoadAny(machine, path, operands[0], type, alignment));
  TermRef made = operands[1];
  TermRef result = old;
  if (instruction.code == Code::kExchange) {
    TermRef same = terms_.Equal(old, operands[1]);
    if (instruction.is_weak) {
      // It may fail for no reason, another time each time.
      Watch(machine, "exchange", {operands[0]});
      same = terms_.Both(same,
                         terms_.Apply(1, "exchanges", {Known(machine.uses)}));
    }
    made = terms_.Choose(same, operands[2], old);
    std::array both = {old, same};
    result = terms_.Concat(both);
  } else if (instruction.word != "xchg") {
    std::array both = {old, operands[1]};
    ASSIGN_OR_RETURN(made, Calculated(machine, path, instruction, both));
  }
  machine.frames.back().registers.insert_or_assign(instruction.result, result);
  return StoreAny(machine, path, operands[0], made, type, alignment);
}

absl::StatusOr<TermRef> Runner::Calculated(Machine &machine, Path &path,
                                           const Instruction &instruction,
                                           std::span<const TermRef> operands) {
  TermRef a = operands[0];
  int width = a->width;
  if (instruction.word.starts_with("fneg")) {
    // The sign is the highest bit, above all others.
    std::array parts = {terms_.Constant(width - 1, 0), terms_.Constant(1, 1)};
    return Flagged(instruction,
                   terms_.Binary(Op::kXor, a, terms_.Concat(parts)));
  }
  if (instruction.word.starts_with('f')) {
    return terms_.Apply(width, instruction.word, {a, operands[1]});
  }
  if (width > kAddress) {
    return WideArithmetic(machine, path, instruction, a, operands[1]);
  }
  return Arithmetic(machine, path, instruction, operands);
}

absl::StatusOr<const Term *absl_nullable> Runner::FitsSigned(
    const Machine &machine, const Path &path, TermRef a, TermRef b) {
  int width = a->width;
  if (2 * width <= kAddress) {
    TermRef wide = terms_.Multiply(terms_.SignExtend(a, 2 * width),
                                   terms_.SignExtend(b, 2 * width));
    return &*terms_.Equal(wide,
                          terms_.SignExtend(terms_.Multiply(a, b), 2 * width));
  }
  if (IsConstant(a)) std::swap(a, b);
  if (!IsProved(machine) || width != kAddress || !IsConstant(b)) return nullptr;
  auto by = std::bit_cast<int64_t>(b->value);
  if (by <= 0) return nullptr;
  auto number = [&](int64_t value) {
    return terms_.Constant(kAddress, std::bit_cast<uint64_t>(value));
  };
  // Division rounds to 0, so these are the last ones that fit.
  TermRef least = number(std::numeric_limits<int64_t>::min() / by);
  TermRef most = number(std::numeric_limits<int64_t>::max() / by);
  TermRef fits =
      terms_.Not(terms_.Either(terms_.Less(Op::kSignedLess, a, least),
                               terms_.Less(Op::kSignedLess, most, a)));
  ASSIGN_OR_RETURN(bool is_proven, oracle_.Proves(path, fits));
  return is_proven ? &*fits : nullptr;
}

absl::StatusOr<TermRef> Runner::Arithmetic(Machine &machine, Path &path,
                                           const Instruction &instruction,
                                           std::span<const TermRef> operands) {
  TermRef a = operands[0];
  TermRef b = operands[1];
  int width = a->width;
  TermRef zero = terms_.Constant(width, 0);
  auto negative = [&](TermRef term ABSL_ATTRIBUTE_LIFETIME_BOUND) {
    return terms_.Less(Op::kSignedLess, term, zero);
  };
  const std::string &word = instruction.word;
  auto flag = [&](std::string_view name, const Term *absl_nullable condition) {
    return Defined(machine, path, absl::StrCat(word, " ", name), {a, b},
                   condition);
  };
  if (word == "add") {
    TermRef sum = terms_.Add(a, b);
    if (instruction.no_signed_wrap) {
      TermRef wraps = terms_.Both(terms_.Binary(Op::kXor, a, sum),
                                  terms_.Binary(Op::kXor, b, sum));
      RETURN_IF_ERROR(flag("nsw", terms_.Not(negative(wraps))));
    }
    if (instruction.no_unsigned_wrap) {
      RETURN_IF_ERROR(
          flag("nuw", terms_.Not(terms_.Less(Op::kUnsignedLess, sum, a))));
    }
    return sum;
  }
  if (word == "sub") {
    TermRef difference = terms_.Subtract(a, b);
    if (instruction.no_signed_wrap) {
      TermRef wraps = terms_.Both(terms_.Binary(Op::kXor, a, b),
                                  terms_.Binary(Op::kXor, a, difference));
      RETURN_IF_ERROR(flag("nsw", terms_.Not(negative(wraps))));
    }
    if (instruction.no_unsigned_wrap) {
      RETURN_IF_ERROR(
          flag("nuw", terms_.Not(terms_.Less(Op::kUnsignedLess, a, b))));
    }
    return difference;
  }
  if (word == "mul") {
    TermRef product = terms_.Multiply(a, b);
    if (instruction.no_signed_wrap) {
      ASSIGN_OR_RETURN(const Term *condition, FitsSigned(machine, path, a, b));
      RETURN_IF_ERROR(flag("nsw", condition));
    }
    if (instruction.no_unsigned_wrap) RETURN_IF_ERROR(flag("nuw", nullptr));
    return product;
  }
  if (word == "and") return terms_.Binary(Op::kAnd, a, b);
  if (word == "xor") return terms_.Binary(Op::kXor, a, b);
  if (word == "or") {
    if (instruction.is_exact) {
      RETURN_IF_ERROR(flag("disjoint", terms_.Equal(terms_.Both(a, b), zero)));
    }
    return terms_.Binary(Op::kOr, a, b);
  }
  if (word == "shl" || word == "lshr" || word == "ashr") {
    TermRef all = terms_.Constant(width, static_cast<uint64_t>(width));
    RETURN_IF_ERROR(flag("shift", terms_.Less(Op::kUnsignedLess, b, all)));
    if (instruction.no_signed_wrap) RETURN_IF_ERROR(flag("nsw", nullptr));
    if (instruction.no_unsigned_wrap) RETURN_IF_ERROR(flag("nuw", nullptr));
    if (instruction.is_exact) RETURN_IF_ERROR(flag("exact", nullptr));
    if (word == "shl") return terms_.Binary(Op::kShiftLeft, a, b);
    if (word == "lshr") return terms_.Binary(Op::kShiftRight, a, b);
    return terms_.Binary(Op::kArithmeticShiftRight, a, b);
  }
  bool is_signed = word == "sdiv" || word == "srem";
  TermRef defined = terms_.Not(terms_.Equal(b, zero));
  if (is_signed) {
    TermRef lowest = terms_.Constant(width, uint64_t{1} << (width - 1));
    TermRef minus_one = terms_.Constant(width, ~uint64_t{0});
    defined = terms_.Both(defined,
                          terms_.Not(terms_.Both(terms_.Equal(a, lowest),
                                                 terms_.Equal(b, minus_one))));
  }
  RETURN_IF_ERROR(flag("division", defined));
  Op divide = is_signed ? Op::kSignedDivide : Op::kUnsignedDivide;
  Op rest = is_signed ? Op::kSignedRemainder : Op::kUnsignedRemainder;
  if (instruction.is_exact) {
    RETURN_IF_ERROR(
        flag("exact", terms_.Equal(terms_.Binary(rest, a, b), zero)));
  }
  return terms_.Binary(word.ends_with("rem") ? rest : divide, a, b);
}

absl::Status Runner::PointsInto(Machine &machine, Path &path, TermRef base,
                                TermRef address, bool by_one) {
  if (HasProperties()) {
    if (IsConstant(base)) {
      // Nothing is there, so nothing is beside it either.
      return MustBe(machine, path, "an address in what a constant one is of",
                    terms_.Equal(address, base));
    }
    if (by_one && IsProved(machine) && !FindVariable(address).has_value()) {
      // No bytes after an address is the address, wherever it is.
      TermRef is_base = terms_.Equal(address, base);
      Path moved = path;
      Assume(moved, terms_.Not(is_base), true);
      ASSIGN_OR_RETURN(bool is_inside,
                       StaysInObject(machine, moved, address,
                                     terms_.Constant(kAddress, 0), base));
      if (is_inside) return absl::OkStatus();
      ASSIGN_OR_RETURN(bool is_still, oracle_.Proves(path, is_base));
      if (is_still) return absl::OkStatus();
    }
    return StaysInVariable(machine, path, "an address", address,
                           terms_.Constant(kAddress, 0), base);
  }
  return Defined(machine, path, "getelementptr inbounds", {base, address},
                 nullptr);
}

absl::Status Runner::IsMadeIn(const Machine &machine, Path &path,
                              const Target &target, TermRef base) {
  ASSIGN_OR_RETURN(Target from, Find(machine, base));
  auto object = [](const Target &in) {
    return std::tuple(in.kind, in.frame, in.variable, in.table);
  };
  if (object(from) == object(target)) return absl::OkStatus();
  return MustBe(machine, path, "an address made from another",
                terms_.Bool(false));
}

absl::StatusOr<TermRef> Runner::Address(Machine &machine, Path &path,
                                        const Instruction &instruction) {
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  TermRef address = operands[0];
  bool is_local = FindLocal(address).has_value();
  TypeRef type = Known(instruction.type);
  for (size_t i = 1; i < operands.size(); ++i) {
    TermRef index = operands[i];
    if (i > 1 && type->kind == Type::Kind::kStruct) {
      if (machine.version == kBefore && instruction.in_bounds && !is_local &&
          !type->name.empty() && !IsPredicate(machine)) {
        path.structs.emplace(type->name, address);
      }
      if (!IsConstant(index) || index->value >= type->members.size()) {
        return UnimplementedErrorBuilder() << "an unknown member";
      }
      size_t member = index->value;
      std::optional<size_t> field =
          is_local ? std::nullopt
                   : program_.FieldOf(machine.version, type, member);
      if (field.has_value()) {
        if (i + 1 != operands.size() || !IsScalar(type->members[member])) {
          return UnimplementedErrorBuilder()
                 << "a part of " << program_.fields()[*field].name;
        }
        TermRef symbol = terms_.Symbol(
            kAddress, absl::StrCat("field:", program_.fields()[*field].name));
        field_symbols_.emplace(symbol, *field);
        return terms_.Add(address, symbol);
      }
      address = terms_.AddConstant(
          address, is_local ? OffsetOf(type, member)
                            : program_.Offset(machine.version, type, member));
      type = type->members[member];
      continue;
    }
    if (i > 1) {
      if (type->kind != Type::Kind::kArray) {
        return UnimplementedErrorBuilder() << "an unknown index";
      }
      type = type->members[0];
    }
    uint64_t size = SizeOf(type);
    if (program_.OldSize(machine.version, size) != size &&
        (!IsConstant(index) || index->value != 0)) {
      return UnimplementedErrorBuilder() << "an array of a struct that grew";
    }
    TermRef wide =
        index->width < kAddress ? terms_.SignExtend(index, kAddress) : index;
    if (instruction.in_bounds && size > 0) {
      // Else the product with `size` might be that of another index.
      TermRef most = terms_.Constant(kAddress, uint64_t{INT64_MAX} / size);
      TermRef least = terms_.Constant(kAddress, ~most->value);
      RETURN_IF_ERROR(Defined(machine, path, "getelementptr index",
                              {wide, terms_.Constant(kAddress, size)},
                              terms_.Not(terms_.Either(
                                  terms_.Less(Op::kSignedLess, most, wide),
                                  terms_.Less(Op::kSignedLess, wide, least)))));
    }
    if (instruction.no_unsigned_wrap) {
      RETURN_IF_ERROR(
          Defined(machine, path, "getelementptr nuw", {wide},
                  terms_.Not(terms_.Less(Op::kSignedLess, wide,
                                         terms_.Constant(kAddress, 0)))));
    }
    address = terms_.Add(
        address, terms_.Multiply(wide, terms_.Constant(kAddress, size)));
  }
  terms_.Derive(address, operands[0]);
  machine.frames.back().pointees.insert_or_assign(instruction.result, type);
  if (!instruction.in_bounds || address == operands[0]) return address;
  ASSIGN_OR_RETURN(Target target, Find(machine, address));
  if (target.kind == Target::Kind::kLocal ||
      target.kind == Target::Kind::kTable) {
    RETURN_IF_ERROR(StaysInside(machine, path, target,
                                terms_.Constant(kAddress, 0), "an address"));
    RETURN_IF_ERROR(IsMadeIn(machine, path, target, operands[0]));
    return address;
  }
  // The struct of a member is there if any other part of it is.
  bool is_member =
      !HasProperties() && operands.size() > 2 && IsConstant(operands[1]) &&
      operands[1]->value == 0 &&
      path.structs.contains(std::pair(instruction.type->name, operands[0]));
  if (machine.version == kBefore && !IsPredicate(machine)) {
    AssumeExtent(path, address, terms_.Constant(kAddress, 0));
  }
  if (!is_member) {
    RETURN_IF_ERROR(
        PointsInto(machine, path, operands[0], address, operands.size() == 2));
  }
  return address;
}

absl::StatusOr<Runner::Target> Runner::Find(const Machine &machine,
                                            TermRef address) const {
  if (std::optional<Local> local = FindLocal(address); local.has_value()) {
    return Target{.kind = Target::Kind::kLocal,
                  .address = local->offset,
                  .frame = local->frame,
                  .variable = local->name};
  }
  if (address->op == Op::kLinear || address->op == Op::kSymbol) {
    std::span<const TermRef> parts = address->arguments;
    if (address->op == Op::kSymbol) parts = std::span(&address, 1);
    for (TermRef part : parts) {
      if (part->op != Op::kSymbol) continue;
      if (auto field = field_symbols_.find(part);
          field != field_symbols_.end()) {
        return Target{.kind = Target::Kind::kField,
                      .address = terms_.Subtract(address, part),
                      .field = field->second};
      }
      if (!part->name.starts_with('@')) continue;
      const GlobalPlace *place =
          program_.FindAddress(machine.version, part->name);
      if (place == nullptr) {
        return UnimplementedErrorBuilder()
               << "memory at " << part->name.substr(0, kMostShown);
      }
      if (!place->table.has_value()) break;
      return Target{.kind = Target::Kind::kTable,
                    .address = terms_.Subtract(address, part),
                    .table = *place->table,
                    .global = place->global};
    }
  }
  return Target{.kind = Target::Kind::kMemory, .address = address};
}

bool Runner::IsOfField(TermRef address) const {
  if (address->op != Op::kLinear) return field_symbols_.contains(address);
  return absl::c_any_of(address->arguments, [this](TermRef part) {
    return field_symbols_.contains(part);
  });
}

absl::Status Runner::KeepsFields(const Machine &machine,
                                 const Instruction &instruction) {
  // Fill and copy look at what they are given.
  if (instruction.code == Code::kCall &&
      instruction.callee.name.starts_with("llvm.")) {
    return absl::OkStatus();
  }
  for (size_t i = 0; i < instruction.operands.size(); ++i) {
    const Value &operand = instruction.operands[i];
    if (operand.kind != Value::Kind::kRegister ||
        instruction.code == Code::kLoad ||
        (instruction.code == Code::kStore && i == 1)) {
      continue;
    }
    if (IsOfField(Evaluate(machine, operand))) {
      return UnimplementedErrorBuilder()
             << "the address of a field goes further";
    }
  }
  return absl::OkStatus();
}

absl::Status Runner::IsSeen(const Machine &machine, size_t field,
                            bool reads) const {
  if (IsPredicate(machine)) return absl::OkStatus();
  const Access &access =
      program_.AccessOf(machine.version, *machine.frames.back().function);
  if ((reads ? access.reads : access.writes).contains(field)) {
    return absl::OkStatus();
  }
  return UnimplementedErrorBuilder()
         << "a use of " << program_.fields()[field].name << " that is not seen";
}

bool Runner::IsPredicate(const Machine &machine) {
  return absl::c_any_of(machine.frames, &Frame::is_predicate);
}

bool Runner::IsNotCompared(const Machine &machine, const Target &target) const {
  return IsPredicate(machine) ||
         (HasProperties() && target.kind == Target::Kind::kMemory);
}

absl::Status Runner::UseAlone(const Machine &machine, Path &path,
                              TermRef address, uint64_t size, bool writes,
                              uint64_t alignment) {
  if (!IsProved(machine)) return absl::OkStatus();
  RETURN_IF_ERROR(UsesMemory(machine, path, address));
  if (IsConstant(address)) {
    return MustBe(machine, path, kConstantAddress, terms_.Bool(false));
  }
  std::string what =
      absl::StrCat(writes ? "a write of " : "a read of ", size, " bytes");
  RETURN_IF_ERROR(AreSet(machine, path, what, std::span(&address, 1)));
  RETURN_IF_ERROR(StaysInVariable(machine, path, what, address,
                                  terms_.Constant(kAddress, size)));
  ASSIGN_OR_RETURN(const Term *is_multiple,
                   IsMultiple(machine, path, address, alignment));
  return MustBe(machine, path,
                absl::StrCat(what, " at a multiple of ", alignment),
                is_multiple);
}

absl::Status Runner::IsAtMultiple(const Machine &machine, Path &path,
                                  const Target &target, std::string_view what,
                                  uint64_t alignment) {
  if (!IsProved(machine) || alignment == 1) return absl::OkStatus();
  // Of a constant it is not known what its address is a multiple of.
  const Term *is_multiple = nullptr;
  if (target.kind == Target::Kind::kLocal) {
    is_multiple = MultipleIn(
        target.address,
        machine.frames[target.frame].variables.at(target.variable).alignment,
        alignment);
  }
  return MustBe(machine, path,
                absl::StrCat(what, " at a multiple of ", alignment),
                is_multiple);
}

absl::Status Runner::Use(Machine &machine, Path &path, const Target &target,
                         uint64_t size, bool writes, uint64_t alignment) {
  if (target.kind == Target::Kind::kField &&
      static_cast<int>(size) * kByte != program_.fields()[target.field].cell) {
    return UnimplementedErrorBuilder() << "a use of a part of a field";
  }
  if (IsNotCompared(machine, target)) {
    return UseAlone(machine, path, target.address, size, writes, alignment);
  }
  if (machine.version == kBefore && IsConstant(target.address) &&
      target.kind != Target::Kind::kLocal &&
      target.kind != Target::Kind::kTable) {
    // Nothing is at a constant address, such as that of a member of a null
    // struct.
    return MustNotBe(machine, path, kConstantAddress);
  }
  std::string what =
      absl::StrCat(writes ? "a write of " : "a read of ", size, " bytes");
  if (target.kind == Target::Kind::kMemory ||
      target.kind == Target::Kind::kField) {
    if (machine.version == kNow && target.kind == Target::Kind::kField &&
        path.structs.contains(std::pair(
            program_.fields()[target.field].field.type, target.address))) {
      return absl::OkStatus();
    }
    auto at_multiples = [&](std::string_view use, uint64_t of) {
      std::string text = absl::StrCat(use, size, " bytes");
      if (of != size) absl::StrAppend(&text, " at a multiple of ", of);
      return text;
    };
    if (machine.version == kNow) {
      return Defined(
          machine, path,
          at_multiples(writes ? "a write of " : "a read of ", alignment),
          {target.address}, nullptr);
    }
    // Who may write may read, and a multiple of 8 is one of 4. As most are of
    // the size, no others are noted for them but 1.
    std::vector<uint64_t> multiples = {1};
    if (alignment >= size && size > 1) multiples.push_back(size);
    for (uint64_t of = 2; alignment != size && of <= alignment; of *= 2) {
      if (of != size) multiples.push_back(of);
    }
    for (std::string_view use : {"a read of ", "a write of "}) {
      if (use == "a write of " && !writes) continue;
      for (uint64_t of : multiples) {
        RETURN_IF_ERROR(Defined(machine, path, at_multiples(use, of),
                                {target.address}, nullptr));
      }
    }
    return absl::OkStatus();
  }
  if (target.kind == Target::Kind::kTable && writes) {
    return UnimplementedErrorBuilder() << "a write to a constant";
  }
  RETURN_IF_ERROR(IsAtMultiple(machine, path, target, what, alignment));
  return StaysInside(machine, path, target, terms_.Constant(kAddress, size),
                     std::move(what));
}

TypeRef Runner::TypeOf(const Machine &machine, const Target &target) {
  if (target.kind == Target::Kind::kTable) return Known(target.global->type);
  return machine.frames[target.frame].variables.at(target.variable).type;
}

absl::Status Runner::StaysInside(Machine &machine, Path &path,
                                 const Target &target, TermRef size,
                                 std::string_view what) {
  uint64_t all = SizeOf(TypeOf(machine, target));
  TermRef end = terms_.Constant(kAddress, all);
  TermRef passes =
      terms_.Either(terms_.Less(Op::kUnsignedLess, end, size),
                    terms_.Less(Op::kUnsignedLess, terms_.Subtract(end, size),
                                target.address));
  // The old version did the same only if what it used was as large.
  return Defined(machine, path, absl::StrCat(what, " of ", all),
                 {target.address, size}, terms_.Not(passes));
}

bool Runner::IsOfTheProgram(TermRef address) {
  return FindVariable(address).has_value() ||
         IsInGlobal(address, terms_.Constant(kAddress, 1), /*base=*/nullptr) !=
             nullptr;
}

bool Runner::IsOfOthers(TermRef read) {
  absl::flat_hash_set<TermRef> seen;
  std::vector<TermRef> open = {read};
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (!seen.insert(at).second) continue;
    if (at->op != Op::kLoad) {
      open.insert(open.end(), at->arguments.begin(), at->arguments.end());
    } else if (!IsOfTheProgram(at->arguments[1])) {
      return true;
    }
  }
  return false;
}

absl::Status Runner::SetByOthers(const Machine &machine, const Path &path,
                                 TermRef address, TermRef size) {
  // Else it is no use to ask.
  bool is_set = !SetIn(path.objects).empty();
  if (is_set) {
    ASSIGN_OR_RETURN(is_set, IsKnownSet(machine, path, address, size));
  }
  if (!is_set) oracle_.TakesForGranted(machine, kSetByOthers);
  return absl::OkStatus();
}

absl::Status Runner::LoadsWhatIsSet(const Machine &machine, const Path &path,
                                    const Target &target, TermRef read) {
  if (!IsProved(machine) || !IsOfOthers(read)) return absl::OkStatus();
  // Such a memory is apart, and no fact is of it.
  if (target.kind == Target::Kind::kField) {
    oracle_.TakesForGranted(machine, kSetByOthers);
    return absl::OkStatus();
  }
  // What the program wrote to its own was looked at when it was read.
  if (IsOfTheProgram(target.address)) return absl::OkStatus();
  return SetByOthers(
      machine, path, target.address,
      terms_.Constant(kAddress, static_cast<uint64_t>(read->width) / kByte));
}

absl::StatusOr<TermRef> Runner::IsSet(const Machine &machine, const Path &path,
                                      TermRef address, TermRef size) {
  ASSIGN_OR_RETURN(TermRef is_there, HasObject(machine, path, address, size));
  if (IsFalse(is_there)) return is_there;
  ASSIGN_OR_RETURN(bool is_set, IsKnownSet(machine, path, address, size));
  if (is_set) return is_there;
  // As in HasObject.
  if (machine.may_have_freed) return terms_.FreshSymbol(1, kIsSet);
  return terms_.Both(
      is_there, terms_.Apply(1, SetInMemory(ProgramMemory(machine, address)),
                             {address, size}));
}

TermRef Runner::ProgramMemory(const Machine &machine, TermRef address) {
  auto predicate = absl::c_find_if(
      machine.frames, [](const Frame &frame) { return frame.is_predicate; });
  auto first = static_cast<uint64_t>(predicate - machine.frames.begin());
  auto is_of_predicate = [&](TermRef term) {
    std::optional<Extent> extent = ExtentOf(term);
    return extent.has_value() && extent->depth >= first;
  };
  absl::flat_hash_set<TermRef> seen;
  std::vector<TermRef> open = {address};
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (is_of_predicate(at)) return machine.memory;
    if (!seen.insert(at).second) continue;
    open.insert(open.end(), at->arguments.begin(), at->arguments.end());
  }
  TermRef memory = machine.memory;
  while (!memory->arguments.empty()) {
    const Term *variable = VariableOf(memory->arguments[1]);
    if (variable == nullptr || !is_of_predicate(Known(variable))) break;
    memory = memory->arguments[0];
  }
  return memory;
}

absl::StatusOr<bool> Runner::IsKnownSet(const Machine &machine,
                                        const Path &path, TermRef place,
                                        TermRef size) {
  // What was set may have ended, and there is another object.
  if (machine.may_have_freed && !IsOfTheProgram(place)) return false;
  // Any one of them.
  TermRef offset = terms_.Constant(kAddress, 0);
  Path known = path;
  known.facts.insert(known.facts.end(), path.objects.begin(),
                     path.objects.end());
  if (!IsConstant(size) || size->value != 1) {
    offset = terms_.FreshSymbol(kAddress, "byte");
    known.facts.push_back(terms_.Less(Op::kUnsignedLess, offset, size));
  }
  TermRef byte = terms_.Add(place, offset);
  terms_.Derive(byte, place);
  SetBytes found;
  TermRef is_set = IsByteSet(SetIn(path.objects), machine.memory, byte, found);
  if (IsConstant(is_set)) return IsTrue(is_set);
  return oracle_.Proves(known, is_set);
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as copies of copies.
TermRef Runner::IsByteSet(std::span<const TermRef> facts, TermRef memory,
                          TermRef address, SetBytes &found) {
  if (auto known = found.find({memory, address}); known != found.end()) {
    return known->second;
  }
  // From the last one on.
  std::vector<TermRef> writes;
  TermRef first = memory;
  for (;;) {
    const Terms::LeftByCall *left = terms_.FindLeft(first);
    if (first->arguments.empty() && left == nullptr) break;
    writes.push_back(first);
    first = left == nullptr ? first->arguments[0] : left->before;
  }
  // A caller's bytes are not the program's, and nothing says that they are set.
  TermRef is_set = terms_.Bool(IsOfTheProgram(address) &&
                               UnsetOfMemory(terms_, first) == Unset::kNo);
  auto with_facts = [&](TermRef at, TermRef before) {
    std::string name = SetInMemory(at);
    for (TermRef fact : facts) {
      if (fact->name != name) continue;
      TermRef is_in = terms_.Less(Op::kUnsignedLess,
                                  terms_.Subtract(address, fact->arguments[0]),
                                  fact->arguments[1]);
      before = terms_.Either(before, terms_.Both(fact, is_in));
    }
    return before;
  };
  is_set = with_facts(first, is_set);
  while (!writes.empty()) {
    TermRef write = writes.back();
    writes.pop_back();
    is_set =
        with_facts(write, IsByteSetBy(facts, write, address, is_set, found));
  }
  found.insert_or_assign({memory, address}, is_set);
  return is_set;
}

TermRef Runner::IsByteSetBy(std::span<const TermRef> facts, TermRef write,
                            TermRef address, TermRef before, SetBytes &found) {
  if (const Terms::LeftByCall *left = terms_.FindLeft(write)) {
    // What a `sets` line says is of variables alone.
    const Term *variable = VariableOf(address);
    bool is_set =
        left->sets && variable != nullptr &&
        (!left->found.has_value() || left->found->contains(Known(variable)));
    return is_set ? terms_.Bool(true) : before;
  }
  TermRef to = write->arguments[1];
  if (LeavesSet(write) || terms_.IsElsewhere(address, to)) return before;
  TermRef offset = terms_.Subtract(address, to);
  TermRef is_set = terms_.Bool(false);
  if (write->op == Op::kCopy) {
    TermRef from = write->arguments[kReadAddress];
    TermRef read = terms_.Add(from, offset);
    terms_.Derive(read, from);
    is_set = IsByteSet(facts, write->arguments[kReadMemory], read, found);
  } else {
    is_set =
        terms_.Bool(FindUnset(terms_, write->arguments.back()) == Unset::kNo);
  }
  return terms_.Choose(
      terms_.Less(Op::kUnsignedLess, offset, LengthOf(terms_, write)), is_set,
      before);
}
// NOLINTEND(misc-no-recursion)

absl::StatusOr<TermRef> Runner::Load(Machine &machine, Path &path,
                                     TermRef address, TypeRef type,
                                     uint64_t alignment) {
  RETURN_IF_ERROR(IsWhole(type->bits));
  uint64_t size = SizeOf(type);
  int width = static_cast<int>(size) * kByte;
  ASSIGN_OR_RETURN(Target target, Find(machine, address));
  RETURN_IF_ERROR(Use(machine, path, target, size, false, alignment));
  TermRef value = terms_.Constant(width, 0);
  switch (target.kind) {
    case Target::Kind::kMemory: {
      ASSIGN_OR_RETURN(value,
                       LoadPast(path, machine.memory, target.address, width));
      RETURN_IF_ERROR(LoadsWhatIsSet(machine, path, target, value));
      break;
    }
    case Target::Kind::kField:
      value = terms_.Load(machine.fields[target.field], target.address, width);
      RETURN_IF_ERROR(LoadsWhatIsSet(machine, path, target, value));
      if (const auto &range = program_.fields()[target.field].field.range;
          range.has_value() && value->op == Op::kLoad &&
          kept_.contains(value->arguments[0])) {
        if (range->first == range->second) {
          value = terms_.Constant(width, static_cast<uint64_t>(range->first));
          break;
        }
        Assume(path, IsWithin(value, *range), true);
      }
      if (const auto &extent = program_.fields()[target.field].field.extent;
          extent.has_value() && value->op == Op::kLoad &&
          kept_.contains(value->arguments[0])) {
        extents_.emplace(value, *extent);
      }
      if (machine.version == kNow) {
        ASSIGN_OR_RETURN(value, oracle_.Learn(path, target.field, value));
      }
      break;
    case Target::Kind::kLocal: {
      const Variable &variable =
          machine.frames[target.frame].variables.at(target.variable);
      value = terms_.Load(variable.content, target.address, width);
      break;
    }
    case Target::Kind::kTable: {
      if (IsConstant(target.address)) {
        uint64_t offset = target.address->value;
        // chosen: 8 bytes, the size of an address.
        constexpr uint64_t kAddressSize = 8;
        for (const auto &[at, pointed_to] : target.global->addresses) {
          if (at == offset && size == kAddressSize) {
            return Evaluate(machine, pointed_to);
          }
          if (at < offset + size && offset < at + kAddressSize) {
            return UnimplementedErrorBuilder()
                   << "a load of a part of an address";
          }
        }
        if (offset + size <= target.global->bytes.size()) {
          uint64_t number = 0;
          for (uint64_t i = size; i-- > 0;) {
            number = number << kByte | target.global->bytes[offset + i];
          }
          return terms_.Constant(width, number);
        }
      }
      value = terms_.Load(terms_.Table(target.table), target.address, width);
      break;
    }
  }
  if (type->bits == 1) {
    RETURN_IF_ERROR(Defined(
        machine, path, "a read of a bit", {value},
        terms_.Less(Op::kUnsignedLess, value, terms_.Constant(kByte, 2))));
    return terms_.Extract(value, 0, 1);
  }
  return value;
}

TermRef Runner::IsWithin(TermRef value,
                         const std::pair<int64_t, int64_t> &range) {
  auto number = [&](int64_t limit) {
    return terms_.Constant(value->width, static_cast<uint64_t>(limit));
  };
  return terms_.Not(
      terms_.Either(terms_.Less(Op::kSignedLess, value, number(range.first)),
                    terms_.Less(Op::kSignedLess, number(range.second), value)));
}

void Runner::AssumeExtent(Path &path, TermRef address, TermRef size) {
  std::span<const TermRef> parts = address->arguments;
  if (address->op != Op::kLinear) parts = std::span(&address, 1);
  for (TermRef part : parts) {
    auto extent = extents_.find(part);
    if (extent == extents_.end()) continue;
    TermRef most = terms_.Constant(kAddress, extent->second);
    TermRef offset = terms_.Subtract(address, part);
    for (TermRef within : {offset, size, terms_.Add(offset, size)}) {
      Assume(path, terms_.Less(Op::kUnsignedLess, most, within), false);
    }
    return;
  }
}

absl::Status Runner::KeepsLimits(const Machine &machine, Path &path) {
  for (const auto &[field, value] : std::exchange(path.written, {})) {
    const FieldMemory &memory = program_.fields()[field];
    if (memory.field.range.has_value()) {
      ASSIGN_OR_RETURN(
          Answer answer,
          oracle_.AnswerTo(path, IsWithin(value, *memory.field.range)));
      if (answer != Answer::kHolds) {
        oracle_.Fails(
            machine,
            absl::StrCat(memory.name, " may leave its range: ", Text(value)),
            answer);
      }
    }
    if (!memory.field.extent.has_value() ||
        (IsConstant(value) && value->value == 0)) {
      continue;
    }
    Answer answer = Answer::kFails;
    for (const auto &[address, size] : path.allocated) {
      if (address != value) continue;
      TermRef most = terms_.Constant(kAddress, *memory.field.extent);
      ASSIGN_OR_RETURN(
          answer, oracle_.AnswerTo(path, terms_.Not(terms_.Less(
                                             Op::kUnsignedLess, most, size))));
    }
    if (answer != Answer::kHolds) {
      oracle_.Fails(
          machine,
          absl::StrCat(memory.name, " may point to more: ", Text(value)),
          answer);
    }
  }
  return absl::OkStatus();
}

void Runner::Forget(Path &path) {
  path.structs.clear();
  path.allocated.clear();
  for (auto &[what, done] : path.done) {
    std::erase_if(done, [](const std::vector<TermRef> &operands) {
      return operands[0]->width == kAddress;
    });
  }
}

absl::Status Runner::Store(Machine &machine, Path &path, TermRef address,
                           TermRef value, uint64_t alignment) {
  RETURN_IF_ERROR(IsWhole(value->width));
  if (value->width == 1) value = terms_.ZeroExtend(value, kByte);
  ASSIGN_OR_RETURN(Target target, Find(machine, address));
  RETURN_IF_ERROR(Use(machine, path, target,
                      static_cast<uint64_t>(value->width / kByte), true,
                      alignment));
  if (target.kind == Target::Kind::kMemory) {
    machine.memory = terms_.Store(machine.memory, target.address, value);
  } else if (target.kind == Target::Kind::kField) {
    const Field &field = program_.fields()[target.field].field;
    if (!IsPredicate(machine) &&
        (field.range.has_value() || field.extent.has_value())) {
      path.written.emplace_back(target.field, value);
    }
    machine.fields[target.field] =
        terms_.Store(machine.fields[target.field], target.address, value);
  } else {
    Variable &variable =
        machine.frames[target.frame].variables.at(target.variable);
    variable.content = terms_.Store(variable.content, target.address, value);
  }
  return absl::OkStatus();
}

absl::Status Runner::MembersAreApart(Machine &machine, Path &path,
                                     std::string_view name, TermRef to,
                                     TermRef size, TermRef from) {
  std::optional<Local> written = FindLocal(to);
  std::optional<Local> read = FindLocal(from);
  // Nothing else has a byte of a variable that has a memory of its own.
  if (written.has_value() != read.has_value()) return absl::OkStatus();
  bool is_local = written.has_value();
  if (is_local && std::pair(written->frame, written->name) !=
                      std::pair(read->frame, read->name)) {
    return absl::OkStatus();
  }
  if (HasProperties()) return IsApart(machine, path, name, to, size, from);
  if (!is_local) return DefinedAt(machine, path, name, to, size, from);
  if (absl::StrContains(name, "memmove")) return absl::OkStatus();
  return Defined(machine, path, "a copy in a variable to, of, from",
                 {to, size, from}, AreApart(to, size, from));
}

absl::Status Runner::CopyMembers(Machine &machine, Path &path, TypeRef type,
                                 std::string_view name, TermRef to,
                                 TermRef from) {
  bool to_local = FindLocal(to).has_value();
  bool from_local = FindLocal(from).has_value();
  RETURN_IF_ERROR(MembersAreApart(
      machine, path, name, to, terms_.Constant(kAddress, SizeOf(type)), from));
  // A member may be written over one that is still to be read.
  std::vector<std::pair<TermRef, TermRef>> writes;
  for (size_t member = 0; member < type->members.size(); ++member) {
    TypeRef part = type->members[member];
    std::optional<size_t> field =
        program_.FieldOf(machine.version, type, member);
    auto address = [&](TermRef base, bool is_local) {
      if (!is_local && field.has_value()) {
        TermRef symbol = terms_.Symbol(
            kAddress, absl::StrCat("field:", program_.fields()[*field].name));
        field_symbols_.emplace(symbol, *field);
        return terms_.Add(base, symbol);
      }
      return terms_.Within(
          base, is_local ? OffsetOf(type, member)
                         : program_.Offset(machine.version, type, member));
    };
    ASSIGN_OR_RETURN(TermRef value,
                     Load(machine, path, address(from, from_local), part,
                          /*alignment=*/1));
    writes.emplace_back(address(to, to_local), value);
  }
  for (const auto &[address, value] : writes) {
    RETURN_IF_ERROR(Store(machine, path, address, value, /*alignment=*/1));
  }
  return absl::OkStatus();
}

absl::Status Runner::CopiesFrom(const Machine &machine, Path &path,
                                TermRef from, TermRef size) {
  if (IsProved(machine) && !IsOfTheProgram(from)) {
    RETURN_IF_ERROR(SetByOthers(machine, path, from, size));
  }
  return StaysInVariable(machine, path, "a read", from, size);
}

absl::Status Runner::CopyAlone(const Machine &machine, Path &path,
                               std::string_view name, TermRef to, TermRef size,
                               TermRef from) {
  RETURN_IF_ERROR(UsesMemory(machine, path, to));
  if (!absl::StrContains(name, "memset")) {
    RETURN_IF_ERROR(UsesMemory(machine, path, from));
  }
  RETURN_IF_ERROR(StaysInVariable(machine, path, "a write", to, size));
  if (absl::StrContains(name, "memset")) return absl::OkStatus();
  // FillOrCopy asks this itself of a variable that has a memory of its own, in
  // which nothing is written here.
  if (FindLocal(from).has_value()) return absl::OkStatus();
  RETURN_IF_ERROR(CopiesFrom(machine, path, from, size));
  return IsApart(machine, path, name, to, size, from);
}

TermRef Runner::AreApart(TermRef to, TermRef size, TermRef from) {
  auto is_past = [&](TermRef a, TermRef b) {
    return terms_.Not(
        terms_.Less(Op::kUnsignedLess, terms_.Subtract(a, b), size));
  };
  return terms_.Either(terms_.Equal(to, from),
                       terms_.Both(is_past(to, from), is_past(from, to)));
}

absl::Status Runner::IsApart(const Machine &machine, Path &path,
                             std::string_view name, TermRef to, TermRef size,
                             TermRef from) {
  if (!IsProved(machine) || absl::StrContains(name, "memmove") ||
      terms_.IsElsewhere(to, from)) {
    return absl::OkStatus();
  }
  std::optional<InVariable> written = FindVariable(to);
  std::optional<InVariable> read = FindVariable(from);
  const Term *is_apart = AreApart(to, size, from);
  if (!written.has_value() || !read.has_value()) {
    ASSIGN_OR_RETURN(bool is_proven, oracle_.Proves(path, Known(is_apart)));
    if (!is_proven) is_apart = nullptr;
  }
  return MustBe(machine, path, "a copy to a part of itself", is_apart);
}

absl::Status Runner::DefinedAt(Machine &machine, Path &path,
                               std::string_view name, TermRef to, TermRef size,
                               TermRef from) {
  if (HasProperties()) return CopyAlone(machine, path, name, to, size, from);
  if (absl::StrContains(name, "memset")) {
    return Defined(machine, path, "a fill of, of", {to, size}, nullptr);
  }
  bool is_move = absl::StrContains(name, "memmove");
  // What memcpy may do, memmove may too.
  if (is_move || machine.version == kBefore) {
    RETURN_IF_ERROR(Defined(machine, path, "a move to, of, from",
                            {to, size, from}, nullptr));
  }
  if (is_move) return absl::OkStatus();
  return Defined(machine, path, "a copy to, of, from", {to, size, from},
                 nullptr);
}

absl::Status Runner::FillOrCopy(Machine &machine, Path &path,
                                const Instruction &instruction) {
  // source: LLVM's memcpy and memset: to, from or the byte, and the size.
  constexpr size_t kFilled = 3;
  bool is_copy = !absl::StrContains(instruction.callee.name, "memset");
  std::vector<TermRef> operands =
      EvaluateAll(machine, std::span(instruction.operands).first(kFilled));
  TermRef to = operands[0];
  TermRef size = terms_.ZeroExtend(operands[2], kAddress);
  // By the size in this version.
  auto spans_of = [&, counted = size](size_t field) {
    return IsConstant(counted)
               ? program_.SpansOf(machine.version, field, counted->value)
               : std::vector<Program::Span>();
  };
  bool may_be_of_fields = MayBeOfFields(machine.version, size);
  // The whole of a struct that has grown is the whole of the old one, where the
  // old version has shown that there is one.
  uint64_t old_size =
      IsConstant(size) ? program_.OldSize(machine.version, size->value) : 0;
  auto is_struct = [&](TermRef address) {
    return absl::c_any_of(path.structs,
                          [&](const auto &found) {
                            return found.second == address &&
                                   program_.HasGrownTo(found.first,
                                                       size->value);
                          }) ||
           absl::c_any_of(path.allocated, [&](const auto &given) {
             return given.first == address &&
                    given.second == terms_.Constant(kAddress, old_size);
           });
  };
  if (IsConstant(size) && old_size != size->value && is_struct(to) &&
      (!is_copy || is_struct(operands[1]))) {
    size = terms_.Constant(kAddress, old_size);
  }
  if (IsOfField(to) || (is_copy && IsOfField(operands[1]))) {
    return UnimplementedErrorBuilder() << "a fill or a copy of a field";
  }
  ASSIGN_OR_RETURN(Target target, Find(machine, to));
  Frame &frame = machine.frames.back();
  if (is_copy && IsConstant(size)) {
    TermRef from = operands[1];
    // A struct is copied by its members, some of which may have a memory of
    // their own. If the variable is of another struct of this size, those are
    // not known.
    bool is_local = FindLocal(to).has_value() && FindLocal(from).has_value();
    auto is_of_another = [&](TypeRef type) {
      for (size_t i = 0; i < machine.fields.size(); ++i) {
        if (!spans_of(i).empty() &&
            program_.fields()[i].field.type != type->name) {
          return true;
        }
      }
      return false;
    };
    for (const Value &operand : std::span(instruction.operands).first(2)) {
      auto pointee = frame.pointees.find(operand.name);
      if (pointee == frame.pointees.end()) continue;
      TypeRef type = pointee->second;
      if (IsOfNumbers(type) && SizeOf(type) == size->value &&
          (is_local || !is_of_another(type))) {
        return CopyMembers(machine, path, type, instruction.callee.name, to,
                           from);
      }
    }
  }
  if (target.kind == Target::Kind::kLocal && !is_copy) {
    Variable &variable =
        machine.frames[target.frame].variables.at(target.variable);
    RETURN_IF_ERROR(StaysInside(machine, path, target, size, "a fill"));
    variable.content =
        terms_.Fill(variable.content, target.address, size, operands[1]);
    return absl::OkStatus();
  }
  if (may_be_of_fields) {
    return UnimplementedErrorBuilder() << "a fill or a copy of several structs";
  }
  if (target.kind == Target::Kind::kLocal) {
    ASSIGN_OR_RETURN(Target source, Find(machine, operands[1]));
    for (size_t i = 0; i < machine.fields.size(); ++i) {
      if (source.kind == Target::Kind::kMemory && !spans_of(i).empty()) {
        return UnimplementedErrorBuilder() << "a copy of a field to a variable";
      }
    }
    return CopyToVariable(machine, path, target, source, operands[1], size);
  }
  if (target.kind != Target::Kind::kMemory) {
    return UnimplementedErrorBuilder() << "a fill of a constant";
  }
  bool is_allocated = absl::c_any_of(path.allocated, [&](const auto &given) {
    return given.first == to && given.second == size;
  });
  if (machine.version == kBefore && !IsPredicate(machine)) {
    AssumeExtent(path, to, size);
  }
  if (!is_allocated || is_copy) {
    RETURN_IF_ERROR(DefinedAt(machine, path, instruction.callee.name, to, size,
                              operands[1]));
  }
  if (!is_copy) {
    TermRef byte = operands[1];
    machine.memory = terms_.Fill(machine.memory, to, size, byte);
    for (size_t i = 0; i < machine.fields.size(); ++i) {
      std::vector<Program::Span> spans = spans_of(i);
      if (spans.empty()) continue;
      RETURN_IF_ERROR(IsSeen(machine, i, false));
      if (!IsConstant(byte) || byte->value != 0) {
        return UnimplementedErrorBuilder() << "a fill of a field";
      }
      ClearField(machine, i, to, spans);
    }
    return absl::OkStatus();
  }
  ASSIGN_OR_RETURN(Target source, Find(machine, operands[1]));
  if (source.kind != Target::Kind::kMemory) {
    RETURN_IF_ERROR(StaysInside(machine, path, source, size, "a copy"));
    for (size_t i = 0; i < machine.fields.size(); ++i) {
      if (!spans_of(i).empty()) {
        return UnimplementedErrorBuilder()
               << "a copy of a field from a variable";
      }
    }
  }
  TermRef from_memory = BeforeCalls(machine.memory, source.address);
  std::vector<TermRef> from_fields = machine.fields;
  if (source.kind == Target::Kind::kTable) {
    from_memory = terms_.Table(source.table);
  } else if (source.kind == Target::Kind::kLocal) {
    from_memory =
        machine.frames[source.frame].variables.at(source.variable).content;
  }
  machine.memory =
      terms_.CopyWords(machine.memory, to, from_memory, source.address, size);
  if (source.kind != Target::Kind::kMemory) return absl::OkStatus();
  for (size_t i = 0; i < machine.fields.size(); ++i) {
    for (const Program::Span &span : spans_of(i)) {
      RETURN_IF_ERROR(IsSeen(machine, i, true));
      RETURN_IF_ERROR(IsSeen(machine, i, false));
      machine.fields[i] =
          terms_.Copy(machine.fields[i], terms_.Within(to, span.offset),
                      from_fields[i], terms_.Within(operands[1], span.offset),
                      terms_.Constant(kAddress, span.size));
    }
  }
  return absl::OkStatus();
}

absl::Status Runner::CopyToVariable(Machine &machine, Path &path,
                                    const Target &target, const Target &source,
                                    TermRef from, TermRef size) {
  RETURN_IF_ERROR(StaysInside(machine, path, target, size, "a copy"));
  TermRef from_memory = BeforeCalls(machine.memory, source.address);
  if (source.kind == Target::Kind::kMemory) {
    if (machine.version == kBefore && !IsPredicate(machine)) {
      AssumeExtent(path, from, size);
    }
    if (HasProperties()) {
      RETURN_IF_ERROR(UsesMemory(machine, path, from));
      RETURN_IF_ERROR(CopiesFrom(machine, path, from, size));
    } else {
      RETURN_IF_ERROR(
          Defined(machine, path, "a copy from, of", {from, size}, nullptr));
    }
  } else {
    RETURN_IF_ERROR(StaysInside(machine, path, source, size, "a copy"));
    if (source.kind == Target::Kind::kTable) {
      from_memory = terms_.Table(source.table);
    } else if (source.variable == target.variable) {
      return UnimplementedErrorBuilder() << "a copy of a variable to itself";
    } else {
      from_memory =
          machine.frames[source.frame].variables.at(source.variable).content;
    }
  }
  Variable &variable =
      machine.frames[target.frame].variables.at(target.variable);
  variable.content = terms_.Copy(variable.content, target.address, from_memory,
                                 source.address, size);
  return absl::OkStatus();
}

bool Runner::MayBeOfFields(Version version, TermRef size) const {
  if (IsConstant(size) && program_.IsSizeOfStruct(version, size->value)) {
    return false;
  }
  uint64_t factor = FactorOf(size);
  return factor > 0 &&
         absl::c_any_of(program_.ModuleOf(version).structs,
                        [&](const auto &entry) {
                          uint64_t of_struct = SizeOf(entry.second);
                          return of_struct > 0 && factor % of_struct == 0 &&
                                 program_.HoldsField(entry.second);
                        });
}

void Runner::Begin(Machine &machine, const std::string &name) {
  size_t depth = machine.frames.size() - 1;
  auto found = machine.frames.back().variables.find(name);
  if (found == machine.frames.back().variables.end()) {
    Renew(machine, name);
    return;
  }
  int life = ++machine.lives[LocalName(depth, name)];
  found->second.content = UnsetMemory(LocalName(depth, name), life);
}

TermRef Runner::UnsetMemory(std::string_view variable, int life) {
  TermRef memory =
      terms_.AnyMemory(absl::StrCat(kUndefined, " ", variable, "#", life));
  // An address of something is not what nothing has set.
  if (HasProperties()) terms_.KnowsOnly(memory, {});
  return memory;
}

void Runner::Renew(Machine &machine, const std::string &name) {
  const Frame &frame = machine.frames.back();
  TermRef address = frame.registers.at(name);
  int life = ++machine.lives[address->name];
  machine.gone.erase(address);
  machine.memory =
      terms_.Copy(machine.memory, address, UnsetMemory(address->name, life),
                  terms_.Constant(kAddress, 0),
                  terms_.Constant(kAddress, SizeOf(frame.pointees.at(name))));
}

void Runner::End(Machine &machine, const std::string &name) {
  if (!HasProperties()) return;
  if (machine.frames.back().variables.contains(name)) {
    Begin(machine, name);
  } else {
    machine.gone.insert(machine.frames.back().registers.at(name));
  }
}

TermRef Runner::ZerosBelow(TermRef number) {
  int width = number->width;
  TermRef zeros = terms_.Constant(width, static_cast<uint64_t>(width));
  for (int bit = width - 1; bit >= 0; --bit) {
    zeros = terms_.Choose(terms_.Extract(number, bit, 1),
                          terms_.Constant(width, static_cast<uint64_t>(bit)),
                          zeros);
  }
  return zeros;
}

TermRef Runner::Swapped(TermRef value, int width) {
  std::vector<TermRef> parts;
  for (int begin = 0; begin < value->width; begin += width) {
    // The last word of a number is the first one then.
    std::vector<TermRef> words;
    for (int bit = 0; bit < width; bit += kAddress) {
      words.push_back(SwappedWord(
          terms_.Extract(value, begin + bit, std::min(kAddress, width - bit))));
    }
    parts.insert(parts.end(), words.rbegin(), words.rend());
  }
  return terms_.Concat(parts);
}

TermRef Runner::SwappedWord(TermRef value) {
  TermRef swapped = terms_.Constant(value->width, 0);
  for (int bit = 0; bit < value->width; bit += kByte) {
    TermRef byte =
        terms_.ZeroExtend(terms_.Extract(value, bit, kByte), value->width);
    TermRef factor = terms_.Constant(
        value->width, uint64_t{1} << (value->width - kByte - bit));
    swapped = terms_.Add(swapped, terms_.Multiply(byte, factor));
  }
  return swapped;
}

absl::Status Runner::Assume(Machine &machine, Path &path,
                            const Instruction &instruction) {
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  RETURN_IF_ERROR(
      Defined(machine, path, "an assumption", {operands[0]}, operands[0]));
  size_t first = 1;
  for (const auto &[what, count] : instruction.bundles) {
    auto begin = operands.begin() + static_cast<std::ptrdiff_t>(first);
    std::vector<TermRef> of(begin, begin + static_cast<std::ptrdiff_t>(count));
    first += count;
    const Term *condition = nullptr;
    if (what == "align" && count == 2 && IsConstant(of[1])) {
      condition = MultipleOf(of[0], of[1]->value);
    }
    RETURN_IF_ERROR(Defined(machine, path,
                            absl::StrCat("an assumption of ", what),
                            std::move(of), condition));
  }
  return absl::OkStatus();
}

const Term *absl_nullable Runner::MultipleIn(TermRef offset, uint64_t alignment,
                                             uint64_t number) {
  if (alignment % number != 0) return terms_.Bool(false);
  return terms_.Equal(
      terms_.Both(offset, terms_.Constant(kAddress, number - 1)),
      terms_.Constant(kAddress, 0));
}

const Term *absl_nullable Runner::MultipleOf(TermRef address, uint64_t number) {
  if (!std::has_single_bit(number)) return nullptr;
  if (HasProperties()) {
    if (number == 1) return terms_.Bool(true);
    std::optional<InVariable> variable = FindVariable(address);
    if (!variable.has_value()) return nullptr;
    return MultipleIn(variable->offset, variable->alignment, number);
  }
  return terms_.Equal(
      terms_.Both(address, terms_.Constant(kAddress, number - 1)),
      terms_.Constant(kAddress, 0));
}

// Whether an intrinsic reads and writes no memory, and so gives always the same
// of the same numbers.
bool Runner::IsOnlyOfItsNumbers(Version version,
                                const Instruction &instruction) const {
  const std::string &name = instruction.callee.name;
  // Though LLVM says so of these, they are of the place where they are.
  bool is_of_the_place = name.starts_with("llvm.returnaddress") ||
                         name.starts_with("llvm.frameaddress") ||
                         name.starts_with("llvm.objectsize.");
  // The reader refuses a call of what is not declared.
  const Function &declared =
      program_.ModuleOf(version).functions.find(name)->second;
  return !is_of_the_place && !instruction.operands.empty() &&
         WidthOf(Known(instruction.type)) > 0 &&
         absl::c_linear_search(declared.attributes, "memory(none)");
}

std::optional<TermRef> Runner::NumberOf(const Machine &machine,
                                        const Instruction &instruction,
                                        const std::vector<TermRef> &operands) {
  const std::string &name = instruction.callee.name;
  // There is one thread. The other gives its first operand, and says what that
  // is most often.
  if (name.starts_with("llvm.threadlocal.address.") ||
      name.starts_with("llvm.expect.")) {
    return operands[0];
  }
  if (name.starts_with("llvm.bswap.")) {
    TypeRef type = Known(instruction.type);
    bool is_vector = type->kind == Type::Kind::kVector;
    return Swapped(operands[0], WidthOf(is_vector ? type->members[0] : type));
  }
  // source: LLVM's language. That of a function further out may be any number.
  if (HasProperties() && name == "llvm.returnaddress" &&
      instruction.operands[0].number == 0) {
    TermRef address = terms_.Apply(
        kAddress, absl::StrCat("the address after ", CallsOf(machine)),
        operands);
    // It is one of the code.
    terms_.KnowsOnly(address, {});
    return address;
  }
  return WithOverflow(name, operands);
}

absl::Status Runner::Intrinsic(Machine &machine, Path &path,
                               const Instruction &instruction) {
  const std::string &name = instruction.callee.name;
  if (name.starts_with("llvm.lifetime.start")) {
    Begin(machine, instruction.operands[0].name);
    return absl::OkStatus();
  }
  if (name.starts_with("llvm.lifetime.end")) {
    End(machine, instruction.operands[0].name);
    return absl::OkStatus();
  }
  if (name.starts_with("llvm.prefetch.")) {
    return absl::OkStatus();
  }
  if (name.starts_with("llvm.memcpy.") || name.starts_with("llvm.memset.") ||
      name.starts_with("llvm.memmove.")) {
    RETURN_IF_ERROR(WatchFill(machine, instruction));
    return FillOrCopy(machine, path, instruction);
  }
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  auto set = [&](TermRef value) {
    machine.frames.back().registers.insert_or_assign(instruction.result, value);
    return absl::OkStatus();
  };
  if (std::optional<TermRef> number =
          NumberOf(machine, instruction, operands)) {
    return set(*number);
  }
  if (name == "llvm.assume") return Assume(machine, path, instruction);
  if (name.starts_with("llvm.cttz.i") && operands[0]->width <= kAddress) {
    TermRef is_none =
        terms_.Equal(operands[0], terms_.Constant(operands[0]->width, 0));
    // source: LLVM's language. The second one says whether 0 has no answer.
    RETURN_IF_ERROR(Defined(machine, path, absl::StrCat("a call of ", name),
                            operands,
                            terms_.Not(terms_.Both(operands[1], is_none))));
    return set(ZerosBelow(operands[0]));
  }
  // Of what it does with them, nothing is known.
  if (IsOnlyOfItsNumbers(machine.version, instruction)) {
    // source: LLVM's language. `is.constant` is defined for any number.
    if (!name.starts_with("llvm.is.constant.")) {
      RETURN_IF_ERROR(Defined(machine, path, absl::StrCat("a call of ", name),
                              operands, nullptr));
    }
    std::string_view flags = instruction.word;
    absl::ConsumePrefix(&flags, "call");
    return set(terms_.Apply(WidthOf(Known(instruction.type)),
                            absl::StrCat(name, flags), operands));
  }
  return UnimplementedErrorBuilder() << "a call of " << name;
}

TermRef Runner::Allocate(Machine &machine, const Instruction &instruction) {
  Frame &frame = machine.frames.back();
  size_t depth = machine.frames.size() - 1;
  bool escapes =
      program_.Escaping(*frame.function).contains(instruction.result);
  std::string name = LocalName(depth, instruction.result);
  if (escapes) {
    absl::StrAppend(&name, " ", SizeOf(Known(instruction.type)));
    // One of another function is another one.
    if (HasProperties()) {
      absl::StrAppend(&name, " by ", AlignmentAt(instruction), " in ",
                      frame.function->name);
    }
    absl::StrAppend(&name, " shared");
  }
  TermRef address =
      escapes && HasProperties()
          ? terms_.Variable(name, {.size = SizeOf(Known(instruction.type)),
                                   .alignment = AlignmentAt(instruction),
                                   .depth = depth})
          : terms_.Symbol(kAddress, name);
  frame.pointees.insert_or_assign(instruction.result, instruction.type);
  if (!escapes) {
    locals_.emplace(address, std::pair(depth, instruction.result));
    frame.variables.insert_or_assign(
        instruction.result, Variable{.content = terms_.FreshMemory("unset"),
                                     .type = Known(instruction.type),
                                     .alignment = AlignmentAt(instruction)});
    Begin(machine, instruction.result);
  } else {
    frame.registers.insert_or_assign(instruction.result, address);
    // Unless a call before this one had one there, that is so.
    if (HasProperties() || machine.lives.contains(address->name)) {
      Renew(machine, instruction.result);
    }
  }
  return address;
}

TermRef Runner::Compared(std::string_view word,
                         std::span<const TermRef> operands) {
  if (word.starts_with("fcmp")) {
    return terms_.Apply(1, word, {operands.begin(), operands.end()});
  }
  if (word == "eq") return terms_.Equal(operands[0], operands[1]);
  if (word == "ne") {
    return terms_.Not(terms_.Equal(operands[0], operands[1]));
  }
  Op op = word.starts_with('s') ? Op::kSignedLess : Op::kUnsignedLess;
  word.remove_prefix(1);
  if (word == "lt") return terms_.Less(op, operands[0], operands[1]);
  if (word == "gt") return terms_.Less(op, operands[1], operands[0]);
  if (word == "ge") {
    return terms_.Not(terms_.Less(op, operands[0], operands[1]));
  }
  return terms_.Not(terms_.Less(op, operands[1], operands[0]));
}

absl::StatusOr<TermRef> Runner::Converted(Machine &machine, Path &path,
                                          const Instruction &instruction,
                                          TermRef value, TypeRef type) {
  int width = type->bits;
  // Without what is said of how exact it has to be.
  std::string_view word = instruction.word;
  word = word.substr(0, word.find(' '));
  // Of floating-point numbers.
  if (word == "fpext" || word == "fptrunc" || word.ends_with("tofp") ||
      word.starts_with("fpto")) {
    if (word.starts_with("fpto")) {
      RETURN_IF_ERROR(Defined(machine, path, absl::StrCat(word, " ", width),
                              {value}, nullptr));
    }
    if (instruction.is_exact) {
      RETURN_IF_ERROR(Defined(machine, path, absl::StrCat(word, " nneg"),
                              {value}, nullptr));
    }
    return terms_.Apply(width, instruction.word, {value});
  }
  if (instruction.word == "sext") {
    return terms_.SignExtend(value, width);
  }
  for (auto [promised, name] :
       std::initializer_list<std::pair<bool, std::string_view>>{
           {instruction.no_signed_wrap, " nsw"},
           {instruction.no_unsigned_wrap, " nuw"},
           {instruction.is_exact, " nneg"}}) {
    if (!promised) continue;
    RETURN_IF_ERROR(Defined(machine, path, absl::StrCat(instruction.word, name),
                            {value}, nullptr));
  }
  return value->width <= width ? terms_.ZeroExtend(value, width)
                               : terms_.Extract(value, 0, width);
}

void Runner::Watch(Machine &machine, std::string_view what,
                   std::vector<TermRef> operands) {
  if (machine.uses != nullptr) operands.push_back(Known(machine.uses));
  machine.uses = terms_.Apply(kAddress, absl::StrCat("volatile ", what),
                              std::move(operands));
}

absl::Status Runner::WatchFill(Machine &machine,
                               const Instruction &instruction) {
  if (instruction.operands.back().number == 0) return absl::OkStatus();
  if (!instruction.callee.name.starts_with("llvm.memset.")) {
    return UnimplementedErrorBuilder() << "a volatile copy";
  }
  Watch(machine, "fill", EvaluateAll(machine, instruction.operands));
  return absl::OkStatus();
}

uint64_t Runner::AlignmentAt(const Instruction &instruction) {
  TypeRef type = Known(instruction.type);
  if (instruction.alignment != 0) return instruction.alignment;
  return IsScalar(type) ? SizeOf(type) : AlignmentOf(type);
}

absl::Status Runner::IsInItsRange(Machine &machine, Path &path, TermRef value,
                                  std::pair<uint64_t, uint64_t> range) {
  constexpr std::string_view kWhat = "a number of a range";
  TermRef least = terms_.Constant(value->width, range.first);
  TermRef end = terms_.Constant(value->width, range.second);
  auto is_in = [&](TermRef number) {
    return terms_.Not(
        terms_.Either(terms_.Less(Op::kUnsignedLess, number, least),
                      terms_.Not(terms_.Less(Op::kUnsignedLess, number, end))));
  };
  if (IsProved(machine) && value->op == Op::kLoad) {
    ASSIGN_OR_RETURN(bool is_known, oracle_.Proves(path, is_in(value)));
    if (is_known) return absl::OkStatus();
    // Whoever stored the number that was there before the program's own stores
    // keeps to its type. Theirs may still be what is read.
    TermRef memory = value->arguments[0];
    while (!memory->arguments.empty()) memory = memory->arguments[0];
    TermRef given =
        is_in(terms_.Load(memory, value->arguments[1], value->width));
    // What is never in the range is not given: everything would follow from it.
    ASSIGN_OR_RETURN(bool is_never, oracle_.Proves(path, terms_.Not(given)));
    if (!is_never) {
      oracle_.TakesForGranted(machine, kWhat);
      Assume(path, given, true);
    }
  }
  return Defined(machine, path, std::string(kWhat), {value, least, end},
                 is_in(value));
}

absl::StatusOr<TermRef> Runner::Loaded(Machine &machine, Path &path,
                                       const Instruction &instruction) {
  TermRef address = Evaluate(machine, instruction.operands[0]);
  TypeRef type = Known(instruction.type);
  ASSIGN_OR_RETURN(TermRef value, LoadAny(machine, path, address, type,
                                          AlignmentAt(instruction)));
  if (instruction.is_volatile) {
    // That it may be another does not set what was not set.
    std::array values = {value};
    RETURN_IF_ERROR(AreSet(machine, path, "a volatile read", values));
    Watch(machine, absl::StrCat("load", value->width), {address});
    // Whatever there is may have changed it.
    // Whoever did knows no address that was not in the memory.
    value = terms_.ApplyInside(value->width, "volatile", {Known(machine.uses)},
                               machine.memory);
  }
  if (instruction.range.has_value()) {
    RETURN_IF_ERROR(IsInItsRange(machine, path, value, *instruction.range));
  }
  TermRef zero = terms_.Constant(value->width, 0);
  if (instruction.is_nonnull) {
    RETURN_IF_ERROR(Defined(machine, path, "an address that is not null",
                            {value}, IsNotNull(value)));
  }
  TermRef multiple = terms_.Constant(value->width, instruction.multiple);
  if (instruction.multiple > 1) {
    const Term *is_multiple =
        HasProperties() ? MultipleOf(value, instruction.multiple) : nullptr;
    if (is_multiple == nullptr) {
      is_multiple = terms_.Equal(
          terms_.Binary(Op::kUnsignedRemainder, value, multiple), zero);
    }
    RETURN_IF_ERROR(
        Defined(machine, path, "a multiple", {value, multiple}, is_multiple));
  }
  return value;
}

absl::StatusOr<TermRef> Runner::Computed(Machine &machine, Path &path,
                                         const Instruction &instruction) {
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  // One bit for a whole vector, or the same bits as another type.
  if ((instruction.code == Code::kSelect && operands[0]->width == 1) ||
      (instruction.code == Code::kCast && instruction.word == "bitcast")) {
    if (instruction.code == Code::kCast) return operands[0];
    return Flagged(instruction,
                   terms_.Choose(operands[0], operands[1], operands[2]));
  }
  return OfEach(instruction, operands,
                [&](TypeRef type,
                    std::span<const TermRef> given) -> absl::StatusOr<TermRef> {
                  if (instruction.code == Code::kBinary) {
                    return Calculated(machine, path, instruction, given);
                  }
                  if (instruction.code == Code::kCompare) {
                    return Compared(instruction.word, given);
                  }
                  if (instruction.code == Code::kCast) {
                    return Converted(machine, path, instruction, given[0],
                                     type);
                  }
                  return Flagged(instruction,
                                 terms_.Choose(given[0], given[1], given[2]));
                });
}

absl::Status Runner::Step(Machine &machine, Path &path,
                          const Instruction &instruction) {
  PlaceForDiagnosis() = Place(machine);
  Frame &frame = machine.frames.back();
  auto set = [&](TermRef value) {
    frame.registers.insert_or_assign(instruction.result, value);
    return absl::OkStatus();
  };
  // There is one thread: an atomic is taken for a plain one.
  if (instruction.is_atomic) {
    RETURN_IF_ERROR(MustBe(machine, path, "an atomic as a plain one", nullptr));
  }
  if (instruction.code == Code::kAlloca) {
    return set(Allocate(machine, instruction));
  }
  if (instruction.code == Code::kLoad) {
    ASSIGN_OR_RETURN(TermRef value, Loaded(machine, path, instruction));
    return set(value);
  }
  if (instruction.code == Code::kStore) {
    std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
    TypeRef type = Known(instruction.type);
    if (instruction.is_volatile) Watch(machine, "store", operands);
    return StoreAny(machine, path, operands[1], operands[0], type,
                    AlignmentAt(instruction));
  }
  if (instruction.code == Code::kAddress) {
    ASSIGN_OR_RETURN(TermRef address, Address(machine, path, instruction));
    return set(address);
  }
  if (instruction.code == Code::kBinary || instruction.code == Code::kCompare ||
      instruction.code == Code::kCast || instruction.code == Code::kSelect) {
    ASSIGN_OR_RETURN(TermRef value, Computed(machine, path, instruction));
    return set(value);
  }
  if (instruction.code == Code::kExtractValue ||
      instruction.code == Code::kInsertValue ||
      instruction.code == Code::kExtractElement ||
      instruction.code == Code::kInsertElement ||
      instruction.code == Code::kShuffle) {
    ASSIGN_OR_RETURN(TermRef value, OfElements(machine, instruction));
    return set(value);
  }
  if (instruction.code == Code::kAtomic ||
      instruction.code == Code::kExchange) {
    return Atomic(machine, path, instruction);
  }
  if (instruction.code == Code::kFence) return absl::OkStatus();
  if (instruction.code == Code::kFreeze) {
    TermRef value = Evaluate(machine, instruction.operands[0]);
    return set(value);
  }
  // Run does the others itself, and Go has done the phis of a block.
  return InternalErrorBuilder() << "an instruction out of its place";
}

TermRef Runner::IsNotNull(TermRef address) {
  if (std::optional<InVariable> variable = FindVariable(address)) {
    TermRef size = terms_.Constant(kAddress, variable->size);
    return terms_.Not(terms_.Less(Op::kUnsignedLess, size, variable->offset));
  }
  TermRef is_other =
      terms_.Not(terms_.Equal(address, terms_.Constant(address->width, 0)));
  std::span<const TermRef> parts = address->arguments;
  if (address->op != Op::kLinear) parts = std::span(&address, 1);
  for (TermRef part : parts) {
    if (!part->name.starts_with('@') || program_.MayBeNull(part->name)) {
      continue;
    }
    if (part == address) return terms_.Bool(true);
    // The programs that have it have it as large.
    // Neither a function nor what only the old one has is found by its address.
    const GlobalPlace *place = program_.FindAddress(kNow, part->name);
    if (place == nullptr) continue;
    TermRef size =
        terms_.Constant(kAddress, SizeOf(Known(place->global->type)));
    // Further away it may be all the same, so where this is taken for granted
    // no more is said than that it is not null.
    return terms_.Either(
        terms_.Not(terms_.Less(Op::kUnsignedLess, size,
                               terms_.Subtract(address, part))),
        is_other);
  }
  return is_other;
}

bool Runner::IsReachedAlone(const Machine &machine, TermRef address,
                            std::span<const TermRef> arguments) {
  const Term *variable = VariableOf(address);
  if (variable == nullptr) return false;
  std::vector<TermRef> reached = {machine.memory};
  size_t count = 0;
  for (TermRef argument : arguments) {
    if (argument == address) {
      ++count;
    } else {
      reached.push_back(argument);
    }
  }
  // A variable of its own holds the address where the callee can't read it.
  std::optional<absl::btree_set<TermRef>> variables =
      terms_.VariablesIn(reached);
  return count == 1 && variables.has_value() && !variables->contains(variable);
}

std::optional<uint64_t> Runner::SizeOfNamed(const Machine &machine,
                                            std::string_view promise) const {
  bool names_struct =
      promise.starts_with("sret(") || promise.starts_with("byval(");
  if (!names_struct) return std::nullopt;
  size_t begin = promise.find('%');
  if (begin == std::string_view::npos) return std::nullopt;
  ++begin;
  std::string name(promise.substr(begin, promise.rfind(')') - begin));
  absl::StrReplaceAll({{"\"", ""}}, &name);
  const auto &structs = program_.ModuleOf(machine.version).structs;
  auto found = structs.find(name);
  if (found == structs.end()) return std::nullopt;
  return SizeOf(found->second);
}

bool Runner::IsChecked(const Machine &machine, TermRef value,
                       std::string_view promise,
                       std::span<const TermRef> arguments) {
  if (!IsProved(machine)) return false;
  // Nothing that is read here (ir.cc) goes on after an exception.
  if (promise == "dead_on_unwind") return true;
  // What is `writable` on the stack is so for all. Renounce() sees to what is
  // dead.
  if (promise == "writable" || promise.starts_with("dead_on_return")) {
    return VariableOf(value) != nullptr;
  }
  return promise == "noalias" && IsReachedAlone(machine, value, arguments);
}

absl::Status Runner::Promised(Machine &machine, Path &path, TermRef value,
                              std::span<const std::string> promises,
                              std::span<const TermRef> arguments) {
  for (const std::string &promise : promises) {
    const Term *condition = nullptr;
    if (IsChecked(machine, value, promise, arguments)) continue;
    // MakeCopies (property.cc) has made the copy that `byval` asks for.
    if (std::optional<uint64_t> size = SizeOfNamed(machine, promise);
        size.has_value() && IsProved(machine)) {
      RETURN_IF_ERROR(StaysInVariable(machine, path, "a struct", value,
                                      terms_.Constant(kAddress, *size)));
      continue;
    }
    if (promise == "nonnull") {
      condition = IsNotNull(value);
    }
    if (HasProperties() && promise.starts_with("align ")) {
      ASSIGN_OR_RETURN(condition,
                       IsMultiple(machine, path, value, NumberIn(promise)));
    }
    if (HasProperties() && promise.starts_with("dereferenceable(")) {
      RETURN_IF_ERROR(
          StaysInVariable(machine, path, "a reference", value,
                          terms_.Constant(kAddress, NumberIn(promise))));
      continue;
    }
    // Without what is in parentheses, such as the struct of `byval`: its name
    // is one that unrelated code may change (cut.h).
    std::string_view said = promise;
    said = said.substr(0, said.find('('));
    RETURN_IF_ERROR(Defined(machine, path, absl::StrCat("something ", said),
                            {value}, condition));
  }
  return absl::OkStatus();
}

absl::Status Runner::Breaks(const Machine &machine, Path &path,
                            std::string_view attribute, size_t first) {
  if (!IsProved(machine)) return absl::OkStatus();
  for (const Frame &frame : std::span(machine.frames).subspan(first)) {
    if (!frame.declared.contains(attribute)) continue;
    RETURN_IF_ERROR(MustBe(
        machine, path,
        absl::StrCat("a call of ", frame.function->name, ", ", attribute),
        nullptr));
  }
  return absl::OkStatus();
}

absl::Status Runner::UsesMemory(const Machine &machine, Path &path,
                                TermRef address) {
  size_t first = 0;
  // A variable is one of others only to those that its function calls.
  if (const Term *variable = VariableOf(address)) {
    first = ExtentOf(Known(variable)).value_or(Extent{}).depth + 1;
  } else if (std::optional<Local> local = FindLocal(address)) {
    first = local->frame + 1;
  }
  return Breaks(machine, path, "memory(none)",
                std::min(first, machine.frames.size()));
}

absl::Status Runner::PromisedOfCall(Machine &machine, Path &path,
                                    const Event &event,
                                    std::span<const std::string> attributes) {
  if (attributes.empty()) return absl::OkStatus();
  if (IsProved(machine)) {
    std::vector<std::string> assumed;
    absl::c_copy_if(
        attributes, std::back_inserter(assumed),
        [](std::string_view attribute) { return !IsFollowed(attribute); });
    if (assumed.empty()) return absl::OkStatus();
    return MustBe(machine, path,
                  absl::StrCat("a call of ", event.callee, ", ",
                               absl::StrJoin(assumed, ", ")),
                  nullptr);
  }
  // The promise may be true of these arguments and this memory alone. That a
  // memory is the same is not asked, so it has to be the same term. A variable
  // that a call is given is in the memory.
  std::vector<TermRef> operands = {terms_.Bool(true)};
  std::string memories = absl::StrCat(machine.memory->id);
  for (TermRef memory : machine.fields) {
    absl::StrAppend(&memories, " ", memory->id);
  }
  operands.insert(operands.end(), event.arguments.begin(),
                  event.arguments.end());
  for (const std::string &attribute : attributes) {
    RETURN_IF_ERROR(Defined(machine, path,
                            absl::StrCat("a call of ", event.callee, ", ",
                                         attribute, ", with memory ", memories),
                            operands, nullptr));
  }
  return absl::OkStatus();
}

absl::btree_map<std::string, std::string> Runner::PassedAs(
    const Machine &machine, const Value &value) const {
  // source: LLVM's language reference, "Parameter Attributes": what changes
  // nothing of how it is passed. Any other may, also one that comes later.
  // `signext` and `zeroext` are apart (ir.h).
  static constexpr auto kSaysNoMore = std::to_array<std::string_view>(
      {"captures", "dead_on_return", "dead_on_unwind", "dereferenceable",
       "dereferenceable_or_null", "elementtype", "initializes", "noalias",
       "nocapture", "nofree", "nonnull", "range", "readnone", "readonly",
       "returned", "writable", "writeonly"});
  std::vector<std::string> promises = value.promises;
  if (!value.copied.empty()) promises.push_back(value.copied);
  absl::btree_map<std::string, std::string> ways;
  for (const std::string &promise : promises) {
    std::string name = promise.substr(0, promise.find_first_of("( "));
    if (absl::c_linear_search(kSaysNoMore, name)) continue;
    // A struct has other names in other files.
    std::optional<uint64_t> size = SizeOfNamed(machine, promise);
    ways[name] = size.has_value() ? absl::StrCat(*size) : promise;
  }
  // It says where a copy lies on the stack, and nothing of another address.
  if (!ways.contains("byval")) ways.erase("align");
  return ways;
}

bool Runner::PassesAlike(const Machine &machine, const Function &function,
                         const Instruction &call) const {
  // source: LLVM's language reference, of `call`: another calling convention
  // than that of the function is undefined, and so is another type.
  return function.extension == call.extension &&
         function.is_fast == call.is_fast &&
         function.is_variadic == call.is_variadic &&
         absl::c_equal(function.parameters, call.operands,
                       [&](const Value &parameter, const Value &argument) {
                         return ArePassedAlike(Known(parameter.type),
                                               Known(argument.type)) &&
                                parameter.extension == argument.extension &&
                                PassedAs(machine, parameter) ==
                                    PassedAs(machine, argument);
                       });
}

const Function *absl_nullable Runner::FunctionAt(
    const Machine &machine, TermRef address, const Instruction &call) const {
  if (!HasProperties() || address->op != Op::kSymbol ||
      program_.MayBeNull(address->name)) {
    return nullptr;
  }
  std::string_view name = address->name;
  if (!absl::ConsumePrefix(&name, "@")) return nullptr;
  const Function *function = program_.FindFunction(machine.version, name);
  if (function == nullptr ||
      !ArePassedAlike(Known(function->result), Known(call.type)) ||
      !PassesAlike(machine, *function, call)) {
    return nullptr;
  }
  bool is_there = absl::c_any_of(machine.frames, [&](const Frame &frame) {
    return frame.function == function;
  });
  return is_there ? nullptr : function;
}

void Runner::SetCallee(const Machine &machine, const Instruction &instruction,
                       Event &event) {
  if (instruction.callee.kind == Value::Kind::kAssembly) {
    event.callee = instruction.callee.name;
    return;
  }
  if (instruction.callee.kind == Value::Kind::kGlobal) {
    event.callee = program_.OldName(machine.version, instruction.callee.name);
    return;
  }
  TermRef address = Evaluate(machine, instruction.callee);
  if (const Function *function = FunctionAt(machine, address, instruction)) {
    event.callee = program_.OldName(machine.version, function->name);
  } else {
    event.callee_address = address;
  }
  const Frame &frame = machine.frames.back();
  event.allocator =
      program_.FindAllocator(frame.function->blocks[frame.block], instruction);
}

Event Runner::Call(Machine &machine, const Instruction &instruction) {
  Event event = {.kind = Event::Kind::kCall,
                 .type = instruction.type,
                 .result = instruction.result,
                 .extension = instruction.extension,
                 .call = &instruction};
  for (const Value &argument : instruction.operands) {
    event.extensions.push_back(argument.extension);
  }
  SetCallee(machine, instruction, event);
  event.arguments = EvaluateAll(machine, instruction.operands);
  if (event.allocator != nullptr && event.allocator->sizes.empty()) {
    event.allocator = nullptr;
    event.is_release = true;
  }
  if (event.allocator != nullptr) {
    event.asked = event.arguments;
    for (size_t i : event.allocator->sizes) {
      if (i >= event.arguments.size() || !IsConstant(event.arguments[i])) {
        continue;
      }
      TermRef &argument = event.arguments[i];
      argument = terms_.Constant(
          argument->width, program_.OldSize(machine.version, argument->value));
    }
  }
  return event;
}

absl::Status Runner::Go(Machine &machine, const std::string &label) {
  if (++machine.blocks >
      (IsPredicate(machine) ? kMostBlocksOfPredicate : kMostBlocks)) {
    return OutOfRangeErrorBuilder()
           << "a loop that the versions do not share, at " << Place(machine);
  }
  Frame &frame = machine.frames.back();
  const std::string &from = frame.function->blocks[frame.block].name;
  size_t block = frame.function->block_index.at(label);
  // The last turn ends where the loop begins.
  if (!IsPredicate(machine) && !program_.spec().from_entry.empty() &&
      ++frame.arrivals[block] > kMostTurns + 1) {
    return OutOfRangeErrorBuilder()
           << "more than " << kMostTurns << " turns of a loop, at "
           << Place(machine);
  }
  // All read before any is set.
  std::vector<std::pair<std::string, TermRef>> phis;
  const std::vector<Instruction> &to =
      frame.function->blocks[block].instructions;
  for (size_t i = 0; to[i].code == Code::kPhi; ++i) {
    const Instruction &instruction = to[i];
    auto label_at = absl::c_find(instruction.labels, from);
    auto of_label = static_cast<size_t>(label_at - instruction.labels.begin());
    TermRef value = Evaluate(machine, instruction.operands.at(of_label));
    if (IsOfField(value)) {
      return UnimplementedErrorBuilder()
             << "the address of a field goes further";
    }
    phis.emplace_back(instruction.result, Flagged(instruction, value));
  }
  frame.block = block;
  frame.next = phis.size();
  for (const auto &[name, value] : phis) {
    frame.registers.insert_or_assign(name, value);
  }
  return absl::OkStatus();
}

absl::Status Runner::CallsPointer(const Machine &machine, Path &path,
                                  const Event &event) {
  if (event.callee_address == nullptr) return absl::OkStatus();
  TermRef address = Known(event.callee_address);
  RETURN_IF_ERROR(AreSet(machine, path, "a call", std::span(&address, 1)));
  return MustBe(machine, path, "a call of a pointer",
                IsConstant(address) ? &*terms_.Bool(false) : nullptr);
}

absl::Status Runner::GoesOutside(const Machine &machine, Path &path,
                                 const Event &event) {
  for (std::string_view attribute : {"willreturn", "memory(none)"}) {
    RETURN_IF_ERROR(Breaks(machine, path, attribute, 0));
  }
  const Spec &spec = program_.spec();
  // A call through a pointer has an assumption of its own.
  if (event.callee.empty() || spec.trusted.contains(event.callee)) {
    return absl::OkStatus();
  }
  return MustBe(machine, path, absl::StrCat(kOutside, event.callee), nullptr);
}

absl::Status Runner::ComesToNone(Machine machine, Path path, Next next) {
  // The call is taken for granted, and so that it does what it is said to.
  std::optional<std::string> stops = LeftForGood(machine);
  RETURN_IF_ERROR(MustBe(machine, path,
                         stops.has_value() ? absl::StrCat(kStops, *stops)
                                           : "a way that is said to be none",
                         stops.has_value() ? nullptr : &*terms_.Bool(false)));
  return next(std::move(machine), std::move(path),
              {.kind = Event::Kind::kImpossible});
}

absl::StatusOr<std::vector<std::pair<std::string, Path>>> Runner::SetWays(
    const Machine &machine, Path path, const Instruction &instruction) {
  PlaceForDiagnosis() = Place(machine);
  RETURN_IF_ERROR(AreSet(machine, path, "a way",
                         EvaluateAll(machine, instruction.operands)));
  return Ways(machine, std::move(path), instruction);
}

absl::StatusOr<std::optional<bool>> Runner::DecideOrAsk(const Machine &machine,
                                                        Path &path,
                                                        TermRef condition) {
  std::optional<bool> known = Decide(path, condition);
  if (known.has_value()) return known;
  // The old version of a property has much to go through, too.
  if (machine.version != kNow && !HasProperties()) return known;
  ASSIGN_OR_RETURN(bool holds, oracle_.Proves(path, condition));
  if (holds) {
    known = true;
  } else {
    ASSIGN_OR_RETURN(bool fails, oracle_.Proves(path, terms_.Not(condition)));
    if (fails) known = false;
  }
  // It took the solver a question, and what comes after may need it, too.
  if (known.has_value() && HasProperties()) Assume(path, condition, *known);
  return known;
}

absl::StatusOr<std::vector<std::pair<std::string, Path>>> Runner::Ways(
    const Machine &machine, Path path, const Instruction &instruction) {
  std::vector<std::pair<std::string, Path>> taken;
  // On a way that no input takes there is none.
  if (absl::c_any_of(path.facts, IsFalse)) return taken;
  if (instruction.operands.empty()) {
    taken.emplace_back(instruction.labels[0], std::move(path));
    return taken;
  }
  std::vector<TermRef> operands = EvaluateAll(machine, instruction.operands);
  // Each condition with its label, in order; the last holds if none else does.
  std::vector<std::pair<TermRef, std::string_view>> ways;
  if (instruction.code == Code::kBranch) {
    ways.emplace_back(operands[0], instruction.labels[0]);
    ways.emplace_back(terms_.Bool(true), instruction.labels[1]);
  } else {
    for (size_t i = 1; i < operands.size(); ++i) {
      ways.emplace_back(terms_.Equal(operands[0], operands[i]),
                        instruction.labels[i]);
    }
    ways.emplace_back(terms_.Bool(true), instruction.labels[0]);
  }
  for (size_t i = 0;; ++i) {
    const auto &[condition, label] = ways[i];
    ASSIGN_OR_RETURN(std::optional<bool> known,
                     DecideOrAsk(machine, path, condition));
    if (known == false) continue;
    if (known == true) {
      taken.emplace_back(label, std::move(path));
      break;
    }
    Path here = path;
    Assume(here, condition, true);
    taken.emplace_back(label, std::move(here));
    Assume(path, condition, false);
  }
  return taken;
}

namespace {

// What the parameter or variable `name` of the source is called in `frame`, or
// nothing if its function has none. Clang gives what it makes itself such
// names, too: the address of a member is called as the member.
std::optional<std::string> SourceNameIn(const Frame &frame,
                                        const std::string &name) {
  const Function &function = *frame.function;
  auto is_variable = [&](const std::string &register_name) {
    return absl::c_any_of(function.blocks[0].instructions,
                          [&](const Instruction &instruction) {
                            return instruction.code == Code::kAlloca &&
                                   instruction.result == register_name;
                          });
  };
  // A parameter has a variable, too, which may have changed since. Where the
  // function begins there is none yet.
  std::string variable = absl::StrCat(name, ".addr");
  bool has_begun = frame.block != 0 || frame.registers.contains(variable);
  if (has_begun && is_variable(variable)) return variable;
  bool is_parameter = absl::c_any_of(
      function.parameters,
      [&](const Value &parameter) { return parameter.name == name; });
  // Clang's own, for what a function returns.
  if (is_parameter || (name != "retval" && is_variable(name))) return name;
  return std::nullopt;
}

// Another variable of `function` that the source may call `name`, or an empty
// name: of two of one name, Clang gives the second a number.
std::string_view PerhapsToo(const Function &function, std::string_view name) {
  for (const Instruction &instruction : function.blocks[0].instructions) {
    std::string_view number = instruction.result;
    if (instruction.code == Code::kAlloca &&
        absl::ConsumePrefix(&number, name) && !number.empty() &&
        absl::c_all_of(number, absl::ascii_isdigit)) {
      return instruction.result;
    }
  }
  return {};
}

}  // namespace

absl::StatusOr<Runner::Named> Runner::NamedAt(const Machine &machine,
                                              const std::string &name,
                                              const Function &predicate) {
  std::vector<Named> found;
  std::vector<std::string_view> others;
  for (const Frame &frame : std::views::reverse(machine.frames)) {
    if (auto called = SourceNameIn(frame, name); called.has_value()) {
      found.push_back({.frame = &frame, .name = *std::move(called)});
      // The function that the line speaks of hides those it was come to from.
      if (&frame == &machine.frames.back()) return found[0];
    } else if (frame.registers.contains(name)) {
      others.push_back(frame.function->name);
    }
  }
  if (found.size() == 1) return found[0];
  std::string what =
      absl::StrCat(name, " for ", predicate.name, " at ", Place(machine));
  if (found.size() > 1) {
    return InvalidArgumentErrorBuilder()
           << "more than one " << what << ": in "
           << absl::StrJoin(
                  found, ", ",
                  [](std::string *absl_nonnull names, const Named &at) {
                    absl::StrAppend(names, at.frame->function->name);
                  });
  }
  if (others.empty()) return InvalidArgumentErrorBuilder() << "no " << what;
  return InvalidArgumentErrorBuilder()
         << "no " << what << ": it is no variable of the source in "
         << absl::StrJoin(others, ", ");
}

TermRef Runner::HeldBy(const Machine &machine, const Named &named,
                       TypeRef type) {
  const auto &[frame, name] = named;
  TermRef value = frame->registers.at(name);
  // A variable has one, and a parameter is what was given.
  auto pointee = frame->pointees.find(name);
  if (pointee == frame->pointees.end() || !IsScalar(pointee->second)) {
    return value;
  }
  auto variable = frame->variables.find(name);
  bool is_in_memory = variable == frame->variables.end();
  TermRef held =
      terms_.Load(is_in_memory ? machine.memory : variable->second.content,
                  is_in_memory ? value : terms_.Constant(kAddress, 0),
                  static_cast<int>(SizeOf(pointee->second)) * kByte);
  if (held->width != kByte || WidthOf(type) != 1) return held;
  // A bool is a byte in memory. What C makes of any byte is right for it.
  return terms_.Not(terms_.Equal(held, terms_.Constant(kByte, 0)));
}

absl::StatusOr<std::vector<TermRef>> Runner::ArgumentsOf(
    const Machine &machine, const Function &predicate,
    std::optional<size_t> given) {
  std::vector<TermRef> arguments;
  for (const Value &parameter :
       std::span(predicate.parameters).subspan(given.value_or(0))) {
    ASSIGN_OR_RETURN(Named named, NamedAt(machine, parameter.name, predicate));
    const Function &function = *named.frame->function;
    // It is not that of a caller then, which may have another value.
    if (!named.frame->registers.contains(named.name)) {
      return InvalidArgumentErrorBuilder()
             << "no " << parameter.name << " for " << predicate.name << " at "
             << Place(machine) << ": it has no value there that is read";
    }
    // Nothing proves what is trusted, so it has to be of the right one.
    if (std::string_view other = PerhapsToo(function, parameter.name);
        given.has_value() && !other.empty()) {
      return InvalidArgumentErrorBuilder()
             << parameter.name << " for " << predicate.name << " at "
             << Place(machine) << " may be each of " << named.name << " and "
             << other << " in " << function.name;
    }
    TermRef value = HeldBy(machine, named, Known(parameter.type));
    if (value->width != WidthOf(Known(parameter.type))) {
      return InvalidArgumentErrorBuilder()
             << parameter.name << " has another type in " << predicate.name;
    }
    arguments.push_back(value);
  }
  return arguments;
}

absl::StatusOr<std::vector<TermRef>> Runner::ArgumentsOf(
    const Function &function, const std::vector<TermRef> &arguments,
    const Function &predicate) {
  // LLVM keeps no names of what is only declared.
  if (absl::c_all_of(function.parameters, [](const Value &parameter) {
        return parameter.name.empty();
      })) {
    bool fits =
        absl::c_equal(arguments, predicate.parameters,
                      [](TermRef value, const Value &parameter) {
                        return value->width == WidthOf(Known(parameter.type));
                      });
    if (fits) return arguments;
    return InvalidArgumentErrorBuilder()
           << predicate.name << " takes other than what " << function.name
           << " is given";
  }
  std::vector<TermRef> given;
  for (const Value &parameter : predicate.parameters) {
    auto named = absl::c_find_if(function.parameters, [&](const Value &other) {
      return other.name == parameter.name;
    });
    auto i = static_cast<size_t>(named - function.parameters.begin());
    if (i >= arguments.size()) {
      return InvalidArgumentErrorBuilder()
             << "no " << parameter.name << " for " << predicate.name
             << " at a call of " << function.name;
    }
    if (arguments[i]->width != WidthOf(Known(parameter.type))) {
      return InvalidArgumentErrorBuilder()
             << parameter.name << " has another type in " << predicate.name;
    }
    given.push_back(arguments[i]);
  }
  return given;
}

absl::Status Runner::Ask(const Machine &machine, Path path,
                         const Function &predicate,
                         std::vector<TermRef> arguments, Answered next) {
  return AskNumber(machine, std::move(path), predicate, std::move(arguments),
                   [&](Path after, TermRef value) {
                     return next(std::move(after),
                                 terms_.Not(terms_.Equal(
                                     value, terms_.Constant(value->width, 0))));
                   });
}

absl::Status Runner::AskNumber(const Machine &machine, Path path,
                               const Function &function,
                               std::vector<TermRef> arguments, Answered next) {
  Machine asked = machine;
  asked.blocks = 0;
  // A volatile load in it is none of the program's, and of no other question.
  asked.uses = terms_.FreshSymbol(kAddress, "volatile uses");
  Frame frame = {.function = &function, .is_predicate = true};
  for (size_t i = 0; i < arguments.size(); ++i) {
    frame.registers.insert_or_assign(function.parameters[i].name, arguments[i]);
  }
  asked.frames.push_back(std::move(frame));
  return Run(
      std::move(asked), std::move(path),
      [&](const Machine &, Path after, const Event &event) -> absl::Status {
        if (event.kind != Event::Kind::kReturn || event.value == nullptr) {
          return InvalidArgumentErrorBuilder()
                 << function.name << " is no predicate";
        }
        return next(std::move(after), Known(event.value));
      });
}

void Runner::ClearField(Machine &machine, size_t field, TermRef address,
                        std::span<const Program::Span> spans) {
  TermRef zero = terms_.Constant(program_.fields()[field].cell, 0);
  for (const Program::Span &span : spans) {
    TermRef at = terms_.AddConstant(address, span.offset);
    TermRef &memory = machine.fields[field];
    memory = span.size == 1
                 ? terms_.Store(memory, at, zero)
                 : terms_.Fill(memory, at, terms_.Constant(kAddress, span.size),
                               zero);
  }
}

const Term *absl_nullable Runner::Leave(Machine &machine,
                                        const Instruction &instruction) {
  const Frame &frame = machine.frames.back();
  const Term *value = nullptr;
  if (!instruction.operands.empty()) {
    value = Evaluate(machine, instruction.operands[0]);
  }
  // What was on the stack is gone.
  for (const std::string &name : program_.Escaping(*frame.function)) {
    if (HasProperties()) {
      Renew(machine, name);
      End(machine, name);
      continue;
    }
    TermRef address = frame.registers.at(name);
    TermRef size = terms_.Constant(kAddress, SizeOf(frame.pointees.at(name)));
    machine.memory =
        terms_.Fill(machine.memory, address, size, terms_.Constant(kByte, 0));
    ++machine.lives[address->name];
  }
  return value;
}

absl::Status Runner::IsResult(const Machine &machine, Path &path,
                              const Term *absl_nullable value) {
  if (value == nullptr) return absl::OkStatus();
  std::array values = {Known(value)};
  return AreSet(machine, path, "a result", values);
}

void Runner::AddDead(Frame &frame, TermRef argument,
                     std::span<const std::string> promises) {
  const Term *variable = VariableOf(argument);
  if (variable == nullptr) return;
  for (const std::string &promise : promises) {
    // Without a number it is all that the address can come to.
    if (promise == "dead_on_return") {
      frame.dead.emplace_back(
          Known(variable), ExtentOf(Known(variable)).value_or(Extent{}).size);
    } else if (promise.starts_with("dead_on_return")) {
      frame.dead.emplace_back(argument, NumberIn(promise));
    }
  }
}

void Runner::Renounce(Machine &machine) {
  for (const auto &[address, size] : machine.frames.back().dead) {
    // The same in both versions, so not any fresh one.
    const std::string &name = Known(VariableOf(address))->name;
    machine.memory = terms_.Copy(
        machine.memory, address, UnsetMemory(name, ++machine.lives[name]),
        terms_.Constant(kAddress, 0), terms_.Constant(kAddress, size));
  }
}

absl::Status Runner::GoBack(Machine &machine, Path &path,
                            const Term *absl_nullable value) {
  const Function &callee = *machine.frames.back().function;
  if (value != nullptr) {
    RETURN_IF_ERROR(Promised(machine, path, Known(value), callee.promises));
  }
  Renounce(machine);
  machine.frames.pop_back();
  if (value == nullptr) return absl::OkStatus();
  Frame &caller = machine.frames.back();
  const Instruction &call =
      caller.function->blocks[caller.block].instructions[caller.next - 1];
  // Without a name nobody reads it.
  caller.registers.insert_or_assign(call.result, value);
  return Promised(machine, path, Known(value), call.promises);
}

absl::Status Runner::GoIn(Machine &machine, Path &path, const Function &callee,
                          const Event &event, const Instruction &call) {
  Frame inner = {.function = &callee};
  bool is_there = absl::c_any_of(machine.frames, [&](const Frame &frame) {
    return frame.function == &callee;
  });
  if (is_there) {
    return UnimplementedErrorBuilder() << Place(machine) << ": " << callee.name
                                       << " followed into, which calls itself";
  }
  if (event.arguments.size() != callee.parameters.size()) {
    return UnimplementedErrorBuilder()
           << Place(machine) << ": " << callee.name
           << " followed into, which names not all it is given";
  }
  for (const Value &parameter : callee.parameters) {
    if (absl::c_any_of(parameter.promises, [](const std::string &promise) {
          return promise.starts_with("byval");
        })) {
      return UnimplementedErrorBuilder()
             << Place(machine) << ": " << callee.name
             << " followed into, which is given a copy";
    }
  }
  if (HasProperties() && !PassesAlike(machine, callee, call)) {
    return UnimplementedErrorBuilder()
           << Place(machine) << ": " << callee.name
           << " followed into, which takes something otherwise than it is "
              "given";
  }
  RETURN_IF_ERROR(PromisedOfCall(machine, path, event, callee.attributes));
  RETURN_IF_ERROR(PromisedOfCall(machine, path, event, call.attributes));
  for (size_t i = 0; i < event.arguments.size(); ++i) {
    RETURN_IF_ERROR(Promised(machine, path, event.arguments[i],
                             callee.parameters[i].promises, event.arguments));
    RETURN_IF_ERROR(Promised(machine, path, event.arguments[i],
                             call.operands[i].promises, event.arguments));
    AddDead(inner, event.arguments[i], callee.parameters[i].promises);
    AddDead(inner, event.arguments[i], call.operands[i].promises);
    inner.registers.insert_or_assign(callee.parameters[i].name,
                                     event.arguments[i]);
  }
  for (std::span<const std::string> attributes :
       {std::span(callee.attributes), std::span(call.attributes)}) {
    absl::c_copy_if(attributes,
                    std::inserter(inner.declared, inner.declared.end()),
                    IsFollowed);
  }
  machine.frames.push_back(std::move(inner));
  return absl::OkStatus();
}

bool Runner::IsDoneHere(const Instruction &call) const {
  // A register may have the name of any of them.
  if (call.callee.kind != Value::Kind::kGlobal) return false;
  return IsIntrinsic(call.callee.name) ||
         (HasProperties() &&
          (call.callee.name == kHasObject || call.callee.name == kIsObject ||
           call.callee.name == kIsSet));
}

absl::Status Runner::DoHere(Machine &machine, Path &path,
                            const Instruction &call) {
  std::string_view name = call.callee.name;
  if (name != kHasObject && name != kIsObject && name != kIsSet) {
    return Intrinsic(machine, path, call);
  }
  std::vector<TermRef> given = EvaluateAll(machine, call.operands);
  TermRef is_so = terms_.Bool(false);
  if (name == kIsObject) {
    is_so = IsObject(machine, given[0], given[1]);
  } else if (name == kIsSet) {
    ASSIGN_OR_RETURN(is_so, IsSet(machine, path, given[0], given[1]));
  } else {
    ASSIGN_OR_RETURN(is_so, HasObject(machine, path, given[0], given[1]));
  }
  machine.frames.back().registers.insert_or_assign(call.result, is_so);
  return absl::OkStatus();
}

const Function *absl_nullable Runner::FollowedInto(
    const Machine &machine, std::string_view name) const {
  const Function *callee = program_.FindFunction(machine.version, name);
  if (callee == nullptr || callee->blocks.empty()) return nullptr;
  bool is_followed =
      IsPredicate(machine) ||
      program_.IsInlined(
          name,
          program_.OldName(machine.version, machine.frames[0].function->name));
  return is_followed ? callee : nullptr;
}

std::optional<std::string> Runner::LeftForGood(const Machine &machine) {
  const Frame &frame = machine.frames.back();
  // The next one is after the one that is being done.
  constexpr size_t kSinceLast = 2;
  if (frame.next < kSinceLast) return std::nullopt;
  const Instruction &last =
      frame.function->blocks[frame.block].instructions[frame.next - kSinceLast];
  if (last.code != Code::kCall) return std::nullopt;
  // An address may be known to be of a function that was followed into.
  Event event = {.kind = Event::Kind::kCall};
  SetCallee(machine, last, event);
  const std::string &name = event.callee;
  if (FollowedInto(machine, name) != nullptr) return std::nullopt;
  const Function *callee = program_.FindFunction(machine.version, name);
  if (!absl::c_linear_search(last.attributes, "noreturn") &&
      (callee == nullptr ||
       !absl::c_linear_search(callee->attributes, "noreturn"))) {
    return std::nullopt;
  }
  return callee == nullptr ? "a pointer" : name;
}

absl::Status Runner::Run(Machine machine, Path path, Next next) {
  // The ways are not calls of this function into itself: a loop that the
  // versions do not share has one for each of its turns, of which there may be
  // more than a stack holds.
  std::vector<Way> waiting;
  RETURN_IF_ERROR(
      GoStraight(std::move(machine), std::move(path), 0, next, waiting));
  while (!waiting.empty()) {
    Way way = std::move(waiting.back());
    waiting.pop_back();
    if (absl::Status gone = Go(way.machine, way.label); !gone.ok()) {
      RETURN_IF_ERROR(oracle_.EndsWay(std::move(gone)));
      continue;
    }
    const Frame &at = way.machine.frames.back();
    if (!IsPredicate(way.machine) &&
        oracle_.IsPlace(way.machine.version, *at.function, at.block)) {
      RETURN_IF_ERROR(Breaks(way.machine, way.path, "willreturn", 0));
      std::string place = Place(way.machine);
      RETURN_IF_ERROR(oracle_.EndsWay(
          next(std::move(way.machine), std::move(way.path),
               {.kind = Event::Kind::kPlace, .place = std::move(place)})));
    } else {
      RETURN_IF_ERROR(oracle_.EndsWay(GoStraight(std::move(way.machine),
                                                 std::move(way.path),
                                                 way.choices, next, waiting)));
    }
  }
  return absl::OkStatus();
}

absl::Status Runner::GoStraight(Machine machine, Path path, int choices,
                                Next next, std::vector<Way> &waiting) {
  for (;;) {
    Frame &frame = machine.frames.back();
    const Instruction &instruction =
        frame.function->blocks[frame.block].instructions[frame.next++];
    RETURN_IF_ERROR(KeepsFields(machine, instruction));
    if (instruction.code == Code::kBranch ||
        instruction.code == Code::kSwitch) {
      return Fork(std::move(machine), std::move(path), instruction, choices,
                  waiting);
    }
    if (instruction.code == Code::kUnreachable) {
      return ComesToNone(std::move(machine), std::move(path), next);
    }
    if (instruction.code == Code::kReturn || instruction.code == Code::kCall) {
      ASSIGN_OR_RETURN(std::optional<Event> event,
                       CallOrReturn(machine, path, instruction));
      if (!event.has_value()) continue;
      return next(std::move(machine), std::move(path), *std::move(event));
    }
    RETURN_IF_ERROR(Step(machine, path, instruction));
  }
}

absl::Status Runner::Fork(Machine machine, Path path,
                          const Instruction &instruction, int choices,
                          std::vector<Way> &waiting) {
  if (machine.blocks % kBlocksUntilAsked == 0 && !IsPredicate(machine)) {
    ASSIGN_OR_RETURN(bool never, oracle_.Proves(path, terms_.Bool(false)));
    if (never) return absl::OkStatus();
  }
  ASSIGN_OR_RETURN(auto ways, SetWays(machine, std::move(path), instruction));
  if (ways.empty()) return absl::OkStatus();
  // Each way that waits keeps what is known on it, so many more would take more
  // memory than there is. Only a predicate, with its far more blocks, can come
  // to so many.
  if (ways.size() > 1 && ++choices > kMostBlocks) {
    return OutOfRangeErrorBuilder()
           << "too many choices on one way, as a loop that is not counted has, "
              "at "
           << Place(machine);
  }
  // The first one is gone first, with all that comes of it.
  for (size_t i = ways.size() - 1; i > 0; --i) {
    waiting.push_back({.machine = machine,
                       .label = std::move(ways[i].first),
                       .path = std::move(ways[i].second),
                       .choices = choices});
  }
  waiting.push_back({.machine = std::move(machine),
                     .label = std::move(ways.front().first),
                     .path = std::move(ways.front().second),
                     .choices = choices});
  return absl::OkStatus();
}

absl::StatusOr<std::optional<Event>> Runner::CallOrReturn(
    Machine &machine, Path &path, const Instruction &instruction) {
  if (instruction.code == Code::kReturn) {
    bool is_of_predicate = machine.frames.back().is_predicate;
    const Term *value = Leave(machine, instruction);
    if (machine.frames.size() > 1 && !is_of_predicate) {
      RETURN_IF_ERROR(GoBack(machine, path, value));
      return std::nullopt;
    }
    RETURN_IF_ERROR(IsResult(machine, path, value));
    return Event{.kind = Event::Kind::kReturn, .value = value};
  }
  if (IsDoneHere(instruction)) {
    RETURN_IF_ERROR(DoHere(machine, path, instruction));
    return std::nullopt;
  }
  Event event = Call(machine, instruction);
  RETURN_IF_ERROR(CallsPointer(machine, path, event));
  if (StandInOf(machine, event).has_value()) {
    RETURN_IF_ERROR(OfStandIn(machine, path, event));
    return event;
  }
  RETURN_IF_ERROR(IsRead(machine, event.callee));
  if (const Function *callee = FollowedInto(machine, event.callee);
      callee != nullptr) {
    RETURN_IF_ERROR(GoIn(machine, path, *callee, event, instruction));
    return std::nullopt;
  }
  RETURN_IF_ERROR(GoesOutside(machine, path, event));
  return event;
}

}  // namespace bedrock
