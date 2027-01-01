// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check bedrock-unseen-lock-call (README.md beside this file): a function
// with a mark of clang's thread safety analysis is called only where clang
// compares the mark with the locks that the caller holds.
//
// Compiled against LLVM's headers and its C++ library, as checks.cc is.
#include <string>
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
#include "clang/AST/DynamicRecursiveASTVisitor.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/OperationKinds.h"
#include "clang/AST/ParentMapContext.h"
#include "clang/AST/TemplateBase.h"
#include "clang/AST/Type.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/DiagnosticSema.h"
#include "clang/Basic/OperatorKinds.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/Regex.h"
#include "tools/tidy_plugin/lock_marks.h"
#include "tools/tidy_plugin/types_within.h"

namespace bedrock {
namespace {

namespace matchers = ::clang::ast_matchers;

using ::clang::dyn_cast;
using ::clang::QualType;
using ::clang::ast_matchers::MatchFinder;
using ::clang::tidy::ClangTidyCheck;
using ::clang::tidy::ClangTidyContext;

using Marks = std::vector<LockMark>;

// What calling an object of `record` asks for, by any base's call, too.
Marks CallMarks(const clang::CXXRecordDecl &record) {
  const clang::ASTContext &context = record.getASTContext();
  Marks marks;
  auto add = [&](const clang::CXXRecordDecl *_Nonnull from) {
    for (const clang::NamedDecl *found : from->lookup(
             context.DeclarationNames.getCXXOperatorName(clang::OO_Call))) {
      const clang::FunctionDecl *call = found->getAsFunction();
      if (call != nullptr) llvm::append_range(marks, MarksOf(*call));
    }
    return true;
  };
  add(&record);
  record.forallBases(add);
  return marks;
}

// Whether whoever makes or ends an object of the class of `function`, or calls
// it, has to hold a lock for that, or must not. Nobody else can hold a lock
// that is in the object.
bool AsksOfOthers(const clang::FunctionDecl &function) {
  return llvm::any_of(MarksOf(function),
                      [](const LockMark &mark) { return !mark.lock.own; });
}

bool AsksOfOthers(const clang::CXXRecordDecl &record) {
  if (!record.hasDefinition()) return false;
  const clang::CXXDestructorDecl *end = record.getDestructor();
  return !CallMarks(record).empty() || (end != nullptr && AsksOfOthers(*end)) ||
         llvm::any_of(record.ctors(),
                      [](const clang::CXXConstructorDecl *_Nonnull made) {
                        return AsksOfOthers(*made);
                      });
}

class MarkedWithin : public TypesWithin {
  Kind KindOf(const clang::CXXRecordDecl &record) const override {
    return AsksOfOthers(record) ? Kind::kSought : Kind::kOther;
  }
};

// Clang asks for the absence of an object's own lock in that object's methods
// alone, whatever a function is marked with.
bool IsOwnAffair(const LockMark &mark) {
  return mark.lock.own &&
         (mark.asks == Asks::kNotHeld || mark.asks == Asks::kExcluded);
}

bool Cover(const Marks &offered, const Marks &asked) {
  return llvm::all_of(
      asked, [&](const LockMark &mark) { return Covers(offered, mark); });
}

// They give their argument back, and call nothing.
bool OnlyCasts(const clang::FunctionDecl &function) {
  return function.isInStdNamespace() &&
         llvm::StringSwitch<bool>(function.getName())
             .Cases({"move", "forward", "as_const", "addressof"}, true)
             .Default(false);
}

bool IsNamed(const clang::CXXRecordDecl &record, llvm::StringRef name) {
  return record.getQualifiedNameAsString() == name;
}

// What `expression` is written around by the compiler or a cast, or null.
const clang::Expr *_Nullable Wrapped(const clang::Expr &expression) {
  const auto *unary = dyn_cast<clang::UnaryOperator>(&expression);
  bool wraps =
      llvm::isa<clang::CastExpr, clang::ParenExpr, clang::FullExpr,
                clang::MaterializeTemporaryExpr, clang::CXXBindTemporaryExpr>(
          expression) ||
      (unary != nullptr && unary->getOpcode() == clang::UO_AddrOf);
  if (wraps) return llvm::cast<clang::Expr>(*expression.child_begin());
  const auto *call = dyn_cast<clang::CallExpr>(&expression);
  if (call != nullptr && call->getDirectCallee() != nullptr &&
      OnlyCasts(*call->getDirectCallee())) {
    return call->getArg(0);
  }
  const auto *made = dyn_cast<clang::CXXConstructExpr>(&expression);
  return made != nullptr && made->getNumArgs() > 0 ? made->getArg(0) : nullptr;
}

// Whether `expression` is written in `record`, or may be.
bool IsWithin(const clang::Expr &expression, const clang::CXXRecordDecl &record,
              clang::ASTContext &context) {
  clang::DynTypedNodeList parents = context.getParents(expression);
  while (!parents.empty() && parents[0].get<clang::Decl>() == nullptr) {
    parents = context.getParents(parents[0]);
  }
  if (parents.empty()) return true;
  const auto *decl = parents[0].get<clang::Decl>();
  const auto *around = dyn_cast<clang::DeclContext>(decl);
  if (around == nullptr) around = decl->getDeclContext();
  for (; around != nullptr; around = around->getParent()) {
    if (around->Equals(&record)) return true;
  }
  return false;
}

// Clang looks at no lock in a constructor or a destructor.
bool ClangPasses(const clang::FunctionDecl &function) {
  return function.hasAttr<clang::NoThreadSafetyAnalysisAttr>() ||
         (llvm::isa<clang::CXXConstructorDecl, clang::CXXDestructorDecl>(
              function) &&
          !function.isImplicit());
}

// Looks for a function that clang passes in a function: a lambda's, or one of a
// class. Of the function itself only the attribute counts.
class PassedWithin : public clang::ConstDynamicRecursiveASTVisitor {
 public:
  static bool IsIn(const clang::FunctionDecl &function) {
    PassedWithin within(function);
    // It goes on until something is found.
    return !within.TraverseDecl(&function);
  }

