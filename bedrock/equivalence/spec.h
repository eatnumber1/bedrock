// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a proof of equivalence is told: what to compare, and where the two
// programs may differ in a way that nobody can see.
#ifndef BEDROCK_EQUIVALENCE_SPEC_H_
#define BEDROCK_EQUIVALENCE_SPEC_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"

namespace bedrock {

// A member of a struct that is kept apart from the rest of the memory. It has
// to be used by its name only.
struct Field {
  std::string type = {};  // such as "struct.code"
  size_t member = 0;      // in the new program
  // Values that may stand for one another: the old one, the new one. All
  // others are the same.
  std::vector<std::pair<uint64_t, uint64_t>> values = {};
  // Another member, and the numbers in it with which this one may differ.
  std::optional<size_t> guard = {};
  std::vector<uint64_t> guard_values = {};
  // The least and the most that it is, with a sign. Each write is checked.
  std::optional<std::pair<int64_t, int64_t>> range = {};
  // It is null or points to at most so many bytes. Each write is checked.
  std::optional<uint64_t> extent = {};
};

// Where a function may leave a field different, or be given it so.
struct Difference {
  std::string type = {};
  size_t member = 0;
  // The parameter in whose struct the field is the same again after the
  // function, but for these results.
  std::optional<size_t> same_in = {};
  std::vector<uint64_t> except_results = {};
};

// A member that holds a function that gives memory, or takes it back.
struct Allocator {
  std::string type = {};
  size_t member = 0;
  // The parameters whose product is how many bytes it gives, or none if it
  // takes memory back.
  std::vector<size_t> sizes = {};
};

// What some parameters are.
struct Case {
  std::vector<std::pair<size_t, uint64_t>> values = {};
  // Variables of the old function. Where one has a constant value, a place is
  // one for each value, so that a loop that counts with it is unrolled.
  std::vector<std::string> each = {};
};

// What a call of a function that is not followed into does to a right.
struct RightLine {
  enum class Kind : uint8_t {
    kMakesResult,  // what it returns has a right, if it may have one
    kMakes,        // `parameter` has a right after it
    kUses,         // `parameter` has the right before it, and not after it
    kNeeds,        // `parameter` has the right before it, and after it too
    kPasses,       // as kUses, but where `unless` holds it has the right again
    kTakesNone,    // it leaves the rights of this name as they are
  };
  Kind kind;
  std::string right = {};
  size_t parameter = 0;
  // Of what has a right before: whether `parameter` may be what has none.
  bool or_none = false;
  // Of kPasses: a predicate of what the function is given and returns.
  std::string unless = {};
};

// What has no right of one kind, as null has none to free a block.
struct NoneOfRight {
  uint64_t value = 0;  // as a number without a sign
  int bits = 0;        // how wide it is, or 0 if what has a right may be any
};

// Parameters of a function that a line names by number, each with the number of
// bytes that are meant from its address on, or without one.
using Parameters = absl::btree_map<size_t, std::optional<uint64_t>>;

struct Spec {
  // The functions that other programs call.
  std::vector<std::string> entries = {};
  // Those of a single program that return true whenever they return, with
  // nothing undefined on the way (property.h).
  std::vector<std::string> proved = {};
  // Those of them of which each way is followed from the entry on, through a
  // few turns of a loop and no more. So a case against one is a call of it.
  absl::btree_set<std::string> from_entry = {};
  // Of functions and constants with two names: the new one's old name.
  absl::btree_map<std::string, std::string> old_names = {};
  // Functions that are followed into, with the functions in whose proofs they
  // are. If there are none, they are in all, and not compared on their own.
  absl::btree_map<std::string, absl::btree_set<std::string>> inlined = {};
  std::vector<Field> fields = {};
  // The members that only the new program has, by struct.
  absl::btree_map<std::string, std::vector<size_t>> new_members = {};
  absl::btree_map<std::string, std::vector<Difference>> differences = {};
  // What they return is taken to be zero.
  std::vector<Allocator> allocators = {};
  std::vector<Allocator> releasers = {};
  // Functions that are compared once for each case, and only called so.
  absl::btree_map<std::string, std::vector<Case>> cases = {};
  // The predicates that hold wherever a function is called. A predicate is a
  // function of the old program, whose parameters are named as what they are
  // given: parameters or variables of the function that it speaks of.
  absl::btree_map<std::string, std::vector<std::string>> required = {};
  // Of a property: the functions that a proof does not follow into, with the
  // predicates that hold after each call. A predicate is given what the
  // function was, then what it returned, and then what the parameters that it
  // has beyond these name where the call is.
  absl::btree_map<std::string, std::vector<std::string>> trusted = {};
  // Those of them that no way comes to: they are in `cases`, too, with none.
  absl::btree_set<std::string> never = {};
  // Those of them that leave in the memory no address that they are given but
  // what is given as these parameters, or none if there are none.
  absl::btree_map<std::string, Parameters> keeps_only = {};
  // Those of them that end no object.
  absl::btree_set<std::string> frees_none = {};
  // Those of them that are not to be trusted: their source is there, so what is
  // said of them is to be proven, and only stands until then.
  absl::btree_set<std::string> owed = {};
  // Those that change only the variables whose addresses they are given as
  // these parameters, or no byte of the memory if there are none. One with a
  // number changes no more than so many bytes from its address on.
  absl::btree_map<std::string, Parameters> changes_only = {};
  // Those of them that set each byte that they may set. What another leaves
  // unset is unset after it, as if it had failed.
  absl::btree_set<std::string> sets = {};
  // Of a property: functions of the program that are in the place of others,
  // which do no more than these. They alone may assume (kAssume of machine.h).
  // Each has the function whose guarantee it is made of, if that is proven
  // (guarantees.h).
  absl::btree_map<std::string, std::string> stand_ins = {};
  // Of a property: the texts in assembly in whose place a proof has C, by the
  // NAME of stand_ins.h.
  absl::btree_set<std::string> assembly = {};
  // The rights that exist once by name, and the lines about them by function,
  // each of which is trusted, or is one of `stand_ins` that takes none.
  absl::btree_map<std::string, NoneOfRight> rights = {};
  // Those of them that have to be used.
  absl::btree_set<std::string> must_use = {};
  absl::btree_map<std::string, std::vector<RightLine>> right_lines = {};
  // Of each of `stand_ins`, the rights that it says nothing of, so that what it
  // stands in for may take them. Prove() finds them.
  absl::btree_map<std::string, absl::btree_set<std::string>> silent_on = {};
  // Those that hold whenever the old version comes to a block, by function and
  // block.
  absl::btree_map<std::pair<std::string, std::string>, std::vector<std::string>>
      held;
  // Those that follow from what `held` has for the block.
  absl::btree_map<std::pair<std::string, std::string>, std::vector<std::string>>
      following;
  // Of a property: numbers that are less at each turn of the loop that begins
  // at a block, so that it ends. Each is a function, as a predicate is.
  absl::btree_map<std::pair<std::string, std::string>, std::vector<std::string>>
      ending = {};
  // Blocks of the old functions where ways meet and the proof does not: it
  // goes on from there for each way.
  absl::btree_set<std::pair<std::string, std::string>> apart = {};
};

// The words of each line that has some, without comments. A name of a C++
// function that `before` or `now`, a program's text, has is its symbol.
absl::StatusOr<std::vector<std::vector<std::string>>> SpecLines(
    std::string_view text, std::optional<std::string_view> before = {},
    std::optional<std::string_view> now = {});

// The C++ name of `symbol`, as a specification may write it: demangled,
// without what names a version of a library. Of no C++ function, `symbol`.
std::string CxxName(std::string_view symbol);

// Who wrote a specification. `stand_in G of F` says that the guarantee of F is
// proven, so that line is an error but in one that guarantees.h has written.
enum class SpecWriter { kAuthor, kGuarantees };

// One line for each thing, as in README.md, "The specification".
absl::StatusOr<Spec> ParseSpec(std::string_view text,
                               std::optional<std::string_view> program = {},
                               SpecWriter writer = SpecWriter::kAuthor);
// The same, of what compares two programs and so has no properties.
absl::StatusOr<Spec> ParseSpecOfTwo(std::string_view text,
                                    std::optional<std::string_view> before = {},
                                    std::optional<std::string_view> now = {});

// The predicates that `spec` has a line for, and the numbers of `ends`.
std::vector<std::string> PredicatesOf(const Spec &spec);
// The functions that `assembly` names. No function has to call them.
std::vector<std::string> AssemblyOf(const Spec &spec);
// What a proof begins with, by the names in both programs: the entries, the
// predicates, and AssemblyOf. None if `spec` names no entry, as each function
// is one then.
std::vector<std::string> RootsOf(const Spec &spec);
// The functions whose bodies nothing asks for.
std::vector<std::string> TrustedOf(const Spec &spec);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_SPEC_H_
