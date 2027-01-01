// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/tidy_plugin/walk.h"

#include <string>
#include <vector>

#include "clang/AST/ASTConcept.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/DynamicRecursiveASTVisitor.h"
#include "clang/AST/Mangle.h"
#include "clang/AST/PrettyPrinter.h"
#include "clang/AST/Type.h"
#include "clang/Basic/Specifiers.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/STLForwardCompat.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringRef.h"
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

// What `function` asks of the parameters of its template, as templates may
// differ in that alone.
void WriteAsked(const clang::FunctionDecl &function,
                const clang::PrintingPolicy &policy, llvm::raw_ostream &out) {
  std::string asked;
  llvm::raw_string_ostream text(asked);
  llvm::SmallVector<clang::AssociatedConstraint> constraints;
  const clang::FunctionTemplateDecl *of =
      function.getDescribedFunctionTemplate();
  // `typename = std::enable_if_t<...>`, or `int kNumber`.
  bool has_others =
      of != nullptr &&
      !llvm::all_of(
          *of->getTemplateParameters(),
          [](const clang::NamedDecl *_Nonnull parameter) {
            return llvm::isa<clang::TemplateTypeParmDecl>(parameter) &&
                   !parameter->getName().empty();
          });
  if (has_others) {
    // With what it requires itself.
    text << " of ";
    of->getTemplateParameters()->print(text, function.getASTContext(), policy);
  }
  if (of == nullptr || has_others) {
    function.getAssociatedConstraints(constraints);
  } else {
    of->getAssociatedConstraints(constraints);
  }
  for (const clang::AssociatedConstraint &constraint : constraints) {
    text << " requires ";
    constraint.ConstraintExpr->printPretty(text, nullptr, policy);
  }
  // Some of it has lines.
  llvm::SmallVector<llvm::StringRef> words;
  llvm::SplitString(asked, words);
  for (llvm::StringRef word : words) out << ' ' << word;
}

bool IsOfLambda(const clang::FunctionDecl &function) {
  const auto *method = llvm::dyn_cast<clang::CXXMethodDecl>(&function);
  return method != nullptr && method->getParent()->isLambda();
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
  WriteAsked(function, policy, text);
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
         !function.isDeleted() && !function.isConsteval() &&
         !function.isImplicit();
}

const clang::FunctionDecl &SourceOf(const clang::FunctionDecl &function) {
  const clang::FunctionDecl *source =
      function.getTemplateInstantiationPattern();
  if (source == nullptr) source = &function;
  const clang::FunctionDecl *definition = source->getDefinition();
  return definition == nullptr ? *source : *definition;
}

// NOLINTNEXTLINE(misc-no-recursion): as deep as the declarations.
bool OwnedCode::TraverseDecl(const clang::Decl *_Nullable declaration) {
  const clang::ValueDecl *outer = owner_;
  const auto *value = llvm::dyn_cast_or_null<clang::ValueDecl>(declaration);
  const auto *function = llvm::dyn_cast_or_null<clang::FunctionDecl>(value);
  const auto *variable = llvm::dyn_cast_or_null<clang::VarDecl>(value);
  bool is_part = (function != nullptr && IsOfLambda(*function)) ||
                 (variable != nullptr && variable->isLocalVarDecl());
  if (value != nullptr && !is_part) owner_ = value;
  bool go_on =
      clang::ConstDynamicRecursiveASTVisitor::TraverseDecl(declaration);
  owner_ = outer;
  return go_on;
}

}  // namespace bedrock
