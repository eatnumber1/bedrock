// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/check.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/cleanup/cleanup.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/fixed_array.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "absl/types/optional_ref.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/machine.h"
#include "bedrock/equivalence/program.h"
#include "bedrock/equivalence/rights.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/equivalence/term.h"
#include "bedrock/status.h"
#include "bedrock/thread.h"

namespace bedrock {

namespace {

// Whether anything reads the register `name` once the call returns where
// `frame` waits, before it is set again.
bool IsReadAfter(const Frame &frame, const std::string &name) {
  const std::vector<Block> &blocks = frame.function->blocks;
  for (size_t block = 0; block < blocks.size(); ++block) {
    const std::vector<Instruction> &instructions = blocks[block].instructions;
    bool is_set = absl::c_any_of(instructions, [&](const Instruction &other) {
      return other.result == name;
    });
    for (size_t i = 0; i < instructions.size(); ++i) {
      const Instruction &instruction = instructions[i];
      bool is_after = !is_set || instruction.code == Code::kPhi ||
                      (block == frame.block && i >= frame.next);
      bool reads =
          absl::c_any_of(instruction.operands, [&](const Value &value) {
            return value.kind == Value::Kind::kRegister && value.name == name;
          });
      if (is_after && reads) return true;
    }
  }
  return false;
}

// source: C's char on every target of ours, 8 bits.
constexpr int kByte = 8;
// source: the System V ABI of x86-64: an address has 64 bits.
constexpr int kAddress = 64;

// chosen: the writes since a field was last known in all of zlib are fewer.
constexpr int kMostWrites = 20;

bool IsLongSum(TermRef term) {
  // chosen: how far one element is from another has fewer.
  constexpr size_t kFewParts = 8;
  return term->op == Op::kLinear && term->arguments.size() > kFewParts;
}

// Which of two terms was made first.
bool ComesFirst(TermRef a, TermRef b) { return a->id < b->id; }

// The long sums in `term` in the order of making, if it is made of many terms.
std::vector<TermRef> LongSums(TermRef term) {
  // chosen: a fact on a number or two is less, and one on a sum is more.
  constexpr size_t kFewTerms = 60;
  std::vector<TermRef> sums;
  absl::flat_hash_set<TermRef> seen;
  std::vector<TermRef> open = {term};
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (!seen.insert(at).second) continue;
    if (IsLongSum(at)) sums.push_back(at);
    open.insert(open.end(), at->arguments.begin(), at->arguments.end());
  }
  if (seen.size() <= kFewTerms) return {};
  // The same each time, as the steps of the solver depend on the order.
  absl::c_sort(sums, ComesFirst);
  return sums;
}

// The numbers and memories in `term` that may be any, in the order of making.
std::vector<TermRef> UnknownsIn(TermRef term) {
  std::vector<TermRef> unknowns;
  absl::flat_hash_set<TermRef> seen;
  std::vector<TermRef> open = {term};
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (!seen.insert(at).second) continue;
    if (at->arguments.empty() && at->op != Op::kConstant) {
      unknowns.push_back(at);
    }
    open.insert(open.end(), at->arguments.begin(), at->arguments.end());
  }
  absl::c_sort(unknowns, ComesFirst);
  return unknowns;
}

// The condition of a choice in `goal` that is not part of an address.
std::optional<TermRef> ChoiceIn(TermRef goal) {
  absl::flat_hash_set<TermRef> seen;
  std::vector<TermRef> open = {goal};
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (!seen.insert(at).second || at->op == Op::kLoad) continue;
    if (at->op == Op::kChoose) return at->arguments[0];
    open.insert(open.end(), at->arguments.begin(), at->arguments.end());
  }
  return std::nullopt;
}

// What `term` is made of that is read from memory, not for an address there.
std::vector<TermRef> NumbersRead(TermRef term) {
  std::vector<TermRef> numbers;
  absl::flat_hash_set<TermRef> seen;
  std::vector<TermRef> open = {term};
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (!seen.insert(at).second) continue;
    if (at->op == Op::kLoad) {
      numbers.push_back(at);
      continue;
    }
    open.insert(open.end(), at->arguments.begin(), at->arguments.end());
  }
  return numbers;
}

// The blocks of two functions that stand for one another: where ways meet, a
// loop's begin among them.
using Pairs = std::vector<std::pair<size_t, size_t>>;

struct Aligned {
  const Function *absl_nonnull before;
  const Function *absl_nonnull now;
  Pairs pairs;
};

// Without the number that clang gives to a name that it had before.
std::string_view Stem(std::string_view name ABSL_ATTRIBUTE_LIFETIME_BOUND) {
  while (!name.empty() && name.back() >= '0' && name.back() <= '9') {
    name.remove_suffix(1);
  }
  return name;
}

// In the order in which a program may come to them.
std::vector<size_t> Order(const Function &function) {
  std::vector<size_t> order;
  absl::FixedArray<bool> seen(function.blocks.size(), false);
  std::vector<std::pair<size_t, size_t>> open = {{0, 0}};
  seen[0] = true;
  while (!open.empty()) {
    auto &[block, next] = open.back();
    const Instruction &end = function.blocks[block].instructions.back();
    bool goes_on = end.code == Code::kBranch || end.code == Code::kSwitch;
    if (goes_on && next < end.labels.size()) {
      size_t to = function.block_index.at(end.labels[next++]);
      if (!seen[to]) {
        seen[to] = true;
        open.emplace_back(to, 0);
      }
      continue;
    }
    order.push_back(block);
    open.pop_back();
  }
  absl::c_reverse(order);
  return order;
}

std::vector<size_t> Meetings(const Function &function) {
  absl::FixedArray<int> ways(function.blocks.size(), 0);
  std::vector<size_t> order = Order(function);
  for (size_t block : order) {
    const Instruction &end = function.blocks[block].instructions.back();
    if (end.code != Code::kBranch && end.code != Code::kSwitch) continue;
    for (const std::string &label : end.labels) {
      ++ways[function.block_index.at(label)];
    }
  }
  std::erase_if(order, [&](size_t block) { return ways[block] < 2; });
  return order;
}

std::string Shape(const Block &block) {
  std::string shape;
  for (const Instruction &instruction : block.instructions) {
    absl::StrAppend(&shape, static_cast<int>(instruction.code),
                    instruction.word, " ");
  }
  return shape;
}

// The longest common run of blocks, in order, that are alike. A wrong pair
// makes no wrong proof: it is found when only one version stops there.
Pairs Align(const Function &before, const Function &now) {
  std::vector<size_t> a = Meetings(before);
  std::vector<size_t> b = Meetings(now);
  auto likeness = [&](size_t i, size_t j) {
    const Block &x = before.blocks[a[i]];
    const Block &y = now.blocks[b[j]];
    if (Stem(x.name) != Stem(y.name)) return 0;
    // chosen: a block that is the same is worth more than two with its name.
    constexpr int kSameShape = 3;
    return Shape(x) == Shape(y) ? kSameShape : 1;
  };
  absl::FixedArray<std::vector<int>> best(a.size() + 1,
                                          std::vector<int>(b.size() + 1));
  for (size_t i = a.size(); i-- > 0;) {
    for (size_t j = b.size(); j-- > 0;) {
      best[i][j] = std::max(best[i + 1][j], best[i][j + 1]);
      if (int like = likeness(i, j); like > 0) {
        best[i][j] = std::max(best[i][j], best[i + 1][j + 1] + like);
      }
    }
  }
  Pairs pairs;
  for (size_t i = 0, j = 0; i < a.size() && j < b.size();) {
    int like = likeness(i, j);
    if (like > 0 && best[i][j] == best[i + 1][j + 1] + like) {
      pairs.emplace_back(a[i++], b[j++]);
    } else if (best[i][j] == best[i + 1][j]) {
      ++i;
    } else {
      ++j;
    }
  }
  return pairs;
}

// Something that a version has at a place: a register, a variable or a member
// of one.
struct Slot {
  size_t frame = 0;
  std::string name = {};
  int width = 0;  // 0 for a variable that is not made of numbers
  bool is_variable = false;
  uint64_t offset = 0;
  // Of a member with values that may stand for one another.
  std::optional<size_t> field = {};
  std::string alias = {};  // what it is called in both versions, if a register

  auto operator<=>(const Slot &) const = default;
};

// What `value` holds, where it is known to hold something.
const Slot &Known(absl::optional_ref<const Slot> value) { return *value; }
const Machine &Known(absl::optional_ref<const Machine> value) { return *value; }
size_t Known(std::optional<size_t> value) {
  // NOLINTNEXTLINE(bugprone-unchecked-optional-access): the caller knows.
  return *value;
}

// Whether `slot` is a variable and `other` has none of its name.
bool IsMissingIn(const Machine &other, const Slot &slot) {
  return slot.is_variable && slot.frame < other.frames.size() &&
         !other.frames[slot.frame].variables.contains(slot.name);
}

// Whether both are the same variable, or registers in the same place.
bool IsNamed(const Slot &before, const Slot &now) {
  return (now.is_variable ? before.name == now.name
                          : before.alias == now.alias) &&
         before.is_variable == now.is_variable && before.offset == now.offset;
}

// `before` and `now` are equal, or one of them and `closed`.
struct Fact {
  std::optional<Slot> before = {};
  std::optional<Slot> now = {};
  const Term *absl_nullable closed = nullptr;
};

// What a field of the struct at `struct_at` is, in both versions.
struct FieldFact {
  size_t field = 0;
  Slot struct_at = {};  // in the old version
  // As this slot, or one of `closed`. Of a field that differs elsewhere
  // neither: it is the same here.
  std::optional<Slot> value = {};
  std::vector<TermRef> closed = {};
};

// What a field of the new version is made from, whose old memory is related.
struct Root {
  size_t field = 0;
  TermRef before;
  const Term *absl_nullable guard = nullptr;  // the memory of the guard
};

// Eight bytes of a variable in the memory, which hold the same since the entry
// of its function.
struct KeptWord {
  TermRef address;
  TermRef value;
};

// The variables whose addresses may be somewhere, or nothing if it may be any.
using Held = std::optional<absl::btree_set<TermRef>>;

void HasOnly(Terms &terms, TermRef term,
             absl::optional_ref<const absl::btree_set<TermRef>> held) {
  if (held.has_value()) terms.KnowsOnly(term, *held);
}

// A place in both versions, and what is known whenever they are there.
struct Place {
  std::array<std::vector<Frame>, 2> frames = {};  // of the first time
  std::vector<Fact> facts = {};
  std::vector<FieldFact> field_facts = {};
  // The structs that the old version used, by type.
  absl::btree_set<std::pair<std::string, Slot>> structs = {};
  // Of the old blocks of its frames.
  std::vector<size_t> order = {};
  // Whether only variables on the stack were written since the entry.
  bool keeps_memory = false;
  std::vector<KeptWord> kept_words = {};
  // What each way here knows of the arguments and the memory at the entry.
  std::vector<TermRef> given_facts = {};
  // By field: whether it may differ in any way.
  std::vector<bool> any = {};
  // Where a property is proven: what may be unset here, by slot, by byte of
  // each variable in the memory, and in the rest of it; and what has ended.
  absl::btree_set<Slot> unset = {};
  absl::btree_map<TermRef, std::vector<bool>> unset_bytes = {};
  bool memory_may_be_unset = false;
  absl::btree_set<TermRef> gone = {};
  bool may_have_freed = false;
  bool may_have_made = false;  // objects: Machine::made_by
  // The variables whose addresses may be in the memory.
  Held held = absl::btree_set<TermRef>();
  // The same of what each slot has.
  absl::btree_map<Slot, Held> held_by = {};
};

// A predicate that is taken to hold where a way begins.
struct Assumed {
  std::string name;
  // It is proven there, from those before it. Otherwise each arrival proves it.
  bool follows = false;
};

// What both versions of a function do, for all that they may be given.
class FunctionCheck : public Oracle {
 public:
  FunctionCheck(const Program &program ABSL_ATTRIBUTE_LIFETIME_BOUND,
                Solver &solver ABSL_ATTRIBUTE_LIFETIME_BOUND,
                const Function &before, const Function &now,
                std::optional<Case> of_case,
                const CompareOptions &options ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : program_(program),
        solver_(solver),
        functions_({&before, &now}),
        case_(std::move(of_case)),
        options_(options) {}

  absl::Status Run();

  FunctionReport TakeReport() { return std::move(report_); }
  // The functions that are called, by their old name.
  const absl::btree_set<std::string> &called() const
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return called_;
  }

  absl::StatusOr<Answer> AnswerTo(const Path &path, TermRef goal) override;
  // Whether no question is needed. An error if no more are wanted.
  absl::StatusOr<bool> IsKnown(const Path &path, TermRef goal);
  bool IsPlace(Version version, const Function &function,
               size_t block) override;
  void Owes(const Machine &machine, std::string_view what,
            Answer answer) override;
  void Fails(const Machine &machine, std::string_view what,
             Answer answer) override {
    FailUnproven(Runner::Place(machine), what, answer);
  }
  void TakesForGranted(const Machine &machine, std::string_view what) override {
    report_.granted[{std::string(what), machine.frames.back().function->name}]
        .insert(Runner::Place(machine));
  }
  absl::Status EndsWay(absl::Status status) override;
  absl::Status ComesTo(Machine &machine, const Path &path) override;
  absl::StatusOr<TermRef> Learn(Path &path, size_t field,
                                TermRef value) override;

 private:
  struct Pair {
    TermRef before;
    TermRef now;
  };

  void Fail(std::string_view place, std::string_view why);
  // The same, and whether the solver had no answer: then nobody knows of a case
  // in which it fails.
  void FailUnproven(std::string_view place, std::string_view why,
                    Answer answer);
  // Whether nobody asks for more than what has failed so far.
  bool IsEnough() const { return is_enough_; }
  void AlignAll();
  absl::Status RunOnce();
  // Makes a failure of what the prover does not know.
  absl::Status SaysUnknown(absl::Status status);
  absl::Status Begin();
  // Says so of what a property is given.
  void GiveAll(std::span<const TermRef> arguments, TermRef memory);
  // Whether what is not on the stack is in `memory` as it was at the entry.
  bool KeepsMemory(TermRef memory) const;
  // What is known, and the memory, where a proof goes on from `place`.
  Path PathAt(const Place &place);
  TermRef MemoryAt(const Place &place) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // `memory` with something that may be unset in each such byte of `variable`.
  TermRef WithUnset(TermRef memory ABSL_ATTRIBUTE_LIFETIME_BOUND,
                    TermRef variable, const std::vector<bool> &unset,
                    absl::optional_ref<const absl::btree_set<TermRef>> held)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // The addresses of those that are in the memory.
  std::vector<TermRef> VariablesOf(std::span<const Frame> frames) const;
  std::vector<KeptWord> KeptWords(const Machine &machine);
  // Whether it says something of nothing but what the function was given.
  bool IsOfGiven(TermRef fact) const;
  // Has `place` say what is as it was at the entry on each way there so far.
  // Whether it says less than before.
  bool KeepAsAtEntry(Place &place, const Machine &machine, const Path &path,
                     bool is_new);
  absl::Status From(const std::string &name);
  absl::Status Both(Machine before, Machine now, Path path);
  absl::Status Meet(const Machine &before, const Event &old_event, Machine now,
                    Path path, const Event &event);
  // Drops the registers that no later step reads: they are no part of a place.
  absl::Status KeepRead(Machine &machine);
  // How the value of `slot` is called where a proof goes on from `place`.
  static std::string HintOf(const Place &place, const Slot &slot,
                            Version version);
  // What `slot` may have whenever a way comes to `place`.
  TermRef AnyAt(const Place &place, const Slot &slot, Version version);
  // Adds the variables whose addresses `machine` has in its memory and in each
  // slot to those of `place`, and whether that was more.
  bool AddHeldAt(Place &place, const Machine &machine);
  // Adds what may have ended, and whether objects may have been made, on the
  // way of `machine`. Returns whether that was more.
  static bool AddObjects(Place &place, const Machine &machine);
  // Machine::made_by where a way goes on from `place`: each way there may have
  // come from another call.
  uint64_t MadeBy(const Place &place) {
    return place.may_have_made ? ++last_made_by_ : 0;
  }
  // Adds what `machine` has not set at `place`, and whether that was more.
  bool AddUnset(Place &place, const Machine &machine);
  bool AddUnsetBytes(Place &place, const Machine &machine);
  absl::Status Arrive(const Machine &before, const Machine &now,
                      const Path &path, const std::string &name);
  // What a `predicate` of what a call is given and returns has to be given.
  absl::StatusOr<std::vector<TermRef>> GivenAfter(
      const Machine &machine, const Event &event,
      const Term *absl_nullable result, const Function &predicate);
  // That what is trusted of the function that `event` calls holds from here on,
  // where it has returned `result`. Whether anything goes on then.
  absl::StatusOr<bool> Trust(const Machine &machine, Path &path,
                             const Event &event,
                             const Term *absl_nullable result);
  // Goes on after the call, with that.
  absl::Status GoOnAfter(const Event &event, const Term *absl_nullable result,
                         Machine before, Machine now, Path path);
  // Has a property know that `left`, which a call left, has no address of a
  // variable that isn't in `known`.
  void KnowsOnly(TermRef left, std::span<const TermRef> known);
  // That each flag in `result`, of an assembly, is 0 or 1.
  void KnowFlags(Path &path, const Event &event, TermRef result);
  // What `event` may leave in the memory of what it is `given`, which is the
  // memory and then its arguments.
  std::vector<TermRef> KeptBy(const Event &event,
                              std::span<const TermRef> given) const;
  // Any memory, as `event` leaves it in both. Gives what it was given.
  absl::StatusOr<std::vector<TermRef>> LeaveAnyMemory(const Path &path,
                                                      const Event &event,
                                                      Machine &before,
                                                      Machine &now);
  // Goes on after a call that only `stand_in` may make.
  absl::Status GoOnInStandIn(const Frame &stand_in, const Event &event,
                             Machine before, Machine now, Path path);
  // The same after one that says something, and after one that gives anything.
  absl::Status GoOnAsSaid(const Event &event, Machine before, Machine now,
                          Path path);
  absl::Status GoOnWithAny(const Frame &stand_in, const Event &event,
                           Machine before, Machine now, Path path);
  // The same where what is assumed `holds`.
  absl::Status GoOnAsAssumed(TermRef holds, Machine before, Machine now,
                             Path path);
  // That something can be as assumed wherever a stand-in says so, or all after
  // it would be proven of nothing.
  void CheckAssumedCanBe();
  // That the function that `event` calls may have ended each object, or, if it
  // ends none, may have made some: what it is declared to give is one.
  void FreeOrMake(const Event &event, const Term *absl_nullable result,
                  Machine &before, Machine &now, Path &path);
  // Any of each right that there is, by its name.
  absl::btree_map<std::string, Rights> AnyRights();
  std::span<const RightLine> RightLinesOf(const Event &event) const;
  // Whether the specification lets `event` be called where `machine` is, which
  // has no right any more then that the call uses. If not that is a failure.
  absl::StatusOr<bool> IsCalledAsSaid(Machine &machine, const Path &path,
                                      const Event &event,
                                      std::string_view callee);
  // Takes from `machine` the rights that the call uses. Whether it has them,
  // and the call takes no other. If not that is a failure. `callee` is how a
  // failure calls the function.
  absl::StatusOr<bool> UseRights(Machine &machine, const Path &path,
                                 const Event &event, std::string_view callee);
  // Gives the parameters those that the call makes, one after the other.
  // Whether none that has to be used is lost by that, since what it is of may
  // have one. If one is, that is a failure.
  absl::StatusOr<bool> GiveToParameters(Machine &machine, const Path &path,
                                        const Event &event,
                                        std::string_view callee);
  // Gives the parameter of `line` its right where `condition` holds. The same
  // is a failure of it.
  absl::StatusOr<bool> GiveWhere(TermRef condition, const RightLine &line,
                                 Machine &machine, const Path &path,
                                 const Event &event, std::string_view callee);
  // Gives the parameters back what they passed, where the call, which returned
  // `result`, has not taken it. The same is a failure of it.
  absl::StatusOr<bool> PassBack(Machine &machine, const Path &path,
                                const Event &event,
                                const Term *absl_nullable result);
  // Whether `said` asks for the `right` of `address`.
  TermRef IsSaid(const std::string &right, TermRef address,
                 std::span<const AskedRight> said);
  // Has `machine`, which begins at a place, know whose rights have to be used:
  // those that the `holds` lines asked for since BeginToAsk().
  void KeepRights(Machine &machine, Path &path);
  // That no right that has to be used is had, but for what is `said`.
  absl::Status AreUsed(const Machine &machine, const Path &path,
                       std::span<const AskedRight> said,
                       std::string_view place);
  // Gives the result those that the call made, which is what had none before.
  void MakeRights(const Event &event, const Term *absl_nullable result,
                  Machine &machine, Path &path);
  // Notes that the proof has not been in what the claim is said to be of.
  void BeginOf();
  // That the proof of a claim went into what the claim is said to be of.
  void CheckComesTo();
  // Which of those a way that begins at `place` is in.
  absl::btree_set<std::string> InAt(const Place &place) const;
  // Notes those that a way may not have been in, which may end at `machine`.
  void NotePassedBy(const Machine &machine);
  // How much of `function` a claim is proven of, as README.md says.
  std::string LevelOf(const std::string &function) const;
  absl::Status CallBoth(Machine before, const Event &old_event, Machine now,
                        Path path, const Event &event);
  // Whether both call the same, where the rest of the two calls `is_alike` or
  // not. If not that is a failure, unless nothing comes here.
  absl::StatusOr<bool> IsSameCallee(
      const Machine &before, const Path &path, const Event &old_event,
      const Event &event, bool is_alike,
      absl::flat_hash_map<TermRef, TermRef> &chosen);
  // What a call leaves of the fields.
  // How many bytes an allocator gives.
  absl::StatusOr<TermRef> GivenBy(const Event &event,
                                  std::span<const TermRef> arguments);
  // That `callee`, which is not part of the programs, can call nothing that
  // could not be read, and that may write a member of its own.
  absl::Status KnowsWhatIsCalled(const std::string &callee,
                                 std::string_view place) const;
  absl::Status PassFields(Machine &before, Machine &now, const Path &path,
                          const std::string &callee, const std::string &place);
  // What the function was given as a parameter.
  absl::StatusOr<TermRef> GivenTo(const Machine &before, size_t parameter);
  absl::Status ReturnBoth(const Machine &before, const Event &old_event,
                          const Machine &now, const Path &path,
                          const Event &event);

