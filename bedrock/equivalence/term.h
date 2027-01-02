// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a program computes, as expressions over what it was given: numbers of up
// to 64 bits, and memories of bytes or of whole numbers. Two equal expressions
// are one object, so that most of a proof that two programs agree is a
// comparison of pointers.
#ifndef BEDROCK_EQUIVALENCE_TERM_H_
#define BEDROCK_EQUIVALENCE_TERM_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/types/optional_ref.h"

namespace bedrock {

enum class Op : uint8_t {
  kConstant,
  kSymbol,  // any number of its width
  kLinear,  // constant + sum of coefficient * argument
  kMultiply,
  kUnsignedDivide,
  kUnsignedRemainder,
  kSignedDivide,
  kSignedRemainder,
  kAnd,
  kOr,
  kXor,
  kShiftLeft,
  kShiftRight,
  kArithmeticShiftRight,
  kEqual,
  kUnsignedLess,
  kSignedLess,
  kChoose,  // condition, then, else
  kZeroExtend,
  kSignExtend,
  kExtract,  // from bit `value` on
  kLoad,     // memory, address
  // Memories: their width is 0. But for a table, `value` is the width of a
  // cell, of which each address has its own, or 0 if they are bytes.
  kAnyMemory,
  kTable,   // a constant of the program (`value` is its index)
  kStore,   // memory, address, number
  kFill,    // memory, address, size, byte or cell
  kCopy,    // memory, address, memory read, address read, size
  kConcat,  // side by side, the lowest bits first
  kApply,   // what `name` makes of numbers: always the same of the same ones
};

struct Term {
  Op op;
  // In bits; 0 for a memory. A number of more than 64 is never a constant, but
  // has them side by side.
  int width = 0;
  uint64_t value = 0;  // of a constant, or what `op` says
  std::vector<const Term *absl_nonnull> arguments = {};
  // Of kLinear. Of a kSymbol, what Extent has, if it is a variable.
  std::vector<uint64_t> coefficients = {};
  std::string name = {};  // of kSymbol, kAnyMemory and kApply
  int id = 0;             // the order of making
};

using TermRef = const Term *absl_nonnull;

// source: Op above: which argument of a kFill the number is.
inline constexpr size_t kFillNumber = 3;
// source: Op above: which argument of a kCopy is the memory that is read.
inline constexpr size_t kReadMemory = 2;
// source: Op above: which one is the address there.
inline constexpr size_t kReadAddress = 3;
// source: Op above: which one is the size.
inline constexpr size_t kReadSize = 4;

// Of a variable on the stack, in bytes. The frame that has it is the outermost
// one if `depth` is 0.
struct Extent {
  uint64_t size = 0;
  uint64_t alignment = 1;
  uint64_t depth = 0;
};

// Makes terms and keeps them. Each function simplifies what it is given.
class Terms {
 public:
  // Those whose addresses may be somewhere, or nothing if it may be any.
  using Variables = std::optional<absl::btree_set<TermRef>>;
  using Others = absl::flat_hash_map<TermRef, TermRef>;

  TermRef Constant(int width, uint64_t value) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // NOLINTNEXTLINE(misc-no-recursion): one bit has no parts.
  TermRef Bool(bool value) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return Constant(1, value ? 1 : 0);
  }
  TermRef Symbol(int width,
                 std::string_view name) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // The address of a variable. No other variable is where it is.
  TermRef Variable(std::string_view name,
                   const Extent &extent) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef AnyMemory(std::string_view name) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // Any memory, or any number, that no other term is.
  TermRef FreshMemory(std::string_view hint,
                      int cell = 0) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef FreshSymbol(int width,
                      std::string_view hint) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Table(uint64_t index) ABSL_ATTRIBUTE_LIFETIME_BOUND;

