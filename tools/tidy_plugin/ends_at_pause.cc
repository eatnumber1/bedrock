// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check bedrock-ends-at-pause (README.md beside this file): a value of a
// type that is marked as ending at a pause does not live over one.
//
// Compiled against LLVM's headers and its C++ library, as checks.cc is.
#include <cstddef>
#include <string>
#include <vector>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"
#include "clang/AST/ASTContext.h"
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
#include "clang/Basic/AttrKinds.h"
#include "clang/Basic/DiagnosticIDs.h"
#include "clang/Basic/SourceLocation.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Casting.h"
#include "tools/tidy_plugin/types_within.h"

namespace bedrock {
namespace {

namespace matchers = ::clang::ast_matchers;

using ::clang::dyn_cast;
using ::clang::isa;
using ::clang::QualType;
using ::clang::ast_matchers::MatchFinder;
using ::clang::tidy::ClangTidyCheck;
using ::clang::tidy::ClangTidyContext;

constexpr llvm::StringLiteral kOurs = "bedrock::";
constexpr llvm::StringLiteral kMark = "bedrock::ends_at_pause";
// Those of bedrock-lent-to-body for a class.
constexpr llvm::StringLiteral kOthers[] = {"bedrock::lent",
                                           "bedrock::keeps_nothing_lent"};

bool IsMarked(const clang::CXXRecordDecl &record) {
  return llvm::any_of(record.specific_attrs<clang::AnnotateAttr>(),
                      [](const clang::AnnotateAttr *_Nonnull attribute) {
                        return attribute->getAnnotation() == kMark;
                      });
}

bool HasMember(const clang::CXXRecordDecl &record, llvm::StringRef name) {
  const clang::ASTContext &context = record.getASTContext();
  return !record.lookup(&context.Idents.get(name)).empty();
}

QualType TypeOf(const clang::CXXRecordDecl &record) {
  return record.getASTContext().getCanonicalTagType(&record);
}

// Whether `record` stands for one coroutine, whose result goes from its
// co_return to the one that awaits it with no pause between. What runs several
// (co::CoGroup) keeps the first result until the last one is there.
bool IsOneCoroutine(const clang::CXXRecordDecl &record) {
  std::string name = record.getQualifiedNameAsString();
  return HasMember(record, "promise_type") || name == "co::ShieldedCo" ||
         name == "co::CancellableCo" || record.getName() == "coroutine_handle";
}

class MarkedWithin : public TypesWithin {
  Kind KindOf(const clang::CXXRecordDecl &record) const override {
    if (IsMarked(record)) return Kind::kSought;
    return IsOneCoroutine(record) ? Kind::kClosed : Kind::kOther;
  }
};

using Expressions = std::vector<const clang::Expr *>;

// A pause in a full expression, and the expressions that it is a part of.
struct Pause {
  const clang::Expr *_Nonnull expression;
  Expressions above;
};

class EndsAtPauseCheck : public ClangTidyCheck {
 public:
  EndsAtPauseCheck(llvm::StringRef name, ClangTidyContext *_Nonnull context)
      : ClangTidyCheck(name, context) {}

  void registerMatchers(MatchFinder *_Nonnull finder) override {
    finder->addMatcher(
        matchers::coroutineBodyStmt(
            matchers::forFunction(matchers::functionDecl().bind("function")))
            .bind("body"),
        this);
    finder->addMatcher(matchers::fieldDecl().bind("field"), this);
    finder->addMatcher(
        matchers::varDecl(matchers::hasGlobalStorage()).bind("global"), this);
    finder->addMatcher(matchers::cxxNewExpr().bind("new"), this);
    finder->addMatcher(
        matchers::cxxRecordDecl(matchers::hasAttr(clang::attr::Annotate))
            .bind("annotated"),
        this);
  }

