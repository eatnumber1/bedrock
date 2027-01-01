// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the checks of this plugin that walk a whole program share, so that what
// they write of a function is under one name.
#ifndef BEDROCK_TOOLS_TIDY_PLUGIN_WALK_H_
#define BEDROCK_TOOLS_TIDY_PLUGIN_WALK_H_

#include <string>
#include <vector>

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DynamicRecursiveASTVisitor.h"
#include "clang/AST/PrettyPrinter.h"

namespace bedrock {

// How they spell a name: without the namespaces that change with a release of
// Abseil or libc++, and without the place of a class that has none.
clang::PrintingPolicy PolicyOf(const clang::ASTContext &context);

// The name of `function` with the types of its parameters, and with what it
// asks of those of its template, as templates may differ in that alone.
std::string NameOf(const clang::FunctionDecl &function,
                   const clang::PrintingPolicy &policy);

// What the linker may call `function`, which is in no template: a constructor
// or destructor has several names.
std::vector<std::string> SymbolsOf(const clang::FunctionDecl &function);

// Whether the source writes a body for it that can run.
bool IsDefinition(const clang::FunctionDecl &function);

// The definition in the source that `function` was made from.
const clang::FunctionDecl &SourceOf(const clang::FunctionDecl &function);

// Keeps the innermost declaration whose code a walk goes through: a function,
// or a variable or member with what it begins with. A lambda is a part of that.
class OwnedCode : public clang::ConstDynamicRecursiveASTVisitor {
 public:
  bool TraverseDecl(const clang::Decl *_Nullable declaration) override;

 protected:
  const clang::ValueDecl *_Nullable owner() const { return owner_; }

 private:
  const clang::ValueDecl *_Nullable owner_ = nullptr;
};

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TIDY_PLUGIN_WALK_H_
