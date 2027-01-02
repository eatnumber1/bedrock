// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check bedrock-lent-to-body (README.md beside this file): what a function
// lends to the body that it is given does not leave that body.
//
// Compiled against LLVM's headers and its C++ library, as checks.cc is.
#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/LambdaCapture.h"
#include "clang/AST/Stmt.h"
#include "clang/AST/TemplateBase.h"
#include "clang/AST/Type.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Analysis/Analyses/ExprMutationAnalyzer.h"
#include "clang/Basic/Lambda.h"
#include "clang/Basic/SourceLocation.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/PointerIntPair.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Casting.h"
#include "tools/tidy_plugin/shared_state_types.h"

namespace bedrock {
namespace {

namespace matchers = ::clang::ast_matchers;

using ::clang::dyn_cast;
using ::clang::isa;
using ::clang::QualType;
using ::clang::ast_matchers::MatchFinder;
using ::clang::tidy::ClangTidyCheck;
using ::clang::tidy::ClangTidyContext;

// On a parameter that gets a body, on a class of which a body gets a pointer
// or a reference, and on a class that keeps none of what its methods are given.
constexpr llvm::StringLiteral kLends = "bedrock::lends_to_body";
constexpr llvm::StringLiteral kLent = "bedrock::lent";
constexpr llvm::StringLiteral kKeepsNothing = "bedrock::keeps_nothing_lent";

bool HasMark(const clang::Decl &decl, llvm::StringRef mark) {
  return llvm::any_of(decl.specific_attrs<clang::AnnotateAttr>(),
                      [&](const clang::AnnotateAttr *_Nonnull attribute) {
                        return attribute->getAnnotation() == mark;
                      });
}

// Whether the parameter of `function` at `index` lends.
bool Lends(const clang::FunctionDecl &function, unsigned index) {
  return index < function.getNumParams() &&
         HasMark(*function.getParamDecl(index), kLends);
}

// How a value of a type could keep what is lent.
enum class Keeps {
  kNothing,
  kLent,     // it has room for a pointer or a view
  kUnknown,  // what it has room for is not seen
};

// NOLINTBEGIN(misc-no-recursion): a type is made of types, and each class is
// asked once.

bool IsLent(const clang::CXXRecordDecl &record) {
  return HasMark(record, kLent) ||
         (record.hasDefinition() &&
          !record.forallBases([](const clang::CXXRecordDecl *_Nonnull base) {
            return !HasMark(*base, kLent);
          }));
}

// What a place of some type can keep, if something is put into it, or into
// what it leads to.
class Room {
 public:
  // `is_written`: whether the place itself may be written. What it points to
  // may be in any case, unless that is const.
  Keeps Of(QualType type, bool is_written) {
    type = type.getCanonicalType();
    while (const clang::ArrayType *array = type->getAsArrayTypeUnsafe()) {
      type = array->getElementType();
    }
    is_written = is_written && !type.isConstQualified();
    if (type->isPointerType() || type->isReferenceType()) {
      QualType pointee = type->getPointeeType();
      if (is_written && MayBeLent(pointee)) return Keeps::kLent;
      return Of(pointee, /*is_written=*/true);
    }
    const clang::CXXRecordDecl *record = type->getAsCXXRecordDecl();
    if (record == nullptr) return OfPlain(type, is_written);
    if (record->hasDefinition()) record = record->getDefinition();
    if (record->isLambda()) return Keeps::kUnknown;
    if (!seen_.insert({record, is_written}).second) return Keeps::kNothing;
    return InLibrary(*record) ? OfLibrary(*record, is_written)
                              : OfFields(*record, is_written);
  }

 private:
  static bool MayBeLent(QualType pointee) {
    const clang::CXXRecordDecl *record = pointee->getAsCXXRecordDecl();
    return pointee->isAnyCharacterType() || pointee->isVoidType() ||
           pointee->isStdByteType() || (record != nullptr && IsLent(*record));
  }

  // Of a type that is no class and points to nothing.
  Keeps OfPlain(QualType type, bool is_written) {
    if (const auto *atomic = type->getAs<clang::AtomicType>()) {
      return Of(atomic->getValueType(), is_written);
    }
    return type->isVoidType() && is_written ? Keeps::kUnknown : Keeps::kNothing;
  }

  Keeps OfFields(const clang::CXXRecordDecl &record, bool is_written) {
    if (HasMark(record, kKeepsNothing)) return Keeps::kNothing;
    if (!record.hasDefinition()) {
      return is_written ? Keeps::kUnknown : Keeps::kNothing;
    }
    for (const clang::CXXBaseSpecifier &base : record.bases()) {
      Keeps keeps = Of(base.getType(), is_written);
      if (keeps != Keeps::kNothing) return keeps;
    }
    for (const clang::FieldDecl *field : record.fields()) {
      Keeps keeps = Of(field->getType(), is_written || field->isMutable());
      if (keeps != Keeps::kNothing) return keeps;
    }
    return Keeps::kNothing;
  }

