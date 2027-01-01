// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_TIDY_PLUGIN_LOCK_MARKS_H_
#define BEDROCK_TOOLS_TIDY_PLUGIN_LOCK_MARKS_H_

#include <string>
#include <vector>

#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"

namespace bedrock {

// What a mark of clang's thread safety analysis asks of a function's caller, or
// does to the lock.
enum class Asks {
  kHeld,        // ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex)
  kHeldShared,  // ABSL_SHARED_LOCKS_REQUIRED(mutex)
  kNotHeld,     // ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex)
  kExcluded,    // ABSL_LOCKS_EXCLUDED(mutex): clang asks no caller's caller
  kChanges,     // it takes the lock or lets it go
};

// A lock as an expression names it, so that two that name one lock the same way
// are equal: where the name starts, and the members from there on.
struct Lock {
  std::string path;
  // Whether it is a part of an object that the function itself has by value:
  // `this`, a variable.
  bool own = false;
  // The variable or member at its end.
  const clang::ValueDecl *_Nullable last = nullptr;

  // The path of what is no name of a lock. It equals none.
  bool known() const { return !path.empty(); }
};

struct LockMark {
  Asks asks;
  Lock lock;
};

// With what a function is called; an argument that is missing is a lock that
// nothing names. Without it, what its marks name is named as
// the function itself names it.
struct CallOf {
  const clang::Expr *_Nullable object = nullptr;
  std::vector<const clang::Expr *> arguments;
};

// The lock that `expression` names, which for a mark of a member is one of
// `object`.
Lock LockOf(const clang::Expr &expression,
            const clang::Expr *_Nullable object = nullptr);

// What `function` asks of a caller, as the caller names the locks.
std::vector<LockMark> MarksOf(const clang::FunctionDecl &function,
                              const CallOf *_Nullable call = nullptr);

// Whether whoever keeps what `offered` asks keeps `asked` too.
bool Covers(const std::vector<LockMark> &offered, const LockMark &asked);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TIDY_PLUGIN_LOCK_MARKS_H_
