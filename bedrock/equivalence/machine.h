// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs one version of a program on terms, up to the next event that both
// versions have to agree on.
#ifndef BEDROCK_EQUIVALENCE_MACHINE_H_
#define BEDROCK_EQUIVALENCE_MACHINE_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/program.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/term.h"

namespace bedrock {

// What the names of numbers and memories begin with that nobody has set. No
// name of a program begins so (ir.cc).
inline constexpr std::string_view kUndefined = "?undefined";
// The same, if it is only so on some ways, or of a part.
inline constexpr std::string_view kPerhapsUndefined = "?perhaps undefined";

// A property and its predicates may ask this function whether so many bytes at
// an address are of one object that is there (object.h). No program has a body
// of it.
inline constexpr std::string_view kHasObject = "bedrock_has_object";
// The same, and whether the object has no other byte.
inline constexpr std::string_view kIsObject = "bedrock_is_object";

// The same of whether so many bytes at an address are of one object that is
// there, and each was set. The facts that tell of it begin with this name.
inline constexpr std::string_view kIsSet = "bedrock_is_set";
// What a memory is called whose bytes a stand-in left: any, but each that was
// set before still is. No name of a program begins so (ir.cc).
inline constexpr std::string_view kLeftSet = "?left as set as before";

// Whether a function is one of LLVM's language that the comparison has to know.
// The others both versions have to call alike, as a function outside: to stop,
// to clear registers of the processor, and to read the arguments past those
// that a function names, which its callers pass alike.
bool IsIntrinsic(std::string_view name);

// What an assumption about a function outside of the program begins with. The
// symbol of the function is the rest.
inline constexpr std::string_view kOutside = "a call outside, of ";
// The same, of a way of the proof that ends in such a call.
inline constexpr std::string_view kStops = "a way that ends in a call of ";
// What an assumption is called that a byte which is read was set, where the
// program did not do so: a caller gave it, or a call outside left it.
inline constexpr std::string_view kSetByOthers = "what others set";

// What a function of a `stand_in` line is made of, by the names that crux has
// for the same (bedrock/proof/crucible.h). Whatever calls one:
// - kAssume: no way goes on where its first argument is 0.
// - kAssert: that is proven not to be 0.
// - kAnyBytes: the memory at the first argument has any bytes, as many as the
//   second says. If some of the variable there was unset, they may be, too.
// - kAnyByte, kAnyNumber: returns any.
// What is any may be an address that is in the memory, or that the stand-in was
// given, and of no other variable.
inline constexpr std::string_view kAssume = "crucible_assume";
inline constexpr std::string_view kAssert = "crucible_assert";
inline constexpr std::string_view kAnyBytes = "crucible_havoc_memory";
inline constexpr std::string_view kAnyByte = "crucible_int8_t";
inline constexpr std::string_view kAnyNumber = "crucible_int64_t";

// Whether a value depends on what nothing has set.
enum class Unset : uint8_t { kNo, kPerhaps, kYes };
Unset FindUnset(Terms &terms, TermRef term);
// The same of all that is in `memory`: perhaps, if some of it was set.
Unset UnsetOfMemory(Terms &terms, TermRef memory);
// Whether something unset may be in it that is not of a variable on the stack.
bool MayGiveUnset(Terms &terms, TermRef memory);
// Of each byte that `variable` has in `memory`, whether it may be unset.
std::vector<bool> UnsetBytes(Terms &terms, TermRef memory, TermRef variable);
// Whether some of what `address` may be the address of may be unset.
bool MayBeUnsetAt(Terms &terms, TermRef memory, TermRef address);

// A variable on the stack that only its function reads and writes. Offsets
// into it are the addresses of `content`.
struct Variable {
  TermRef content;
  const Type *absl_nonnull type;
  uint64_t alignment = 1;
};

struct Frame {
  const Function *absl_nonnull function;
  size_t block = 0;
  size_t next = 0;  // the instruction
  // How often a way came to each block, if it is `from_entry` (spec.h).
  absl::btree_map<size_t, int> arrivals = {};
  absl::btree_map<std::string, TermRef> registers = {};
  absl::btree_map<std::string, Variable> variables = {};
  // What registers with addresses point to, where the code says so.
  absl::btree_map<std::string, const Type *absl_nonnull> pointees = {};
  // Whether it is a predicate, whose result is wanted.
  bool is_predicate = false;
  // Where a property is proven: the addresses and sizes of what nobody reads
  // after its return.
  std::vector<std::pair<TermRef, uint64_t>> dead = {};
  // There, too: what it is declared to be, and is checked on the way.
  absl::btree_set<std::string> declared = {};
};

struct Machine {
  Version version;
  std::vector<Frame> frames = {};
  TermRef memory;
  std::vector<TermRef> fields = {};  // by Program::fields
  // The volatile uses, one in the other, or nothing if there was none.
  const Term *absl_nullable uses = nullptr;
  // How often each variable began to live, for the names of what it holds then.
  absl::btree_map<std::string, int> lives = {};
  // The addresses of variables that have ended, where a property is proven.
  absl::btree_set<TermRef> gone = {};
  // Whether a call may have ended what the facts say is there.
  bool may_have_freed = false;
  // The last call that ended nothing but may have made objects, or 0. What
  // kHasObject gave before it is no answer after it, where it said that none
  // is there.
  uint64_t made_by = 0;
  int blocks = 0;  // since both versions were at one place
};

// What holds on one way through a piece of the program.
struct Path {
  std::vector<TermRef> facts = {};
  // The facts that tell of objects (kHasObject, kIsObject, kIsSet). They are of
  // no use to another question, and would only make it slower.
  std::vector<TermRef> objects = {};
  absl::flat_hash_map<TermRef, bool> known = {};
  absl::flat_hash_map<TermRef, TermRef> numbers = {};
  // What the old version did that may be undefined: the new one may do it too.
  absl::btree_map<std::string, std::vector<std::vector<TermRef>>> done = {};
  // The structs, by type and address, of which the old version used a member.
  // They are there as a whole.
  absl::btree_set<std::pair<std::string, TermRef>> structs = {};
  // The fields with limits that were written, and with what.
  std::vector<std::pair<size_t, TermRef>> written = {};
  // What an allocator gave: its address and size.
  std::vector<std::pair<TermRef, TermRef>> allocated = {};
};

struct Event {
  enum class Kind : uint8_t {
    kPlace,       // the begin of a block where both are compared
    kCall,        // of a function that is compared on its own, or unknown
    kReturn,      // of the outermost function
    kImpossible,  // the program is undefined
  };
  Kind kind;
  std::string place = {};
  // Of a call. The callee is the old name, or a term.
  std::string callee = {};
  const Term *absl_nullable callee_address = nullptr;
  std::vector<TermRef> arguments = {};
  const Type *absl_nullable type = nullptr;
  std::string result = {};
  Extension extension = Extension::kNone;  // of the result of a call
  std::vector<Extension> extensions = {};  // of the arguments
  const Instruction *absl_nullable call = nullptr;
  // Of an allocator: the arguments, where `arguments` has the sizes that
  // structs had in the old version.
  std::vector<TermRef> asked = {};
  const Allocator *absl_nullable allocator = nullptr;
  bool is_release = false;
  const Term *absl_nullable value = nullptr;  // of a return
};

// What the machine asks of the proof.
class Oracle {
 public:
  Oracle() = default;
  Oracle(const Oracle &) = delete;
  Oracle &operator=(const Oracle &) = delete;
  Oracle(Oracle &&) = delete;
  Oracle &operator=(Oracle &&) = delete;
  virtual ~Oracle();
  // Whether `goal` holds wherever the facts of `path` do.
  virtual absl::StatusOr<Answer> AnswerTo(const Path &path, TermRef goal) = 0;
  // The same, for who does without what is not proven.
  absl::StatusOr<bool> Proves(const Path &path, TermRef goal);
  virtual bool IsPlace(Version version, const Function &function,
                       size_t block) = 0;
  // The new version does what the old one did not, and that may be undefined.
  // `answer` is what the solver said of it.
  virtual void Owes(const Machine &machine, std::string_view what,
                    Answer answer) = 0;
  // What `status` of a way is for the others: nothing, if they are looked at
  // all the same.
  virtual absl::Status EndsWay(absl::Status status) = 0;
  // Something that the specification says is not so.
  virtual void Fails(const Machine &machine, std::string_view what,
                     Answer answer) = 0;
  // Something that a program does, and that may be undefined for all that is
  // known here.
  virtual void TakesForGranted(const Machine &machine,
                               std::string_view what) = 0;
  // The new version read `value` of a field that may differ. Adds what is known
  // of it to `path`, and returns the same number, maybe in other words.
  virtual absl::StatusOr<TermRef> Learn(Path &path, size_t field,
                                        TermRef value) = 0;
};

class Runner {
 public:
  using Next = absl::FunctionRef<absl::Status(Machine, Path, Event)>;