  // Its fields say how it works, and its arguments what it holds.
  Keeps OfLibrary(const clang::CXXRecordDecl &record, bool is_written) {
    const auto *made =
        dyn_cast<clang::ClassTemplateSpecializationDecl>(&record);
    llvm::ArrayRef<clang::TemplateArgument> arguments;
    if (made != nullptr) arguments = made->getTemplateArgs().asArray();
    Library kind = KindOf(record.getASTContext().getCanonicalTagType(&record));
    if (kind == Library::kLock) return Keeps::kNothing;
    if (kind == Library::kAtomic || kind == Library::kValue) {
      return OfArguments(arguments, is_written);
    }
    if (kind == Library::kView && is_written) return Keeps::kLent;
    if (kind == Library::kView || kind == Library::kOwner) {
      return OfArguments(arguments, /*is_written=*/true);
    }
    return Keeps::kUnknown;
  }

  Keeps OfArguments(llvm::ArrayRef<clang::TemplateArgument> arguments,
                    bool is_written) {
    for (const clang::TemplateArgument &argument : arguments) {
      Keeps keeps = Keeps::kNothing;
      if (argument.getKind() == clang::TemplateArgument::Pack) {
        keeps = OfArguments(argument.getPackAsArray(), is_written);
      } else if (argument.getKind() == clang::TemplateArgument::Type &&
                 !IsPolicy(argument.getAsType())) {
        keeps = Of(argument.getAsType(), is_written);
      }
      if (keeps != Keeps::kNothing) return keeps;
    }
    return Keeps::kNothing;
  }

  // An allocator, a hash or a comparator of the library: it holds no value. It
  // has no definition where nothing has needed one.
  static bool IsPolicy(QualType type) {
    const clang::CXXRecordDecl *record = type->getAsCXXRecordDecl();
    return record != nullptr && InLibrary(*record) &&
           KindOf(type) == Library::kUnknown &&
           (!record->hasDefinition() || record->isEmpty());
  }

  // With whether its fields may be written.
  llvm::DenseSet<llvm::PointerIntPair<const clang::CXXRecordDecl *, 1, bool>>
      seen_;
};

class LentToBodyCheck : public ClangTidyCheck {
 public:
  LentToBodyCheck(llvm::StringRef name, ClangTidyContext *_Nonnull context)
      : ClangTidyCheck(name, context) {}

  void registerMatchers(MatchFinder *_Nonnull finder) override {
    finder->addMatcher(
        matchers::callExpr(
            matchers::callee(matchers::functionDecl().bind("to")))
            .bind("call"),
        this);
  }

  void check(const MatchFinder::MatchResult &result) override {
    const auto &call = *result.Nodes.getNodeAs<clang::CallExpr>("call");
    const auto &to = *result.Nodes.getNodeAs<clang::FunctionDecl>("to");
    context_ = result.Context;
    // The object of an operator is its first argument.
    bool has_object =
        isa<clang::CXXOperatorCallExpr>(call) && isa<clang::CXXMethodDecl>(to);
    unsigned skipped = has_object ? 1 : 0;
    for (unsigned i = skipped; i < call.getNumArgs(); ++i) {
      if (Lends(to, i - skipped)) CheckBody(*call.getArg(i), call.getType());
    }
  }

 private:
  void Report(clang::SourceLocation location, Keeps keeps, QualType type,
              llvm::StringRef what) {
    if (keeps == Keeps::kNothing || !reported_.insert(location).second) return;
    if (keeps == Keeps::kLent) {
      diag(location, "%0 can keep what is lent to this body: %1")
          << what << type;
    } else {
      diag(location,
           "what %0 can keep of what is lent to this body is not "
           "seen: %1")
          << what << type;
    }
  }

  // `given_back`: what the function that runs the body returns.
  void CheckBody(const clang::Expr &argument, QualType given_back) {
    const clang::Expr &body = *argument.IgnoreUnlessSpelledInSource();
    const auto *named = dyn_cast<clang::DeclRefExpr>(&body);
    const clang::CXXRecordDecl *record =
        body.getType().getNonReferenceType()->getAsCXXRecordDecl();
    if (record != nullptr && record->isLambda()) {
      const clang::CXXMethodDecl *call = record->getLambdaCallOperator();
      // One with an `auto` parameter has a result for each type.
      bool is_generic = call->getDescribedFunctionTemplate() != nullptr;
      CheckResult(record->getLocation(),
                  is_generic ? given_back : call->getReturnType());
      CheckLambda(*record);
    } else if (named != nullptr && isa<clang::FunctionDecl>(named->getDecl())) {
      const auto &function = *llvm::cast<clang::FunctionDecl>(named->getDecl());
      CheckResult(body.getBeginLoc(), function.getReturnType());
    } else if (named == nullptr || !HasMark(*named->getDecl(), kLends)) {
      // One with the mark was judged where it was given.
      Report(body.getBeginLoc(), Keeps::kUnknown, body.getType(), "this form");
    }
  }