  // The memory of a field in each version: one, or two that are related.
  // `guards` are the memories so far, among them that of its guard.
  Pair AnyField(size_t field, bool is_any, const std::vector<TermRef> &guards);
  // The fields, each after its guard.
  std::vector<size_t> FieldOrder() const;
  void LearnAt(Path &path, TermRef memory, TermRef address,
               int most = kMostWrites);
  // The memory, and the volatile uses.
  absl::StatusOr<Answer> SameEffects(const Path &path, const Machine &before,
                                     const Machine &now);
  absl::StatusOr<Answer> SameMemory(const Path &path, TermRef before,
                                    TermRef now);
  absl::StatusOr<Answer> SameField(const Path &path, size_t field,
                                   const std::vector<TermRef> &before,
                                   const std::vector<TermRef> &now);
  // What a value is one of, or nothing if that is not known.
  std::vector<TermRef> NumbersOf(TermRef value) const;
  // The structs in which a field is the same that is not the same in all.
  void FindSame(Place &place, size_t field,
                const std::array<Machine, 2> &machines);
  // Drops those in which it no longer is, and says whether there were any.
  bool KeepSame(Place &place, size_t field,
                const std::array<Machine, 2> &machines);
  std::vector<FieldFact> FindFieldFacts(const Machine &machine,
                                        const Path &path);
  // Whether `value`, of a `predicate` that has to follow from `path`, does. If
  // not that is a failure.
  absl::StatusOr<bool> FollowsIfSaid(const Path &path, const Assumed &predicate,
                                     TermRef value);
  // Both, for all that the old version may be given where `predicates` hold.
  absl::Status BothWhere(std::span<const Assumed> predicates, Machine before,
                         Machine now, Path path);
  // `term` with a number that may be any for each long sum.
  TermRef WithoutSums(TermRef term);
  // What is seen of `goal` without a question.
  bool IsSeenToHold(const Path &path, TermRef goal);
  // Whether `goal` holds by what its sums are as whole numbers.
  absl::StatusOr<bool> HoldsAsSums(const Path &path, TermRef goal);
  absl::StatusOr<Answer> AskByAllFacts(const Path &path, TermRef goal);
  // Without the facts on long sums that `goal` does not have, and without what
  // those are that it has. What holds then holds, and is easier to find.
  absl::StatusOr<bool> HoldsByItsSums(const Path &path, TermRef goal);
  // Whether `goal` holds by one of the questions that leave out long sums.
  absl::StatusOr<bool> HoldsWithoutSums(const Path &path, TermRef goal);
  // LongSums, which it finds once.
  const std::vector<TermRef> &LongSumsOf(TermRef term);
  // The same of UnknownsIn().
  const std::vector<TermRef> &MadeOf(TermRef term);
  // The same of NumbersOfSums().
  const std::vector<TermRef> &SumsMadeOf(TermRef term);
  // Whether `goal` holds by those facts alone that have no unknown but those
  // that it has. That it does not says nothing, as the others may rule it out.
  absl::StatusOr<bool> FollowsFromItsOwn(const Path &path, TermRef goal);
  // Whether `goal` holds whichever way each choice in it goes, by what the
  // facts say of the numbers that are read, whatever those are.
  absl::StatusOr<bool> HoldsInEachCase(std::span<const TermRef> given,
                                       TermRef goal, int depth);
  // Whether `goal` holds with each value of some small number in it.
  bool HoldsForEachValue(std::span<const TermRef> facts, TermRef goal);
  // `term` with each load from what the memory was before stores that are
  // proven to be elsewhere, or to all of what is loaded.
  absl::StatusOr<TermRef> PastStores(const Path &path, TermRef term);
  // Assumes `predicate` as one fact. A path for each way through it would be
  // asked all that comes after.
  absl::Status AssumeHolds(const Machine &before, const Function &predicate,
                           std::vector<TermRef> arguments, Path &path);
  // As Proves, of each part of what an `and` joins.
  absl::StatusOr<Answer> ProvesAll(const Path &path, TermRef goal);
  absl::StatusOr<Answer> Holds(const Machine &before, const Path &path,
                               const Function &predicate,
                               std::vector<TermRef> arguments);
  // Whether what the function `number` returns is less where `machine` is, at
  // the end of `path`, than it was where this way began.
  absl::StatusOr<Answer> IsLess(const Machine &machine, const Path &path,
                                const Function &number);
  // The numbers that are less at each turn of the loop that begins where
  // `machine` is, by its last frame.
  std::vector<std::string> EndingAt(const Frame &frame) const;
  // Fails unless they are less where a turn is done: `path` is one if it began
  // where it comes to, at the place `name`.
  absl::Status CheckTurn(const Machine &machine, const Path &path,
                         const std::string &name);
  // Fails for each loop with such numbers that has another place on the way of
  // a turn: nothing says then what they were where the turn began.
  void CheckTurnsAreWhole();
  // The places from which a way comes to `name`, by way of others.
  absl::btree_set<std::string> PlacesBefore(const std::string &name) const;
  absl::StatusOr<const Function *absl_nonnull> FindPredicate(
      const std::string &name) const;
  absl::StatusOr<Answer> MayCall(const Machine &before, const Path &path,
                                 const std::string &callee,
                                 const std::vector<TermRef> &arguments);
  // The predicates of the place where the last frame is.
  std::vector<Assumed> AssumedAt(const Machine &before) const;
  TermRef MayStandFor(
      size_t field, TermRef before ABSL_ATTRIBUTE_LIFETIME_BOUND,
      TermRef now ABSL_ATTRIBUTE_LIFETIME_BOUND) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // Whether the guard of `field` lets it differ.
  TermRef IsFree(size_t field, TermRef guard ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  bool MayDiffer(size_t field) const;
  const Difference *absl_nullable DifferenceOf(std::string_view function,
                                               size_t field) const;

  // Where the block is in Order(function).
  size_t OrderOf(const Function &function, size_t block);
  absl::btree_set<std::pair<std::string, Slot>> StructsOf(
      const Machine &machine, const Path &path);
  // The variables whose values make places of their own.
  std::string Counts(const Machine &before);
  std::vector<Slot> Slots(const Machine &machine);
  TermRef Read(const Machine &machine,
               const Slot &slot) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  absl::StatusOr<Answer> AskIfNever(const Path &path);
  // Whether the solver has numbers for the facts of `path`, which `what` is
  // assumed in. Else that is a failure: anything would be proven of what can't
  // be, and a contradiction that it is slow to see may be seen later on. It is
  // none if nothing comes there, as the path `without` it tells.
  absl::StatusOr<bool> MayBe(const Path &path, std::string_view what,
                             const Path *absl_nullable without = nullptr);
  // Equal, or that nothing comes here.
  absl::StatusOr<Answer> SameNumber(const Path &path, TermRef before,
                                    TermRef now);
  // Equal, or not defined in the old version, which may then have any value:
  // it is taken to have the new one's, always the same.
  absl::StatusOr<Answer> SameValue(
      const Path &path, TermRef before, TermRef now,
      absl::flat_hash_map<TermRef, TermRef> &chosen);

  const Program &program_;
  Solver &solver_;
  std::array<const Function *absl_nonnull, 2> functions_;
  std::optional<Case> case_;
  Terms terms_;
  Runner runner_{program_, terms_, *this};
  std::vector<Aligned> alignment_;
  std::array<absl::flat_hash_map<const Function *absl_nonnull,
                                 absl::flat_hash_set<size_t>>,
             2>
      stops_;
  absl::btree_map<std::string, Place> places_;
  std::deque<std::string> open_;
  // From which places a way came to each so far.
  absl::btree_map<std::string, absl::btree_set<std::string>> came_from_;
  // The old version where this way began, if that is a place.
  std::optional<Machine> begun_;
  absl::flat_hash_map<TermRef, Root> field_roots_;  // by the new memory
  absl::btree_set<std::string> called_;
  // By the place where a stand-in says what is assumed: kFails once something
  // can be so there.
  absl::btree_map<std::string, Answer> never_as_assumed_;
  absl::flat_hash_map<const Function *absl_nonnull, std::vector<size_t>> order_;
  absl::flat_hash_map<TermRef, std::vector<TermRef>> one_of_;
  // The loads of PastStores so far, where these facts hold.
  std::vector<TermRef> past_stores_where_;
  Terms::Others past_stores_;
  bool looks_past_stores_ = false;
  absl::flat_hash_map<TermRef, std::vector<TermRef>> long_sums_;
  absl::flat_hash_map<TermRef, std::vector<TermRef>> made_of_;
  absl::flat_hash_map<TermRef, std::vector<TermRef>> sums_made_of_;
  absl::flat_hash_map<TermRef, TermRef> without_sums_;
  // Where a property begins.
  const Term *absl_nullable memory_at_entry_ = nullptr;
  uint64_t last_made_by_ = 0;  // of all machines: Machine::made_by
  bool restart_ = false;
  bool stopped_ = false;  // at a failure, as no more are wanted
  const CompareOptions &options_;
  bool is_enough_ = false;
  std::string at_;
  FunctionReport report_;
};

// NOLINTBEGIN(misc-no-recursion): one level: PastStores does not come back
// again.
absl::StatusOr<bool> FunctionCheck::IsKnown(const Path &path, TermRef goal) {
  if (IsTrue(goal)) return true;
  // A property that fails somewhere is not proven, whatever comes after. A
  // comparison may begin again without the place where it failed.
  if (runner_.HasProperties() && IsEnough()) {
    stopped_ = true;
    return AbortedErrorBuilder() << "one failure is enough";
  }
  return runner_.Decide(path, goal).value_or(false);
}

absl::StatusOr<Answer> FunctionCheck::AnswerTo(const Path &path, TermRef goal) {
  ASSIGN_OR_RETURN(bool is_known, IsKnown(path, goal));
  if (is_known) return Answer::kHolds;
  // Where the facts hold, all of these are equal, and one may be much easier.
  goal = terms_.WhereTheRestFails(goal);
  if (IsSeenToHold(path, goal)) return Answer::kHolds;
  ASSIGN_OR_RETURN(bool holds, HoldsAsSums(path, goal));
  if (holds) return Answer::kHolds;
  if (absl::c_all_of(path.facts,
                     [&](TermRef fact) { return LongSumsOf(fact).empty(); })) {
    return AskByAllFacts(path, goal);
  }
  // Those questions leave out facts, so that they have no answer says nothing.
  if (looks_past_stores_) {
    ASSIGN_OR_RETURN(holds, HoldsWithoutSums(path, goal));
    return holds ? Answer::kHolds : Answer::kUnknown;
  }
  ASSIGN_OR_RETURN(TermRef past, PastStores(path, goal));
  if (past != goal) {
    goal = terms_.WhereTheRestFails(past);
    if (IsSeenToHold(path, goal)) return Answer::kHolds;
  }
  // Of a store that is not surely elsewhere, the next question will have it.
  ASSIGN_OR_RETURN(holds, HoldsWithoutSums(path, goal));
  if (holds) return Answer::kHolds;
  return AskByAllFacts(path, goal);
}
// NOLINTEND(misc-no-recursion)

bool FunctionCheck::IsSeenToHold(const Path &path, TermRef goal) {
  return absl::c_any_of(std::array{terms_.Replace(path.facts, goal), goal},
                        [&](TermRef what) {
                          return IsTrue(what) ||
                                 FollowsFromSizes(terms_, path.facts, what);
                        }) ||
         HoldsForEachValue(path.facts, goal);
}

absl::StatusOr<bool> FunctionCheck::HoldsAsSums(const Path &path,
                                                TermRef goal) {
  // That nothing comes here is seen by the sums of the facts alone.
  if (!(IsFalse(goal) ? absl::c_any_of(path.facts, HasSum) : HasSum(goal))) {
    return false;
  }
  // Most follows from what is known of its own numbers. Those facts are the
  // same on many ways, and the solver knows its answer to a question that it
  // had. A copy, as the next one may move what is in the map.
  std::vector<TermRef> has = SumsMadeOf(goal);
  std::vector<TermRef> facts;
  absl::c_copy_if(path.facts, std::back_inserter(facts), [&](TermRef fact) {
    return absl::c_includes(has, SumsMadeOf(fact), ComesFirst);
  });
  if (facts.size() < path.facts.size() && !IsFalse(goal)) {
    ASSIGN_OR_RETURN(Answer answer,
                     solver_.Ask(QuestionOfSums(facts, goal), Effort::kShort));
    if (answer == Answer::kHolds) return true;
  }
  ASSIGN_OR_RETURN(Answer answer, solver_.Ask(QuestionOfSums(path.facts, goal),
                                              Effort::kShort));
  return answer == Answer::kHolds;
}

absl::StatusOr<Answer> FunctionCheck::AskByAllFacts(const Path &path,
                                                    TermRef goal) {
  TermRef replaced = terms_.Replace(path.facts, goal);
  auto ask = [&](Effort effort) -> absl::StatusOr<Answer> {
    ASSIGN_OR_RETURN(
        Answer answer,
        solver_.Ask(Question(path.facts, replaced, program_.tables()), effort));
    if (answer != Answer::kUnknown) return answer;
    // The solver knows its answer if both are the same.
    return solver_.Ask(Question(path.facts, goal, program_.tables()), effort);
  };
  ASSIGN_OR_RETURN(Answer answer, ask(Effort::kShort));
  if (answer != Answer::kUnknown) return answer;
  // That the path is impossible is seen soon or, by all of zlib, never.
  if (replaced == terms_.Bool(false)) return answer;
  // Many facts on other things can keep the solver from an answer.
  ASSIGN_OR_RETURN(bool holds, FollowsFromItsOwn(path, replaced));
  if (holds) return Answer::kHolds;
  return ask(Effort::kLong);
}

absl::StatusOr<bool> FunctionCheck::HoldsByItsSums(const Path &path,
                                                   TermRef goal) {
  std::vector<TermRef> sums = LongSumsOf(goal);
  std::vector<TermRef> facts;
  absl::c_copy_if(path.facts, std::back_inserter(facts), [&](TermRef fact) {
    return absl::c_all_of(LongSumsOf(fact), [&](TermRef sum) {
      return absl::c_linear_search(sums, sum);
    });
  });
  ASSIGN_OR_RETURN(Answer answer,
                   solver_.Ask(Question(facts, goal, program_.tables(), sums),
                               Effort::kShort));
  return answer == Answer::kHolds;
}

// NOLINTNEXTLINE(misc-no-recursion): HoldsInEachCase has a limit.
absl::StatusOr<bool> FunctionCheck::HoldsWithoutSums(const Path &path,
                                                     TermRef goal) {
  std::vector<TermRef> facts;
  facts.reserve(path.facts.size());
  for (TermRef fact : path.facts) facts.push_back(WithoutSums(fact));
  ASSIGN_OR_RETURN(bool holds, HoldsInEachCase(facts, WithoutSums(goal), 0));
  if (holds) return true;
  TermRef replaced = terms_.Replace(path.facts, goal);
  if (!looks_past_stores_ && replaced != goal) {
    ASSIGN_OR_RETURN(holds, HoldsByItsSums(path, replaced));
    if (holds) return true;
  }
  return HoldsByItsSums(path, goal);
}

absl::StatusOr<bool> FunctionCheck::FollowsFromItsOwn(const Path &path,
                                                      TermRef goal) {
  // A copy, as the next one may move what is in the map.
  std::vector<TermRef> has = MadeOf(goal);
  std::vector<TermRef> facts;
  absl::c_copy_if(path.facts, std::back_inserter(facts), [&](TermRef fact) {
    return absl::c_includes(has, MadeOf(fact), ComesFirst);
  });
  if (facts.size() == path.facts.size()) return false;
  ASSIGN_OR_RETURN(
      Answer answer,
      solver_.Ask(Question(facts, goal, program_.tables()), Effort::kShort));
  return answer == Answer::kHolds;
}

TermRef FunctionCheck::WithoutSums(TermRef term) {
  if (auto found = without_sums_.find(term); found != without_sums_.end()) {
    return found->second;
  }
  Terms::Others others;
  absl::flat_hash_set<TermRef> seen;
  std::vector<TermRef> open = {term};
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (!seen.insert(at).second) continue;
    if (IsLongSum(at)) {
      others.emplace(at,
                     terms_.Symbol(at->width, absl::StrCat("sum ", at->id)));
    } else {
      open.insert(open.end(), at->arguments.begin(), at->arguments.end());
    }
  }
  TermRef without = others.empty() ? term : terms_.ReplaceIn(others, term);
  return without_sums_.emplace(term, without).first->second;
}