  // A lambda's class is implicit, and its call has its marks.
  explicit PassedWithin(const clang::FunctionDecl &function)
      : function_(function) {
    ShouldVisitImplicitCode = true;
  }

  bool VisitFunctionDecl(
      const clang::FunctionDecl *_Nonnull function) override {
    return function == &function_
               ? !function->hasAttr<clang::NoThreadSafetyAnalysisAttr>()
               : !ClangPasses(*function);
  }

 private:
  const clang::FunctionDecl &function_;
};

// What calling an object of `type` asks for, if nothing else of it asks for
// anything. Otherwise empty.
Marks MarksOfCallAlone(QualType type) {
  const clang::CXXRecordDecl *record =
      type.getNonReferenceType()->getAsCXXRecordDecl();
  if (record == nullptr || !record->hasDefinition()) return {};
  const clang::CXXDestructorDecl *end = record->getDestructor();
  if (end != nullptr && !MarksOf(*end).empty()) return {};
  return CallMarks(*record);
}

// Whether clang compares all `marks` in any function: that a lock is held which
// has a name everywhere. What a mark says of `this` it takes for the object of
// the function that it is in, and it asks for no absence there.
bool AreComparedAnywhere(const Marks &marks) {
  return llvm::all_of(marks, [](const LockMark &mark) {
    const auto *variable =
        llvm::dyn_cast_or_null<clang::VarDecl>(mark.lock.last);
    return (mark.asks == Asks::kHeld || mark.asks == Asks::kHeldShared) &&
           variable != nullptr && variable->hasGlobalStorage();
  });
}

// The marks of a call of an object of `type`, a type of the program. Its own
// locks are not those of the one that makes it.
Marks KeptBy(const clang::CXXRecordDecl &type) {
  if (type.isLambda()) return {};
  Marks kept = CallMarks(type);
  llvm::erase_if(kept, [](const LockMark &mark) { return mark.lock.own; });
  return kept;
}

class UnseenLockCallCheck : public ClangTidyCheck {
 public:
  UnseenLockCallCheck(llvm::StringRef name, ClangTidyContext *_Nonnull context)
      : ClangTidyCheck(name, context),
        left_out_(context->getOptions().ExcludeHeaderFilterRegex.value_or("")) {
  }

  void registerMatchers(MatchFinder *_Nonnull finder) override {
    finder->addMatcher(matchers::callExpr().bind("call"), this);
    finder->addMatcher(matchers::cxxConstructExpr().bind("made"), this);
    finder->addMatcher(
        matchers::expr(
            matchers::anyOf(matchers::declRefExpr(matchers::to(
                                matchers::functionDecl().bind("named"))),
                            matchers::memberExpr(matchers::member(
                                matchers::functionDecl().bind("named")))))
            .bind("name"),
        this);
    finder->addMatcher(
        matchers::declaratorDecl(
            matchers::anyOf(matchers::varDecl(), matchers::fieldDecl()))
            .bind("declared"),
        this);
    finder->addMatcher(
        matchers::cxxMethodDecl(matchers::isOverride()).bind("override"), this);
    finder->addMatcher(matchers::cxxConstructorDecl().bind("constructor"),
                       this);
  }