  void check(const MatchFinder::MatchResult &result) override {
    const clang::ast_matchers::BoundNodes &nodes = result.Nodes;
    if (const auto *body = nodes.getNodeAs<clang::CoroutineBodyStmt>("body")) {
      CheckCoroutine(*nodes.getNodeAs<clang::FunctionDecl>("function"), *body);
    } else if (const auto *field = nodes.getNodeAs<clang::FieldDecl>("field")) {
      CheckField(*field);
    } else if (const auto *global = nodes.getNodeAs<clang::VarDecl>("global")) {
      if (Contains(global->getType())) {
        Report(global->getLocation(), global->getType(),
               "a variable that stays");
      }
    } else if (const auto *made = nodes.getNodeAs<clang::CXXNewExpr>("new")) {
      if (Contains(made->getAllocatedType())) {
        Report(made->getBeginLoc(), made->getAllocatedType(), "the heap");
      }
    } else {
      CheckName(*nodes.getNodeAs<clang::CXXRecordDecl>("annotated"));
    }
  }

 private:
  // Whether an object of `type` has one of a marked type in it.
  bool Contains(QualType type) { return marked_.IsIn(type); }

  // The same of what `type` refers or points to.
  bool Reaches(QualType type) {
    type = type.getNonReferenceType();
    while (type->isPointerType()) type = type->getPointeeType();
    return Contains(type);
  }

  void Report(clang::SourceLocation location, QualType type,
              llvm::StringRef place) {
    diag(location, "%0 ends at the next pause, and %1 keeps it for longer")
        << type << place;
  }

  void ReportPause(const clang::Expr &pause) {
    diag(pause.getExprLoc(), "the pause", clang::DiagnosticIDs::Note);
  }

  // A mark that nothing reads would protect nothing.
  void CheckName(const clang::CXXRecordDecl &record) {
    for (const auto *attribute : record.specific_attrs<clang::AnnotateAttr>()) {
      llvm::StringRef name = attribute->getAnnotation();
      if (name.starts_with(kOurs) && name != kMark &&
          !llvm::is_contained(kOthers, name)) {
        diag(attribute->getLocation(), "no check reads the mark '%0'") << name;
      }
    }
  }

  // An object that may be anywhere, so that no pause is seen that it lives
  // over, has no such value, unless it is one itself.
  void CheckField(const clang::FieldDecl &field) {
    const auto &record = llvm::cast<clang::CXXRecordDecl>(*field.getParent());
    if (!Contains(field.getType()) || Contains(TypeOf(record)) ||
        // The result of a coroutine, which IsOneCoroutine is about.
        HasMember(record, "get_return_object")) {
      return;
    }
    Report(field.getLocation(), field.getType(),
           record.isLambda() ? "a lambda" : "a class without the mark");
  }

  void CheckCoroutine(const clang::FunctionDecl &function,
                      const clang::CoroutineBodyStmt &body) {
    // What a template stands for is known where it is used.
    if (function.isDependentContext()) return;
    for (const clang::ParmVarDecl *parameter : function.parameters()) {
      if (Reaches(parameter->getType())) {
        Report(parameter->getLocation(), parameter->getType(), "a coroutine");
      }
    }
    if (const auto *method = dyn_cast<clang::CXXMethodDecl>(&function)) {
      CheckObject(*method);
    }
    live_.clear();
    WalkStatement(body.getBody());
  }

  // What a coroutine reaches through `this`, a lambda's captures among it.
  void CheckObject(const clang::CXXMethodDecl &method) {
    const clang::CXXRecordDecl &record = *method.getParent();
    QualType type = TypeOf(record);
    if (method.isInstance() && Contains(type)) {
      Report(method.getLocation(), type, "its coroutine");
    }
    if (!record.isLambda()) return;
    for (const clang::FieldDecl *field : record.fields()) {
      if (Reaches(field->getType())) {
        Report(field->getLocation(), field->getType(), "a coroutine");
      }
    }
  }

  // As deep as the code that is read is nested, which clang limits.
  // NOLINTBEGIN(misc-no-recursion): the syntax tree is a tree.