// NOLINTBEGIN(misc-no-recursion): each level decides a choice, and has a limit.
absl::StatusOr<bool> FunctionCheck::HoldsInEachCase(
    std::span<const TermRef> given, TermRef goal, int depth) {
  goal = terms_.WhereTheRestFails(goal);
  if (IsTrue(goal)) return true;
  // chosen: an element of one array that is the place in another has two.
  constexpr int kMostChoices = 4;
  if (std::optional<TermRef> choice = ChoiceIn(goal); choice.has_value()) {
    TermRef condition = *choice;
    if (depth == kMostChoices) return false;
    for (bool value : {true, false}) {
      Terms::Others others = {{condition, terms_.Bool(value)}};
      TermRef in_case = terms_.ReplaceIn(others, goal);
      TermRef other_case = value ? terms_.Not(condition) : condition;
      ASSIGN_OR_RETURN(
          bool holds, HoldsInEachCase(given, terms_.Either(other_case, in_case),
                                      depth + 1));
      if (!holds) return false;
    }
    return true;
  }
  std::vector<TermRef> unknown = NumbersRead(goal);
  absl::flat_hash_set<TermRef> read(unknown.begin(), unknown.end());
  std::vector<TermRef> facts;
  for (TermRef fact : given) {
    std::vector<TermRef> numbers = NumbersRead(fact);
    if (absl::c_any_of(numbers,
                       [&](TermRef number) { return read.contains(number); })) {
      facts.push_back(fact);
    }
  }
  for (TermRef fact : facts) {
    for (TermRef number : NumbersRead(fact)) {
      if (read.insert(number).second) unknown.push_back(number);
    }
  }
  ASSIGN_OR_RETURN(
      Answer answer,
      solver_.Ask(Question(facts, goal, program_.tables(), unknown),
                  Effort::kShort));
  return answer == Answer::kHolds;
}
// NOLINTEND(misc-no-recursion)

const std::vector<TermRef> &FunctionCheck::MadeOf(TermRef term) {
  if (auto found = made_of_.find(term); found != made_of_.end()) {
    return found->second;
  }
  return made_of_.emplace(term, UnknownsIn(term)).first->second;
}

const std::vector<TermRef> &FunctionCheck::SumsMadeOf(TermRef term) {
  if (auto found = sums_made_of_.find(term); found != sums_made_of_.end()) {
    return found->second;
  }
  return sums_made_of_.emplace(term, NumbersOfSums(term)).first->second;
}

const std::vector<TermRef> &FunctionCheck::LongSumsOf(TermRef term) {
  if (auto found = long_sums_.find(term); found != long_sums_.end()) {
    return found->second;
  }
  return long_sums_.emplace(term, LongSums(term)).first->second;
}

bool FunctionCheck::HoldsForEachValue(std::span<const TermRef> facts,
                                      TermRef goal) {
  // chosen: a length of a code of Deflate, or half a byte.
  constexpr uint64_t kMost = 15;
  for (TermRef number : Terms::SmallNumbers(facts, goal, kMost)) {
    bool holds = true;
    for (uint64_t i = 0; holds && i <= Most(facts, number); ++i) {
      TermRef value = terms_.Constant(number->width, i);
      if (absl::c_linear_search(facts,
                                terms_.Not(terms_.Equal(number, value)))) {
        continue;
      }
      auto with_value = [&](TermRef term ABSL_ATTRIBUTE_LIFETIME_BOUND) {
        Terms::Others others = {{number, value}};
        return terms_.ReplaceIn(others, term);
      };
      // Twice, as what the facts put in may have the number, too.
      TermRef made = terms_.WhereTheRestFails(
          with_value(terms_.Replace(facts, with_value(goal))));
      holds = IsTrue(made) || FollowsFromSizes(terms_, facts, made);
    }
    if (holds) return true;
  }
  return false;
}

// NOLINTBEGIN(misc-no-recursion): each level is one store further back.
absl::StatusOr<TermRef> FunctionCheck::PastStores(const Path &path,
                                                  TermRef term) {
  if (path.facts != past_stores_where_) {
    past_stores_where_ = path.facts;
    past_stores_.clear();
  }
  looks_past_stores_ = true;
  absl::Cleanup done = [this] { looks_past_stores_ = false; };
  // With whether the loads that are part of its address are done.
  std::vector<std::pair<TermRef, bool>> open = {{term, false}};
  absl::flat_hash_set<TermRef> seen;
  while (!open.empty()) {
    auto [at, is_ready] = open.back();
    open.pop_back();
    if (past_stores_.contains(at)) continue;
    if (!is_ready) {
      if (at->width == 0 || !seen.insert(at).second) continue;
      if (at->op == Op::kLoad) open.emplace_back(at, true);
      for (TermRef argument : at->arguments) open.emplace_back(argument, false);
      continue;
    }
    TermRef memory = at->arguments[0];
    Terms::Others inner = past_stores_;
    TermRef address = terms_.ReplaceIn(inner, at->arguments[1]);
    // Where the address is the first, the load gives the second.
    std::vector<std::pair<TermRef, TermRef>> written;
    while (memory->op == Op::kStore && CellOf(memory) == 0) {
      TermRef stored = memory->arguments[1];
      TermRef value = memory->arguments[2];
      auto is_after = [&](TermRef a, TermRef b, int width) {
        TermRef size =
            terms_.Constant(kAddress, static_cast<uint64_t>(width / kByte));
        return terms_.Not(
            terms_.Less(Op::kUnsignedLess, terms_.Subtract(a, b), size));
      };
      TermRef is_elsewhere =
          terms_.Both(is_after(address, stored, value->width),
                      is_after(stored, address, at->width));
      ASSIGN_OR_RETURN(bool is_other, Proves(path, is_elsewhere));
      if (!is_other) {
        TermRef is_there = terms_.Equal(address, stored);
        if (value->width != at->width) break;
        // Such as two elements of an array, which do not overlap in part.
        ASSIGN_OR_RETURN(bool is_whole,
                         Proves(path, terms_.Either(is_there, is_elsewhere)));
        if (!is_whole) break;
        written.emplace_back(is_there, value);
      }
      memory = memory->arguments[0];
    }
    TermRef loaded = terms_.Load(memory, address, at->width);
    for (const auto &[is_there, value] : std::views::reverse(written)) {
      loaded = terms_.Choose(is_there, value, loaded);
    }
    past_stores_.emplace(at, loaded);
  }
  Terms::Others others = past_stores_;
  return terms_.ReplaceIn(others, term);
}
// NOLINTEND(misc-no-recursion)

bool FunctionCheck::IsPlace(Version version, const Function &function,
                            size_t block) {
  auto found = stops_[version].find(&function);
  return found != stops_[version].end() && found->second.contains(block);
}

void FunctionCheck::Fail(std::string_view place, std::string_view why) {
  FailUnproven(place, why, Answer::kFails);
}

void FunctionCheck::FailUnproven(std::string_view place, std::string_view why,
                                 Answer answer) {
  // chosen: more than someone reads at once.
  constexpr size_t kMost = 20;
  bool has_case = answer != Answer::kUnknown;
  bool is_asked_for = options_.until.empty() ||
                      (has_case && absl::StrContains(why, options_.until));
  bool is_last = !options_.all_failures || !options_.until.empty();
  if (is_asked_for && is_last) is_enough_ = true;
  std::string failure = absl::StrCat(
      place, ": ", why, has_case ? "" : " (the solver has no answer)");
  // The one that ends the search is said in any case.
  if ((report_.failures.size() < kMost || is_enough_) &&
      !absl::c_linear_search(report_.failures, failure)) {
    report_.failures.push_back(std::move(failure));
  }
}

void FunctionCheck::Owes(const Machine &machine, std::string_view what,
                         Answer answer) {
  FailUnproven(
      Runner::Place(machine),
      absl::StrCat("the new version may do what is not defined, and the old "
                   "one does not: ",
                   what),
      answer);
}

TermRef FunctionCheck::MayStandFor(size_t field, TermRef before, TermRef now) {
  TermRef same = terms_.Equal(before, now);
  for (const auto &[a, b] : program_.fields()[field].field.values) {
    same = terms_.Either(
        same,
        terms_.Both(terms_.Equal(before, terms_.Constant(before->width, a)),
                    terms_.Equal(now, terms_.Constant(now->width, b))));
  }
  return same;
}

absl::StatusOr<TermRef> FunctionCheck::Learn(Path &path, size_t /*field*/,
                                             TermRef value) {
  if (value->op != Op::kLoad) return value;
  LearnAt(path, value->arguments[0], value->arguments[1]);
  auto found = field_roots_.find(value->arguments[0]);
  if (found == field_roots_.end()) return value;
  // With one that has to be the same the old one goes on.
  TermRef before =
      terms_.Load(found->second.before, value->arguments[1], value->width);
  ASSIGN_OR_RETURN(bool is_same, Proves(path, terms_.Equal(before, value)));
  return is_same ? before : value;
}

// NOLINTBEGIN(misc-no-recursion): it is counted by `most`.
void FunctionCheck::LearnAt(Path &path, TermRef memory, TermRef address,
                            int most) {
  for (; most > 0; --most) {
    if (auto found = field_roots_.find(memory); found != field_roots_.end()) {
      const Root &root = found->second;
      const FieldMemory &field = program_.fields()[root.field];
      TermRef may =
          MayStandFor(root.field, terms_.Load(root.before, address, field.cell),
                      terms_.Load(memory, address, field.cell));
      if (root.guard != nullptr) {
        may = terms_.Either(
            may, IsFree(root.field, terms_.Load(Known(root.guard), address,
                                                CellOf(Known(root.guard)))));
      }
      runner_.Assume(path, may, true);
      return;
    }
    if (memory->arguments.empty()) return;
    if (memory->op == Op::kCopy) {
      LearnAt(path, memory->arguments[kReadMemory],
              terms_.Add(memory->arguments[kReadAddress],
                         terms_.Subtract(address, memory->arguments[1])),
              most - 1);
    }
    memory = memory->arguments[0];
  }
}
// NOLINTEND(misc-no-recursion)

TermRef FunctionCheck::IsFree(size_t field, TermRef guard) {
  TermRef is_free = terms_.Bool(false);
  for (uint64_t value : program_.fields()[field].field.guard_values) {
    is_free = terms_.Either(
        is_free, terms_.Equal(guard, terms_.Constant(guard->width, value)));
  }
  return is_free;
}

bool FunctionCheck::MayDiffer(size_t field) const {
  return !program_.fields()[field].members[kBefore].has_value();
}

const Difference *absl_nullable FunctionCheck::DifferenceOf(
    std::string_view function, size_t field) const {
  auto found = program_.spec().differences.find(std::string(function));
  if (found == program_.spec().differences.end()) return nullptr;
  const Field &wanted = program_.fields()[field].field;
  for (const Difference &difference : found->second) {
    if (difference.type == wanted.type && difference.member == wanted.member) {
      return &difference;
    }
  }
  return nullptr;
}

std::vector<size_t> FunctionCheck::FieldOrder() const {
  std::vector<size_t> order;
  for (bool is_guarded : {false, true}) {
    for (size_t i = 0; i < program_.fields().size(); ++i) {
      if (program_.fields()[i].guard.has_value() == is_guarded) {
        order.push_back(i);
      }
    }
  }
  return order;
}

FunctionCheck::Pair FunctionCheck::AnyField(
    size_t field, bool is_any, const std::vector<TermRef> &guards) {
  const FieldMemory &memory = program_.fields()[field];
  TermRef before = terms_.FreshMemory(memory.name, memory.cell);
  runner_.Keeps(before);
  if (!is_any && memory.field.values.empty() && !memory.guard.has_value()) {
    return {.before = before, .now = before};
  }
  TermRef now = terms_.FreshMemory(memory.name, memory.cell);
  runner_.Keeps(now);
  if (is_any) return {.before = before, .now = now};
  Root root = {.field = field, .before = before};
  if (memory.guard.has_value()) root.guard = guards[*memory.guard];
  field_roots_.emplace(now, root);
  return {.before = before, .now = now};
}

absl::StatusOr<Answer> FunctionCheck::SameEffects(const Path &path,
                                                  const Machine &before,
                                                  const Machine &now) {
  if (before.uses != now.uses) {
    if (before.uses == nullptr || now.uses == nullptr) return Answer::kFails;
    ASSIGN_OR_RETURN(
        Answer same,
        AnswerTo(path, terms_.Equal(Known(before.uses), Known(now.uses))));
    if (same != Answer::kHolds) return same;
  }
  return SameMemory(path, before.memory, now.memory);
}

absl::StatusOr<Answer> FunctionCheck::SameMemory(const Path &path,
                                                 TermRef before, TermRef now) {
  // The same writes to the same memory, one after the other.
  std::vector<TermRef> conditions;
  TermRef a = before;
  TermRef b = now;
  while (a != b && a->op == Op::kStore && b->op == Op::kStore &&
         a->arguments[1] == b->arguments[1] &&
         a->arguments[2]->width == b->arguments[2]->width) {
    conditions.push_back(terms_.Equal(a->arguments[2], b->arguments[2]));
    a = a->arguments[0];
    b = b->arguments[0];
  }
  if (a == b) {
    bool all = true;
    for (TermRef condition : conditions) {
      ASSIGN_OR_RETURN(bool same, Proves(path, condition));
      all = all && same;
    }
    if (all) return Answer::kHolds;
  }
  return AnswerTo(path, terms_.Equal(before, now));
}

absl::StatusOr<Answer> FunctionCheck::SameField(
    const Path &path, size_t field, const std::vector<TermRef> &before,
    const std::vector<TermRef> &now) {
  TermRef a = before[field];
  TermRef b = now[field];
  if (a == b) return Answer::kHolds;
  const FieldMemory &memory = program_.fields()[field];
  const Term *guard =
      memory.guard.has_value() ? before[*memory.guard] : nullptr;
  if (memory.field.values.empty() && guard == nullptr) {
    return SameMemory(path, a, b);
  }
  if (auto root = field_roots_.find(b); root != field_roots_.end() &&
                                        root->second.before == a &&
                                        root->second.guard == guard) {
    return Answer::kHolds;
  }
  // Of any struct.
  TermRef address = terms_.FreshSymbol(kAddress, "any");
  Path here = path;
  LearnAt(here, b, address);
  TermRef may = MayStandFor(field, terms_.Load(a, address, memory.cell),
                            terms_.Load(b, address, memory.cell));
  if (guard != nullptr) {
    may = terms_.Either(
        may, IsFree(field, terms_.Load(guard, address, CellOf(guard))));
  }
  return AnswerTo(here, may);
}