  void CheckResult(clang::SourceLocation location, QualType type) {
    if (type->isVoidType()) return;
    Report(location, Room().Of(type, /*is_written=*/true), type, "the result");
  }

  void CheckLambda(const clang::CXXRecordDecl &lambda) {
    if (!lambdas_.insert(&lambda).second) return;
    const clang::CXXMethodDecl *call = lambda.getLambdaCallOperator();
    const clang::Stmt &body = *call->getBody();
    for (const clang::LambdaCapture &capture : lambda.captures()) {
      if (capture.capturesThis()) {
        CheckObject(capture.getLocation(), body);
      } else if (capture.capturesVariable()) {
        CheckVariable(
            capture.getLocation(),
            // The copy of a mutable lambda lives on in it.
            capture.getCaptureKind() == clang::LCK_ByRef || !call->isConst(),
            *llvm::cast<clang::VarDecl>(capture.getCapturedVar()), body);
      }
    }
  }

  void CheckVariable(clang::SourceLocation location, bool may_write,
                     const clang::VarDecl &variable, const clang::Stmt &body) {
    QualType type = variable.getType().getNonReferenceType();
    const clang::CXXRecordDecl *record = type->getAsCXXRecordDecl();
    if (record != nullptr && record->isLambda()) {
      CheckLambda(*record);
      return;
    }
    bool is_written = may_write && IsWritten(variable, body);
    Report(location, Room().Of(type, is_written), type,
           variable.getNameAsString());
  }

  // Whether `body`, or a lambda in it, may write `variable`. A capture of that
  // lambda does nothing, and what it does with the variable is a use too.
  bool IsWritten(const clang::VarDecl &variable, const clang::Stmt &body) {
    auto uses = matchers::match(
        matchers::findAll(
            matchers::declRefExpr(
                matchers::to(
                    matchers::varDecl(matchers::equalsNode(&variable))),
                matchers::unless(matchers::hasParent(matchers::lambdaExpr())))
                .bind("use")),
        body, *context_);
    return llvm::any_of(uses, [&](const matchers::BoundNodes &nodes) {
      return MayWrite(*nodes.getNodeAs<clang::Expr>("use"), body);
    });
  }

  bool MayWrite(const clang::Expr &use, const clang::Stmt &body) {
    return clang::ExprMutationAnalyzer(body, *context_).isMutated(&use);
  }

  // What the body does with the members of its method's object.
  void CheckObject(clang::SourceLocation location, const clang::Stmt &body) {
    auto field = matchers::memberExpr(
        matchers::member(matchers::fieldDecl().bind("field")));
    auto reads = matchers::memberExpr(
        matchers::member(matchers::cxxMethodDecl(matchers::anyOf(
            matchers::isConst(), matchers::isStaticStorageClass()))));
    auto uses = matchers::match(
        matchers::findAll(
            matchers::cxxThisExpr(
                matchers::unless(matchers::hasParent(matchers::lambdaExpr())),
                matchers::optionally(
                    matchers::hasParent(matchers::expr(field).bind("member"))),
                matchers::optionally(
                    matchers::hasParent(matchers::expr(reads).bind("reads"))))
                .bind("this")),
        body, *context_);
    for (const matchers::BoundNodes &nodes : uses) {
      if (const auto *of = nodes.getNodeAs<clang::FieldDecl>("field")) {
        bool is_written =
            MayWrite(*nodes.getNodeAs<clang::Expr>("member"), body);
        Report(location, Room().Of(of->getType(), is_written), of->getType(),
               of->getNameAsString());
        continue;
      }
      QualType type =
          nodes.getNodeAs<clang::Expr>("this")->getType()->getPointeeType();
      bool is_read = nodes.getNodeAs<clang::Expr>("reads") != nullptr;
      Report(location, Room().Of(type, !is_read), type, "the object");
    }
  }

  clang::ASTContext *_Nullable context_ = nullptr;
  llvm::DenseSet<const clang::CXXRecordDecl *> lambdas_;
  llvm::DenseSet<clang::SourceLocation> reported_;
};

// NOLINTEND(misc-no-recursion)

class LentToBodyModule : public clang::tidy::ClangTidyModule {
 public:
  void addCheckFactories(
      clang::tidy::ClangTidyCheckFactories &factories) override {
    factories.registerCheck<LentToBodyCheck>("bedrock-lent-to-body");
  }
};

const clang::tidy::ClangTidyModuleRegistry::Add<LentToBodyModule> kModule(
    "bedrock-lent-to-body", "What a body is lent stays in it.");

}  // namespace
}  // namespace bedrock
