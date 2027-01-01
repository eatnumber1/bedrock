// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What becomes of the object that an expression names, for shared_state.cc.
#ifndef BEDROCK_TOOLS_TIDY_PLUGIN_SHARED_STATE_USES_H_
#define BEDROCK_TOOLS_TIDY_PLUGIN_SHARED_STATE_USES_H_

#include "clang/AST/ASTTypeTraits.h"
#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/AST/Type.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/STLFunctionalExtras.h"

namespace bedrock {

// Where the object that an expression names begins.
struct Root {
  enum class Kind { kUnknown, kThis, kLocal, kTemporary };
  Root() = default;
  explicit Root(Kind k, const clang::VarDecl *_Nullable variable = nullptr)
      : kind(k), local(variable) {}

  Kind kind = Kind::kUnknown;
  const clang::VarDecl *_Nullable local = nullptr;
};

Root RootOf(const clang::Expr &start);

// std::move and the like, which name their argument.
bool NamesItsArgument(const clang::CallExpr &call);

// Whether a library's function only passes on a reference to what `argument`
// names, or keeps it, and changes nothing.
bool OnlyForwards(const clang::FunctionDecl &callee, unsigned argument);

// The type of the parameter that `argument` of a call goes to.
clang::QualType ParameterOf(const clang::FunctionDecl *_Nullable callee,
                            unsigned argument);

// What becomes of an object that an expression names, by what is around it.
struct Use {
  Use() = default;
  Use(bool is_written, bool is_kept, clang::QualType of)
      : writes(is_written), kept(is_kept), type(of) {}

  bool writes = false;   // unless it is known only to read
  bool kept = false;     // a pointer or a reference to it goes on
  clang::QualType type;  // of the part of it that the last step named
};

// A name of an object, or a pointer to it: what the walk outwards carries.
struct Subject {
  Subject() = default;
  explicit Subject(clang::QualType of, bool is_pointer = false)
      : type(of), pointer(is_pointer) {}

  clang::QualType type;
  bool pointer = false;
};

// What becomes of `subject`, which the last of `nodes` names: they go from the
// file down to it. `returned` is the type that the function around it
// returns. `whole` asks for the whole object, also if it is named
// by a field of it.
Use UseOf(llvm::ArrayRef<clang::DynTypedNode> nodes, Subject subject,
          bool whole, llvm::function_ref<clang::QualType()> returned);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TIDY_PLUGIN_SHARED_STATE_USES_H_
