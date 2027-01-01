// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The facts of one file for the check that what requests share is guarded
// (tools/shared_state): its types, its variables and what it calls.
// Nothing is judged here, for a field may be written in any file.
//
// They go to the file that the option Output names, and
// //tools/shared_state:facts reads them. They are no diagnostic, which a
// comment could suppress; the check does nothing without the option. Like
// checks.cc, this is compiled against LLVM's headers alone.
#include <cstddef>
#include <string>
#include <system_error>
#include <vector>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/ASTTypeTraits.h"
#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/AST/Stmt.h"
#include "clang/AST/Type.h"
#include "clang/AST/TypeBase.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/DiagnosticIDs.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/raw_ostream.h"
#include "tools/tidy_plugin/shared_state_types.h"

namespace bedrock {
namespace {

using ::clang::dyn_cast;
using ::clang::QualType;
using ::clang::tidy::ClangTidyCheck;
using ::clang::tidy::ClangTidyContext;

class Visitor : public clang::RecursiveASTVisitor<Visitor> {
 public:
  using Base = clang::RecursiveASTVisitor<Visitor>;

  Visitor(clang::ASTContext &context, Facts &facts)
      : context_(context), names_(context), facts_(facts) {}

  // NOLINTBEGIN(bugprone-derived-method-shadowing-base-method): the base class
  // finds them by their names.
  // NOLINTBEGIN(readability-convert-member-functions-to-static): as above.
  // NOLINTBEGIN(misc-no-recursion): it goes as deep as the code nests.
  // NOLINTNEXTLINE(readability-identifier-naming): the base class's name.
  bool shouldVisitTemplateInstantiations() const { return true; }
  // NOLINTNEXTLINE(readability-identifier-naming): the base class's name.
  bool shouldVisitImplicitCode() const { return true; }

  bool TraverseStmt(clang::Stmt *_Nullable stmt) {
    if (stmt == nullptr) return true;
    nodes_.push_back(clang::DynTypedNode::create(*stmt));
    bool go_on = Base::TraverseStmt(stmt);
    nodes_.pop_back();
    return go_on;
  }

  bool TraverseDecl(clang::Decl *_Nullable decl) {
    if (decl == nullptr) return true;
    // A template's pattern: its instances are what runs.
    const auto *inside = dyn_cast<clang::DeclContext>(decl);
    if (inside != nullptr && inside->isDependentContext()) return true;
    nodes_.push_back(clang::DynTypedNode::create(*decl));
    bool go_on = Base::TraverseDecl(decl);
    nodes_.pop_back();
    return go_on;
  }

  bool VisitCXXRecordDecl(clang::CXXRecordDecl *_Nonnull record) {
    if (!record->isThisDeclarationADefinition() || InLibrary(*record) ||
        IsOfC(*record)) {
      return true;
    }
    std::string name = names_.Record(*record);
    facts_.Add({"record", name, record->isUnion() ? "union" : "struct"});
    for (const clang::CXXBaseSpecifier &base : record->bases()) {
      const clang::CXXRecordDecl *opened = Opened(base.getType());
      if (opened != nullptr) {
        facts_.Add({"base", name, "value", names_.Record(*opened)});
      } else if (!base.getType()->getAsCXXRecordDecl()->isEmpty()) {
        // No name of a field of ours is around what writes this one.
        facts_.Add({"field", name + "::(base)", "plain", "unguarded",
                    "unguarded", "opened", names_.Place(base.getBeginLoc()),
                    "is", "opaque"});
      }
    }
    for (const clang::FieldDecl *field : record->fields()) Declare(*field);
    return true;
  }

  bool VisitVarDecl(clang::VarDecl *_Nonnull variable) {
    if (variable->isThisDeclarationADefinition() !=
        clang::VarDecl::DeclarationOnly) {
      Declare(*variable);
    }
    return true;
  }

  bool VisitFunctionDecl(clang::FunctionDecl *_Nonnull function) {
    if (!function->doesThisDeclarationHaveABody()) return true;
    if (InLibrary(*function)) return true;
    std::string name = names_.Function(*function);
    facts_.Add({"defined", name, function->getQualifiedNameAsString()});
    return true;
  }

  bool VisitDeclRefExpr(clang::DeclRefExpr *_Nonnull name) {
    const clang::ValueDecl *decl = name->getDecl();
    if (const auto *function = dyn_cast<clang::FunctionDecl>(decl)) {
      NoteFunction(*function, IsCallee(*name));
    } else if (const auto *variable = dyn_cast<clang::VarDecl>(decl)) {
      // What the program uses and no file of it defines: the C library's.
      Declare(*variable);
    }
    return true;
  }

  // NOLINTEND(misc-no-recursion)
  // NOLINTEND(readability-convert-member-functions-to-static)
  // NOLINTEND(bugprone-derived-method-shadowing-base-method)