absl::StatusOr<const Function *absl_nonnull> FunctionCheck::FindPredicate(
    const std::string &name) const {
  auto found = program_.ModuleOf(kBefore).functions.find(name);
  if (found == program_.ModuleOf(kBefore).functions.end() ||
      found->second.blocks.empty()) {
    return InvalidArgumentErrorBuilder() << "no predicate " << name;
  }
  return &found->second;
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as the goal is made.
absl::StatusOr<Answer> FunctionCheck::ProvesAll(const Path &path,
                                                TermRef goal) {
  if (goal->op != Op::kAnd) return AnswerTo(path, goal);
  for (TermRef part : goal->arguments) {
    ASSIGN_OR_RETURN(Answer holds, ProvesAll(path, part));
    if (holds != Answer::kHolds) return holds;
  }
  return Answer::kHolds;
}
// NOLINTEND(misc-no-recursion)

absl::StatusOr<Answer> FunctionCheck::Holds(const Machine &before,
                                            const Path &path,
                                            const Function &predicate,
                                            std::vector<TermRef> arguments) {
  std::vector<std::pair<Path, TermRef>> ends;
  RETURN_IF_ERROR(runner_.Ask(before, path, predicate, std::move(arguments),
                              [&](Path after, TermRef value) {
                                ends.emplace_back(std::move(after), value);
                                return absl::OkStatus();
                              }));
  for (const auto &[after, value] : ends) {
    ASSIGN_OR_RETURN(Answer holds, ProvesAll(after, value));
    if (holds != Answer::kHolds) return holds;
  }
  return Answer::kHolds;
}

absl::StatusOr<Answer> FunctionCheck::IsLess(const Machine &machine,
                                             const Path &path,
                                             const Function &number) {
  // On each way through it both times: what it was, and then what it is.
  std::vector<std::pair<Path, std::vector<TermRef>>> ways = {{path, {}}};
  for (const Machine *absl_nonnull at : {&Known(begun_), &machine}) {
    ASSIGN_OR_RETURN(std::vector<TermRef> given,
                     runner_.ArgumentsOf(*at, number));
    std::vector<std::pair<Path, std::vector<TermRef>>> further;
    for (auto &[before, numbers] : ways) {
      RETURN_IF_ERROR(
          runner_.AskNumber(*at, std::move(before), number, given,
                            [&](Path after, TermRef value) {
                              further.emplace_back(std::move(after), numbers);
                              further.back().second.push_back(value);
                              return absl::OkStatus();
                            }));
    }
    ways = std::move(further);
  }
  for (const auto &[after, numbers] : ways) {
    ASSIGN_OR_RETURN(Answer holds,
                     AnswerTo(after, terms_.Less(Op::kUnsignedLess, numbers[1],
                                                 numbers[0])));
    if (holds != Answer::kHolds) return holds;
  }
  return Answer::kHolds;
}

absl::btree_set<std::string> FunctionCheck::PlacesBefore(
    const std::string &name) const {
  absl::btree_set<std::string> before;
  std::vector<std::string> open = {name};
  while (!open.empty()) {
    auto found = came_from_.find(open.back());
    open.pop_back();
    if (found == came_from_.end()) continue;
    for (const std::string &place : found->second) {
      if (place != name && before.insert(place).second) open.push_back(place);
    }
  }
  return before;
}

std::vector<std::string> FunctionCheck::EndingAt(const Frame &frame) const {
  auto found = program_.spec().ending.find(std::pair(
      frame.function->name, frame.function->blocks[frame.block].name));
  if (found == program_.spec().ending.end()) return {};
  return found->second;
}

// Only once all ways are known: the last one of a turn may come to any place.
void FunctionCheck::CheckTurnsAreWhole() {
  for (const auto &[name, place] : places_) {
    if (EndingAt(place.frames[kBefore].back()).empty()) continue;
    for (const std::string &other : PlacesBefore(name)) {
      if (!PlacesBefore(other).contains(name)) continue;
      Fail(name, absl::StrCat("not known to end, as a turn stops at ", other));
    }
  }
}

absl::Status FunctionCheck::CheckTurn(const Machine &machine, const Path &path,
                                      const std::string &name) {
  if (at_ != name) return absl::OkStatus();
  for (const std::string &number : EndingAt(machine.frames.back())) {
    ASSIGN_OR_RETURN(const Function *function, FindPredicate(number));
    ASSIGN_OR_RETURN(Answer is_less, IsLess(machine, path, *function));
    if (is_less == Answer::kHolds) continue;
    FailUnproven(name, absl::StrCat(number, " is not less after a turn"),
                 is_less);
  }
  return absl::OkStatus();
}

absl::Status FunctionCheck::AssumeHolds(const Machine &before,
                                        const Function &predicate,
                                        std::vector<TermRef> arguments,
                                        Path &path) {
  size_t known = path.facts.size();
  size_t objects = path.objects.size();
  // On each way: what holds there, and the same with what tells of objects.
  std::vector<std::pair<TermRef, TermRef>> ways;
  RETURN_IF_ERROR(runner_.Ask(
      before, path, predicate, std::move(arguments),
      [&](const Path &after, TermRef value) {
        bool tells = runner_.TellsOfObject(value);
        TermRef all = tells ? terms_.Bool(true) : value;
        for (TermRef fact : std::span(after.facts).subspan(known)) {
          all = terms_.Both(all, fact);
        }
        TermRef more = terms_.Both(all, value);
        for (TermRef object : std::span(after.objects).subspan(objects)) {
          more = terms_.Both(more, object);
        }
        ways.emplace_back(all, more);
        return absl::OkStatus();
      }));
  TermRef any = terms_.Bool(false);
  TermRef any_with_objects = terms_.Bool(false);
  for (const auto &[all, more] : ways) {
    any = terms_.Either(any, all);
    any_with_objects = terms_.Either(any_with_objects, more);
  }
  runner_.Assume(path, any, true);
  if (any_with_objects != any) runner_.Assume(path, any_with_objects, true);
  return absl::OkStatus();
}

absl::StatusOr<bool> FunctionCheck::FollowsIfSaid(const Path &path,
                                                  const Assumed &predicate,
                                                  TermRef value) {
  if (!predicate.follows) return true;
  ASSIGN_OR_RETURN(Answer holds, ProvesAll(path, value));
  if (holds == Answer::kHolds) return true;
  FailUnproven(at_, absl::StrCat(predicate.name, " does not follow"), holds);
  return false;
}

// NOLINTNEXTLINE(misc-no-recursion): a level for each of `predicates`.
absl::Status FunctionCheck::BothWhere(std::span<const Assumed> predicates,
                                      Machine before, Machine now, Path path) {
  // What only follows has no say in which rights may be left.
  if (predicates.empty() || predicates[0].follows) KeepRights(before, path);
  if (predicates.empty()) {
    return Both(std::move(before), std::move(now), std::move(path));
  }
  const Assumed &predicate = predicates[0];
  ASSIGN_OR_RETURN(const Function *function, FindPredicate(predicate.name));
  ASSIGN_OR_RETURN(std::vector<TermRef> given,
                   runner_.ArgumentsOf(before, *function));
  if (runner_.HasProperties() && !predicate.follows) {
    RETURN_IF_ERROR(AssumeHolds(before, *function, std::move(given), path));
    if (predicates.size() == 1) {
      ASSIGN_OR_RETURN(bool may, MayBe(path, "what is assumed"));
      if (!may) return absl::OkStatus();
    }
    return BothWhere(predicates.subspan(1), before, now, std::move(path));
  }
  return runner_.Ask(
      before, std::move(path), *function, std::move(given),
      [&](Path after, TermRef value) -> absl::Status {
        ASSIGN_OR_RETURN(bool follows, FollowsIfSaid(after, predicate, value));
        if (!follows || IsFalse(value)) return absl::OkStatus();
        runner_.Assume(after, value, true);
        return BothWhere(predicates.subspan(1), before, now, std::move(after));
      });
}

std::vector<Assumed> FunctionCheck::AssumedAt(const Machine &before) const {
  const Frame &frame = before.frames.back();
  std::pair at(frame.function->name, frame.function->blocks[frame.block].name);
  const Spec &spec = program_.spec();
  std::vector<Assumed> assumed;
  if (auto found = spec.held.find(at); found != spec.held.end()) {
    for (const std::string &name : found->second) {
      assumed.push_back({.name = name, .follows = false});
    }
  }
  if (auto found = spec.following.find(at); found != spec.following.end()) {
    for (const std::string &name : found->second) {
      assumed.push_back({.name = name, .follows = true});
    }
  }
  return assumed;
}

// Whether the callee is only called as what is proven of it says.
absl::StatusOr<Answer> FunctionCheck::MayCall(
    const Machine &before, const Path &path, const std::string &callee,
    const std::vector<TermRef> &arguments) {
  const Spec &spec = program_.spec();
  if (auto found = spec.required.find(callee); found != spec.required.end()) {
    const Function *function = program_.FindFunction(kBefore, callee);
    for (const std::string &name : found->second) {
      ASSIGN_OR_RETURN(const Function *predicate, FindPredicate(name));
      ASSIGN_OR_RETURN(
          std::vector<TermRef> given,
          Runner::ArgumentsOf(*Known(function), arguments, *predicate));
      ASSIGN_OR_RETURN(Answer holds,
                       Holds(before, path, *predicate, std::move(given)));
      if (holds != Answer::kHolds) return holds;
    }
  }
  auto cases = spec.cases.find(callee);
  if (cases == spec.cases.end()) return Answer::kHolds;
  TermRef any = terms_.Bool(false);
  for (const Case &of_case : cases->second) {
    TermRef all = terms_.Bool(true);
    for (const auto &[parameter, value] : of_case.values) {
      if (parameter >= arguments.size()) return Answer::kFails;
      TermRef argument = arguments[parameter];
      all = terms_.Both(
          all, terms_.Equal(argument, terms_.Constant(argument->width, value)));
    }
    any = terms_.Either(any, all);
  }
  return AnswerTo(path, any);
}

void FunctionCheck::AlignAll() {
  alignment_.clear();
  absl::flat_hash_set<const Function *absl_nonnull> done;
  auto add = [&](const Function *absl_nullable before,
                 const Function *absl_nullable now) {
    if (before == nullptr || now == nullptr || before->blocks.empty() ||
        now->blocks.empty() || !done.insert(before).second) {
      return;
    }
    Pairs pairs = Align(*before, *now);
    std::erase_if(pairs, [&](const auto &pair) {
      return program_.spec().apart.contains(
          std::pair(before->name, before->blocks[pair.first].name));
    });
    alignment_.push_back(
        {.before = &*before, .now = &*now, .pairs = std::move(pairs)});
  };
  add(functions_[kBefore], functions_[kNow]);
  for (const auto &[name, functions] : program_.spec().inlined) {
    add(program_.FindFunction(kBefore, name),
        program_.FindFunction(kNow, name));
  }
}

absl::Status FunctionCheck::Run() {
  AlignAll();
  do {
    restart_ = stopped_ = is_enough_ = false;
    for (auto &stops : stops_) stops.clear();
    for (const Aligned &aligned : alignment_) {
      for (const auto &[a, b] : aligned.pairs) {
        stops_[kBefore][aligned.before].insert(a);
        stops_[kNow][aligned.now].insert(b);
      }
    }
    report_ = {.name = functions_[kBefore]->name};
    if (case_.has_value()) {
      for (const auto &[parameter, value] : case_->values) {
        absl::StrAppend(&report_.name, " with argument ", parameter, " = ",
                        value);
      }
    }
    BeginOf();
    places_.clear();
    open_.clear();
    came_from_.clear();
    begun_.reset();
    called_.clear();
    never_as_assumed_.clear();
    RETURN_IF_ERROR(RunOnce());
  } while (restart_);
  CheckTurnsAreWhole();
  CheckAssumedCanBe();
  CheckComesTo();
  report_.places = static_cast<int>(places_.size()) + 1;
  return absl::OkStatus();
}

absl::Status FunctionCheck::RunOnce() {
  absl::Status begun = Begin();
  while (begun.ok() && !open_.empty() && !restart_ && !IsEnough()) {
    // Places in the order of the program: what comes later waits for the rest.
    auto first = absl::c_min_element(open_, [&](const auto &a, const auto &b) {
      return places_.at(a).order < places_.at(b).order;
    });
    std::string name = std::move(*first);
    open_.erase(first);
    begun = From(name);
  }
  if (stopped_) return absl::OkStatus();
  return SaysUnknown(begun);
}

absl::Status FunctionCheck::SaysUnknown(absl::Status status) {
  // What the tool does not know is no proof, and no error of the run.
  if (absl::IsUnimplemented(status) || absl::IsOutOfRange(status)) {
    Fail(at_, absl::StrCat(status));
    return absl::OkStatus();
  }
  return status;
}

absl::Status FunctionCheck::EndsWay(absl::Status status) {
  // A failure is left, so nothing is proven of a program with such a way.
  return options_.until.empty() ? std::move(status)
                                : SaysUnknown(std::move(status));
}

// Whether two results are given in the same place, if both are there.
bool AreGivenAlike(TypeRef before, TypeRef now) {
  return WidthOf(before) == 0 || WidthOf(now) == 0 ||
         ArePassedAlike(before, now);
}

absl::Status FunctionCheck::Begin() {
  at_ = absl::StrCat(functions_[kBefore]->name, " begins");
  const Function &before = *functions_[kBefore];
  const Function &now = *functions_[kNow];
  if (before.parameters.size() != now.parameters.size()) {
    return UnimplementedErrorBuilder() << "another number of parameters";
  }
  if (before.extension != now.extension ||
      !AreGivenAlike(Known(before.result), Known(now.result)) ||
      !Program::IsPromised(before.promises, now.promises)) {
    return UnimplementedErrorBuilder() << "another type of the result";
  }
  if (!Program::IsPromised(before.attributes, now.attributes)) {
    return UnimplementedErrorBuilder() << "the new version promises more";
  }
  Path path;
  std::vector<TermRef> arguments;
  for (size_t i = 0; i < before.parameters.size(); ++i) {
    int width = WidthOf(Known(before.parameters[i].type));
    if (width == 0 ||
        !ArePassedAlike(Known(before.parameters[i].type),
                        Known(now.parameters[i].type)) ||
        before.parameters[i].extension != now.parameters[i].extension ||
        !Program::IsPromised(before.parameters[i].promises,
                             now.parameters[i].promises)) {
      return UnimplementedErrorBuilder() << "another type of a parameter";
    }
    arguments.push_back(terms_.FreshSymbol(width, before.parameters[i].name));
    runner_.GiveObject(path, arguments.back(), before.parameters[i].promises);
  }
  if (case_.has_value()) {
    for (const auto &[parameter, value] : case_->values) {
      if (parameter >= arguments.size()) {
        return InvalidArgumentErrorBuilder() << "a case of no parameter";
      }
      arguments[parameter] =
          terms_.Constant(arguments[parameter]->width, value);
    }
  }
  TermRef memory = terms_.FreshMemory("memory");
  GiveAll(arguments, memory);
  std::array<std::vector<TermRef>, 2> fields;
  for (auto &of_version : fields) {
    of_version.assign(program_.fields().size(), memory);
  }
  for (size_t i : FieldOrder()) {
    Pair pair =
        AnyField(i, MayDiffer(i) || DifferenceOf(before.name, i) != nullptr,
                 fields[kBefore]);
    fields[kBefore][i] = pair.before;
    fields[kNow][i] = pair.now;
  }
  Machine entered = Runner::Enter(kBefore, before, arguments, memory,
                                  std::move(fields[kBefore]));
  // KeepRights() leaves those that the `requires` lines ask for.
  entered.rights = AnyRights();
  runner_.BeginToAsk(path);
  std::vector<Assumed> required;
  if (auto found = program_.spec().required.find(before.name);
      found != program_.spec().required.end()) {
    for (const std::string &name : found->second) {
      required.push_back({.name = name, .follows = false});
    }
  }
  return BothWhere(
      required, std::move(entered),
      Runner::Enter(kNow, now, arguments, memory, std::move(fields[kNow])),
      std::move(path));
}

void FunctionCheck::GiveAll(std::span<const TermRef> arguments,
                            TermRef memory) {
  if (!runner_.HasProperties()) return;
  for (TermRef argument : arguments) terms_.Give(argument);
  terms_.Give(memory);
  memory_at_entry_ = memory;
  terms_.Begin(0);
}

bool FunctionCheck::KeepsMemory(TermRef memory) const {
  while (memory != memory_at_entry_) {
    if (memory->arguments.empty() ||
        VariableOf(memory->arguments[1]) == nullptr) {
      return false;
    }
    memory = memory->arguments[0];
  }
  return true;
}

std::vector<TermRef> FunctionCheck::VariablesOf(
    std::span<const Frame> frames) const {
  std::vector<TermRef> variables;
  for (const Frame &frame : frames) {
    for (const std::string &name : program_.Escaping(*frame.function)) {
      auto found = frame.registers.find(name);
      if (found != frame.registers.end()) variables.push_back(found->second);
    }
  }
  return variables;
}

bool FunctionCheck::IsOfGiven(TermRef fact) const {
  absl::flat_hash_set<TermRef> seen;
  std::vector<TermRef> open = {fact};
  while (!open.empty()) {
    TermRef at = open.back();
    open.pop_back();
    if (!seen.insert(at).second || terms_.IsGiven(at)) continue;
    if (at->op == Op::kSymbol || at->op == Op::kAnyMemory) return false;
    open.insert(open.end(), at->arguments.begin(), at->arguments.end());
  }
  return true;
}

std::vector<KeptWord> FunctionCheck::KeptWords(const Machine &machine) {
  // chosen: more than most structs have, and few of an array.
  constexpr uint64_t kMost = 256;
  constexpr uint64_t kWord = kAddress / kByte;
  std::vector<KeptWord> kept;
  for (TermRef variable : VariablesOf(machine.frames)) {
    uint64_t size = std::min(ExtentOf(variable).value_or(Extent{}).size, kMost);
    for (uint64_t i = 0; i + kWord <= size; i += kWord) {
      TermRef address = terms_.AddConstant(variable, i);
      TermRef value =
          runner_.LoadBeforeCalls(machine.memory, address, kAddress);
      if (runner_.IsClosed(value)) {
        kept.push_back({.address = address, .value = value});
      }
    }
  }
  return kept;
}

bool FunctionCheck::KeepAsAtEntry(Place &place, const Machine &machine,
                                  const Path &path, bool is_new) {
  if (!runner_.HasProperties()) return false;
  bool keeps_memory = KeepsMemory(machine.memory);
  if (is_new) {
    place.keeps_memory = keeps_memory;
    place.kept_words = KeptWords(machine);
    for (std::span<const TermRef> facts :
         {std::span(path.facts), std::span(path.objects)}) {
      absl::c_copy_if(facts, std::back_inserter(place.given_facts),
                      [this](TermRef fact) { return IsOfGiven(fact); });
    }
    return false;
  }
  size_t changed = std::erase_if(place.kept_words, [&](const KeptWord &word) {
    return runner_.LoadBeforeCalls(machine.memory, word.address, kAddress) !=
           word.value;
  });
  changed += std::erase_if(place.given_facts, [&](TermRef fact) {
    return !absl::c_linear_search(path.facts, fact) &&
           !absl::c_linear_search(path.objects, fact);
  });
  bool is_less = changed > 0 || (place.keeps_memory && !keeps_memory);
  place.keeps_memory = place.keeps_memory && keeps_memory;
  return is_less;
}

TermRef FunctionCheck::WithUnset(
    TermRef memory, TermRef variable, const std::vector<bool> &unset,
    absl::optional_ref<const absl::btree_set<TermRef>> held) {
  for (size_t i = 0; i < unset.size();) {
    size_t end = i;
    while (end < unset.size() && unset[end] == unset[i]) ++end;
    if (unset[i]) {
      TermRef any = terms_.FreshMemory(kPerhapsUndefined);
      if (held.has_value()) terms_.KnowsOnly(any, *held);
      memory = terms_.Copy(memory, terms_.AddConstant(variable, i), any,
                           terms_.Constant(kAddress, 0),
                           terms_.Constant(kAddress, end - i));
    }
    i = end;
  }
  return memory;
}

Path FunctionCheck::PathAt(const Place &place) {
  Path path;
  for (TermRef fact : place.given_facts) runner_.Assume(path, fact, true);
  return path;
}

TermRef FunctionCheck::MemoryAt(const Place &place) {
  if (!runner_.HasProperties()) return terms_.FreshMemory("memory");
  auto any_memory = [&](std::string_view name) {
    TermRef any = terms_.FreshMemory(name);
    HasOnly(terms_, any, place.held);
    return any;
  };
  TermRef memory = place.keeps_memory ? Known(memory_at_entry_)
                                      : any_memory(place.memory_may_be_unset
                                                       ? kPerhapsUndefined
                                                       : "memory");
  TermRef zero = terms_.Constant(kAddress, 0);
  for (TermRef variable : VariablesOf(place.frames[kBefore])) {
    const std::vector<bool> &unset = place.unset_bytes.at(variable);
    if (place.keeps_memory) {
      memory = terms_.Copy(memory, variable, any_memory(variable->name), zero,
                           terms_.Constant(kAddress, unset.size()));
    }
    memory = WithUnset(memory, variable, unset, place.held);
  }
  for (const KeptWord &word : place.kept_words) {
    memory = terms_.Store(memory, word.address, word.value);
  }
  return memory;
}

// Whether `name` is the address of a variable, which is always the same.
bool IsVariable(const Program &program, const Frame &frame,
                const std::string &name) {
  return frame.variables.contains(name) ||
         program.Escaping(*frame.function).contains(name);
}

std::vector<Slot> FunctionCheck::Slots(const Machine &machine) {
  std::vector<Slot> slots;
  for (size_t i = 0; i < machine.frames.size(); ++i) {
    const Frame &frame = machine.frames[i];
    absl::flat_hash_map<std::string_view, std::string> phis;
    const std::vector<Instruction> &here =
        frame.function->blocks[frame.block].instructions;
    for (size_t j = 0; here[j].code == Code::kPhi; ++j) {
      phis.emplace(here[j].result, absl::StrCat("phi ", j));
    }
    for (const auto &[name, value] : frame.registers) {
      if (IsVariable(program_, frame, name)) continue;
      auto phi = phis.find(name);
      slots.push_back({.frame = i,
                       .name = name,
                       .width = value->width,
                       .alias = phi == phis.end() ? name : phi->second});
    }
    for (const auto &[name, variable] : frame.variables) {
      Slot slot = {.frame = i, .name = name, .is_variable = true};
      if (IsScalar(variable.type)) {
        slot.width = static_cast<int>(SizeOf(variable.type)) * kByte;
        slots.push_back(slot);
        continue;
      }
      if (!IsOfNumbers(variable.type)) {
        slots.push_back(slot);
        continue;
      }
      for (size_t j = 0; j < variable.type->members.size(); ++j) {
        slot.width =
            static_cast<int>(SizeOf(variable.type->members[j])) * kByte;
        slot.offset = OffsetOf(variable.type, j);
        slot.field = program_.FieldOf(machine.version, variable.type, j);
        if (slot.field.has_value() &&
            program_.fields()[*slot.field].field.values.empty()) {
          slot.field.reset();
        }
        slots.push_back(slot);
      }
    }
  }
  return slots;
}

TermRef FunctionCheck::Read(const Machine &machine, const Slot &slot) {
  const Frame &frame = machine.frames[slot.frame];
  if (!slot.is_variable) return frame.registers.at(slot.name);
  TermRef content = frame.variables.at(slot.name).content;
  if (slot.width == 0) return content;
  return terms_.Load(content, terms_.Constant(kAddress, slot.offset),
                     slot.width);
}

// The names of the memories and numbers that nothing has set, in `term`.
// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as terms are in terms.
void Undefined(TermRef term, absl::flat_hash_set<TermRef> &seen,
               std::vector<TermRef> &found) {
  if (!seen.insert(term).second) return;
  if ((term->op == Op::kAnyMemory || term->op == Op::kSymbol) &&
      term->name.starts_with(kUndefined)) {
    found.push_back(term);
  }
  for (TermRef argument : term->arguments) Undefined(argument, seen, found);
}

// Whether nothing goes this way. Proves gives up early on that, since it is
// asked at many places. Where a property returns false it decides the proof.
absl::StatusOr<Answer> FunctionCheck::AskIfNever(const Path &path) {
  return solver_.Ask(
      Question(path.facts, terms_.Bool(false), program_.tables()),
      Effort::kLong);
}

absl::StatusOr<bool> FunctionCheck::MayBe(const Path &path,
                                          std::string_view what,
                                          const Path *absl_nullable without) {
  Path known = path;
  known.facts.insert(known.facts.end(), path.objects.begin(),
                     path.objects.end());
  ASSIGN_OR_RETURN(Answer answer, AskIfNever(known));
  if (answer == Answer::kFails) return true;
  // Where nothing is known to come here, nothing is known to be wrong here.
  Answer never_comes = Answer::kFails;
  if (without != nullptr) {
    ASSIGN_OR_RETURN(never_comes, AskIfNever(*without));
    if (never_comes == Answer::kHolds) return false;
  }
  bool is_judged = answer == Answer::kHolds && never_comes == Answer::kFails;
  FailUnproven(at_,
               absl::StrCat(what, answer == Answer::kHolds
                                      ? " can't all be true"
                                      : " is not known to be possible"),
               is_judged ? Answer::kFails : Answer::kUnknown);
  return false;
}

absl::StatusOr<Answer> FunctionCheck::SameNumber(const Path &path,
                                                 TermRef before, TermRef now) {
  TermRef is_same = terms_.Equal(before, now);
  ASSIGN_OR_RETURN(Answer same, ProvesAll(path, is_same));
  if (same == Answer::kHolds || !runner_.HasProperties() || !IsFalse(is_same)) {
    return same;
  }
  return AskIfNever(path);
}

absl::StatusOr<Answer> FunctionCheck::SameValue(
    const Path &path, TermRef before, TermRef now,
    absl::flat_hash_map<TermRef, TermRef> &chosen) {
  if (before->width != now->width) return Answer::kFails;
  if (before != now) {
    TermRef source = before->op == Op::kLoad ? before->arguments[0] : before;
    if (source->name.starts_with(kUndefined)) {
      auto [found, is_new] = chosen.emplace(source, now);
      return is_new || found->second == now ? Answer::kHolds : Answer::kFails;
    }
    ASSIGN_OR_RETURN(Answer same, SameNumber(path, before, now));
    if (same != Answer::kHolds) return same;
  }
  std::vector<TermRef> undefined;
  absl::flat_hash_set<TermRef> seen;
  Undefined(before, seen, undefined);
  for (TermRef source : undefined) {
    if (chosen.emplace(source, source).first->second != source) {
      return Answer::kFails;
    }
  }
  return Answer::kHolds;
}

std::vector<TermRef> FunctionCheck::NumbersOf(TermRef value) const {
  if (runner_.IsClosed(value)) return {value};
  auto found = one_of_.find(value);
  return found == one_of_.end() ? std::vector<TermRef>() : found->second;
}

void FunctionCheck::FindSame(Place &place, size_t field,
                             const std::array<Machine, 2> &machines) {
  int cell = program_.fields()[field].cell;
  absl::flat_hash_set<TermRef> seen;
  for (const Slot &slot : Slots(machines[kBefore])) {
    if (slot.width != kAddress) continue;
    TermRef at = Read(machines[kBefore], slot);
    if (runner_.IsClosed(at) || !seen.insert(at).second) continue;
    if (terms_.Load(machines[kBefore].fields[field], at, cell) ==
        terms_.Load(machines[kNow].fields[field], at, cell)) {
      place.field_facts.push_back({.field = field, .struct_at = slot});
    }
  }
}

bool FunctionCheck::KeepSame(Place &place, size_t field,
                             const std::array<Machine, 2> &machines) {
  int cell = program_.fields()[field].cell;
  return std::erase_if(place.field_facts, [&](const FieldFact &fact) {
           if (fact.field != field) return false;
           TermRef at = Read(machines[kBefore], fact.struct_at);
           return terms_.Load(machines[kBefore].fields[field], at, cell) !=
                  terms_.Load(machines[kNow].fields[field], at, cell);
         }) > 0;
}

std::vector<FieldFact> FunctionCheck::FindFieldFacts(const Machine &machine,
                                                     const Path &path) {
  std::vector<FieldFact> facts;
  std::vector<Slot> slots = Slots(machine);
  absl::flat_hash_map<TermRef, Slot> by_value;
  for (const Slot &slot : slots) {
    if (slot.width == 0) continue;
    TermRef value = Read(machine, slot);
    if (!runner_.IsClosed(value)) by_value.try_emplace(value, slot);
  }
  for (size_t i = 0; i < program_.fields().size(); ++i) {
    const FieldMemory &field = program_.fields()[i];
    if (MayDiffer(i) || !field.field.values.empty() ||
        field.guard.has_value()) {
      continue;
    }
    for (const Slot &slot : slots) {
      if (slot.width != kAddress) continue;
      TermRef at = Read(machine, slot);
      auto first = by_value.find(at);
      if (first == by_value.end() || first->second != slot) continue;
      TermRef value = terms_.Load(machine.fields[i], at, field.cell);
      if (auto number = path.numbers.find(value);
          number != path.numbers.end()) {
        value = number->second;
      }
      if (std::vector<TermRef> numbers = NumbersOf(value); !numbers.empty()) {
        facts.push_back(
            {.field = i, .struct_at = slot, .closed = std::move(numbers)});
      } else if (auto same = by_value.find(value); same != by_value.end()) {
        facts.push_back({.field = i, .struct_at = slot, .value = same->second});
      }
    }
  }
  return facts;
}

std::string FunctionCheck::Counts(const Machine &before) {
  std::string counts;
  if (!case_.has_value()) return counts;
  for (const std::string &name : case_->each) {
    auto variable = before.frames[0].variables.find(name);
    if (variable == before.frames[0].variables.end() ||
        !IsScalar(variable->second.type)) {
      continue;
    }
    TermRef value =
        terms_.Load(variable->second.content, terms_.Constant(kAddress, 0),
                    static_cast<int>(SizeOf(variable->second.type)) * kByte);
    if (IsConstant(value)) {
      absl::StrAppend(&counts, " ", name, " = ", value->value);
    }
  }
  return counts;
}

absl::btree_set<std::pair<std::string, Slot>> FunctionCheck::StructsOf(
    const Machine &machine, const Path &path) {
  absl::btree_set<std::pair<std::string, Slot>> structs;
  for (const Slot &slot : Slots(machine)) {
    if (slot.width != kAddress) continue;
    TermRef address = Read(machine, slot);
    if (runner_.IsClosed(address)) continue;
    for (const auto &[type, at] : path.structs) {
      if (at == address) structs.emplace(type, slot);
    }
  }
  return structs;
}

size_t FunctionCheck::OrderOf(const Function &function, size_t block) {
  auto [found, is_new] = order_.try_emplace(&function);
  if (is_new) found->second = Order(function);
  return static_cast<size_t>(absl::c_find(found->second, block) -
                             found->second.begin());
}

bool FunctionCheck::AddUnsetBytes(Place &place, const Machine &machine) {
  bool is_more = false;
  for (TermRef variable : VariablesOf(machine.frames)) {
    std::vector<bool> now = UnsetBytes(terms_, machine.memory, variable);
    std::vector<bool> &known = place.unset_bytes[variable];
    known.resize(now.size());
    for (size_t i = 0; i < now.size(); ++i) {
      if (!now[i] || known[i]) continue;
      known[i] = is_more = true;
    }
  }
  return is_more;
}

// Whether `held` is more, with those in `value`.
bool AddHeld(const Terms &terms, Held &held, TermRef value) {
  if (!held.has_value()) return false;
  Held more = terms.VariablesIn(std::span(&value, 1));
  if (!more.has_value()) {
    held.reset();
    return true;
  }
  size_t count = held->size();
  held->insert(more->begin(), more->end());
  return held->size() > count;
}

bool FunctionCheck::AddHeldAt(Place &place, const Machine &machine) {
  bool is_more = AddHeld(terms_, place.held, machine.memory);
  for (const Slot &slot : Slots(machine)) {
    Held &held = place.held_by.try_emplace(slot, std::in_place).first->second;
    if (AddHeld(terms_, held, Read(machine, slot))) is_more = true;
  }
  return is_more;
}

bool FunctionCheck::AddObjects(Place &place, const Machine &machine) {
  bool is_more = false;
  if (machine.may_have_freed && !place.may_have_freed) {
    place.may_have_freed = is_more = true;
  }
  if (machine.made_by != 0 && !place.may_have_made) {
    place.may_have_made = is_more = true;
  }
  size_t count = place.gone.size();
  place.gone.insert(machine.gone.begin(), machine.gone.end());
  return is_more || place.gone.size() > count;
}

bool FunctionCheck::AddUnset(Place &place, const Machine &machine) {
  if (program_.spec().proved.empty()) return false;
  bool is_more = false;
  for (const Slot &slot : Slots(machine)) {
    TermRef value = Read(machine, slot);
    Unset unset = slot.width == 0 ? UnsetOfMemory(terms_, value)
                                  : FindUnset(terms_, value);
    if (unset != Unset::kNo && place.unset.insert(slot).second) is_more = true;
  }
  if (!place.memory_may_be_unset && MayGiveUnset(terms_, machine.memory)) {
    place.memory_may_be_unset = is_more = true;
  }
  if (AddUnsetBytes(place, machine)) is_more = true;
  if (AddHeldAt(place, machine)) is_more = true;
  if (AddObjects(place, machine)) is_more = true;
  return is_more;
}

absl::Status FunctionCheck::KeepRead(Machine &machine) {
  Frame &frame = machine.frames.back();
  absl::btree_set<std::string> live =
      runner_.Live(*frame.function, frame.block);
  for (const Instruction &instruction :
       frame.function->blocks[frame.block].instructions) {
    if (instruction.code == Code::kPhi) live.insert(instruction.result);
  }
  absl::erase_if(frame.registers, [&](const auto &entry) {
    return !live.contains(entry.first) &&
           !IsVariable(program_, frame, entry.first);
  });
  for (Frame &each : machine.frames) {
    absl::erase_if(each.registers, [&](const auto &entry) {
      return &each != &frame && runner_.IsOfField(entry.second) &&
             !IsReadAfter(each, entry.first);
    });
    if (absl::c_any_of(each.registers, [&](const auto &entry) {
          return runner_.IsOfField(entry.second);
        })) {
      return UnimplementedErrorBuilder()
             << "the address of a field goes further";
    }
    if (&each != &frame) runner_.KeepLive(each);
  }
  return absl::OkStatus();
}

absl::Status FunctionCheck::Arrive(const Machine &before, const Machine &now,
                                   const Path &path, const std::string &name) {
  std::array machines = {before, now};
  for (Machine &machine : machines) RETURN_IF_ERROR(KeepRead(machine));
  ASSIGN_OR_RETURN(Answer same_memory, SameEffects(path, before, now));
  if (same_memory != Answer::kHolds) {
    FailUnproven(name, "the memory differs", same_memory);
    return absl::OkStatus();
  }
  const Frame &last = before.frames.back();
  report_.stops.emplace(last.function->name,
                        last.function->blocks[last.block].name);
  // As the proof goes on from here with what is left in them.
  const Machine &left = machines[kBefore];
  runner_.BeginToAsk(path);
  for (const Assumed &predicate : AssumedAt(left)) {
    if (predicate.follows) continue;
    ASSIGN_OR_RETURN(const Function *function, FindPredicate(predicate.name));
    ASSIGN_OR_RETURN(std::vector<TermRef> given,
                     runner_.ArgumentsOf(left, *function));
    ASSIGN_OR_RETURN(Answer holds,
                     Holds(left, path, *function, std::move(given)));
    if (holds != Answer::kHolds) {
      FailUnproven(name,
                   absl::StrCat(predicate.name, " does not hold, from ", at_),
                   holds);
      return absl::OkStatus();
    }
  }
  RETURN_IF_ERROR(AreUsed(left, path, runner_.EndAsking(), name));
  came_from_[name].insert(at_);
  RETURN_IF_ERROR(CheckTurn(left, path, name));
  auto [found, is_new] = places_.try_emplace(name);
  Place &place = found->second;
  absl::flat_hash_map<TermRef, TermRef> chosen;
  bool weaker = is_new;
  bool keeps_less = KeepAsAtEntry(place, before, path, is_new);
  if (is_new) {
    place.frames = {machines[kBefore].frames, machines[kNow].frames};
    place.any.resize(program_.fields().size());
    for (const Frame &frame : before.frames) {
      place.order.push_back(OrderOf(*frame.function, frame.block));
    }
    std::vector<Slot> old_slots = Slots(machines[kBefore]);
    for (const Slot &slot : old_slots) {
      TermRef value = Read(machines[kBefore], slot);
      if (runner_.IsClosed(value)) {
        place.facts.push_back({.before = slot, .closed = value});
      }
    }
    for (const Slot &slot : Slots(machines[kNow])) {
      TermRef value = Read(machines[kNow], slot);
      if (runner_.IsClosed(value)) {
        place.facts.push_back({.now = slot, .closed = value});
      }
      for (const Slot &old_slot : old_slots) {
        if (old_slot.width != slot.width) continue;
        TermRef old_value = Read(machines[kBefore], old_slot);
        bool is_named = IsNamed(old_slot, slot);
        if (slot.field.has_value() || old_slot.field.has_value()) {
          if (!is_named) continue;
          ASSIGN_OR_RETURN(
              bool may,
              Proves(path, MayStandFor(*slot.field, old_value, value)));
          if (may) place.facts.push_back({.before = old_slot, .now = slot});
          continue;
        }
        // Two constants say little, unless the variable has a new name.
        bool same = old_value == value &&
                    (!runner_.IsClosed(value) ||
                     (IsMissingIn(now, old_slot) && IsMissingIn(before, slot)));
        if (is_named) {
          ASSIGN_OR_RETURN(Answer is_same,
                           SameValue(path, old_value, value, chosen));
          same = is_same == Answer::kHolds;
        }
        if (same) place.facts.push_back({.before = old_slot, .now = slot});
      }
    }
    // What nobody has set in the old version may be any one number: that of the
    // same name, first of all.
    std::ranges::stable_partition(place.facts, [](const Fact &fact) {
      return fact.closed == nullptr && IsNamed(*fact.before, *fact.now);
    });
    place.field_facts = FindFieldFacts(machines[kBefore], path);
    place.structs = StructsOf(machines[kBefore], path);
  } else {
    auto structs = StructsOf(machines[kBefore], path);
    size_t gone = absl::erase_if(place.structs, [&](const auto &entry) {
      return !structs.contains(entry);
    });
    size_t count = place.facts.size();
    std::vector<Fact> kept;
    for (Fact &fact : place.facts) {
      TermRef a = fact.before.has_value()
                      ? Read(machines[kBefore], *fact.before)
                      : Known(fact.closed);
      TermRef b = fact.now.has_value() ? Read(machines[kNow], *fact.now)
                                       : Known(fact.closed);
      bool holds = a == b;
      if (fact.closed == nullptr && fact.now->field.has_value()) {
        ASSIGN_OR_RETURN(holds,
                         Proves(path, MayStandFor(*fact.now->field, a, b)));
      } else if (fact.closed == nullptr) {
        ASSIGN_OR_RETURN(Answer is_same, SameValue(path, a, b, chosen));
        holds = is_same == Answer::kHolds;
      }
      if (holds) kept.push_back(std::move(fact));
    }
    weaker = kept.size() != count || gone > 0 || keeps_less;
    place.facts = std::move(kept);
    std::vector<FieldFact> kept_of_fields;
    for (FieldFact &fact : place.field_facts) {
      if (place.any[fact.field]) {
        kept_of_fields.push_back(std::move(fact));
        continue;
      }
      const Machine &machine = machines[kBefore];
      int cell = program_.fields()[fact.field].cell;
      TermRef value = terms_.Load(machine.fields[fact.field],
                                  Read(machine, fact.struct_at), cell);
      TermRef wanted = terms_.Bool(false);
      if (fact.value.has_value()) {
        wanted = terms_.Equal(value, Read(machine, *fact.value));
      }
      for (TermRef closed : fact.closed) {
        wanted = terms_.Either(wanted, terms_.Equal(value, closed));
      }
      ASSIGN_OR_RETURN(bool holds, Proves(path, wanted));
      // chosen: a field that says where a program is has few numbers at a
      // place.
      constexpr size_t kMostNumbers = 4;
      std::vector<TermRef> numbers = NumbersOf(value);
      if (!holds && !fact.value.has_value() && !numbers.empty()) {
        for (TermRef number : numbers) {
          if (!absl::c_linear_search(fact.closed, number)) {
            fact.closed.push_back(number);
          }
        }
        holds = fact.closed.size() <= kMostNumbers;
        weaker = true;
      }
      if (holds) {
        kept_of_fields.push_back(std::move(fact));
      } else {
        weaker = true;
      }
    }
    place.field_facts = std::move(kept_of_fields);
  }
  weaker = AddUnset(place, left) || weaker;
  for (size_t i = 0; i < place.any.size(); ++i) {
    if (place.any[i]) {
      weaker = KeepSame(place, i, machines) || weaker;
      continue;
    }
    Answer same = Answer::kFails;
    if (!MayDiffer(i)) {
      ASSIGN_OR_RETURN(same, SameField(path, i, before.fields, now.fields));
    }
    if (same != Answer::kHolds) {
      place.any[i] = true;
      weaker = true;
      std::erase_if(place.field_facts,
                    [i](const FieldFact &fact) { return fact.field == i; });
      if (!MayDiffer(i)) FindSame(place, i, machines);
    }
  }
  if (weaker && !absl::c_linear_search(open_, name)) open_.push_back(name);
  return absl::OkStatus();
}

std::string FunctionCheck::HintOf(const Place &place, const Slot &slot,
                                  Version version) {
  // Not certain, as another way here may have set it.
  if (place.unset.contains(slot)) return std::string(kPerhapsUndefined);
  return absl::StrCat(slot.name, "@", version == kBefore ? "old" : "new");
}

TermRef FunctionCheck::AnyAt(const Place &place, const Slot &slot,
                             Version version) {
  std::string hint = HintOf(place, slot, version);
  TermRef value = slot.width == 0 ? terms_.FreshMemory(hint)
                                  : terms_.FreshSymbol(slot.width, hint);
  if (auto held = place.held_by.find(slot); held != place.held_by.end()) {
    HasOnly(terms_, value, held->second);
  }
  return value;
}

absl::Status FunctionCheck::From(const std::string &name) {
  at_ = name;
  const Place &place = places_.at(name);
  Path path = PathAt(place);
  TermRef memory = MemoryAt(place);
  uint64_t made_by = MadeBy(place);
  runner_.KeepWholes(path, made_by);
  std::array<Machine, 2> machines = {
      Machine{.version = kBefore,
              .frames = place.frames[kBefore],
              .memory = memory,
              .gone = place.gone,
              .may_have_freed = place.may_have_freed,
              .made_by = made_by,
              .rights = AnyRights()},
      Machine{.version = kNow,
              .frames = place.frames[kNow],
              .memory = memory,
              .made_by = made_by}};
  // A volatile load from here on is none of those before, of which the facts
  // may tell.
  machines[kBefore].uses = machines[kNow].uses =
      terms_.FreshSymbol(kAddress, "volatile uses");
  machines[kBefore].been_in = InAt(place);
  auto write = [&](Machine &machine, const Slot &slot, TermRef value) {
    Frame &frame = machine.frames[slot.frame];
    if (!slot.is_variable) {
      frame.registers.insert_or_assign(slot.name, value);
      return;
    }
    TermRef &content = frame.variables.at(slot.name).content;
    content = slot.width == 0
                  ? value
                  : terms_.Store(slot.offset == 0 ? terms_.AnyMemory("nothing")
                                                  : content,
                                 terms_.Constant(kAddress, slot.offset), value);
  };
  // What facts say is equal has one value, a constant if one is among it.
  using Where = std::pair<Version, Slot>;
  absl::btree_map<Where, Where> same;
  absl::btree_map<Where, const Term *> value_of;
  auto first_of = [&](Where slot) {
    for (;;) {
      auto next = same.find(slot);
      if (next == same.end()) return slot;
      slot = next->second;
    }
  };
  for (const Fact &fact : place.facts) {
    if (fact.closed != nullptr || Known(fact.now).field.has_value()) continue;
    Where before = first_of({kBefore, Known(fact.before)});
    Where now = first_of({kNow, Known(fact.now)});
    if (before != now) same.emplace(now, before);
  }
  for (const Fact &fact : place.facts) {
    if (fact.closed == nullptr) continue;
    value_of[first_of(fact.before.has_value() ? Where(kBefore, *fact.before)
                                              : Where(kNow, Known(fact.now)))] =
        fact.closed;
  }
  for (Machine &machine : machines) {
    for (const Slot &slot : Slots(machine)) {
      const Term *&value = value_of[first_of({machine.version, slot})];
      if (value == nullptr) {
        // Such an address would be one of the memory.
        if (!slot.is_variable &&
            runner_
                .FindLocal(machine.frames[slot.frame].registers.at(slot.name))
                .has_value()) {
          return UnimplementedErrorBuilder()
                 << "the address of a part of a variable goes further";
        }
        value = AnyAt(place, slot, machine.version);
      }
      write(machine, slot, value);
    }
  }
  for (const Fact &fact : place.facts) {
    if (fact.closed != nullptr || !Known(fact.now).field.has_value()) continue;
    runner_.Assume(path,
                   MayStandFor(Known(Known(fact.now).field),
                               Read(machines[kBefore], Known(fact.before)),
                               Read(machines[kNow], Known(fact.now))),
                   true);
  }
  terms_.Begin(place.frames[kBefore].size() - 1);
  for (const auto &[type, slot] : place.structs) {
    path.structs.emplace(type, Read(machines[kBefore], slot));
  }
  for (Machine &machine : machines) {
    machine.fields.assign(place.any.size(), memory);
  }
  for (size_t i : FieldOrder()) {
    Pair pair = AnyField(i, place.any[i], machines[kBefore].fields);
    // What is known of it is written to it.
    for (const FieldFact &fact : place.field_facts) {
      if (fact.field != i) continue;
      const Machine &machine = machines[kBefore];
      const Term *value = nullptr;
      if (place.any[i]) {
        value = terms_.FreshSymbol(program_.fields()[i].cell, "same");
        TermRef address = Read(machine, fact.struct_at);
        pair.before = terms_.Store(pair.before, address, value);
        pair.now = terms_.Store(pair.now, address, value);
        continue;
      }
      if (fact.value.has_value()) {
        value = Read(machine, *fact.value);
      } else if (fact.closed.size() == 1) {
        value = fact.closed[0];
      } else {
        value = terms_.FreshSymbol(program_.fields()[i].cell, "one of");
        TermRef one = terms_.Bool(false);
        for (TermRef closed : fact.closed) {
          one = terms_.Either(one, terms_.Equal(value, closed));
        }
        runner_.Assume(path, one, true);
        one_of_.emplace(value, fact.closed);
      }
      pair.before = pair.now =
          terms_.Store(pair.before, Read(machine, fact.struct_at), value);
    }
    runner_.Keeps(pair.before);
    runner_.Keeps(pair.now);
    machines[kBefore].fields[i] = pair.before;
    machines[kNow].fields[i] = pair.now;
  }
  std::vector<Assumed> assumed = AssumedAt(machines[kBefore]);
  begun_ = machines[kBefore];
  runner_.BeginToAsk(path);
  return BothWhere(assumed, std::move(machines[kBefore]),
                   std::move(machines[kNow]), std::move(path));
}

absl::Status FunctionCheck::Both(Machine before, Machine now, Path path) {
  return EndsWay(runner_.Run(
      std::move(before), std::move(path),
      [&](Machine old_machine, Path old_path, Event old_event) -> absl::Status {
        if (restart_) return absl::OkStatus();
        // The old version is taken to be defined, whatever it is given.
        if (old_event.kind == Event::Kind::kImpossible) return absl::OkStatus();
        RETURN_IF_ERROR(runner_.KeepsLimits(old_machine, old_path));
        return runner_.Run(
            now, std::move(old_path),
            [&](Machine new_machine, Path new_path,
                const Event &event) -> absl::Status {
              if (restart_) return absl::OkStatus();
              RETURN_IF_ERROR(runner_.KeepsLimits(new_machine, new_path));
              ++report_.paths;
              return Meet(old_machine, old_event, std::move(new_machine),
                          std::move(new_path), event);
            });
      }));
}

// The function and block of an event that is a place.
using Stops = std::pair<const Function *absl_nullable, size_t>;
Stops StopOf(const Machine &machine, const Event &event) {
  if (event.kind != Event::Kind::kPlace) return {nullptr, 0};
  return {machine.frames.back().function, machine.frames.back().block};
}

absl::Status FunctionCheck::Meet(const Machine &before, const Event &old_event,
                                 Machine now, Path path, const Event &event) {
  auto differ = [&](std::string_view why) -> absl::Status {
    ASSIGN_OR_RETURN(Answer never, AnswerTo(path, terms_.Bool(false)));
    if (never != Answer::kHolds) {
      FailUnproven(
          at_,
          absl::StrCat(why, ": the old one is at ", Runner::Place(before),
                       ", the new one at ", Runner::Place(now)),
          never);
    }
    return absl::OkStatus();
  };
  auto is_pair = [&] {
    const Frame &old_frame = before.frames.back();
    const Frame &frame = now.frames.back();
    return absl::c_any_of(alignment_, [&](const Aligned &aligned) {
      return aligned.before == old_frame.function &&
             aligned.now == frame.function &&
             absl::c_linear_search(aligned.pairs,
                                   std::pair(old_frame.block, frame.block));
    });
  };
  if (old_event.kind == Event::Kind::kPlace &&
      event.kind == Event::Kind::kPlace && is_pair()) {
    return Arrive(
        before, now, path,
        absl::StrCat(old_event.place, " | ", event.place, Counts(before)));
  }
  if (old_event.kind == Event::Kind::kPlace ||
      event.kind == Event::Kind::kPlace) {
    // The two do not stand for one another here: do without those places.
    Stops old_stop = StopOf(before, old_event);
    Stops new_stop = StopOf(now, event);
    for (Aligned &aligned : alignment_) {
      // Of two in one function the other may be the next place of both.
      auto wrong = absl::c_find_if(aligned.pairs, [&](const auto &pair) {
        return (aligned.before == old_stop.first &&
                pair.first == old_stop.second) ||
               (aligned.now == new_stop.first &&
                pair.second == new_stop.second);
      });
      if (wrong == aligned.pairs.end()) continue;
      aligned.pairs.erase(wrong);
      restart_ = true;
    }
    return absl::OkStatus();
  }
  if (old_event.kind != event.kind) return differ("they do other things");
  if (event.kind == Event::Kind::kReturn) {
    return ReturnBoth(before, old_event, now, path, event);
  }
  return CallBoth(before, old_event, std::move(now), std::move(path), event);
}

absl::Status FunctionCheck::KnowsWhatIsCalled(const std::string &callee,
                                              std::string_view place) const {
  // Of a program that is compared all is read.
  const auto &unread = program_.ModuleOf(kBefore).unread;
  if (program_.fields().empty() || unread.empty()) return absl::OkStatus();
  for (const std::string &name : program_.CalledThroughPointers(kBefore)) {
    auto found = unread.find(name);
    if (found == unread.end()) continue;
    return UnimplementedErrorBuilder()
           << place << " calls " << callee << ", which may call " << name
           << ", which can't be read: " << found->second;
  }
  return absl::OkStatus();
}

absl::Status FunctionCheck::PassFields(Machine &before, Machine &now,
                                       const Path &path,
                                       const std::string &callee,
                                       const std::string &place) {
  std::array access = {program_.FindAccess(kBefore, callee),
                       program_.FindAccess(kNow, callee)};
  // One that is not part of the programs, or not known, knows no field but
  // through what it may call.
  bool is_known = access[kBefore] != nullptr && access[kNow] != nullptr;
  if (!is_known) {
    RETURN_IF_ERROR(KnowsWhatIsCalled(callee, place));
    access = {&program_.AccessOfUnknown(kBefore),
              &program_.AccessOfUnknown(kNow)};
  }
  auto may_leave = [&](size_t field) {
    if (is_known) return DifferenceOf(callee, field) != nullptr;
    return absl::c_any_of(program_.pointed_to(), [&](const std::string &name) {
      return DifferenceOf(name, field) != nullptr;
    });
  };
  auto writes = [&](size_t field) {
    return access[kBefore]->writes.contains(field) ||
           access[kNow]->writes.contains(field);
  };
  std::array fields = {before.fields, now.fields};
  for (size_t i : FieldOrder()) {
    const std::optional<size_t> &guard = program_.fields()[i].guard;
    bool written = writes(i) || (guard.has_value() && writes(*guard));
    bool may = MayDiffer(i) || may_leave(i);
    bool is_read =
        access[kBefore]->reads.contains(i) || access[kNow]->reads.contains(i);
    if (!written && !is_read) continue;
    if (!may) {
      ASSIGN_OR_RETURN(Answer same,
                       SameField(path, i, fields[kBefore], fields[kNow]));
      if (same != Answer::kHolds) {
        FailUnproven(place,
                     absl::StrCat(program_.fields()[i].name,
                                  " differs at a call of ", callee),
                     same);
      }
    }
    if (!written) continue;
    Pair pair = AnyField(i, may, before.fields);
    before.fields[i] = pair.before;
    now.fields[i] = pair.now;
  }
  return absl::OkStatus();
}

absl::StatusOr<TermRef> FunctionCheck::GivenBy(
    const Event &event, std::span<const TermRef> arguments) {
  const std::vector<size_t> &sizes = event.allocator->sizes;
  TermRef size = terms_.Constant(kAddress, 1);
  for (size_t i : sizes) {
    if (i >= arguments.size()) {
      return UnimplementedErrorBuilder() << "an allocator without its size";
    }
    TermRef argument = terms_.ZeroExtend(arguments[i], kAddress);
    bool may_wrap = static_cast<size_t>(arguments[i]->width) * sizes.size() >
                    static_cast<size_t>(kAddress);
    if (IsConstant(size) && IsConstant(argument)) {
      may_wrap =
          argument->value != 0 && size->value > UINT64_MAX / argument->value;
    }
    if (sizes.size() > 1 && may_wrap) {
      return UnimplementedErrorBuilder() << "an allocator whose size may wrap";
    }
    size = terms_.Multiply(size, argument);
  }
  return size;
}

absl::StatusOr<std::vector<TermRef>> FunctionCheck::GivenAfter(
    const Machine &machine, const Event &event,
    const Term *absl_nullable result, const Function &predicate) {
  std::vector<TermRef> given = event.arguments;
  if (result != nullptr) given.push_back(result);
  const std::vector<Value> &parameters = predicate.parameters;
  bool fits =
      given.size() <= parameters.size() &&
      absl::c_equal(given, std::span(parameters).first(given.size()),
                    [](TermRef value, const Value &parameter) {
                      return value->width == WidthOf(Known(parameter.type));
                    });
  if (!fits) {
    return InvalidArgumentErrorBuilder()
           << predicate.name << " takes other than what " << event.callee
           << " is given and returns";
  }
  // The others are of those that the call was come to from.
  ASSIGN_OR_RETURN(std::vector<TermRef> named,
                   runner_.ArgumentsOf(machine, predicate, given.size()));
  given.insert(given.end(), named.begin(), named.end());
  return given;
}

absl::StatusOr<bool> FunctionCheck::Trust(const Machine &machine, Path &path,
                                          const Event &event,
                                          const Term *absl_nullable result) {
  auto trusted = program_.spec().trusted.find(event.callee);
  if (trusted == program_.spec().trusted.end()) return true;
  Path without = path;
  for (const std::string &name : trusted->second) {
    ASSIGN_OR_RETURN(const Function *predicate, FindPredicate(name));
    ASSIGN_OR_RETURN(std::vector<TermRef> given,
                     GivenAfter(machine, event, result, *predicate));
    RETURN_IF_ERROR(AssumeHolds(machine, *predicate, std::move(given), path));
  }
  if (trusted->second.empty()) return true;
  ASSIGN_OR_RETURN(
      bool goes_on,
      MayBe(path, absl::StrCat("what is trusted of ", event.callee), &without));
  // They may hold for some of what the claim is given alone. Nothing is proven
  // of the rest, which goes no further than here.
  if (goes_on) NotePassedBy(machine);
  return goes_on;
}

absl::Status FunctionCheck::GoOnAfter(const Event &event,
                                      const Term *absl_nullable result,
                                      Machine before, Machine now, Path path) {
  ASSIGN_OR_RETURN(bool goes_on, Trust(before, path, event, result));
  if (!goes_on) return absl::OkStatus();
  ASSIGN_OR_RETURN(goes_on, PassBack(before, path, event, result));
  if (!goes_on) return absl::OkStatus();
  return Both(std::move(before), std::move(now), std::move(path));
}

void FunctionCheck::KnowsOnly(TermRef left, std::span<const TermRef> known) {
  if (!runner_.HasProperties()) return;
  std::optional<absl::btree_set<TermRef>> variables = terms_.VariablesIn(known);
  if (variables.has_value()) terms_.KnowsOnly(left, *variables);
}

std::vector<TermRef> FunctionCheck::KeptBy(
    const Event &event, std::span<const TermRef> given) const {
  auto keeps = program_.spec().keeps_only.find(event.callee);
  if (keeps == program_.spec().keeps_only.end()) {
    return {given.begin(), given.end()};
  }
  std::vector<TermRef> kept = {given.front()};
  for (const auto &[parameter, bytes] : keeps->second) {
    if (parameter < event.arguments.size()) {
      kept.push_back(event.arguments[parameter]);
    }
  }
  return kept;
}

absl::StatusOr<std::vector<TermRef>> FunctionCheck::LeaveAnyMemory(
    const Path &path, const Event &event, Machine &before, Machine &now) {
  std::vector<TermRef> given = {before.memory};
  given.insert(given.end(), event.arguments.begin(), event.arguments.end());
  TermRef any = terms_.FreshMemory("memory");
  KnowsOnly(any, KeptBy(event, given));
  terms_.Left(any, {.before = before.memory,
                    .found = terms_.VariablesIn(given),
                    .sets = !runner_.HasProperties() ||
                            program_.spec().sets.contains(event.callee)});
  auto changes = program_.spec().changes_only.find(event.callee);
  if (changes == program_.spec().changes_only.end()) {
    before.memory = now.memory = any;
    return given;
  }
  TermRef left = before.memory;
  for (auto [parameter, bytes] : changes->second) {
    const Term *variable = nullptr;
    if (parameter < event.arguments.size()) {
      variable = VariableOf(event.arguments[parameter]);
    }
    uint64_t size = 0;
    bool is_in = false;
    if (variable != nullptr) {
      size = ExtentOf(variable).value_or(Extent{}).size;
      TermRef offset = terms_.Subtract(event.arguments[parameter], variable);
      // How many offsets are of a place with all of `bytes` behind it.
      uint64_t places = size - std::min(size, bytes.value_or(1) - 1);
      ASSIGN_OR_RETURN(
          is_in, Proves(path, terms_.Less(Op::kUnsignedLess, offset,
                                          terms_.Constant(kAddress, places))));
    }
    if (!is_in) {
      // It may be the address of any that is there.
      left = any;
      break;
    }
    TermRef from = bytes.has_value() ? event.arguments[parameter] : variable;
    left = terms_.Copy(left, from, any, from,
                       terms_.Constant(kAddress, bytes.value_or(size)));
  }
  before.memory = now.memory = left;
  return given;
}

absl::StatusOr<bool> FunctionCheck::IsSameCallee(
    const Machine &before, const Path &path, const Event &old_event,
    const Event &event, bool is_alike,
    absl::flat_hash_map<TermRef, TermRef> &chosen) {
  Answer same = is_alike ? Answer::kHolds : Answer::kFails;
  if (is_alike && event.callee_address != nullptr) {
    ASSIGN_OR_RETURN(same, SameValue(path, Known(old_event.callee_address),
                                     Known(event.callee_address), chosen));
  }
  if (same == Answer::kHolds) return true;
  ASSIGN_OR_RETURN(Answer never, AnswerTo(path, terms_.Bool(false)));
  if (never == Answer::kHolds) return false;
  auto name_of = [](const Event &call) {
    return call.callee.empty() ? "a pointer" : call.callee;
  };
  FailUnproven(Runner::Place(before),
               absl::StrCat("the old one calls ", name_of(old_event),
                            ", the new one ", name_of(event)),
               IfBothFail(same, never));
  return false;
}

absl::btree_map<std::string, Rights> FunctionCheck::AnyRights() {
  absl::btree_map<std::string, Rights> each;
  for (const auto &[name, none] : program_.spec().rights) {
    each.emplace(name, Rights::Any(terms_, none.value));
  }
  return each;
}

std::span<const RightLine> FunctionCheck::RightLinesOf(
    const Event &event) const {
  auto found = program_.spec().right_lines.find(event.callee);
  if (found == program_.spec().right_lines.end()) return {};
  return found->second;
}

absl::StatusOr<bool> FunctionCheck::IsCalledAsSaid(Machine &machine,
                                                   const Path &path,
                                                   const Event &event,
                                                   std::string_view callee) {
  ASSIGN_OR_RETURN(Answer answer,
                   MayCall(machine, path, event.callee, event.arguments));
  if (answer == Answer::kHolds) return UseRights(machine, path, event, callee);
  FailUnproven(Runner::Place(machine),
               absl::StrCat(callee, " is not called as the specification says"),
               answer);
  return false;
}

absl::StatusOr<bool> FunctionCheck::UseRights(Machine &machine,
                                              const Path &path,
                                              const Event &event,
                                              std::string_view callee) {
  std::span<const RightLine> lines = RightLinesOf(event);
  for (const auto &[name, rights] : machine.rights) {
    bool has_line = absl::c_any_of(
        lines, [&](const RightLine &line) { return line.right == name; });
    if (has_line || !rights.MayHaveSome()) continue;
    Fail(Runner::Place(machine),
         absl::StrCat(callee, " may take the right ", name,
                      ", which may be had here: say `uses` or `takes_none`"));
    return false;
  }
  for (const RightLine &line : lines) {
    if (line.kind != RightLine::Kind::kUses &&
        line.kind != RightLine::Kind::kNeeds &&
        line.kind != RightLine::Kind::kPasses) {
      continue;
    }
    Rights &rights = machine.rights.at(line.right);
    TermRef address =
        terms_.ZeroExtend(event.arguments[line.parameter], kAddress);
    TermRef has = rights.Has(terms_, address);
    if (line.or_none) has = terms_.Either(rights.IsNone(terms_, address), has);
    ASSIGN_OR_RETURN(Answer answer, AnswerTo(path, has));
    if (answer != Answer::kHolds) {
      FailUnproven(Runner::Place(machine),
                   absl::StrCat(callee, " uses the right ", line.right,
                                " of its parameter ", line.parameter,
                                ", which may not have it"),
                   answer);
      return false;
    }
    if (line.kind != RightLine::Kind::kNeeds) rights.Take(terms_, address);
  }
  return GiveToParameters(machine, path, event, callee);
}

absl::StatusOr<bool> FunctionCheck::GiveToParameters(Machine &machine,
                                                     const Path &path,
                                                     const Event &event,
                                                     std::string_view callee) {
  for (const RightLine &line : RightLinesOf(event)) {
    if (line.kind != RightLine::Kind::kMakes) continue;
    ASSIGN_OR_RETURN(bool gives, GiveWhere(terms_.Bool(true), line, machine,
                                           path, event, callee));
    if (!gives) return false;
  }
  return true;
}

absl::StatusOr<bool> FunctionCheck::GiveWhere(
    TermRef condition, const RightLine &line, Machine &machine,
    const Path &path, const Event &event, std::string_view callee) {
  Rights &rights = machine.rights.at(line.right);
  TermRef address =
      terms_.ZeroExtend(event.arguments[line.parameter], kAddress);
  TermRef is_given =
      terms_.Both(condition, terms_.Not(rights.IsNone(terms_, address)));
  TermRef has = rights.Has(terms_, address);
  Answer none_lost = Answer::kHolds;
  if (program_.spec().must_use.contains(line.right)) {
    ASSIGN_OR_RETURN(none_lost,
                     AnswerTo(path, terms_.Not(terms_.Both(is_given, has))));
  }
  if (none_lost != Answer::kHolds) {
    FailUnproven(
        Runner::Place(machine),
        absl::StrCat(callee, " makes the right ", line.right,
                     " of its parameter ", line.parameter,
                     ", which may have it: one of the two would be lost"),
        none_lost);
    return false;
  }
  rights.Give(address, terms_.Either(is_given, has),
              absl::StrCat(event.callee, " at ", Runner::Place(machine)));
  return true;
}

absl::StatusOr<bool> FunctionCheck::PassBack(Machine &machine, const Path &path,
                                             const Event &event,
                                             const Term *absl_nullable result) {
  for (const RightLine &line : RightLinesOf(event)) {
    if (line.kind != RightLine::Kind::kPasses) continue;
    ASSIGN_OR_RETURN(const Function *predicate, FindPredicate(line.unless));
    ASSIGN_OR_RETURN(std::vector<TermRef> given,
                     GivenAfter(machine, event, result, *predicate));
    std::vector<TermRef> ways;
    RETURN_IF_ERROR(
        runner_.Ask(machine, path, *predicate, std::move(given),
                    [&](const Path &after, TermRef value) {
                      TermRef all = value;
                      for (TermRef fact :
                           std::span(after.facts).subspan(path.facts.size())) {
                        all = terms_.Both(all, fact);
                      }
                      ways.push_back(all);
                      return absl::OkStatus();
                    }));
    TermRef condition = terms_.Bool(false);
    for (TermRef way : ways) condition = terms_.Either(condition, way);
    ASSIGN_OR_RETURN(bool gives, GiveWhere(condition, line, machine, path,
                                           event, event.callee));
    if (!gives) return false;
  }
  return true;
}

TermRef FunctionCheck::IsSaid(const std::string &right, TermRef address,
                              std::span<const AskedRight> said) {
  TermRef is_said = terms_.Bool(false);
  for (const AskedRight &one : said) {
    if (one.right != right) continue;
    is_said = terms_.Either(
        is_said, terms_.Both(one.where, terms_.Equal(address, one.address)));
  }
  return is_said;
}

void FunctionCheck::KeepRights(Machine &machine, Path &path) {
  std::vector<AskedRight> said = runner_.EndAsking();
  for (auto &[name, rights] : machine.rights) {
    bool is_said = absl::c_any_of(
        said, [&](const AskedRight &one) { return one.right == name; });
    // A claim begins with none but those that its callers say it has.
    if (!begun_.has_value() && !is_said) rights = Rights(rights.none());
  }
  for (const AskedRight &one : said) {
    if (!program_.spec().must_use.contains(one.right)) continue;
    Rights &rights = machine.rights.at(one.right);
    rights.Keep(one.address, at_);
    // AreUsed() has shown it on each way to here. Of a claim, it is what its
    // callers are taken to say.
    runner_.Assume(path,
                   terms_.Either(terms_.Not(rights.Has(terms_, one.address)),
                                 IsSaid(one.right, one.address, said)),
                   true);
  }
}

absl::Status FunctionCheck::AreUsed(const Machine &machine, const Path &path,
                                    std::span<const AskedRight> said,
                                    std::string_view place) {
  for (const std::string &name : program_.spec().must_use) {
    const Rights &rights = machine.rights.at(name);
    for (const auto &[address, by] : rights.given()) {
      ASSIGN_OR_RETURN(
          Answer answer,
          AnswerTo(path, terms_.Either(terms_.Not(rights.Has(terms_, address)),
                                       IsSaid(name, address, said))));
      if (answer == Answer::kHolds) continue;
      FailUnproven(place,
                   absl::StrCat("the right ", name, " of ", by,
                                " may still be had, and is not used"),
                   answer);
    }
  }
  return absl::OkStatus();
}

void FunctionCheck::MakeRights(const Event &event,
                               const Term *absl_nullable result,
                               Machine &machine, Path &path) {
  std::string by = absl::StrCat(event.callee, " at ", Runner::Place(machine));
  for (const RightLine &line : RightLinesOf(event)) {
    if (line.kind != RightLine::Kind::kMakesResult) continue;
    Rights &rights = machine.rights.at(line.right);
    TermRef address = terms_.ZeroExtend(Known(result), kAddress);
    TermRef is_none = rights.IsNone(terms_, address);
    // No two are of one address.
    runner_.Assume(
        path, terms_.Either(is_none, terms_.Not(rights.Has(terms_, address))),
        true);
    rights.Give(address, terms_.Not(is_none), by);
  }
}

absl::Status FunctionCheck::GoOnInStandIn(const Frame &stand_in,
                                          const Event &event, Machine before,
                                          Machine now, Path path) {
  if (event.callee == kAssume || event.callee == kAssert) {
    return GoOnAsSaid(event, std::move(before), std::move(now),
                      std::move(path));
  }
  return GoOnWithAny(stand_in, event, std::move(before), std::move(now),
                     std::move(path));
}

absl::Status FunctionCheck::GoOnAsSaid(const Event &event, Machine before,
                                       Machine now, Path path) {
  TermRef said = event.arguments[0];
  TermRef holds =
      terms_.Not(terms_.Equal(said, terms_.Constant(said->width, 0)));
  if (event.callee == kAssume) {
    return GoOnAsAssumed(holds, std::move(before), std::move(now),
                         std::move(path));
  }
  ASSIGN_OR_RETURN(Answer answer, AnswerTo(path, holds));
  if (answer != Answer::kHolds) {
    FailUnproven(Runner::Place(before),
                 "a function is not called as it requires", answer);
    return absl::OkStatus();
  }
  return Both(std::move(before), std::move(now), std::move(path));
}

absl::Status FunctionCheck::GoOnWithAny(const Frame &stand_in,
                                        const Event &event, Machine before,
                                        Machine now, Path path) {
  // What it was given, unless some of that is no longer known.
  std::vector<TermRef> given = {before.memory};
  for (const Value &parameter : stand_in.function->parameters) {
    auto found = stand_in.registers.find(parameter.name);
    if (found != stand_in.registers.end()) given.push_back(found->second);
  }
  bool has_all = given.size() == stand_in.function->parameters.size() + 1;
  auto knows_what_was_given = [&](TermRef any) {
    if (has_all) KnowsOnly(any, given);
  };
  if (event.callee == kAnyBytes) {
    TermRef to = event.arguments[0];
    TermRef size = event.arguments[1];
    // It need not have written each of them.
    bool may_be_unset = MayBeUnsetAt(terms_, before.memory, to);
    TermRef any = terms_.FreshMemory(may_be_unset ? kPerhapsUndefined
                                                  : std::string_view("memory"));
    knows_what_was_given(any);
    before.memory = now.memory =
        may_be_unset ? terms_.Copy(before.memory, to, any, to, size)
                     : terms_.CopyWords(before.memory, to, any, to, size);
    return Both(std::move(before), std::move(now), std::move(path));
  }
  TermRef any =
      terms_.FreshSymbol(WidthOf(Known(event.type)), stand_in.function->name);
  knows_what_was_given(any);
  before.frames.back().registers.insert_or_assign(event.result, any);
  now.frames.back().registers.insert_or_assign(event.result, any);
  return Both(std::move(before), std::move(now), std::move(path));
}

absl::Status FunctionCheck::GoOnAsAssumed(TermRef holds, Machine before,
                                          Machine now, Path path) {
  std::string place = Runner::Place(before);
  Path there = path;
  runner_.Assume(path, holds, true);
  auto found = never_as_assumed_.find(place);
  if (found == never_as_assumed_.end() || found->second != Answer::kFails) {
    ASSIGN_OR_RETURN(Answer never, AskIfNever(path));
    Answer never_comes = Answer::kFails;
    if (never != Answer::kFails) {
      ASSIGN_OR_RETURN(never_comes, AskIfNever(there));
    }
    // Where nothing comes, nothing is assumed.
    if (never_comes != Answer::kHolds) {
      never_as_assumed_[place] =
          never_comes == Answer::kFails ? never : Answer::kUnknown;
    }
  }
  // As in Trust: nothing is proven of where it does not hold.
  NotePassedBy(before);
  if (IsFalse(holds)) return absl::OkStatus();
  return Both(std::move(before), std::move(now), std::move(path));
}

void FunctionCheck::CheckAssumedCanBe() {
  for (const auto &[place, never] : never_as_assumed_) {
    if (never == Answer::kFails) continue;
    FailUnproven(place, "what a stand-in assumes can't be true",
                 never == Answer::kHolds ? Answer::kFails : Answer::kUnknown);
  }
}

void FunctionCheck::BeginOf() {
  const auto &of = program_.spec().of;
  auto found = of.find(functions_[kBefore]->name);
  if (found == of.end()) return;
  for (const std::string &function : found->second) {
    report_.never_in.emplace(function, Answer::kHolds);
  }
}

absl::Status FunctionCheck::ComesTo(Machine &machine, const Path &path) {
  auto found = report_.never_in.find(machine.frames.back().function->name);
  if (found == report_.never_in.end()) return absl::OkStatus();
  machine.been_in.insert(found->first);
  // One way is enough.
  if (found->second == Answer::kFails) return absl::OkStatus();
  ASSIGN_OR_RETURN(Answer never, AnswerTo(path, terms_.Bool(false)));
  if (never != Answer::kHolds) found->second = never;
  return absl::OkStatus();
}

void FunctionCheck::CheckComesTo() {
  // A proof that failed may have come to an end before.
  if (!report_.failures.empty()) return;
  for (const auto &[function, never] : report_.never_in) {
    if (never == Answer::kFails) continue;
    FailUnproven(functions_[kBefore]->name,
                 absl::StrCat("the proof never comes to ", function), never);
  }
  if (!report_.failures.empty()) return;
  for (const auto &[function, never] : report_.never_in) {
    report_.of.push_back(absl::StrCat(
        function, " by ", functions_[kBefore]->name, ": ", LevelOf(function)));
  }
}

absl::btree_set<std::string> FunctionCheck::InAt(const Place &place) const {
  absl::btree_set<std::string> in;
  for (const Frame &frame : place.frames[kBefore]) {
    const std::string &function = frame.function->name;
    if (program_.spec().stand_ins.contains(function)) break;
    if (report_.never_in.contains(function)) in.insert(function);
  }
  return in;
}

void FunctionCheck::NotePassedBy(const Machine &machine) {
  for (const auto &[function, never] : report_.never_in) {
    if (!machine.been_in.contains(function)) report_.passed_by.insert(function);
  }
}

std::string FunctionCheck::LevelOf(const std::string &function) const {
  const Spec &spec = program_.spec();
  std::vector<std::string> where;
  if (auto found = spec.required.find(functions_[kBefore]->name);
      found != spec.required.end()) {
    for (const std::string &name : found->second) {
      where.push_back(CxxName(name));
    }
  }
  if (case_.has_value()) {
    for (const auto &[parameter, value] : case_->values) {
      where.push_back(absl::StrCat("argument ", parameter, " = ", value));
    }
  }
  std::string values =
      where.empty() ? "all"
                    : absl::StrCat("where ", absl::StrJoin(where, " and "));
  if (report_.passed_by.contains(function)) values = "some";
  bool ends = absl::c_all_of(
      report_.stops, [&](const auto &at) { return spec.ending.contains(at); });
  bool has_atomic = absl::c_any_of(report_.granted, [](const auto &granted) {
    return granted.first.first.starts_with("an atomic");
  });
  // What C's assert() calls. The text of a program has it only if the program
  // was built with them, and has one.
  bool asserts = program_.FindFunction(kBefore, "__assert_fail") != nullptr;
  return absl::StrCat("values ", values, ", ends ", ends ? "yes" : "not shown",
                      ", threads ",
                      has_atomic ? "atomic taken as plain" : "one",
                      ", asserts ", asserts ? "on" : "off");
}

// What a report has of what is called.
std::string CalleeOf(const Event &event) {
  return event.callee.empty() ? "a pointer" : event.callee;
}

void FunctionCheck::FreeOrMake(const Event &event,
                               const Term *absl_nullable result,
                               Machine &before, Machine &now, Path &path) {
  if (!program_.spec().frees_none.contains(event.callee)) {
    before.may_have_freed = true;
    return;
  }
  before.made_by = now.made_by = ++last_made_by_;
  runner_.KeepWholes(path, before.made_by);
  if (result != nullptr &&
      runner_.GiveBlock(before, path, event, Known(result))) {
    report_.sized.insert(event.callee);
  }
}

void FunctionCheck::KnowFlags(Path &path, const Event &event, TermRef result) {
  std::string_view constraints = event.callee;
  if (!absl::ConsumePrefix(&constraints, "assembly ")) return;
  // They are quoted, after the text of the assembly.
  absl::ConsumeSuffix(&constraints, "\"");
  constraints.remove_prefix(constraints.rfind('"') + 1);
  size_t output = 0;
  for (std::string_view constraint : absl::StrSplit(constraints, ',')) {
    // One in memory is no part of the result.
    if (!constraint.starts_with('=') || absl::StrContains(constraint, '*')) {
      continue;
    }
    size_t member = output++;
    // source: LLVM's language, of an output that is a flag. It sets a register
    // to 0 or 1 by it, whatever the assembly is.
    if (!constraint.starts_with("={@cc")) continue;
    TypeRef type = Known(event.type);
    int bit = 0;
    if (type->kind == Type::Kind::kStruct) {
      bit = BitOf(type, member);
      type = Known(type->members[member]);
    }
    int width = WidthOf(type);
    // A bit is nothing else anyway, and has no 2.
    if (width == 1) continue;
    runner_.Assume(
        path,
        terms_.Less(Op::kUnsignedLess, terms_.Extract(result, bit, width),
                    terms_.Constant(width, 2)),
        true);
  }
}

absl::Status FunctionCheck::CallBoth(Machine before, const Event &old_event,
                                     Machine now, Path path,
                                     const Event &event) {
  std::string place = Runner::Place(before);
  std::string callee = CalleeOf(event);
  absl::flat_hash_map<TermRef, TermRef> chosen;
  bool same = old_event.callee == event.callee &&
              old_event.arguments.size() == event.arguments.size() &&
              old_event.allocator == event.allocator &&
              old_event.is_release == event.is_release &&
              old_event.extension == event.extension &&
              Program::IsPromised(Known(old_event.call)->promises,
                                  Known(event.call)->promises) &&
              ArePassedAlike(Known(old_event.type), Known(event.type));
  auto promises_of = [&](Version version) -> std::span<const std::string> {
    const Function *called = program_.FindFunction(version, callee);
    if (called == nullptr) return {};
    return called->attributes;
  };
  if (same && (!Program::IsPromised(old_event.call->attributes,
                                    event.call->attributes) ||
               !Program::IsPromised(promises_of(kBefore), promises_of(kNow)))) {
    Fail(place, absl::StrCat("the new version promises more of ", callee));
    return absl::OkStatus();
  }
  ASSIGN_OR_RETURN(same,
                   IsSameCallee(before, path, old_event, event, same, chosen));
  if (!same) return absl::OkStatus();
  for (size_t i = 0; i < event.arguments.size(); ++i) {
    ASSIGN_OR_RETURN(
        Answer same_argument,
        SameValue(path, old_event.arguments[i], event.arguments[i], chosen));
    if (same_argument != Answer::kHolds ||
        !ArePassedAlike(Known(old_event.call->operands[i].type),
                        Known(event.call->operands[i].type)) ||
        old_event.extensions[i] != event.extensions[i] ||
        !Program::IsPromised(old_event.call->operands[i].promises,
                             event.call->operands[i].promises)) {
      FailUnproven(place,
                   absl::StrCat("argument ", i, " of ", callee,
                                " differs: ", Text(old_event.arguments[i]),
                                " and ", Text(event.arguments[i])),
                   same_argument);
      return absl::OkStatus();
    }
  }
  ASSIGN_OR_RETURN(Answer same_memory, SameEffects(path, before, now));
  if (same_memory != Answer::kHolds) {
    FailUnproven(place,
                 absl::StrCat("the memory differs at a call of ", callee),
                 same_memory);
    return absl::OkStatus();
  }
  if (auto stand_in = runner_.StandInOf(before, event); stand_in.has_value()) {
    return GoOnInStandIn(before.frames[*stand_in], event, before,
                         std::move(now), std::move(path));
  }
  if (!event.callee.empty()) called_.insert(event.callee);
  ASSIGN_OR_RETURN(bool may_call, IsCalledAsSaid(before, path, event, callee));
  if (!may_call) return absl::OkStatus();
  if (event.allocator == nullptr && !event.is_release) {
    RETURN_IF_ERROR(PassFields(before, now, path, event.callee, place));
  }
  const Access *access = program_.FindAccess(kBefore, event.callee);
  if (access == nullptr || access->goes_outside) Runner::Forget(path);
  // The callee may do anything, but both versions of it do the same.
  ASSIGN_OR_RETURN(std::vector<TermRef> given,
                   LeaveAnyMemory(path, event, before, now));
  auto go_on = [&](Path next_path,
                   const Term *absl_nullable result) -> absl::Status {
    Machine next_before = before;
    Machine next_now = now;
    FreeOrMake(event, result, next_before, next_now, next_path);
    if (result != nullptr) {
      // Without a name it is not used.
      next_before.frames.back().registers.insert_or_assign(old_event.result,
                                                           result);
      next_now.frames.back().registers.insert_or_assign(event.result, result);
    }
    if (event.allocator != nullptr && !IsConstant(Known(result))) {
      // What an allocator returns is taken to be zero.
      ASSIGN_OR_RETURN(TermRef size, GivenBy(event, event.arguments));
      ASSIGN_OR_RETURN(TermRef asked, GivenBy(event, event.asked));
      if (asked == size && IsConstant(size) &&
          program_.WasSizeOf(size->value)) {
        // The new version may have to ask for more.
        return UnimplementedErrorBuilder()
               << "an allocator is asked for " << size->value
               << " bytes, as many as a struct had that has grown";
      }
      TermRef zero = terms_.Constant(kByte, 0);
      next_before.memory = next_now.memory =
          terms_.Fill(next_now.memory, Known(result), size, zero);
      for (size_t i = 0; i < before.fields.size(); ++i) {
        if (!IsConstant(size)) continue;
        std::vector<Program::Span> spans =
            program_.SpansOf(kBefore, i, size->value);
        if (spans.empty()) continue;
        RETURN_IF_ERROR(runner_.IsSeen(before, i, false));
        RETURN_IF_ERROR(runner_.IsSeen(now, i, false));
        runner_.ClearField(next_before, i, Known(result), spans);
        runner_.ClearField(next_now, i, Known(result), spans);
      }
      next_path.allocated.emplace_back(result, size);
    }
    MakeRights(event, result, next_before, next_path);
    return GoOnAfter(event, result, std::move(next_before), std::move(next_now),
                     std::move(next_path));
  };
  if (event.type->kind == Type::Kind::kVoid) {
    if (event.allocator != nullptr) {
      return UnimplementedErrorBuilder() << "an allocator without a result";
    }
    return go_on(std::move(path), nullptr);
  }
  TermRef result = terms_.FreshSymbol(WidthOf(Known(event.type)), callee);
  KnowsOnly(result, given);
  KnowFlags(path, event, result);
  if (event.allocator == nullptr) return go_on(std::move(path), result);
  TermRef zero = terms_.Constant(kAddress, 0);
  TermRef failed = terms_.Equal(result, zero);
  Path other = path;
  runner_.Assume(other, failed, true);
  RETURN_IF_ERROR(go_on(std::move(other), zero));
  runner_.Assume(path, failed, false);
  return go_on(std::move(path), result);
}

absl::StatusOr<TermRef> FunctionCheck::GivenTo(const Machine &before,
                                               size_t parameter) {
  // Clang keeps it in a variable, which has to be set once.
  const Function &function = *before.frames[0].function;
  if (parameter >= function.parameters.size()) {
    return InvalidArgumentErrorBuilder() << "same_in no parameter";
  }
  std::string name = absl::StrCat(function.parameters[parameter].name, ".addr");
  int stores = 0;
  for (const Block &block : function.blocks) {
    for (const Instruction &instruction : block.instructions) {
      if (instruction.code == Code::kStore &&
          instruction.operands[1].name == name) {
        ++stores;
      }
    }
  }
  auto variable = before.frames[0].variables.find(name);
  if (stores != 1 || variable == before.frames[0].variables.end()) {
    return UnimplementedErrorBuilder()
           << "the parameter " << name << " changes";
  }
  return terms_.Load(variable->second.content, terms_.Constant(kAddress, 0),
                     kAddress);
}

absl::Status FunctionCheck::ReturnBoth(const Machine &before,
                                       const Event &old_event,
                                       const Machine &now, const Path &path,
                                       const Event &event) {
  std::string place = Runner::Place(before);
  NotePassedBy(before);
  absl::flat_hash_map<TermRef, TermRef> chosen;
  RETURN_IF_ERROR(AreUsed(before, path, {}, place));
  if ((event.value == nullptr) != (old_event.value == nullptr)) {
    Fail(place, "only one has a result");
    return absl::OkStatus();
  }
  if (event.value != nullptr) {
    ASSIGN_OR_RETURN(Answer same, SameValue(path, Known(old_event.value),
                                            Known(event.value), chosen));
    if (same != Answer::kHolds) {
      FailUnproven(
          place,
          absl::StrCat("the results differ: ", Text(Known(old_event.value)),
                       " and ", Text(Known(event.value))),
          same);
    }
  }
  ASSIGN_OR_RETURN(Answer same_memory, SameEffects(path, before, now));
  if (same_memory != Answer::kHolds) {
    FailUnproven(place, "the memory differs at the end", same_memory);
  }
  for (size_t i = 0; i < before.fields.size(); ++i) {
    if (MayDiffer(i)) continue;
    const Difference *difference = DifferenceOf(functions_[kBefore]->name, i);
    Path here = path;
    if (difference != nullptr) {
      if (!difference->same_in.has_value()) continue;
      if (event.value == nullptr && !difference->except_results.empty()) {
        return InvalidArgumentErrorBuilder()
               << functions_[kBefore]->name << " has no result";
      }
      for (uint64_t result : difference->except_results) {
        runner_.Assume(
            here,
            terms_.Equal(Known(event.value),
                         terms_.Constant(event.value->width, result)),
            false);
      }
    }
    Answer same = Answer::kFails;
    if (difference != nullptr) {
      ASSIGN_OR_RETURN(TermRef address,
                       GivenTo(before, Known(difference->same_in)));
      int cell = program_.fields()[i].cell;
      ASSIGN_OR_RETURN(
          same, AnswerTo(here, terms_.Equal(
                                   terms_.Load(before.fields[i], address, cell),
                                   terms_.Load(now.fields[i], address, cell))));
    } else {
      ASSIGN_OR_RETURN(same, SameField(here, i, before.fields, now.fields));
    }
    if (same != Answer::kHolds) {
      FailUnproven(
          place, absl::StrCat(program_.fields()[i].name, " differs at the end"),
          same);
    }
  }
  return absl::OkStatus();
}

// All that is compared, and what is only declared.
struct Reached {
  // By the old name; null where a version has none.
  absl::btree_map<std::string, std::array<const Function *absl_nullable, 2>>
      functions;
  absl::btree_set<std::string> outside = {};
  // Those that may be called through a pointer.
  absl::btree_set<std::string> pointed_to = {};
};

const Function *absl_nullable FindDefined(const Program &program,
                                          Version version,
                                          std::string_view name) {
  const Function *function = program.FindFunction(version, name);
  return function == nullptr || function->blocks.empty() ? nullptr : function;
}

// The entries and the functions that they may come to, by a call or by the
// address of the function.
// Nobody follows into one that is called through a pointer.
void AddPointedTo(const Program &program, Reached &reached) {
  for (const std::string &name : reached.pointed_to) {
    if (reached.outside.contains(name)) continue;
    reached.functions.try_emplace(
        name, std::array{FindDefined(program, kBefore, name),
                         FindDefined(program, kNow, name)});
  }
}

Reached Reach(const Program &program, const std::vector<std::string> &entries) {
  Reached reached;
  std::vector<std::string> open;
  absl::btree_set<std::string> seen;
  std::array<absl::btree_set<std::string>, 2> read;
  auto add = [&](const std::string &name) {
    if (seen.insert(name).second) open.push_back(name);
  };
  for (const std::string &entry : entries) add(entry);
  // The functions whose address is `value` or in the constant that it is.
  auto look = [&](Version version, const Value &value) {
    std::vector<Value> found = {value};
    const Module &module = program.ModuleOf(version);
    while (!found.empty()) {
      Value at = std::move(found.back());
      found.pop_back();
      if (at.kind != Value::Kind::kGlobal) continue;
      if (module.functions.contains(at.name)) {
        std::string name = program.OldName(version, at.name);
        reached.pointed_to.insert(name);
        add(name);
        continue;
      }
      if (!read[version].insert(at.name).second) continue;
      for (const auto &[offset, address] :
           module.globals.at(at.name).addresses) {
        found.push_back(address);
      }
    }
  };
  while (!open.empty()) {
    std::string name = std::move(open.back());
    open.pop_back();
    std::array<const Function *absl_nullable, 2> functions = {
        FindDefined(program, kBefore, name), FindDefined(program, kNow, name)};
    if (functions[kBefore] == nullptr && functions[kNow] == nullptr) {
      reached.outside.insert(name);
      continue;
    }
    auto inlined = program.spec().inlined.find(name);
    if (inlined == program.spec().inlined.end() || !inlined->second.empty() ||
        absl::c_linear_search(entries, name)) {
      reached.functions.emplace(name, functions);
    }
    for (Version version : kVersions) {
      if (functions[version] == nullptr) continue;
      for (const Block &block : functions[version]->blocks) {
        for (const Instruction &instruction : block.instructions) {
          if (instruction.callee.kind == Value::Kind::kGlobal) {
            add(program.OldName(version, instruction.callee.name));
          } else if (instruction.callee.kind == Value::Kind::kAssembly) {
            reached.outside.insert(instruction.callee.name);
          }
          for (const Value &value : instruction.operands) look(version, value);
        }
      }
    }
  }
  AddPointedTo(program, reached);
  return reached;
}

// One comparison of a function: in one case, if it has cases.
struct Job {
  std::string name = {};
  std::array<const Function *absl_nullable, 2> functions = {};
  std::optional<Case> of_case = {};
};

absl::StatusOr<FunctionReport> Do(const Program &program, Solver &solver,
                                  const Reached &reached, const Job &job,
                                  const CompareOptions &options) {
  if (job.functions[kBefore] == nullptr || job.functions[kNow] == nullptr) {
    return FunctionReport{.name = job.name,
                          .failures = {"only one version has it"}};
  }
  FunctionCheck check(program, solver, *job.functions[kBefore],
                      *job.functions[kNow], job.of_case, options);
  RETURN_IF_ERROR(check.Run());
  FunctionReport report = check.TakeReport();
  for (const std::string &name : check.called()) {
    bool is_reached =
        reached.functions.contains(name) || reached.outside.contains(name);
    if (!is_reached) report.failures.push_back(name + " is not compared");
  }
  return report;
}

std::vector<std::string> DifferencesOf(const Program &program) {
  const Spec &spec = program.spec();
  std::vector<std::string> differences;
  auto member_of = [](std::string_view type, size_t member) {
    return absl::StrCat("member ", member, " of ", type);
  };
  for (const Field &field : spec.fields) {
    std::string member = member_of(field.type, field.member);
    for (const auto &[old_value, new_value] : field.values) {
      differences.push_back(absl::StrCat(member, " may be ", new_value,
                                         " where it was ", old_value));
    }
    if (field.guard.has_value()) {
      differences.push_back(absl::StrCat(
          member, " may be anything while member ", Known(field.guard), " is ",
          absl::StrJoin(field.guard_values, " or ")));
    }
  }
  for (const auto &[type, members] : spec.new_members) {
    for (size_t member : members) {
      differences.push_back(absl::StrCat(member_of(type, member), " is new"));
    }
    auto grown = program.ModuleOf(kNow).structs.find(type);
    if (grown == program.ModuleOf(kNow).structs.end()) continue;
    uint64_t size = SizeOf(grown->second);
    uint64_t old_size = program.OldSize(kNow, size);
    if (!spec.allocators.empty() && old_size != size) {
      differences.push_back(absl::StrCat("an allocator may be asked for ", size,
                                         " bytes where it was asked for ",
                                         old_size, ", as ", type,
                                         " has grown"));
    }
  }
  for (const auto &[function, of_function] : spec.differences) {
    for (const Difference &difference : of_function) {
      std::string text =
          absl::StrCat(member_of(difference.type, difference.member),
                       " may be anything after ", function);
      if (difference.same_in.has_value()) {
        absl::StrAppend(&text, ", but not in what parameter ",
                        *difference.same_in, " points to");
      }
      if (!difference.except_results.empty()) {
        std::vector<int32_t> results;
        results.reserve(difference.except_results.size());
        for (uint64_t result : difference.except_results) {
          results.push_back(static_cast<int32_t>(result));
        }
        absl::StrAppend(&text, " unless the result is ",
                        absl::StrJoin(results, " or "));
      }
      differences.push_back(std::move(text));
    }
  }
  return differences;
}

std::string PairOfMember(std::string_view kind, std::string_view type,
                         size_t member) {
  return absl::StrCat(kind, " ", type, " member ", member);
}

// What nobody checks of who calls `entries`.
void AssumeOfCallers(const Spec &spec, const std::vector<std::string> &entries,
                     Report &report) {
  for (const std::string &entry : entries) {
    if (auto found = spec.required.find(entry); found != spec.required.end()) {
      for (const std::string &predicate : found->second) {
        report.Assume(
            absl::StrCat("requires ", CxxName(entry), " ", CxxName(predicate)),
            absl::StrCat(entry, " is only called where ", predicate, " holds"));
      }
    }
    if (spec.cases.contains(entry)) {
      report.Assume(absl::StrCat("case ", CxxName(entry)),
                    absl::StrCat(entry, " is only called as its cases say"));
    }
  }
}

// What the lines about members take for granted.
void AssumeOfMembers(const Spec &spec, Report &report) {
  constexpr std::string_view kApart =
      "only the functions of the programs read or change it, and only by its "
      "name or with the whole struct: what else is cleared or copied has no "
      "such member";
  for (const Field &field : spec.fields) {
    std::string pair = PairOfMember("field", field.type, field.member);
    report.Assume(pair, kApart);
    if (field.range.has_value() || field.extent.has_value()) {
      report.Assume(pair, "it keeps to its limits in the memory that is given");
    }
  }
  for (const auto &[type, members] : spec.new_members) {
    for (size_t member : members) {
      report.Assume(PairOfMember("new_member", type, member), kApart);
    }
  }
  for (const Allocator &allocator : spec.allocators) {
    std::string pair =
        PairOfMember("allocator", allocator.type, allocator.member);
    report.Assume(
        pair,
        "it gives memory that is zero, and calls nothing of the programs");
    if (!spec.new_members.empty()) {
      report.Assume(pair,
                    "where it is asked for the same number of bytes as before, "
                    "no struct that has grown is there");
    }
  }
  for (const Allocator &releaser : spec.releasers) {
    report.Assume(PairOfMember("releaser", releaser.type, releaser.member),
                  "it reads no field that is kept apart, and calls nothing of "
                  "the programs");
  }
}

// What the programs have that no proof reads.
void AssumeOfPrograms(const Program &program, const Reached &reached,
                      Report &report) {
  if (absl::c_any_of(kVersions, [&](Version version) {
        return !program.ModuleOf(version).assembly.empty();
      })) {
    report.Assume(kAssemblyOfFiles,
                  "the assembly that stands outside of all functions, which is "
                  "not read, changes nothing of them or of what they use");
  }
  // A property is of one program. AddGranted has what its ways come to.
  if (!program.spec().proved.empty()) return;
  for (const std::string &name : reached.outside) {
    if (IsIntrinsic(name)) continue;
    report.Assume(absl::StrCat("outside ", CxxName(name)),
                  absl::StrCat(name,
                               " is not part of the programs, and does the "
                               "same when it is given the same"));
  }
}

}  // namespace