  // The finder comes to a call before what is in it.
  void check(const MatchFinder::MatchResult &result) override {
    const clang::ast_matchers::BoundNodes &nodes = result.Nodes;
    if (const auto *call = nodes.getNodeAs<clang::CallExpr>("call")) {
      CheckCall(*call);
    } else if (const auto *made =
                   nodes.getNodeAs<clang::CXXConstructExpr>("made")) {
      AcceptInOwnType(*made);
      AcceptOfGuard(*made);
      CheckCallee(*made, *made->getConstructor());
    } else if (const auto *name = nodes.getNodeAs<clang::Expr>("name")) {
      const auto &named = *nodes.getNodeAs<clang::FunctionDecl>("named");
      if (!seen_.contains(name)) CheckName(*name, named, *result.Context);
    } else if (const auto *declared =
                   nodes.getNodeAs<clang::DeclaratorDecl>("declared")) {
      CheckType(*declared);
    } else if (const auto *constructor =
                   nodes.getNodeAs<clang::CXXConstructorDecl>("constructor")) {
      AcceptInMembers(*constructor);
    } else {
      CheckOverride(*nodes.getNodeAs<clang::CXXMethodDecl>("override"));
    }
  }

 private:
  void Report(clang::SourceLocation location, const clang::NamedDecl &to) {
    diag(location,
         "nothing checks the locks of whoever calls a function that has marks "
         "of its own here, by way of %0")
        << &to;
  }

  void CheckName(const clang::Expr &name, const clang::FunctionDecl &named,
                 clang::ASTContext &context) {
    Marks marks = MarksOf(named);
    if (marks.empty()) return;
    const auto *method = dyn_cast<clang::CXXMethodDecl>(&named);
    bool own = method != nullptr && llvm::all_of(marks, IsOwnAffair) &&
               !IsWithin(name, *method->getParent(), context);
    if (!own) Report(name.getExprLoc(), named);
  }

  void CheckCall(const clang::CallExpr &call) {
    seen_.insert(call.getCallee()->IgnoreParenImpCasts());
    if (const auto *method = dyn_cast<clang::CXXMemberCallExpr>(&call)) {
      AcceptOfObject(*method);
    }
    const clang::FunctionDecl *callee = call.getDirectCallee();
    if (callee == nullptr) return;
    const auto *conversion = dyn_cast<clang::CXXConversionDecl>(callee);
    if (conversion != nullptr && conversion->getParent()->isLambda() &&
        !CallMarks(*conversion->getParent()).empty()) {
      Report(call.getExprLoc(), *callee);
    }
    CheckCallee(call, *callee);
  }

  // Whether what is found in the file of `location` is reported.
  bool IsReported(clang::SourceLocation location,
                  const clang::SourceManager &sources) const {
    clang::SourceLocation place = sources.getExpansionLoc(location);
    if (sources.isInMainFile(place)) return true;
    llvm::StringRef file = sources.getFilename(place);
    return !llvm::Regex(left_out_).match(file);
  }

  // Whether clang looks at the locks in all of `callee`, made of a template,
  // and this check at what it passes on. In a constructor itself
  // bedrock-constructor-locks does, for clang.
  bool IsReadByClang(const clang::FunctionDecl &callee) const {
    const clang::FunctionDecl *body = nullptr;
    if (!callee.isDefined(body)) return false;
    clang::ASTContext &context = callee.getASTContext();
    return IsReported(body->getLocation(), context.getSourceManager()) &&
           !context.getDiagnostics().isIgnored(
               clang::diag::warn_fun_requires_lock, body->getLocation()) &&
           !PassedWithin::IsIn(*body);
  }

  // A template is compiled for the function that it is given, and clang says
  // nothing of what one of a library does.
  void CheckCallee(const clang::Expr &call, const clang::FunctionDecl &callee) {
    if (seen_.contains(&call) || OnlyCasts(callee)) return;
    const clang::TemplateArgumentList *own =
        callee.getTemplateSpecializationArgs();
    const auto *made = dyn_cast<clang::ClassTemplateSpecializationDecl>(
        callee.getDeclContext());
    if ((own != nullptr && HasMarked(own->asArray()) &&
         !IsCheckedWithin(callee, own->asArray())) ||
        (made != nullptr && HasMarked(made->getTemplateArgs().asArray()))) {
      Report(call.getExprLoc(), callee);
    }
  }