  // Follows the scopes of variables. One is alive at what comes after it in
  // its scope, in the order of the text: who jumps back to before it ends it.
  void WalkStatement(const clang::Stmt *_Nullable statement) {
    if (statement == nullptr) return;
    if (const auto *expression = dyn_cast<clang::Expr>(statement)) {
      WalkFullExpression(*expression);
      return;
    }
    if (const auto *declared = dyn_cast<clang::DeclStmt>(statement)) {
      for (const clang::Decl *declaration : declared->decls()) {
        const auto *variable = dyn_cast<clang::VarDecl>(declaration);
        if (variable != nullptr) WalkVariable(*variable);
      }
      return;
    }
    if (const auto *end = dyn_cast<clang::CoreturnStmt>(statement)) {
      // Its other child is a call with the same operand.
      WalkStatement(end->getOperand());
      return;
    }
    size_t outside = live_.size();
    for (const clang::Stmt *child : statement->children()) {
      WalkStatement(child);
    }
    bool is_scope =
        !isa<clang::SwitchCase, clang::LabelStmt, clang::AttributedStmt>(
            statement);
    if (is_scope) live_.resize(outside);
  }

  void WalkVariable(const clang::VarDecl &variable) {
    if (variable.hasInit()) WalkFullExpression(*variable.getInit());
    if (variable.hasLocalStorage() && Reaches(variable.getType())) {
      live_.push_back(&variable);
    }
  }

  void WalkFullExpression(const clang::Expr &expression) {
    std::vector<Pause> pauses;
    Expressions values;
    Expressions above;
    Collect(expression, above, pauses, &values);
    for (const Pause &pause : pauses) {
      for (const clang::VarDecl *variable : live_) {
        if (!reported_.insert(variable->getLocation()).second) continue;
        Report(variable->getLocation(), variable->getType(),
               variable->getName());
        ReportPause(*pause.expression);
      }
      for (const clang::Expr *value : values) {
        // What is made of the pause's result is made after it.
        bool after =
            value == pause.expression || llvm::is_contained(pause.above, value);
        if (after) continue;
        Report(value->getBeginLoc(), value->getType(), "its expression");
        ReportPause(*pause.expression);
        break;
      }
    }
  }

  // The pauses in `expression`, without those of a lambda's body, and if asked
  // for the values that it makes of a type that ends at one.
  void Collect(const clang::Expr &expression, Expressions &above,
               std::vector<Pause> &pauses, Expressions *_Nullable values) {
    const auto *pause = dyn_cast<clang::CoroutineSuspendExpr>(&expression);
    if (pause != nullptr) pauses.push_back({&expression, above});
    if (values != nullptr && expression.isPRValue() &&
        Contains(expression.getType())) {
      values->push_back(&expression);
    }
    above.push_back(&expression);
    if (pause != nullptr) {
      // The other children are what the compiler makes of the operand.
      Collect(*pause->getOperand(), above, pauses, values);
    } else if (const auto *lambda = dyn_cast<clang::LambdaExpr>(&expression)) {
      for (const clang::Expr *captured : lambda->capture_inits()) {
        Collect(*captured, above, pauses, values);
      }
    } else if (const auto *block = dyn_cast<clang::StmtExpr>(&expression)) {
      // Its own values go at the ends of its statements.
      WalkStatement(block->getSubStmt());
      CollectParts(*block->getSubStmt(), above, pauses, nullptr);
    } else {
      CollectParts(expression, above, pauses, values);
    }
    above.pop_back();
  }

  void CollectParts(const clang::Stmt &whole, Expressions &above,
                    std::vector<Pause> &pauses, Expressions *_Nullable values) {
    for (const clang::Stmt *part : whole.children()) {
      if (part == nullptr) continue;
      if (const auto *expression = dyn_cast<clang::Expr>(part)) {
        Collect(*expression, above, pauses, values);
      } else {
        CollectParts(*part, above, pauses, values);
      }
    }
  }

  // NOLINTEND(misc-no-recursion)

  MarkedWithin marked_;
  // The variables in scope that reach such a value.
  std::vector<const clang::VarDecl *> live_;
  llvm::DenseSet<clang::SourceLocation> reported_;
};

class EndsAtPauseModule : public clang::tidy::ClangTidyModule {
 public:
  void addCheckFactories(
      clang::tidy::ClangTidyCheckFactories &factories) override {
    factories.registerCheck<EndsAtPauseCheck>("bedrock-ends-at-pause");
  }
};

const clang::tidy::ClangTidyModuleRegistry::Add<EndsAtPauseModule> kModule(
    "bedrock-ends-at-pause", "Values that end where a coroutine pauses.");

}  // namespace
}  // namespace bedrock
