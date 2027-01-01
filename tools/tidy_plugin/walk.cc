// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/tidy_plugin/walk.h"

#include <string>
#include <vector>

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Mangle.h"
#include "clang/AST/PrettyPrinter.h"
#include "clang/AST/Type.h"
#include "clang/Basic/Specifiers.h"
#include "llvm/ADT/STLForwardCompat.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/raw_ostream.h"

namespace bedrock {
namespace {

// What stands behind the parameters of a member.
void WriteQualifiers(const clang::CXXMethodDecl &method,
                     llvm::raw_ostream &text) {
  if (method.isConst()) text << " const";
  if (method.isVolatile()) text << " volatile";
  if (method.getRefQualifier() == clang::RQ_LValue) text << " &";
  if (method.getRefQualifier() == clang::RQ_RValue) text << " &&";
}

}  // namespace

clang::PrintingPolicy PolicyOf(const clang::ASTContext &context) {
  using Inline = clang::PrintingPolicy::SuppressInlineNamespaceMode;
  using Anonymous = clang::PrintingPolicy::AnonymousTagMode;
  clang::PrintingPolicy policy(context.getLangOpts());
  policy.SuppressInlineNamespace = llvm::to_underlying(Inline::All);
  policy.AnonymousTagNameStyle = llvm::to_underlying(Anonymous::Plain);
  return policy;
}

std::string NameOf(const clang::FunctionDecl &function,
                   const clang::PrintingPolicy &policy) {
  std::string name;
  llvm::raw_string_ostream text(name);
  function.getNameForDiagnostic(text, policy, /*Qualified=*/true);
  text << '(';
  llvm::ListSeparator comma;
  for (const clang::ParmVarDecl *parameter : function.parameters()) {
    clang::QualType type = parameter->getType().getLocalUnqualifiedType();
    // A canonical one has numbers for the parameters of a template.
    if (!type->isDependentType()) type = type.getCanonicalType();
    text << comma << type.getAsString(policy);
  }
  if (function.isVariadic()) text << comma << "...";
  text << ')';
  if (const auto *method = llvm::dyn_cast<clang::CXXMethodDecl>(&function)) {
    WriteQualifiers(*method, text);
  }
  return name;
}

std::vector<std::string> SymbolsOf(const clang::FunctionDecl &function) {
  clang::ASTNameGenerator names(function.getASTContext());
  std::vector<std::string> symbols = names.getAllManglings(&function);
  // There are none but of a member.
  if (symbols.empty()) symbols.push_back(names.getName(&function));
  return symbols;
}

bool IsDefinition(const clang::FunctionDecl &function) {
  return function.isThisDeclarationADefinition() && !function.isDefaulted() &&
         !function.isDeleted() && !function.isConsteval();
}

}  // namespace bedrock
