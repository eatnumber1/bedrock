// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A program in LLVM's intermediate language, read from the text that llvm-dis
// writes. What this does not know is an error if it is needed, never left out.
#ifndef BEDROCK_EQUIVALENCE_IR_H_
#define BEDROCK_EQUIVALENCE_IR_H_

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
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/statusor.h"
#include "bedrock/equivalence/crux_proofs.h"
#include "bedrock/equivalence/twins.h"

namespace bedrock {

struct Type {
  enum class Kind : uint8_t {
    kVoid,
    kInteger,
    kPointer,
    kFloat,
    kArray,
    kStruct,
    kVector,
    kToken,  // what ties calls of LLVM's own functions together
  };
  Kind kind = Kind::kVoid;
  int bits = 0;        // of an integer, a pointer or a float
  uint64_t count = 0;  // of an array or a vector
  // Of an array or a vector one, of a struct all.
  std::vector<const Type *absl_nonnull> members = {};
  std::string name = {};  // of a struct that has one, such as "struct.code"
  bool is_packed = false;
  bool is_defined = true;
};
using TypeRef = const Type *absl_nonnull;

// `pointer`, where it is known not to be null.
template <typename T>
T *absl_nonnull Known(T *absl_nullable pointer ABSL_ATTRIBUTE_LIFETIME_BOUND) {
  return &*pointer;
}

// How a caller or a callee makes a small number as wide as a register.
enum class Extension : uint8_t { kNone, kSigned, kUnsigned };

inline bool IsScalar(TypeRef type) {
  return type->kind == Type::Kind::kInteger ||
         type->kind == Type::Kind::kPointer || type->kind == Type::Kind::kFloat;
}

// How many bits a value of `type` has. A struct has those of its members, side
// by side, and nothing between them.
int WidthOf(TypeRef type);
// Whether a number of either type is given to a function in the same place, as
// a pointer and an integer of 64 bits are. Of integers it asks only the width.
bool ArePassedAlike(TypeRef a, TypeRef b);
// Where the bits of a member begin.
int BitOf(TypeRef type, size_t member);

// In bytes, on x86-64.
uint64_t SizeOf(TypeRef type);
uint64_t AlignmentOf(TypeRef type);
uint64_t OffsetOf(TypeRef type, size_t member);
// Whether it is a small struct of numbers with nothing between them.
bool IsOfNumbers(TypeRef type);

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as values are in values.
struct Value {
  enum class Kind : uint8_t {
    kRegister,   // `name`
    kNumber,     // `number`; null is the pointer 0
    kGlobal,     // the address of `name`, and `number` more
    kUndefined,  // undef, poison, or no value or token
    kElements,   // `elements`, of a vector or a struct
    kAssembly,   // as a callee: the text in `name`
  };
  Kind kind = Kind::kUndefined;
  const Type *absl_nullable type = nullptr;
  std::string name = {};
  uint64_t number = 0;
  uint64_t high = 0;  // the upper half, if it has 128 bits
  std::vector<Value> elements = {};
  Extension extension = Extension::kNone;  // of a parameter or an argument
  std::vector<std::string> promises = {};  // the same, such as `nonnull`
  // `byval(...)` of a parameter of which the function makes the copy itself
  // (property.cc), so it is no longer one of the promises.
  std::string copied = {};
};

enum class Code : uint8_t {
  kAlloca,
  kLoad,     // operands: address
  kStore,    // value, address
  kAddress,  // getelementptr: base, indices; `type` is what is indexed
  kBinary,   // `word` is the operation
  kCompare,  // `word` is the predicate
  kCast,     // `word` is the kind
  kSelect,
  kPhi,  // operands with `labels`
  kCall,
  kBranch,  // condition, or none; `labels`
  kSwitch,  // the value and the cases; `labels`, the default first
  kReturn,  // the value, or none
  kUnreachable,
  kFreeze,
  kExtractValue,    // struct; `indices`
  kInsertValue,     // struct, value; `indices`
  kExtractElement,  // vector, index
  kInsertElement,   // vector, value, index
  kShuffle,         // two vectors; `indices`, or -1 for any number
  kAtomic,          // atomicrmw: address, value; `word` is the operation
  kExchange,        // cmpxchg: address, the old value, the new one
  kFence,
};

struct Instruction {
  Code code;
  std::string result = {};  // the register, or empty
  // Of the result. For kStore of the value, for kAlloca and kAddress see there.
  const Type *absl_nullable type = nullptr;
  std::string word = {};
  std::vector<Value> operands = {};
  std::vector<std::string> labels = {};
  Value callee = {};
  std::vector<int64_t> indices = {};
  // What makes a result undefined.
  bool no_signed_wrap = false;
  bool no_unsigned_wrap = false;
  bool is_exact = false;  // or `disjoint`, `nneg`
  bool in_bounds = false;
  bool is_volatile = false;
  bool is_weak = false;    // an exchange, which may fail for no reason
  bool is_atomic = false;  // a fence is one, too
  // Of a load or a store: what the address is a multiple of, or 0 for the size.
  uint64_t alignment = 0;
  // Of the same: the type that the compiler took what lies there for, by the
  // name of clang, such as "p1 int". None if the text says nothing of it.
  const std::string *absl_nullable lies_there = nullptr;
  // Of a load: the least number, and the first one that is too large.
  std::optional<std::pair<uint64_t, uint64_t>> range = {};
  // Of a load of an address: that it is not null, and a multiple of a number.
  bool is_nonnull = false;
  uint64_t multiple = 1;
  Extension extension = Extension::kNone;  // of the result of a call
  std::vector<std::string> promises = {};  // the same
  // Of llvm.assume: what is said of the operands behind the first one, and of
  // how many.
  std::vector<std::pair<std::string, size_t>> bundles = {};
  // Of a call: what it promises of the callee, as in Function.
  std::vector<std::string> attributes = {};
  // Of a call: as in Function, by the type that it gives the callee.
  bool is_fast = false;
  bool is_variadic = false;
};

struct Block {
  std::string name = {};
  std::vector<Instruction> instructions = {};
};

struct Function {
  std::string name = {};
  const Type *absl_nullable result = nullptr;
  Extension extension = Extension::kNone;  // of the result
  std::vector<std::string> promises = {};  // the same
  // What a compiler may take for granted of a call, such as `memory(none)`.
  std::vector<std::string> attributes = {};
  std::vector<Value> parameters = {};
  std::vector<Block> blocks = {};  // none of one that is only declared
  absl::flat_hash_map<std::string, size_t> block_index = {};
  // Whether no other object can name it.
  bool is_internal = false;
  bool is_fast = false;      // whether it is `fastcc`
  bool is_variadic = false;  // whether it takes any more arguments
};

// A constant or a variable of the whole program.
struct Global {
  std::string name = {};
  const Type *absl_nullable type = nullptr;
  bool is_constant = false;
  bool is_defined = false;
  // Whether nothing depends on where it is.
  bool is_unnamed = false;
  // Whether no other object can name it.
  bool is_internal = false;
  std::vector<uint8_t> bytes = {};
  // What nothing is said of, which is 0 above: where it begins, and its size.
  std::vector<std::pair<uint64_t, uint64_t>> undefined = {};
  // The addresses in it, by offset. Their bytes are 0 above.
  absl::btree_map<uint64_t, Value> addresses = {};
};

// A function that runs before all others, the ones with small numbers first.
struct Constructor {
  std::string function = {};
  uint64_t priority = 0;
};

// The pair of a report (check.h) for Module::assembly.
inline constexpr std::string_view kAssemblyOfFiles = "assembly_of_files";

struct Module {
  std::deque<Type> types = {};              // which the rest points to
  std::deque<std::string> type_names = {};  // the same
  absl::btree_map<std::string, const Type *absl_nonnull> structs = {};
  absl::btree_map<std::string, Global> globals = {};
  absl::btree_map<std::string, Function> functions = {};
  std::vector<Constructor> constructors = {};  // as they stand there
  // What stands outside of all functions, a line for each text, and is not
  // read. What it may define is not known. That it does nothing else has
  // kAssemblyOfFiles.
  std::string assembly = {};
  // What is called in place of assembly in the functions (stand_ins.h). That it
  // does the same is left to prove, unless it is in `crux_proofs`.
  absl::btree_set<std::string> stand_ins = {};
  CruxProofs crux_proofs = {};
  // Declared so that they may be nowhere: their address is then null.
  absl::btree_set<std::string> weak = {};
  // Defined as `weak`: if another object defines one of that name, a linker
  // takes that in its place. What is said of a program that has any takes for
  // granted that none does, and has a line of OnlyDefinitions for each.
  absl::btree_set<std::string> replaceable = {};
  // What is needed and not known, and why, if that is no error.
  absl::btree_map<std::string, std::string> unread = {};
  Twins twins = {};
  bool names_may_be_lost = false;  // other twins than these
};

// With only what the functions `entries` may come to, and what runs before
// them, or everything if there are none. What is not known in the rest is no
// error.
absl::StatusOr<Module> ParseModule(std::string_view text,
                                   std::span<const std::string> entries = {});
// With everything, and also with what is Module::replaceable, which is an error
// for the others. What the assembly of the program may define is as it is
// declared, with no body: for who says what is taken for granted of that.
absl::StatusOr<Module> ParseProgram(std::string_view text);
// As ParseModule, but what is not known is in Module::unread, and nothing runs
// before. The functions `without_body` are only declared.
absl::StatusOr<Module> ParseWhatIsKnown(
    std::string_view text, std::span<const std::string> entries,
    std::span<const std::string> without_body = {});

// "weak NAME" for each Module::replaceable, as README.md has it.
absl::btree_set<std::string> OnlyDefinitions(const Module &module);

// Names at function definitions and declarations, before any bodies are read.
std::vector<std::string> FunctionSymbols(std::string_view text);

// `names` and what they name, by a call or an address, and so on.
absl::btree_set<std::string> NeededBy(const Module &module,
                                      std::span<const std::string> names);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_IR_H_
