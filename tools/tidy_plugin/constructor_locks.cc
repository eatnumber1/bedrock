// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check bedrock-constructor-locks (README.md beside this file): clang's
// thread safety analysis skips the bodies of constructors and destructors, so
// one that does what asks for a mark has that mark itself.
//
// Compiled against LLVM's headers and its C++ library, as checks.cc is.
#include <utility>
#include <vector>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"
#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/Stmt.h"
#include "clang/AST/StmtCXX.h"
#include "clang/AST/Type.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceLocation.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Support/Casting.h"
#include "tools/tidy_plugin/lock_marks.h"

namespace bedrock {
namespace {

namespace matchers = ::clang::ast_matchers;

using ::clang::dyn_cast;
using ::clang::QualType;
using ::clang::ast_matchers::MatchFinder;
using ::clang::tidy::ClangTidyCheck;
using ::clang::tidy::ClangTidyContext;

// What is asked at a place of the source.
struct Asked {
  clang::SourceLocation location;
  LockMark mark;
  // Whether what is after it may come before it, too.
  bool repeats;
};

// What ends an object of `type`, if its class has something for that.
const clang::CXXDestructorDecl *_Nullable EndOf(QualType type) {
  while (const clang::ArrayType *array = type->getAsArrayTypeUnsafe()) {
    type = array->getElementType();
  }
  const clang::CXXRecordDecl *record = type->getAsCXXRecordDecl();
  return record != nullptr && record->hasDefinition() ? record->getDestructor()
                                                      : nullptr;
}

// Collects what a body asks for, but for the bodies of lambdas, which clang
// checks.
class Body {
 public:
  // NOLINTBEGIN(misc-no-recursion): the syntax tree is a tree.
  void Walk(const clang::Stmt *_Nullable statement) {
    if (statement == nullptr) return;
    bool repeated = repeats_;
    repeats_ |= llvm::isa<clang::ForStmt, clang::WhileStmt, clang::DoStmt,
                          clang::CXXForRangeStmt, clang::LabelStmt>(statement);
    WalkParts(*statement);
    // After a label, all that follows is what a goto repeats.
    if (!llvm::isa<clang::LabelStmt>(statement)) repeats_ = repeated;
  }

  void WalkParts(const clang::Stmt &part) {
    const clang::Stmt *statement = &part;
    if (const auto *expression = dyn_cast<clang::Expr>(statement)) {
      AddExpression(*expression);
    } else if (const auto *declared = dyn_cast<clang::DeclStmt>(statement)) {
      for (const clang::Decl *declaration : declared->decls()) {
        const auto *variable = dyn_cast<clang::VarDecl>(declaration);
        if (variable != nullptr && !variable->getType()->isReferenceType()) {
          AddEnd(variable->getLocation(), variable->getType(), nullptr);
        }
      }
    }
    if (const auto *lambda = dyn_cast<clang::LambdaExpr>(statement)) {
      for (const clang::Expr *captured : lambda->capture_inits()) {
        Walk(captured);
      }
      return;
    }
    // Defaults are written elsewhere, and are no children.
    if (const auto *field = dyn_cast<clang::CXXDefaultInitExpr>(statement)) {
      Walk(field->getExpr());
    } else if (const auto *argument =
                   dyn_cast<clang::CXXDefaultArgExpr>(statement)) {
      Walk(argument->getExpr());
    }
    for (const clang::Stmt *child : statement->children()) Walk(child);
  }
  // NOLINTEND(misc-no-recursion)

  // The end of an object of `type`, which `object` points to. Without one it
  // is a part of this function's own.
  void AddEnd(clang::SourceLocation location, QualType type,
              const clang::Expr *_Nullable object) {
    const clang::CXXDestructorDecl *end = EndOf(type);
    if (end != nullptr) Add(location, *end, {object, {}});
  }

  const std::vector<Asked> &asked() const { return asked_; }

 private:
  void Add(clang::SourceLocation location, const clang::FunctionDecl &function,
           const CallOf &call) {
    for (LockMark &mark : MarksOf(function, &call)) {
      asked_.push_back({location, std::move(mark), repeats_});
    }
  }

