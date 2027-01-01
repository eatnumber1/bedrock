// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The facts of a program (facts.h), by what the judgement asks of them.
#ifndef BEDROCK_TOOLS_SHARED_STATE_INDEX_H_
#define BEDROCK_TOOLS_SHARED_STATE_INDEX_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"
#include "tools/shared_state/facts.h"

namespace bedrock {

using NameSet = absl::btree_set<std::string>;
using NameRelation = absl::btree_map<std::string, NameSet>;

// What `relation` has for `name`, which may be nothing.
const NameSet &NamesOf(const NameRelation &relation, std::string_view name);

// What a part of a type is: `value` or `pointee` and a record, or `is` and why
// it cannot be followed.
struct TypePart {
  std::string how;
  std::string what;
};

// A field, or a variable.
struct Declaration {
  std::string name;
  std::string storage;  // plain, const, constexpr, mutable or thread_local
  std::string guard;    // unguarded, guarded, or misguarded: see `guards`
  std::string pointee_guard;
  std::string what;  // value, atomic, lock, or opened: into its own fields
  std::string place;
  std::vector<TypePart> parts;
};

struct ProgramIndex {
  absl::btree_map<std::string, std::vector<Declaration>> fields;  // by record
  std::vector<Declaration> variables;
  NameSet records;
  NameSet unions;
  NameRelation bases;                                   // of a record
  NameRelation derived;                                 // from a record
  absl::btree_map<std::string, std::string> functions;  // defined: as written
  NameSet any_time;
  NameRelation named_by;
  NameRelation callers;
  NameRelation calls;
  NameRelation writers;    // of a field or a variable
  NameRelation unchecked;  // the functions where Clang checks no guard of it
  NameRelation guards;     // the types, which are not the library's locks
  NameRelation casts;      // the types whose const a function takes away
  // Of a field or a variable. Two variables of functions that overload each
  // other have one name.
  absl::btree_map<std::string, std::vector<Layout>> layouts;

  // Takes `locks` for locks, like the library's: what they guard is guarded,
  // and what they are made of is theirs.
  void Trust(const std::vector<std::string> &locks);

  // A function, by the name that a person knows.
  std::string Readable(std::string_view function) const;
};

absl::StatusOr<ProgramIndex> IndexOf(const FactLines &facts);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SHARED_STATE_INDEX_H_