  Runner(const Program &program ABSL_ATTRIBUTE_LIFETIME_BOUND,
         Terms &terms ABSL_ATTRIBUTE_LIFETIME_BOUND,
         Oracle &oracle ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : program_(program), terms_(terms), oracle_(oracle) {}

  // Calls `next` for each event that comes next, on each way there.
  absl::Status Run(Machine machine, Path path, Next next);

  // That so many bytes at `address` are of one object, after the call
  // `made_by` (Machine).
  TermRef IsObject(TermRef address, TermRef size, uint64_t made_by);
  // The same, and that it has no other byte.
  TermRef WholeAfter(TermRef address, TermRef size, uint64_t made_by);
  // Adds that what `path` knows to be whole is so after the call `made_by` too,
  // which ended nothing. With 0 there was no such call.
  void KeepWholes(Path &path, uint64_t made_by);

  // Adds to `path` what a call that ended no object is declared to give: null
  // or an object, of a size that it is given (`allocsize` of LLVM). Returns
  // whether it is.
  bool GiveBlock(const Machine &machine, Path &path, const Event &event,
                 TermRef result);

  // Adds to `path` what the type of a claim's parameter says of `argument`: how
  // large the object is whose address it is, and what it is a multiple of.
  void GiveObject(Path &path, TermRef argument,
                  std::span<const std::string> promises);

  // A machine at the begin of `function`.
  static Machine Enter(Version version, const Function &function,
                       std::span<const TermRef> arguments, TermRef memory,
                       std::vector<TermRef> fields);

  // Whether `condition` has a kHasObject, kIsObject or kIsSet in it. Assume
  // puts it apart then.
  bool TellsOfObject(TermRef condition);
  // Adds that `condition` is `value`.
  void Assume(Path &path, TermRef condition, bool value);
  // Whether the path says so without a proof.
  std::optional<bool> Decide(const Path &path, TermRef condition) const;
  // The same of an `and` or an `or`: Assume() keeps the parts of what is so,
  // not the whole.
  std::optional<bool> DecideByParts(const Path &path, TermRef condition) const;

  // The registers that block `block` or a later one reads, besides those that
  // it sets.
  const absl::btree_set<std::string> &Live(
      const Function &function, size_t block) ABSL_ATTRIBUTE_LIFETIME_BOUND;

  // Sets the fields of what an allocator gave, or of a struct that is cleared.
  void ClearField(Machine &machine, size_t field, TermRef address,
                  std::span<const Program::Span> spans);

  static std::string Place(const Machine &machine);
  // The calls that it is in, from the first function on.
  static std::string CallsOf(const Machine &machine);
  // Whether `address` is that of a field with a memory of its own, or in it.
  bool IsOfField(TermRef address) const;
  // That who calls the function of the last frame knows that it writes `field`,
  // or reads it, since Program::AccessOf has it.
  absl::Status IsSeen(const Machine &machine, size_t field, bool reads) const;
  // The address of a variable that only its function uses.
  struct Local {
    size_t frame;
    std::string name = {};
    TermRef offset;
  };
  std::optional<Local> FindLocal(TermRef address) const;
  // Only of addresses of the program and its stack, of constants, and of what a
  // property is given. For a property, also what is made of them.
  bool IsClosed(TermRef term) const;
  bool HasProperties() const;
  // Which frame is that of the stand-in, if `event` is a call that only one may
  // make.
  std::optional<size_t> StandInOf(const Machine &machine,
                                  const Event &event) const;

  // Drops the registers of a frame that waits for a call which it does not read
  // after it. So the same ones are there on each way to a place.
  void KeepLive(Frame &frame);

  // Calls `next` with the result of `predicate` where `machine` is, on each way
  // through it. The predicate has a meaning, always the same, also where a
  // program would be undefined.
  using Answered = absl::FunctionRef<absl::Status(Path, TermRef)>;
  absl::Status Ask(const Machine &machine, Path path, const Function &predicate,
                   std::vector<TermRef> arguments, Answered next);
  // The same, with what `function` returns, which may be any number.
  absl::Status AskNumber(const Machine &machine, Path path,
                         const Function &function,
                         std::vector<TermRef> arguments, Answered next);
  // That the fields keep to their ranges and extents, wherever `machine` wrote.
  // This is asked at an event only: by then the old version may have done what
  // is only defined with a value in its range.
  absl::Status KeepsLimits(const Machine &machine, Path &path);
  // That `memory`, of a field, has kept to them so far.
  void Keeps(TermRef memory) { kept_.insert(memory); }
  // What it loads, past all calls that can't have changed it.
  TermRef LoadBeforeCalls(TermRef memory, TermRef address, int width);
  // After a call that may free memory.
  static void Forget(Path &path);
  // What the parameters of `predicate` name at `machine` (NamedAt). Of what is
  // trusted after a call, those after the first `given`, which the call gives.
  absl::StatusOr<std::vector<TermRef>> ArgumentsOf(
      const Machine &machine, const Function &predicate,
      std::optional<size_t> given = std::nullopt);
  // The same of `arguments`, by the names of the parameters of `function`, or
  // in order if it has none.
  static absl::StatusOr<std::vector<TermRef>> ArgumentsOf(
      const Function &function, const std::vector<TermRef> &arguments,
      const Function &predicate);

 private:
  struct Target {
    enum class Kind : uint8_t { kMemory, kField, kLocal, kTable } kind;
    TermRef address;  // in what `kind` says
    size_t field = 0;
    size_t frame = 0;
    std::string variable = {};
    size_t table = 0;
    const Global *absl_nullable global = nullptr;
  };

  TermRef Evaluate(const Machine &machine, const Value &value);
  std::vector<TermRef> EvaluateAll(const Machine &machine,
                                   std::span<const Value> values);
  // A place in a variable whose address goes further.
  struct InVariable {
    std::string_view name;
    TermRef address;  // where it begins
    TermRef offset;
    uint64_t size = 0;
    uint64_t alignment = 0;
  };
  std::optional<InVariable> FindVariable(TermRef address);
  // Whether it is the program of a property (property.h), and not a predicate
  // or the program that it is compared with. There, all that `Defined` is told
  // has to be proven.
  bool IsProved(const Machine &machine) const;
  // Whether nothing is left to ask of `condition`.
  static bool IsSettled(const Machine &machine,
                        const Term *absl_nullable condition);
  // Adds that `condition` is `value` to those of the facts where it belongs.
  void AddFact(Path &path, TermRef condition, bool value);
  // A whole object, which is there unless `unless` holds.
  struct Whole {
    TermRef address;
    TermRef size;
    std::optional<TermRef> unless = {};
    uint64_t made_by = 0;  // Machine
  };
  // The one that a fact of Path::objects tells of.
  std::optional<Whole> WholeIn(TermRef fact);
  // None if the global at `address` may share bytes with another.
  std::optional<Whole> WholeOfGlobal(TermRef address);
  // Adds what follows from such a fact: that the object is there, and that it
  // is apart from the others. With a global, that is added where it is used.
  void AddWhole(Path &path, TermRef fact);
  // Adds that `whole` is apart from each that the facts tell of, or is that.
  void AddPairs(Path &path, const Whole &whole);
  void AddPair(Path &path, const Whole &one, const Whole &other);
  // That `condition` holds, or that what has none is only listed.
  absl::Status MustBe(const Machine &machine, Path &path, std::string_view what,
                      const Term *absl_nullable condition);
  // That no input comes here. Of two programs, the old one is taken not to.
  absl::Status MustNotBe(const Machine &machine, Path &path,
                         std::string_view what);
  // That the place is one of `alignment`, where a property is proven.
  absl::Status IsAtMultiple(const Machine &machine, Path &path,
                            const Target &target, std::string_view what,
                            uint64_t alignment);
  // Whether `size` bytes at `address` are proven to be in an object that `path`
  // tells of, or in a global variable.
  absl::StatusOr<bool> StaysInObject(const Machine &machine, const Path &path,
                                     TermRef address, TermRef size,
                                     const Term *absl_nullable base = nullptr);
  // The same of the objects alone, which are all still there.
  absl::StatusOr<bool> StaysInKnownObject(const Path &path, TermRef address,
                                          TermRef size,
                                          const Term *absl_nullable base);
  // That `size` bytes at `address` are in a global variable, if it is in one.
  const Term *absl_nullable IsInGlobal(TermRef address, TermRef size,
                                       const Term *absl_nullable base);
  // Whether the bytes there are the program's own: of a variable, of which it
  // is known what was not set, or of a global one, which begins with all set.
  bool IsOfTheProgram(TermRef address);
  // Whether some of `read` is not what the program wrote, nor of what is its
  // own.
  bool IsOfOthers(TermRef read);
  // Says that `size` bytes at `address`, which the program reads and did not
  // set, are taken to be set, if that is not known.
  absl::Status SetByOthers(const Machine &machine, const Path &path,
                           TermRef address, TermRef size);
  // The same of `read`, which was loaded just now from `target`, if some of it
  // is not what the program wrote.
  absl::Status LoadsWhatIsSet(const Machine &machine, const Path &path,
                              const Target &target, TermRef read);
  // What kIsSet gives of `address` and `size`.
  absl::StatusOr<TermRef> IsSet(const Machine &machine, const Path &path,
                                TermRef address, TermRef size);
  // The memory without what a predicate wrote last to variables of its own,
  // which are gone after it, unless `address` may be in one. So what it says of
  // the program is known after it.
  static TermRef ProgramMemory(const Machine &machine, TermRef address);
  // Whether each of `size` bytes at `place` is known to be set. Nothing is
  // said of whether they are there.
  absl::StatusOr<bool> IsKnownSet(const Machine &machine, const Path &path,
                                  TermRef place, TermRef size);
  // That the byte at `address` in `memory` is set, if one of `facts`, which
  // tell of what is, or a write says so. What is not known is false, so this is
  // only to be proven and not to be assumed. `found` has the answers so far.
  using SetBytes = absl::flat_hash_map<std::pair<TermRef, TermRef>, TermRef>;
  TermRef IsByteSet(std::span<const TermRef> facts, TermRef memory,
                    TermRef address, SetBytes &found);
  // The same where `write`, or the call that left it, is the last one: `before`
  // is the answer without it. A call leaves a byte as set as it was, but for a
  // `sets` line.
  TermRef IsByteSetBy(std::span<const TermRef> facts, TermRef write,
                      TermRef address, TermRef before, SetBytes &found);
  // What kHasObject gives of `address` and `size`.
  absl::StatusOr<TermRef> HasObject(const Machine &machine, const Path &path,
                                    TermRef address, TermRef size);
  // What kIsObject gives of them.
  TermRef IsObject(const Machine &machine, TermRef address, TermRef size);
  // That `size` bytes from `offset` on are in what has `all`.
  TermRef IsInside(TermRef offset, TermRef size, TermRef all);
  // That those at `address` are in `object`, which has `all`, and `base`, from
  // which the address was made, is too.
  TermRef AreInside(TermRef object, TermRef all, TermRef address, TermRef size,
                    const Term *absl_nullable base);
  // The same as MultipleOf, but also if only the facts of `path` say so.
  absl::StatusOr<const Term *absl_nullable> IsMultiple(const Machine &machine,
                                                       const Path &path,
                                                       TermRef address,
                                                       uint64_t number);
  // That `size` bytes at `address` are of one variable, if they are of any.
  absl::Status StaysInVariable(const Machine &machine, Path &path,
                               std::string_view what, TermRef address,
                               TermRef size,
                               const Term *absl_nullable base = nullptr);
  // Whether what is done at `target` is not to be what another version did.
  bool IsNotCompared(const Machine &machine, const Target &target) const;
  // That such a use is defined.
  absl::Status UseAlone(const Machine &machine, Path &path, TermRef address,
                        uint64_t size, bool writes, uint64_t alignment);
  // That the read of a copy is, and that what it reads is set.
  absl::Status CopiesFrom(const Machine &machine, Path &path, TermRef from,
                          TermRef size);
  // The same of a fill, a copy or a move.
  absl::Status CopyAlone(const Machine &machine, Path &path,
                         std::string_view name, TermRef to, TermRef size,
                         TermRef from);
  // That memcpy, if `name` is that, copies nothing to a part of itself.
  absl::Status IsApart(const Machine &machine, Path &path,
                       std::string_view name, TermRef to, TermRef size,
                       TermRef from);
  // The same of a struct that is copied by its members.
  absl::Status MembersAreApart(Machine &machine, Path &path,
                               std::string_view name, TermRef to, TermRef size,
                               TermRef from);
  // Whether the bytes at `to` are none of those at `from`, or all.
  TermRef AreApart(TermRef to, TermRef size, TermRef from);
  // That `base`, from which an address in `target` was made, is in it too.
  absl::Status IsMadeIn(const Machine &machine, Path &path,
                        const Target &target, TermRef base);
  // That `address`, made from `base`, is of the same object. `by_one` index:
  // several might lead away from the object and back.
  absl::Status PointsInto(Machine &machine, Path &path, TermRef base,
                          TermRef address, bool by_one);
  // That a function that is called could be read.
  absl::Status IsRead(const Machine &machine, const std::string &callee) const;
  // That what `event`, of a stand-in, is given was set, and that what it writes
  // is there.
  absl::Status OfStandIn(const Machine &machine, Path &path,
                         const Event &event);
  // That `values` were set, where `what` needs them.
  absl::Status AreSet(const Machine &machine, Path &path, std::string_view what,
                      std::span<const TermRef> values);
  // That the address is one that may be called, if it is of an address.
  absl::Status CallsPointer(const Machine &machine, Path &path,
                            const Event &event);
  // That a function that is not of the program does what is defined, and leaves
  // what is set, if no line of the specification is about it. Of what called
  // it, that it returns and uses no memory, where that is declared.
  absl::Status GoesOutside(const Machine &machine, Path &path,
                           const Event &event);
  // That what the outermost function returns was set.
  absl::Status IsResult(const Machine &machine, Path &path,
                        const Term *absl_nullable value);
  // To the caller of the last frame.
  absl::Status GoBack(Machine &machine, Path &path,
                      const Term *absl_nullable value);
  // The same as Ways, of what was set.
  absl::StatusOr<std::vector<std::pair<std::string, Path>>> SetWays(
      const Machine &machine, Path path, const Instruction &instruction);
  // A way at a branch that is yet to be gone: to the block `label`.
  struct Way {
    Machine machine;
    std::string label;
    Path path;
    int choices;  // branches with more than one way on the way to here
  };
  // Goes on to where a way ends, which `next` is told of, or branches: then its
  // ways are added to `waiting`, the first one last.
  absl::Status GoStraight(Machine machine, Path path, int choices, Next next,
                          std::vector<Way> &waiting);
  // At a branch or a switch: its ways are added to `waiting`, the first one
  // last.
  absl::Status Fork(Machine machine, Path path, const Instruction &instruction,
                    int choices, std::vector<Way> &waiting);
  // Does a call or a return. What it tells of it, if anything goes out.
  absl::StatusOr<std::optional<Event>> CallOrReturn(
      Machine &machine, Path &path, const Instruction &instruction);
  // Where the code says that it never comes to.
  absl::Status ComesToNone(Machine machine, Path path, Next next);
  // A parameter or variable of the source, by what `frame` calls it.
  struct Named {
    const Frame *absl_nonnull frame;
    std::string name;
  };
  // What the source calls `name`, which `predicate` asks for: in the last
  // frame, or in the only other one.
  static absl::StatusOr<Named> NamedAt(const Machine &machine,
                                       const std::string &name,
                                       const Function &predicate);
  // What it is to a predicate that takes a `type`: if it is a variable, what
  // that holds.
  TermRef HeldBy(const Machine &machine, const Named &named, TypeRef type);
  // A memory that has the same at `address` as `memory`: one from before the
  // last calls, if they can't have changed what is there.
  TermRef BeforeCalls(TermRef memory ABSL_ATTRIBUTE_LIFETIME_BOUND,
                      TermRef address);
  // What it loads, as simple as `path` lets it be.
  absl::StatusOr<TermRef> LoadPast(const Path &path, TermRef memory,
                                   TermRef address, int width);
  // Makes a variable, and returns its address.
  TermRef Allocate(Machine &machine, const Instruction &instruction);
  // What a comparison, and what a cast, gives.
  TermRef Compared(std::string_view word, std::span<const TermRef> operands);
  absl::StatusOr<TermRef> Converted(Machine &machine, Path &path,
                                    const Instruction &instruction,
                                    TermRef value, TypeRef type);
  // `make` of the operands, or of each element of vectors.
  using OfElement = absl::FunctionRef<absl::StatusOr<TermRef>(
      TypeRef, std::span<const TermRef>)>;
  absl::StatusOr<TermRef> OfEach(const Instruction &instruction,
                                 std::span<const TermRef> operands,
                                 OfElement make);
  // Of two vectors of `count` elements, one behind the other, one of them, or
  // any number if `index` is -1.
  TermRef ElementOf(std::span<const TermRef> two, int index, int count);
  // What takes a value of several numbers apart, or puts one together.
  absl::StatusOr<TermRef> OfElements(const Machine &machine,
                                     const Instruction &instruction);
  // What a choice gives if it says how exact a number has to be.
  TermRef Flagged(const Instruction &instruction,
                  TermRef value ABSL_ATTRIBUTE_LIFETIME_BOUND);
  // `whole` with `part` from bit `begin` on.
  TermRef With(TermRef whole, int begin, TermRef part);
  // What a `ret` gives, if anything. What was on the stack is gone then.
  const Term *absl_nullable Leave(Machine &machine,
                                  const Instruction &instruction);
  // Begins `callee`, by a call that `event` tells of.
  absl::Status GoIn(Machine &machine, Path &path, const Function &callee,
                    const Event &event, const Instruction &call);
  absl::Status Step(Machine &machine, Path &path,
                    const Instruction &instruction);
  // Adds one of `operands` to those that are volatile.
  void Watch(Machine &machine, std::string_view what,
             std::vector<TermRef> operands);
  // The same of a fill, if it is volatile.
  absl::Status WatchFill(Machine &machine, const Instruction &instruction);
  static uint64_t AlignmentAt(const Instruction &instruction);
  // That a loaded `value` is at least the first number of `range`, and less
  // than the other.
  absl::Status IsInItsRange(Machine &machine, Path &path, TermRef value,
                            std::pair<uint64_t, uint64_t> range);
  // What a load, and what an operation on numbers, gives.
  absl::StatusOr<TermRef> Loaded(Machine &machine, Path &path,
                                 const Instruction &instruction);
  absl::StatusOr<TermRef> Computed(Machine &machine, Path &path,
                                   const Instruction &instruction);
  // What an operation on two numbers gives: Arithmetic has the integers of up
  // to 64 bits, and WideArithmetic the others.
  absl::StatusOr<TermRef> Calculated(Machine &machine, Path &path,
                                     const Instruction &instruction,
                                     std::span<const TermRef> operands);
  // That the product of two signed numbers fits its width. Of 64 bits it is
  // there only if it is proven.
  absl::StatusOr<const Term *absl_nullable> FitsSigned(const Machine &machine,
                                                       const Path &path,
                                                       TermRef a, TermRef b);
  absl::StatusOr<TermRef> Arithmetic(Machine &machine, Path &path,
                                     const Instruction &instruction,
                                     std::span<const TermRef> operands);
  // The sum or the difference, of any width.
  TermRef SumOf(TermRef a, TermRef b, bool subtracts);
  // What the intrinsic `name` gives if it adds or subtracts: the number, and
  // whether it has wrapped.
  std::optional<TermRef> WithOverflow(std::string_view name,
                                      std::span<const TermRef> operands);
  // Of WideArithmetic. WideShift has a number
  // for a constant that it knows, and otherwise what is only always the same.
  TermRef WideProduct(TermRef a, TermRef b);
  TermRef WideShift(std::string_view word,
                    TermRef a ABSL_ATTRIBUTE_LIFETIME_BOUND, TermRef by);
  absl::StatusOr<TermRef> WideArithmetic(Machine &machine, Path &path,
                                         const Instruction &instruction,
                                         TermRef a, TermRef b);
  absl::Status Atomic(Machine &machine, Path &path,
                      const Instruction &instruction);
  absl::StatusOr<TermRef> Address(Machine &machine, Path &path,
                                  const Instruction &instruction);
  absl::StatusOr<Target> Find(const Machine &machine, TermRef address) const;
  // That `size` bytes at `target` may be used, whose address is said to be a
  // multiple of `alignment`.
  absl::Status Use(Machine &machine, Path &path, const Target &target,
                   uint64_t size, bool writes, uint64_t alignment);
  // That `value` is as `promises`, of a parameter or a result, say.
  absl::Status Promised(Machine &machine, Path &path, TermRef value,
                        std::span<const std::string> promises,
                        std::span<const TermRef> arguments = {});
  // Whether `promise` of `value` is kept, or is checked elsewhere.
  bool IsChecked(const Machine &machine, TermRef value,
                 std::string_view promise, std::span<const TermRef> arguments);
  // Notes in `frame` what of `argument` is dead after its return, by what is
  // promised of it.
  static void AddDead(Frame &frame, TermRef argument,
                      std::span<const std::string> promises);
  // Whether a function that is given `arguments` has no other way to the
  // variable that `address` is in.
  bool IsReachedAlone(const Machine &machine, TermRef address,
                      std::span<const TermRef> arguments);
  // The size of the struct that `promise` names: that of `sret(%struct.a)` or
  // `byval(%struct.a)`.
  std::optional<uint64_t> SizeOfNamed(const Machine &machine,
                                      std::string_view promise) const;
  // Makes unset what the last frame was given and is dead after it.
  void Renounce(Machine &machine);
  // Notes that `attribute` is not proven of those of the frames from `first` on
  // that are declared so.
  absl::Status Breaks(const Machine &machine, Path &path,
                      std::string_view attribute, size_t first);
  // That a function that is declared to use no memory of others uses `address`.
  absl::Status UsesMemory(const Machine &machine, Path &path, TermRef address);
  // What the attributes of a function, or of a call of it, say.
  absl::Status PromisedOfCall(Machine &machine, Path &path, const Event &event,
                              std::span<const std::string> attributes);
  // Whether `size` may be that of several structs with a field.
  bool MayBeOfFields(Version version, TermRef size) const;
  // That `instruction` only reads or writes where it is given the address of a
  // field. Elsewhere that address would be one of the memory.
  absl::Status KeepsFields(const Machine &machine,
                           const Instruction &instruction);
  // Of a variable or a table.
  static TypeRef TypeOf(const Machine &machine, const Target &target);
  // That `size` bytes at `target`, a variable or a table, do not pass its end.
  absl::Status StaysInside(Machine &machine, Path &path, const Target &target,
                           TermRef size, std::string_view what);
  absl::StatusOr<TermRef> Load(Machine &machine, Path &path, TermRef address,
                               TypeRef type, uint64_t alignment);
  // The same of what may be wider than an address, or a struct.
  absl::StatusOr<TermRef> LoadAny(Machine &machine, Path &path, TermRef address,
                                  TypeRef type, uint64_t alignment);
  absl::Status StoreAny(Machine &machine, Path &path, TermRef address,
                        TermRef value, TypeRef type, uint64_t alignment);
  // What a value is loaded or stored by, each no wider than an address.
  struct Piece {
    uint64_t offset = 0;
    Type type = {};
  };
  absl::StatusOr<std::vector<Piece>> PiecesOf(Machine &machine, Path &path,
                                              TermRef address, TypeRef type,
                                              uint64_t alignment);
  TermRef IsWithin(TermRef value ABSL_ATTRIBUTE_LIFETIME_BOUND,
                   const std::pair<int64_t, int64_t> &range);
  // The old version uses `size` bytes at `address`, or gets there.
  void AssumeExtent(Path &path, TermRef address, TermRef size);
  absl::Status Store(Machine &machine, Path &path, TermRef address,
                     TermRef value, uint64_t alignment);
  // With the bytes of each number of `width` bits, or of one of up to 64, the
  // other way around.
  TermRef Swapped(TermRef value, int width);
  TermRef SwappedWord(TermRef value);
  // How many bits that are 0 a number of up to 64 has below its first 1.
  TermRef ZerosBelow(TermRef number);
  absl::Status Assume(Machine &machine, Path &path,
                      const Instruction &instruction);
  // That `address` is a multiple of `number`, or nothing if that is no power of
  // two.
  const Term *absl_nullable MultipleOf(
      TermRef address ABSL_ATTRIBUTE_LIFETIME_BOUND, uint64_t number);
  // The same of an address at `offset` in what is at a multiple of `alignment`.
  const Term *absl_nullable MultipleIn(TermRef offset
                                           ABSL_ATTRIBUTE_LIFETIME_BOUND,
                                       uint64_t alignment, uint64_t number);
  TermRef IsNotNull(TermRef address ABSL_ATTRIBUTE_LIFETIME_BOUND);
  bool IsOnlyOfItsNumbers(Version version,
                          const Instruction &instruction) const;
  // What an intrinsic gives that does no more than give a number.
  std::optional<TermRef> NumberOf(const Machine &machine,
                                  const Instruction &instruction,
                                  const std::vector<TermRef> &operands);
  absl::Status Intrinsic(Machine &machine, Path &path,
                         const Instruction &instruction);
  // Does what an intrinsic does, or kHasObject, kIsObject or kIsSet.
  absl::Status DoHere(Machine &machine, Path &path, const Instruction &call);
  // That the function `name` may be given these.
  absl::Status DefinedAt(Machine &machine, Path &path, std::string_view name,
                         TermRef to, TermRef size, TermRef from);
  absl::Status FillOrCopy(Machine &machine, Path &path,
                          const Instruction &instruction);
  // Copies `size` bytes at `from`, which is `source`, to a variable that only
  // its function uses.
  absl::Status CopyToVariable(Machine &machine, Path &path,
                              const Target &target, const Target &source,
                              TermRef from, TermRef size);
  // The same of a struct `type`. `name` is the intrinsic's.
  absl::Status CopyMembers(Machine &machine, Path &path, TypeRef type,
                           std::string_view name, TermRef to, TermRef from);
  // That something is not undefined, which is a fact of the old version and
  // owed by the new.
  absl::Status Defined(Machine &machine, Path &path, std::string what,
                       std::vector<TermRef> operands,
                       const Term *absl_nullable condition);
  // Whether `condition` holds on `path` or fails there, if one of them is
  // known or proven. What is proven of a property is a fact of `path` then.
  absl::StatusOr<std::optional<bool>> DecideOrAsk(const Machine &machine,
                                                  Path &path,
                                                  TermRef condition);
  // Where a branch may go, each with what is known there.
  absl::StatusOr<std::vector<std::pair<std::string, Path>>> Ways(
      const Machine &machine, Path path, const Instruction &instruction);
  // To the block `label`, past its phis.
  absl::Status Go(Machine &machine, const std::string &label);
  // What of the attributes of a parameter or an argument says how it is passed,
  // by name.
  absl::btree_map<std::string, std::string> PassedAs(const Machine &machine,
                                                     const Value &value) const;
  // Whether `call` gives each argument where `function` looks for it, and takes
  // the result from where that leaves it.
  bool PassesAlike(const Machine &machine, const Function &function,
                   const Instruction &call) const;
  // The function at `address`, if it is known which one that is and `call` may
  // call it so. None that the proof is in: it goes into none twice.
  const Function *absl_nullable FunctionAt(const Machine &machine,
                                           TermRef address,
                                           const Instruction &call) const;
  // Notes in `event` what `instruction` calls, by its name if that is known.
  void SetCallee(const Machine &machine, const Instruction &instruction,
                 Event &event);
  Event Call(Machine &machine, const Instruction &instruction);
  void Begin(Machine &machine, const std::string &name);
  // What `variable` holds when it begins to live for the `life`-th time.
  TermRef UnsetMemory(std::string_view variable, int life);
  // Where the variable ends, by its block or its function.
  void End(Machine &machine, const std::string &name);
  // Sets what a variable in the memory holds when it begins to live: nothing
  // that is known.
  void Renew(Machine &machine, const std::string &name);
  static bool IsPredicate(const Machine &machine);
  // Whether DoHere does all of `call`, and nothing is followed into.
  bool IsDoneHere(const Instruction &call) const;
  // The function `name` if a call of it is followed into, or null.
  const Function *absl_nullable FollowedInto(const Machine &machine,
                                             std::string_view name) const;
  // Of what, if the last thing done was a call outside that is said not to
  // return.
  std::optional<std::string> LeftForGood(const Machine &machine);
  static std::string LocalName(size_t frame, std::string_view name);

  const Program &program_;
  Terms &terms_;
  Oracle &oracle_;
  absl::flat_hash_map<const Function *absl_nonnull,
                      std::vector<absl::btree_set<std::string>>>
      live_;
  // The variables that have an address symbol, by it.
  absl::flat_hash_map<TermRef, std::pair<size_t, std::string>> locals_;
  absl::flat_hash_map<TermRef, size_t> field_symbols_;
  // To how many bytes at most a value of a field with an extent points.
  absl::flat_hash_map<TermRef, uint64_t> extents_;
  absl::flat_hash_set<TermRef> kept_;
  absl::flat_hash_map<TermRef, bool> tells_of_object_;
};

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_MACHINE_H_