  void CheckType(const clang::DeclaratorDecl &declared) {
    QualType type = declared.getType().getNonReferenceType();
    while (type->isPointerType()) type = type->getPointeeType();
    const auto *made =
        llvm::dyn_cast_or_null<clang::ClassTemplateSpecializationDecl>(
            type->getAsCXXRecordDecl());
    if (made != nullptr && HasMarked(made->getTemplateArgs().asArray())) {
      Report(declared.getLocation(), *made);
    }
  }

  // Who calls it by the class that declared it is checked for that one's marks.
  void CheckOverride(const clang::CXXMethodDecl &method) {
    Marks marks = MarksOf(method);
    for (const clang::CXXMethodDecl *declared : method.overridden_methods()) {
      Marks known = MarksOf(*declared);
      if (!llvm::all_of(marks, [&](const LockMark &mark) {
            return Covers(known, mark) || IsOwnAffair(mark);
          })) {
        Report(method.getLocation(), *declared->getParent());
      }
    }
  }

  // NOLINTNEXTLINE(misc-no-recursion): only a pack has arguments in it.
  bool HasMarked(llvm::ArrayRef<clang::TemplateArgument> arguments) {
    for (const clang::TemplateArgument &argument : arguments) {
      if (argument.getKind() == clang::TemplateArgument::Pack) {
        if (HasMarked(argument.getPackAsArray())) return true;
        continue;
      }
      if (argument.getKind() != clang::TemplateArgument::Type) continue;
      QualType type = argument.getAsType().getNonReferenceType();
      while (type->isPointerType()) type = type->getPointeeType();
      if (marked_.IsIn(type)) return true;
    }
    return false;
  }

  // Whether `holds` is true of the marks of each of `arguments` that has any.
  // NOLINTNEXTLINE(misc-no-recursion): only a pack has arguments in it.
  bool OfAllMarked(llvm::ArrayRef<clang::TemplateArgument> arguments,
                   llvm::function_ref<bool(const Marks &)> holds) {
    return llvm::all_of(
        arguments,
        // NOLINTNEXTLINE(misc-no-recursion): only a pack has arguments in it.
        [&](const clang::TemplateArgument &argument) {
          if (argument.getKind() == clang::TemplateArgument::Pack) {
            return OfAllMarked(argument.getPackAsArray(), holds);
          }
          if (!HasMarked(argument)) return true;
          Marks marks = MarksOfCallAlone(argument.getAsType());
          return !marks.empty() && holds(marks);
        });
  }

  // Whether the template that `callee` is made of, for `arguments`, may have
  // them.
  bool IsCheckedWithin(const clang::FunctionDecl &callee,
                       llvm::ArrayRef<clang::TemplateArgument> arguments) {
    // What a constructor does but to keep them (AcceptInMembers), this check
    // and bedrock-constructor-locks refuse there.
    const auto *constructor = dyn_cast<clang::CXXConstructorDecl>(&callee);
    Marks kept;
    if (constructor != nullptr) kept = KeptBy(*constructor->getParent());
    return OfAllMarked(arguments,
                       [&](const Marks &marks) {
                         return constructor != nullptr
                                    ? Cover(kept, marks)
                                    : AreComparedAnywhere(marks);
                       }) &&
           IsReadByClang(callee);
  }

  // absl::Condition(object, &Class::Method).
  void AcceptMethod(const clang::CXXConstructExpr &condition,
                    const Marks &kept) {
    constexpr unsigned kObjectAndMethod = 2;
    if (condition.getNumArgs() != kObjectAndMethod) return;
    const clang::Expr *name = condition.getArg(1);
    while (const clang::Expr *inner = Wrapped(*name)) name = inner;
    const auto *named = dyn_cast<clang::DeclRefExpr>(name);
    if (named == nullptr) return;
    const auto *method = dyn_cast<clang::CXXMethodDecl>(named->getDecl());
    if (method == nullptr) return;
    CallOf call = {condition.getArg(0), {}};
    if (Cover(kept, MarksOf(*method, &call))) seen_.insert(name);
  }

  // Takes `argument` for checked if it is a function, or made of one, all of
  // whose marks are in `kept`.
  void Accept(const clang::Expr &argument, const Marks &kept) {
    std::vector<const clang::Expr *> around;
    const clang::Expr *given = &argument;
    for (const clang::Expr *next = given; next != nullptr;
         next = Wrapped(*given)) {
      given = next;
      around.push_back(given);
    }
    const clang::CXXRecordDecl *record = given->getType()->getAsCXXRecordDecl();
    if (record == nullptr || !record->hasDefinition()) return;
    if (Cover(kept, CallMarks(*record))) {
      seen_.insert(around.begin(), around.end());
    }
  }