 private:
  // Whether the function that `name` names is what the call around it calls:
  // what is called is the pointer that the name is cast to.
  bool IsCallee(const clang::DeclRefExpr &name) const {
    // The name itself, the cast and then the call.
    constexpr size_t kToCall = 3;
    const auto *call = nodes_[nodes_.size() - kToCall].get<clang::CallExpr>();
    return call != nullptr && call->getCallee()->IgnoreImpCasts() == &name;
  }

  // The function whose code is being visited, as the facts name it.
  std::string Function() {
    for (const clang::DynTypedNode &node : llvm::reverse(nodes_)) {
      const auto *function = node.get<clang::FunctionDecl>();
      if (function != nullptr) return names_.Function(*function);
    }
    return "the start of the program";
  }

  void NoteFunction(const clang::FunctionDecl &function, bool called) {
    if (InLibrary(function) || function.getBuiltinID() != 0) return;
    facts_.Add(
        {called ? "calls" : "names", Function(), names_.Function(function)});
  }

  // A guard, as a word of a declaration.
  template <typename Attribute>
  static llvm::StringRef Guard(const clang::ValueDecl &decl) {
    const auto *by = decl.getAttr<Attribute>();
    if (by == nullptr) return "unguarded";
    return llvm::all_of(by->args(), IsMutex) ? "guarded" : "misguarded";
  }

  static bool IsMutex(const clang::Expr *_Nonnull lock) {
    QualType type = lock->IgnoreParenImpCasts()->getType();
    if (type->isPointerType()) type = type->getPointeeType();
    return KindOf(type) == Library::kLock;
  }

  void Declare(const clang::FieldDecl &field) {
    QualType type = field.getType();
    std::string how = IsConst(type) ? "const" : "plain";
    if (field.isMutable()) how = "mutable";
    Declared("field", names_.Field(field), how, field);
  }

  void Declare(const clang::VarDecl &variable) {
    if (!variable.hasGlobalStorage() || InLibrary(variable)) return;
    std::string how = "plain";
    if (variable.isConstexpr()) {
      how = "constexpr";
    } else if (IsConst(variable.getType())) {
      how = "const";
    } else if (variable.getTLSKind() != clang::VarDecl::TLS_None) {
      how = "thread_local";
    }
    Declared("variable", names_.Variable(variable), how, variable);
  }

  // A reference names the same object for ever, as a const pointer does.
  bool IsConst(QualType type) const {
    return type->isReferenceType() ||
           context_.getBaseElementType(type).isConstQualified();
  }

  void Declared(llvm::StringRef kind, const std::string &name,
                const std::string &how, const clang::ValueDecl &decl) {
    llvm::StringRef guard = Guard<clang::GuardedByAttr>(decl);
    llvm::StringRef pointee = Guard<clang::PtGuardedByAttr>(decl);
    TypeParts parts(names_);
    parts.Content(decl.getType());
    // Of an object that is opened, the facts are its fields'.
    std::string what = "value";
    if (Opened(decl.getType()) != nullptr) what = "opened";
    if (KindOf(decl.getType()) == Library::kLock) what = "lock";
    if (KindOf(decl.getType()) == Library::kAtomic) what = "atomic";
    facts_.Add({kind, name, how, guard, pointee, what,
                names_.Place(decl.getLocation()), parts.Text()});
  }

  clang::ASTContext &context_;
  Names names_;
  Facts &facts_;
  // From the file down to what is visited.
  std::vector<clang::DynTypedNode> nodes_;
};

class SharedStateCheck : public ClangTidyCheck {
 public:
  SharedStateCheck(llvm::StringRef name, ClangTidyContext *_Nonnull context)
      : ClangTidyCheck(name, context), output_(Options.get("Output", "")) {}

  void registerMatchers(
      clang::ast_matchers::MatchFinder *_Nonnull finder) override {
    if (output_.empty()) return;
    finder->addMatcher(clang::ast_matchers::translationUnitDecl().bind("file"),
                       this);
  }

  void check(
      const clang::ast_matchers::MatchFinder::MatchResult &result) override {
    Facts facts;
    Visitor visitor(*result.Context, facts);
    visitor.TraverseDecl(result.Context->getTranslationUnitDecl());
    std::error_code error;
    llvm::raw_fd_ostream file(output_, error);
    file << facts.Text();
    file.close();
    if (!error) error = file.error();
    if (!error) return;
    file.clear_error();
    diag("cannot write %0: %1", clang::DiagnosticIDs::Error)
        << output_ << error.message();
  }

 private:
  std::string output_;
};

class SharedState : public clang::tidy::ClangTidyModule {
 public:
  void addCheckFactories(
      clang::tidy::ClangTidyCheckFactories &factories) override {
    factories.registerCheck<SharedStateCheck>("bedrock-shared-state");
  }
};

const clang::tidy::ClangTidyModuleRegistry::Add<SharedState> kSharedState(
    "bedrock-shared-state", "The facts of what requests share.");

}  // namespace
}  // namespace bedrock