  void AddExpression(const clang::Expr &expression) {
    clang::SourceLocation location = expression.getExprLoc();
    if (const auto *call = dyn_cast<clang::CallExpr>(&expression)) {
      AddCall(*call);
    } else if (const auto *made =
                   dyn_cast<clang::CXXConstructExpr>(&expression)) {
      Add(location, *made->getConstructor(),
          {nullptr, {made->arg_begin(), made->arg_end()}});
    } else if (const auto *inherited =
                   dyn_cast<clang::CXXInheritedCtorInitExpr>(&expression)) {
      // By `using Base::Base`: it can have no mark, so that is refused where
      // it is used.
      Add(location, *inherited->getConstructor(), {nullptr, {}});
    } else if (const auto *temporary =
                   dyn_cast<clang::CXXBindTemporaryExpr>(&expression)) {
      AddEnd(location, temporary->getType(), nullptr);
    } else if (const auto *ended =
                   dyn_cast<clang::CXXDeleteExpr>(&expression)) {
      AddEnd(location, ended->getDestroyedType(), ended->getArgument());
    } else if (const auto *member = dyn_cast<clang::MemberExpr>(&expression)) {
      // What an object of this function's own has is nobody else's yet.
      if (!LockOf(*member->getBase()).own) {
        AddGuards(location, *member->getMemberDecl(), member->getBase());
      }
    } else if (const auto *name = dyn_cast<clang::DeclRefExpr>(&expression)) {
      AddGuards(location, *name->getDecl(), nullptr);
    }
  }

  void AddCall(const clang::CallExpr &call) {
    const clang::FunctionDecl *callee = call.getDirectCallee();
    if (callee == nullptr) return;
    CallOf with = {nullptr, {call.arg_begin(), call.arg_end()}};
    const auto *method = dyn_cast<clang::CXXMethodDecl>(callee);
    if (const auto *of = dyn_cast<clang::CXXMemberCallExpr>(&call)) {
      with.object = of->getImplicitObjectArgument();
    } else if (method != nullptr &&
               llvm::isa<clang::CXXOperatorCallExpr>(call)) {
      with.object = with.arguments.front();
      with.arguments.erase(with.arguments.begin());
    }
    Add(call.getExprLoc(), *callee, with);
  }

  void AddGuards(clang::SourceLocation location, const clang::ValueDecl &decl,
                 const clang::Expr *_Nullable object) {
    for (const auto *guard : decl.specific_attrs<clang::GuardedByAttr>()) {
      AddGuards(location, *guard, object);
    }
    for (const auto *guard : decl.specific_attrs<clang::PtGuardedByAttr>()) {
      AddGuards(location, *guard, object);
    }
  }

  template <typename Guard>
  void AddGuards(clang::SourceLocation location, const Guard &guard,
                 const clang::Expr *_Nullable object) {
    for (const clang::Expr *lock : guard.args()) {
      asked_.push_back(
          {location, {Asks::kHeld, LockOf(*lock, object)}, repeats_});
    }
  }

  std::vector<Asked> asked_;
  bool repeats_ = false;
};

bool Forbids(const LockMark &mark) {
  return mark.asks == Asks::kNotHeld || mark.asks == Asks::kExcluded;
}

// Whether clang asks a method of `type` that does what asks for `mark` to have
// it, too. Of a lock that must not be held it does so for a variable outside of
// functions and classes, and for a member of the method's own class.
bool IsPassedOn(const LockMark &mark, const clang::CXXRecordDecl &type) {
  if (mark.asks == Asks::kExcluded) return false;
  if (mark.asks != Asks::kNotHeld || mark.lock.last == nullptr) return true;
  const clang::DeclContext *of = mark.lock.last->getDeclContext();
  return of->isFileContext() || of->Equals(&type);
}

// Whether a function with the marks `own` may do what asks for `mark`.
bool MayAsk(const std::vector<LockMark> &own, const LockMark &mark) {
  if (mark.lock.own || Covers(own, mark)) return true;
  // A lock's own class: what it takes and lets go is what its object stands
  // for.
  return mark.asks == Asks::kChanges &&
         llvm::any_of(own, [](const LockMark &has) {
           return has.asks == Asks::kChanges;
         });
}

class ConstructorLocksCheck : public ClangTidyCheck {
 public:
  ConstructorLocksCheck(llvm::StringRef name,
                        ClangTidyContext *_Nonnull context)
      : ClangTidyCheck(name, context) {}