  // A type of the program whose call has the same marks.
  void AcceptInOwnType(const clang::CXXConstructExpr &made) {
    Marks kept = KeptBy(*made.getConstructor()->getParent());
    if (kept.empty()) return;
    for (const clang::Expr *argument : made.arguments()) {
      Accept(*argument, kept);
    }
  }

  // The same type, where a template of its constructor keeps the function.
  void AcceptInMembers(const clang::CXXConstructorDecl &constructor) {
    if (constructor.isDependentContext()) return;
    Marks kept = KeptBy(*constructor.getParent());
    if (kept.empty()) return;
    for (const clang::CXXCtorInitializer *initializer : constructor.inits()) {
      const clang::FieldDecl *member = initializer->getAnyMember();
      if (member == nullptr) continue;
      const clang::CXXRecordDecl *type =
          member->getType()->getAsCXXRecordDecl();
      if (type != nullptr && IsNamed(*type, "absl::FunctionRef")) {
        Accept(*initializer->getInit(), kept);
      }
    }
  }

  void AcceptOfObject(const clang::CXXMemberCallExpr &call) {
    const clang::Expr &object = *call.getImplicitObjectArgument();
    const clang::CXXRecordDecl *type = call.getRecordDecl();
    if (IsNamed(*type, "absl::Mutex")) {
      AcceptConditions(call.arguments(), LockOf(object),
                       call.getMethodDecl()->getName());
      return;
    }
    // bedrock::CallerLocksRef: clang has checked that the locks which guard the
    // object are held for this call.
    const auto *member =
        dyn_cast<clang::MemberExpr>(object.IgnoreParenImpCasts());
    if (member == nullptr) return;
    Marks kept;
    for (const auto *guard :
         member->getMemberDecl()->specific_attrs<clang::GuardedByAttr>()) {
      // Of several, one is enough to read.
      if (guard->args_size() != 1) continue;
      kept.push_back(
          {Asks::kHeld, LockOf(**guard->args_begin(), member->getBase())});
    }
    for (const clang::Expr *argument : call.arguments()) {
      const clang::CXXRecordDecl *taken =
          argument->getType()->getAsCXXRecordDecl();
      if (taken != nullptr && IsNamed(*taken, "bedrock::CallerLocksRef")) {
        Accept(*argument, kept);
      }
    }
  }

  // absl::MutexLock lock(mutex, condition), and its kind.
  void AcceptOfGuard(const clang::CXXConstructExpr &made) {
    std::string name =
        made.getConstructor()->getParent()->getQualifiedNameAsString();
    bool takes =
        llvm::StringSwitch<bool>(name)
            .Cases({"absl::MutexLock", "absl::ReaderMutexLock",
                    "absl::WriterMutexLock", "absl::ReleasableMutexLock"},
                   true)
            .Default(false);
    if (takes) {
      AcceptConditions(made.arguments(), LockOf(*made.getArg(0)), name);
    }
  }

  // A mutex calls the function of a Condition while it is held, shared if that
  // is how `taker`, the function or the class, takes it.
  void AcceptConditions(clang::CallExpr::const_arg_range arguments,
                        const Lock &mutex, llvm::StringRef taker) {
    Asks held = taker.contains("Reader") ? Asks::kHeldShared : Asks::kHeld;
    for (const clang::Expr *argument : arguments) {
      const clang::CXXRecordDecl *type =
          argument->getType()->getAsCXXRecordDecl();
      if (type != nullptr && IsNamed(*type, "absl::Condition")) {
        Marks kept = {{held, mutex}};
        Accept(*argument, kept);
        const clang::Expr *made = argument;
        while (!llvm::isa<clang::CXXConstructExpr>(made)) {
          made = Wrapped(*made);
          if (made == nullptr) return;
        }
        AcceptMethod(llvm::cast<clang::CXXConstructExpr>(*made), kept);
      }
    }
  }

  // Calls that are known to be checked, and the names of functions in them.
  llvm::DenseSet<const clang::Expr *> seen_;
  MarkedWithin marked_;
  // The configuration's: of which headers no finding is reported. Of all others
  // they are (CheckHeaderFilter, tools/style/query_files.h). Without it, of
  // all.
  std::string left_out_;
};

class UnseenLockCallModule : public clang::tidy::ClangTidyModule {
 public:
  void addCheckFactories(
      clang::tidy::ClangTidyCheckFactories &factories) override {
    factories.registerCheck<UnseenLockCallCheck>("bedrock-unseen-lock-call");
  }
};

const clang::tidy::ClangTidyModuleRegistry::Add<UnseenLockCallModule> kModule(
    "bedrock-unseen-lock-call", "Marks of locks that clang does not compare.");

}  // namespace
}  // namespace bedrock