bool Report::same() const {
  return !functions.empty() &&
         absl::c_all_of(functions, [](const FunctionReport &function) {
           return function.failures.empty();
         });
}

void Report::Assume(std::string_view pair, std::string_view means) {
  assumptions[std::string(pair)].emplace(means);
}

absl::btree_set<std::string> Report::pairs() const {
  absl::btree_set<std::string> pairs;
  for (const auto &[pair, means] : assumptions) pairs.insert(pair);
  return pairs;
}

namespace {

// The kind of what MustBe (machine.h) takes for granted, by how it says it.
std::string_view KindOf(std::string_view what) {
  if (absl::StrContains(what, " that depends on ")) return "unset_or_null";
  if (absl::StrContains(what, " at a multiple of ")) return "alignment";
  static constexpr std::array<std::pair<std::string_view, std::string_view>, 12>
      kKinds = {{{"something ", "unset_or_null"},
                 {"a reference", "unset_or_null"},
                 {"an assumption of align", "alignment"},
                 // Before the other calls.
                 {"a call of a pointer", "pointer"},
                 {"a call of ", "call"},
                 {"mul ", "product"},
                 {"an atomic", "atomic"},
                 {"a number of a range", "range"},
                 {"a read", "memory"},
                 {"a write", "memory"},
                 {"an address", "memory"},
                 {"a copy", "memory"}}};
  for (auto [begin, kind] : kKinds) {
    if (what.starts_with(begin)) return kind;
  }
  return "other";
}

void AddGranted(Report &report) {
  for (const FunctionReport &function : report.functions) {
    for (const auto &[granted, places] : function.granted) {
      const auto &[what, in] = granted;
      std::string_view outside = what;
      std::string pair;
      if (absl::ConsumePrefix(&outside, kOutside)) {
        pair = absl::StrCat("outside ", CxxName(outside));
      } else if (absl::ConsumePrefix(&outside, kStops)) {
        pair = absl::StrCat("stops ", CxxName(outside));
      } else {
        pair = absl::StrCat(KindOf(what), " ", CxxName(in));
      }
      for (const std::string &place : places) {
        report.Assume(pair, absl::StrCat(place, ": ", what, " is defined"));
      }
    }
  }
}

// Fails for what is said of a block where no proof ever stops: nothing checked
// it, and nothing used it.
void AddUnused(const Spec &spec, Report &report) {
  absl::btree_set<std::pair<std::string, std::string>> stops;
  for (const FunctionReport &function : report.functions) {
    stops.insert(function.stops.begin(), function.stops.end());
  }
  for (const auto *said : {&spec.held, &spec.following, &spec.ending}) {
    for (const auto &[at, predicates] : *said) {
      if (stops.contains(at)) continue;
      report.functions.push_back(
          {.name = at.first,
           .failures = {absl::StrCat(
               "the proof never stops at ", at.second, ", so nothing checks ",
               absl::StrJoin(predicates, ", "), " there")}});
    }
  }
}

// What runs before the entries: when, and the old name.
using Constructors = std::vector<std::pair<uint64_t, std::string>>;

Constructors ConstructorsOf(const Program &program, Version version) {
  Constructors constructors;
  for (const Constructor &constructor :
       program.ModuleOf(version).constructors) {
    constructors.emplace_back(constructor.priority,
                              program.OldName(version, constructor.function));
  }
  return constructors;
}

absl::Status AreDefined(const Program &program,
                        const std::vector<std::string> &entries) {
  for (const std::string &entry : entries) {
    if (FindDefined(program, kBefore, entry) == nullptr &&
        FindDefined(program, kNow, entry) == nullptr) {
      return InvalidArgumentErrorBuilder() << "no function " << entry;
    }
  }
  return absl::OkStatus();
}

// Does all of `jobs`, by several threads. Once one is not proven the others are
// not tried, where the options ask for no more failures.
absl::Status DoAll(
    std::span<const Job> jobs, const CompareOptions &options,
    absl::FunctionRef<absl::StatusOr<FunctionReport>(const Job &)> do_one,
    std::span<absl::StatusOr<FunctionReport>> results) {
  std::atomic<size_t> next = 0;
  std::atomic<bool> is_enough = false;
  auto work = [&] {
    for (size_t job = next++; job < jobs.size(); job = next++) {
      if (is_enough) {
        results[job] =
            FunctionReport{.name = jobs[job].name,
                           .failures = {"not tried, as another is not proven"}};
        continue;
      }
      results[job] = do_one(jobs[job]);
      bool is_proven = !results[job].ok() || results[job]->failures.empty();
      if (!options.all_failures && !is_proven) is_enough.store(true);
    }
  };
  std::vector<Thread> workers;
  for (size_t i = 0; i < options.threads; ++i) {
    ASSIGN_OR_RETURN(Thread worker, Thread::Start({.name = "compare"}, work));
    workers.push_back(std::move(worker));
  }
  return absl::OkStatus();
}

}  // namespace