  void registerMatchers(MatchFinder *_Nonnull finder) override {
    finder->addMatcher(
        matchers::cxxConstructorDecl(matchers::isDefinition()).bind("made"),
        this);
    finder->addMatcher(
        matchers::cxxDestructorDecl(matchers::isDefinition()).bind("ended"),
        this);
    finder->addMatcher(
        matchers::cxxRecordDecl(matchers::isDefinition()).bind("record"), this);
  }

  void check(const MatchFinder::MatchResult &result) override {
    const clang::ast_matchers::BoundNodes &nodes = result.Nodes;
    Body body;
    // What a template stands for is known where it is used.
    if (const auto *made = nodes.getNodeAs<clang::CXXConstructorDecl>("made")) {
      if (made->isDependentContext()) return;
      for (const clang::CXXCtorInitializer *initializer : made->inits()) {
        body.Walk(initializer->getInit());
      }
      body.Walk(made->getBody());
      Judge(body, MarksOf(*made), *made->getParent());
    } else if (const auto *ended =
                   nodes.getNodeAs<clang::CXXDestructorDecl>("ended")) {
      if (ended->isDependentContext()) return;
      AddParts(*ended->getParent(), ended->getLocation(), body);
      body.Walk(ended->getBody());
      Judge(body, MarksOf(*ended), *ended->getParent());
    } else {
      const auto &record = *nodes.getNodeAs<clang::CXXRecordDecl>("record");
      if (record.hasUserDeclaredDestructor() || record.isDependentContext()) {
        return;
      }
      AddParts(record, record.getLocation(), body);
      Judge(body, {}, record);
    }
  }

 private:
  // What the end of a `record` ends.
  static void AddParts(const clang::CXXRecordDecl &record,
                       clang::SourceLocation location, Body &body) {
    for (const clang::CXXBaseSpecifier &base : record.bases()) {
      body.AddEnd(location, base.getType(), nullptr);
    }
    for (const clang::FieldDecl *field : record.fields()) {
      body.AddEnd(location, field->getType(), nullptr);
    }
  }

  // The locks that may be held where the first thing is asked for.
  static llvm::StringSet<> HeldFirst(const Body &body,
                                     const std::vector<LockMark> &own) {
    llvm::StringSet<> held;
    for (const LockMark &mark : own) {
      if (mark.asks == Asks::kHeld || mark.asks == Asks::kHeldShared) {
        held.insert(mark.lock.path);
      }
    }
    for (const Asked &asked : body.asked()) {
      bool changes = asked.mark.asks == Asks::kChanges;
      if (changes && asked.repeats) held.insert(asked.mark.lock.path);
    }
    return held;
  }

  void Judge(const Body &body, const std::vector<LockMark> &own,
             const clang::CXXRecordDecl &type) {
    llvm::StringSet<> held = HeldFirst(body, own);
    for (const Asked &asked : body.asked()) {
      const LockMark &mark = asked.mark;
      if (mark.asks == Asks::kChanges) held.insert(mark.lock.path);
      if (Forbids(mark) && held.contains(mark.lock.path)) {
        diag(asked.location,
             "clang checks no lock in a constructor or a destructor, and this "
             "may run with the lock that must not be held");
      } else if (IsPassedOn(mark, type) && !MayAsk(own, mark)) {
        diag(asked.location,
             "clang checks no lock in a constructor or a destructor, and this "
             "asks for a mark that it does not have");
      }
    }
  }
};

class ConstructorLocksModule : public clang::tidy::ClangTidyModule {
 public:
  void addCheckFactories(
      clang::tidy::ClangTidyCheckFactories &factories) override {
    factories.registerCheck<ConstructorLocksCheck>("bedrock-constructor-locks");
  }
};

const clang::tidy::ClangTidyModuleRegistry::Add<ConstructorLocksModule> kModule(
    "bedrock-constructor-locks",
    "Locks where clang's thread safety analysis does not look.");

}  // namespace
}  // namespace bedrock