  TermRef Add(TermRef a, TermRef b) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Subtract(TermRef a, TermRef b) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef AddConstant(TermRef a, uint64_t value) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Multiply(TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND,
                   TermRef b ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // A division, a remainder, a shift or a bitwise operation.
  TermRef Binary(Op op, TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND,
                 TermRef b ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Equal(TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND,
                TermRef b) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // `op` is kUnsignedLess or kSignedLess.
  TermRef Less(Op op, TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND,
               TermRef b ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Not(TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as terms are in terms.
  TermRef Both(TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND,
               TermRef b ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return Binary(Op::kAnd, a, b);
  }
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as terms are in terms.
  TermRef Either(TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND,
                 TermRef b ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return Binary(Op::kOr, a, b);
  }
  TermRef Choose(TermRef condition ABSL_ATTRIBUTE_LIFETIME_BOUND,
                 TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND,
                 TermRef b ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef ZeroExtend(TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND,
                     int width) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef SignExtend(TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND,
                     int width) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Extract(TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND, int first_bit,
                  int width) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Concat(std::span<const TermRef> parts) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Apply(int width, std::string_view name,
                std::vector<TermRef> arguments) ABSL_ATTRIBUTE_LIFETIME_BOUND;

  // Little-endian. Of cells one is read or written, and a size counts them.
  TermRef Load(TermRef memory, TermRef address,
               int width) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Store(TermRef memory, TermRef address,
                TermRef value) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Fill(TermRef memory ABSL_ATTRIBUTE_LIFETIME_BOUND, TermRef address,
               TermRef size, TermRef byte) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Copy(TermRef memory ABSL_ATTRIBUTE_LIFETIME_BOUND, TermRef to,
               TermRef from_memory, TermRef from,
               TermRef size) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // The same, with a store for each number of a few bytes. The solver knows
  // more of these, but what was not set is not seen as well.
  TermRef CopyWords(TermRef memory ABSL_ATTRIBUTE_LIFETIME_BOUND, TermRef to,
                    TermRef from_memory, TermRef from,
                    TermRef size) ABSL_ATTRIBUTE_LIFETIME_BOUND;

  // These tell Load what cannot be the address of a variable.
  // `term` was there before all variables: a number, or a memory with what is
  // in it.
  void Give(TermRef term) { given_.insert(term); }
  bool IsGiven(TermRef term) const { return given_.contains(term); }
  // The same of an address in something that was there. What it is an address
  // in is not a variable that is made later, even if the number is the same.
  void GiveAddress(TermRef term) {
    given_.insert(term);
    addresses_.insert(term);
  }
  // What the program does next depends on `decides`. So whatever it does may
  // say which number the address of a variable is that may be in them: from
  // here on any number may be it, even one that is not made of it.
  void Tell(std::span<const TermRef> decides) { Tell(VariablesIn(decides)); }
  // That of these variables, or of each.
  void Tell(absl::optional_ref<const absl::btree_set<TermRef>> variables);
  // The names of the variables that are told of. Another proof begins with
  // those of the one before it, as a loop comes back to what was seen before.
  const absl::btree_set<std::string> &told() const
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return told_names_;
  }
  void TellAgain(const absl::btree_set<std::string> &names) {
    told_names_ = names;
  }
  // What there is now was there before the variables that are made from here
  // on, and those are of deeper frames than `depth`.
  void Begin(uint64_t depth);
  // That `term`, a memory or a number that a call left, has no address of
  // another variable than these: the others were not there.
  void KnowsOnly(TermRef term, const absl::btree_set<TermRef> &variables);
  // What a call can find.
  struct Reach {
    // The variables: what it is given may be the address of one, or that may be
    // in what is in no variable, or in one that is found. Or it was told, as
    // what a call before could keep is, also if it is written over since.
    absl::btree_set<TermRef> found;
    // Those of them that are not found by what it is given alone.
    absl::btree_set<TermRef> held;
  };
  // A memory that a call outside left where `before` was.
  struct LeftByCall {
    TermRef before;
    // The variables whose addresses it has found, and of them those that it may
    // have left in what it wrote, or nothing if it may be any. It can't have
    // changed another, nor a constant: a call that does is undefined.
    std::optional<Reach> reach;
    // Whether it set all that was unset of those. If not, that is unset yet.
    bool sets = false;
  };
  void Left(TermRef memory, const LeftByCall &left) {
    left_.try_emplace(memory, left);
  }
  // What Left() says of `memory`, if a call left it.
  const LeftByCall *absl_nullable FindLeft(TermRef memory) const {
    auto found = left_.find(memory);
    return found == left_.end() ? nullptr : &found->second;
  }
  // What `name` makes of numbers and of what is in `memory`: where a property
  // is proven it has no address of a variable that is not there. Where others
  // are, it is another term, as what is known of a term holds wherever it is.
  TermRef ApplyInside(int width, std::string_view name,
                      std::vector<TermRef> arguments,
                      TermRef memory) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // The variables whose addresses may be in `terms`: in a number, or in what is
  // written to a memory. Nothing if it may be any. They are added to `others`.
  Variables VariablesIn(std::span<const TermRef> terms,
                        absl::btree_set<TermRef> others = {});
  // What a call can find that is given `given`, or nothing if that may be any.
  std::optional<Reach> ReachOf(TermRef memory, std::span<const TermRef> given);
  // Tells of each variable that it can find.
  void TellOfFound(TermRef memory, std::span<const TermRef> given);
  // `address` was calculated as a place in what is at `base`.
  void Derive(TermRef address, TermRef base);
  // The address `offset` bytes into what is at `base`.
  TermRef Within(TermRef base, uint64_t offset) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // `address` is where a global begins, of which each use is proven to stay in
  // it, or is taken to. `is_alone`: no other such global has a byte of it.
  void PlaceGlobal(TermRef address, bool is_alone) {
    globals_.insert_or_assign(address, is_alone);
  }
  // Of one that was placed.
  bool IsAlone(TermRef global) const { return globals_.at(global); }
  // The address of the one global that `address` is in.
  const Term *absl_nullable GlobalOf(
      TermRef address ABSL_ATTRIBUTE_LIFETIME_BOUND) const;
  // Whether no byte that is read at `address` is one that is written at
  // `written`, as they are in two variables or globals, or as one of them is in
  // a variable and the other is not.
  bool IsElsewhere(TermRef address, TermRef written);

  // `term` with each number that `facts` say is equal to another put for the
  // other, once. Where the facts hold, the two are equal.
  TermRef Replace(std::span<const TermRef> facts,
                  TermRef term ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // The same for each key and value of `others`, whose other keys it adds.
  TermRef ReplaceIn(Others &others, TermRef term ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // The same of a load, a store or a sum.
  TermRef ReplaceInMany(Others &others,
                        TermRef term ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;

  // As good as `goal`: where a part of an `or` says that a number does not have
  // a value, the others may take it that it has.
  TermRef WhereTheRestFails(TermRef goal ABSL_ATTRIBUTE_LIFETIME_BOUND)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;

  // The numbers that are part of an address in `goal` and by `facts` no more
  // than `most`.
  static std::vector<TermRef> SmallNumbers(std::span<const TermRef> facts,
                                           TermRef goal, uint64_t most);

 private:
  struct Hash {
    size_t operator()(TermRef term) const;
  };
  struct Same {
    bool operator()(TermRef a, TermRef b) const;
  };
  using Parts = std::vector<std::pair<TermRef, uint64_t>>;

  // `memory` without the last writes, as far as they are elsewhere.
  TermRef PastElsewhere(TermRef memory ABSL_ATTRIBUTE_LIFETIME_BOUND,
                        TermRef address);
  // `memory` without any write that is elsewhere, those before others too. The
  // solver does not know which variables an address can't be in, and would take
  // it to be in one.
  TermRef WithoutElsewhere(TermRef memory ABSL_ATTRIBUTE_LIFETIME_BOUND,
                           TermRef address) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // What a load gives of which the last write to `memory` has a part, as its
  // two halves: in the end that part is known apart from the rest.
  TermRef LoadHalves(TermRef memory, TermRef address,
                     int width) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // Whether the number, or what is in the memory, was there before `variable`,
  // so has not its address.
  bool IsOlder(TermRef term, TermRef variable);
  // Whether a number that was given may be the address of a variable that came
  // later, for one who knows that address.
  bool MayBeGuessed(TermRef given) const { return !addresses_.contains(given); }
  // What `term` is made of. A number that is read says which place it was read
  // from, as in a table that has each number at itself, and a memory says where
  // it was written. But which variable or global a place is in says nothing.
  std::vector<TermRef> NumbersIn(TermRef term) const;
  // A number, or a memory, of which only what is read at `at` is asked for. If
  // that is null, all of it is.
  struct Seen {
    TermRef term;
    const Term *absl_nullable at;
  };
  static void AddAll(std::span<const TermRef> terms, std::vector<Seen> &open);
  // What `write` writes, where, and how much.
  void AddWritten(TermRef write, std::vector<Seen> &open) const;
  void AddPartsOf(TermRef term, std::vector<Seen> &open) const;
  // The same of the part of a memory that is read, if it is one that was
  // written or that a call left. What that call left is added to `variables`.
  bool AddPartOf(const Seen &memory, std::vector<Seen> &open,
                 absl::btree_set<TermRef> &variables);
  // Whether it may be in a variable that is not one of `found`.
  bool MayBeInAnother(TermRef address, const absl::btree_set<TermRef> &found);
  // The variables in `term`, if that is known without its parts.
  bool AddKnown(TermRef term, absl::btree_set<TermRef> &variables) const;
  // Those in `open`, and `variables`.
  Variables VariablesOf(std::vector<Seen> open,
                        absl::btree_set<TermRef> variables);
  // The variables whose addresses may be in one of `objects`, or in what is in
  // no variable.
  Variables HeldBy(TermRef memory, absl::btree_set<TermRef> objects);
  // What says where in a variable or a global `address` is, or `address` itself
  // if it is not known to be in one.
  std::vector<TermRef> OffsetIn(TermRef address) const;

  TermRef Keep(Term term) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef Make(Op op, int width, std::vector<TermRef> arguments,
               uint64_t value = 0) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // The 64 bits of `a` and `b` that belong together, or fewer at the end, the
  // lowest first.
  std::vector<std::pair<TermRef, TermRef>> WordsOf(TermRef a, TermRef b);
  // One term for the two side by side, if they are constants or neighbours.
  const Term *absl_nullable Joined(TermRef low,
                                   TermRef high) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // What `a` and `b` have in common, if one of them is minus a bit: the other,
  // where that is 1.
  const Term *absl_nullable Masked(TermRef a,
                                   TermRef b) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // The one number whose low bits are one of them, and whose next ones are the
  // other, which was shifted there, if they are so.
  const Term *absl_nullable SideBySide(TermRef a,
                                       TermRef b) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // One of these, if `op` is theirs.
  const Term *absl_nullable Joined(Op op, TermRef a,
                                   TermRef b) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef LessByWords(Op op, TermRef a,
                      TermRef b) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // Extract, of a number that was widened or shifted, if it is of what that was
  // made of.
  const Term *absl_nullable ExtractOfInner(TermRef a, int first_bit, int width)
      ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // Extract, of kConcat and of the low bits of kLinear.
  TermRef ExtractOfParts(TermRef a, int first_bit,
                         int width) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  TermRef LowBitsOfSum(TermRef sum, int width) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  // Makes one part of the bits that say which value a number has: of a == 1 and
  // a == 2, that a is one of them.
  void JoinValues(int width, Parts &parts);
  TermRef Linear(int width, uint64_t constant,
                 Parts parts) ABSL_ATTRIBUTE_LIFETIME_BOUND;
  static void Split(TermRef term, uint64_t factor, uint64_t &constant,
                    Parts &parts);

  // Whether `value` has no address of a variable, where a property is proven.
  bool KnowsNone(TermRef value);

  std::deque<Term> terms_;
  absl::flat_hash_set<TermRef, Hash, Same> known_;
  int fresh_ = 0;
  absl::flat_hash_set<TermRef> given_;
  absl::flat_hash_set<TermRef> addresses_;  // of given_, those of GiveAddress
  absl::btree_set<TermRef> variables_;
  absl::btree_set<TermRef> told_;
  absl::btree_set<std::string> told_names_;  // of some there is no term yet
  size_t begun_ = 0;                         // how many terms there were
  uint64_t depth_ = 0;
  absl::flat_hash_map<TermRef, absl::btree_set<TermRef>> known_to_;
  absl::flat_hash_map<TermRef, LeftByCall> left_;
  // What an address was calculated from, null if that is not one thing.
  absl::flat_hash_map<TermRef, const Term *absl_nullable> bases_;
  absl::flat_hash_map<std::pair<TermRef, TermRef>, bool> is_older_;
  absl::flat_hash_map<TermRef, bool> globals_;
};

// The lowest `width` bits.
uint64_t Bits(uint64_t value, int width);
// The most that has so many bits, without a sign.
uint64_t MostOf(int width);
// The number that the lowest `width` bits are in two's complement.
int64_t SignedBits(uint64_t value, int width);

inline bool IsConstant(TermRef term) { return term->op == Op::kConstant; }
inline bool IsTrue(TermRef term) {
  return IsConstant(term) && term->width == 1 && term->value == 1;
}
inline bool IsFalse(TermRef term) {
  return IsConstant(term) && term->width == 1 && term->value == 0;
}

// If `term` is Terms::Variable.
std::optional<Extent> ExtentOf(TermRef term);
// The variable that an address is in.
const Term *absl_nullable VariableOf(
    TermRef address ABSL_ATTRIBUTE_LIFETIME_BOUND);

// The width of the cells of a memory, 0 if they are bytes.
inline int CellOf(TermRef memory) {
  return memory->op == Op::kTable ? 0 : static_cast<int>(memory->value);
}

// For people: cut where it is deep.
// chosen: more would fill the screen.
inline constexpr int kTextDepth = 5;
std::string Text(TermRef term, int depth = kTextDepth);

// The most that `term` may be by `facts`, without a sign.
uint64_t Most(std::span<const TermRef> facts, TermRef term);

// Whether `goal`, that one number is less than another, or is not, follows from
// how large the parts of the two may be by `facts`. Solvers that look at bits
// are slow at this. False says nothing.
bool FollowsFromSizes(Terms &terms, std::span<const TermRef> facts,
                      TermRef goal);

// The commands of SMT-LIB that ask whether all of `facts` can hold and `goal`
// not. `tables` are the bytes of each kTable, or nothing of one that may have
// any. Each of `unknown` may be any number: if `goal` follows even so, it
// follows.
std::string Question(std::span<const TermRef> facts, TermRef goal,
                     std::span<const std::vector<uint8_t>> tables,
                     std::span<const TermRef> unknown = {});

// The same of whole numbers instead of bits, which a solver finds in no time
// where a few numbers are added and compared. What is not made of sums,
// comparisons and choices may be any number, but for what is read twice in one
// place. So what follows even so follows, and that `goal` does not says
// nothing.
std::string QuestionOfSums(std::span<const TermRef> facts, TermRef goal);
// Whether `goal` has a sum that QuestionOfSums tells.
bool HasSum(TermRef goal);
// The numbers and bits that the question has `term` made of, and that may be
// any there, in the order of making.
std::vector<TermRef> NumbersOfSums(TermRef term);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_TERM_H_