namespace {

bool IsAsked(const Spec &spec, const CompareOptions &options,
             const std::string &name) {
  if (options.only.has_value()) return name == *options.only;
  // A property follows into what it calls by name. The report has a call
  // through a pointer as assumed, whatever has an address.
  return spec.proved.empty() || absl::c_linear_search(spec.proved, name);
}

}  // namespace

absl::StatusOr<Report> Compare(const Module &before, const Module &now,
                               const Spec &spec, Solver &solver,
                               const CompareOptions &options) {
  ASSIGN_OR_RETURN(Program program, Program::Create(before, now, spec));
  std::vector<std::string> entries = spec.entries;
  Constructors constructors = ConstructorsOf(program, kBefore);
  for (const auto &[priority, name] : constructors) entries.push_back(name);
  if (options.only.has_value()) entries = {*options.only};
  RETURN_IF_ERROR(AreDefined(program, entries));
  Reached reached = Reach(program, entries);
  std::vector<Job> jobs;
  for (const auto &[name, functions] : reached.functions) {
    if (!IsAsked(spec, options, name)) continue;
    if (auto found = spec.cases.find(name); found != spec.cases.end()) {
      for (const Case &of_case : found->second) {
        jobs.push_back(
            {.name = name, .functions = functions, .of_case = of_case});
      }
    } else {
      jobs.push_back(
          {.name = name, .functions = functions, .of_case = std::nullopt});
    }
  }
  absl::FixedArray<absl::StatusOr<FunctionReport>> results(jobs.size());
  auto do_one = [&](const Job &job) {
    return Do(program, solver, reached, job, options);
  };
  RETURN_IF_ERROR(DoAll(jobs, options, do_one, std::span(results)));
  Report report;
  for (absl::StatusOr<FunctionReport> &result : results) {
    ASSIGN_OR_RETURN(FunctionReport function, std::move(result));
    report.functions.push_back(std::move(function));
  }
  // The proof of such a function takes for granted what each call by name is
  // checked for.
  for (const std::string &name : reached.pointed_to) {
    if (spec.required.contains(name) || spec.cases.contains(name)) {
      report.functions.push_back(
          {.name = name,
           .failures = {"may be called through a pointer, where what it "
                        "requires is not checked"}});
    }
  }
  if (constructors != ConstructorsOf(program, kNow)) {
    report.functions.push_back(
        {.name = "what runs before the entries",
         .failures = {"the versions have other constructors"}});
  }
  // Of one function alone, the others' lines are not to be judged.
  if (!options.only.has_value()) AddUnused(spec, report);
  report.differences = DifferencesOf(program);
  AssumeOfCallers(spec, entries, report);
  AssumeOfMembers(spec, report);
  AssumeOfPrograms(program, reached, report);
  AddGranted(report);
  return report;
}

}  // namespace bedrock
