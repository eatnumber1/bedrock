// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/tidy_plugin/shared_state_uses.h"

#include <algorithm>
#include <cstddef>

#include "clang/AST/ASTTypeTraits.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/OperationKinds.h"
#include "clang/AST/Stmt.h"
#include "clang/AST/StmtCXX.h"
#include "clang/AST/StmtVisitor.h"
#include "clang/AST/Type.h"
#include "clang/AST/TypeBase.h"
#include "clang/Basic/Builtins.h"
#include "clang/Basic/OperatorKinds.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/Support/Casting.h"
#include "tools/tidy_plugin/shared_state_types.h"

namespace bedrock {

using ::clang::dyn_cast;
using ::clang::dyn_cast_or_null;
using ::clang::isa;
using ::clang::QualType;

namespace {

// The object of a call of an accessor, or an element of it: a part of that
// object, unless it owns by a pointer, which may have been given away.
const clang::Expr *_Nullable AccessedObject(const clang::CallExpr &call) {
  const auto *method =
      dyn_cast_or_null<clang::CXXMethodDecl>(call.getDirectCallee());
  if (method == nullptr || !InLibrary(*method) || !IsAccessor(*method) ||
      LibraryKind(method->getParent()->getQualifiedNameAsString()) !=
          Library::kValue) {
    return nullptr;
  }
  const auto *of = dyn_cast<clang::CXXMemberCallExpr>(&call);
  return of != nullptr ? of->getImplicitObjectArgument() : call.getArg(0);
}

// The expression inside one, which names the same object or one that has it as
// a part: null where there is none.
class Inside : public clang::ConstStmtVisitor<Inside, const clang::Expr *> {
 public:
  // NOLINTBEGIN(bugprone-derived-method-shadowing-base-method): LLVM finds them
  // by their names.
  // NOLINTBEGIN(readability-convert-member-functions-to-static): as above.
  const clang::Expr *_Nullable VisitParenExpr(
      const clang::ParenExpr *_Nonnull expr) {
    return expr->getSubExpr();
  }
  const clang::Expr *_Nullable VisitCastExpr(
      const clang::CastExpr *_Nonnull expr) {
    bool loads = expr->getCastKind() == clang::CK_LValueToRValue;
    return loads ? nullptr : expr->getSubExpr();
  }
  const clang::Expr *_Nullable VisitMemberExpr(
      const clang::MemberExpr *_Nonnull expr) {
    bool other = expr->getMemberDecl()->getType()->isReferenceType();
    return other ? nullptr : expr->getBase();
  }
  const clang::Expr *_Nullable VisitArraySubscriptExpr(
      const clang::ArraySubscriptExpr *_Nonnull expr) {
    return expr->getBase();
  }
  const clang::Expr *_Nullable VisitUnaryDeref(
      const clang::UnaryOperator *_Nonnull expr) {
    return expr->getSubExpr();
  }
  const clang::Expr *_Nullable VisitUnaryAddrOf(
      const clang::UnaryOperator *_Nonnull expr) {
    return expr->getSubExpr();
  }
  const clang::Expr *_Nullable VisitCallExpr(
      const clang::CallExpr *_Nonnull expr) {
    return NamesItsArgument(*expr) ? expr->getArg(0) : AccessedObject(*expr);
  }
  const clang::Expr *_Nullable VisitDeclRefExpr(
      const clang::DeclRefExpr *_Nonnull expr) {
    // A part of what it is made from, or a reference to what that gave.
    const auto *binding = dyn_cast<clang::BindingDecl>(expr->getDecl());
    return binding == nullptr ? nullptr : binding->getBinding();
  }
  // NOLINTEND(readability-convert-member-functions-to-static)
  // NOLINTEND(bugprone-derived-method-shadowing-base-method)
};

// The root that a name is.
Root RootNamed(const clang::DeclRefExpr &name) {
  const auto *local = dyn_cast<clang::VarDecl>(name.getDecl());
  bool own = local != nullptr && local->hasLocalStorage() &&
             !local->getType()->isReferenceType() &&
             !name.refersToEnclosingVariableOrCapture();
  return own ? Root(Root::Kind::kLocal, local) : Root();
}

// How the next node outwards takes a subject: with it as another name of the
// same thing, or for the last time.
struct Step {
  bool goes_on = false;
  Subject subject;
  Use use;
};

Step Reads() { return {}; }
Step GoesOn(Subject subject) { return Step{true, subject, Use()}; }
Step Ends(Use use) { return Step{false, Subject(), use}; }
// A pointer or a reference to it goes on, by which nothing can write it here.
Step Keeps(const Subject &subject) {
  return Ends(Use(/*is_written=*/false, /*is_kept=*/true, subject.type));
}
Step Writes(const Subject &subject) {
  return Ends(Use(/*is_written=*/true, /*is_kept=*/true, subject.type));
}

// The subject is handed to what knows it as `as`, a parameter or a variable: by
// a reference or a pointer, which goes on, or by its value.
Step HandedAs(QualType as, const Subject &subject) {
  QualType target;
  if (subject.pointer) {
    target = subject.type;
  } else if (as->isReferenceType()) {
    target = as->getPointeeType();
  } else {
    return Reads();
  }
  // The bodies that get an object of a type of ours name what they write, and
  // HandOver has what gets it and has no such body.
  bool writes = !target.isConstQualified() && Opened(subject.type) == nullptr;
  return writes ? Writes(subject) : Keeps(subject);
}

// A cast of the subject.
Step Cast(const clang::CastExpr &cast, const Subject &subject) {
  QualType to = cast.getType();
  switch (cast.getCastKind()) {
    case clang::CK_LValueToRValue:
    case clang::CK_ToVoid:
    case clang::CK_PointerToBoolean:
      return Reads();
    case clang::CK_ArrayToPointerDecay:
      return GoesOn(Subject(to->getPointeeType(), /*is_pointer=*/true));
    case clang::CK_NoOp:
    case clang::CK_DerivedToBase:
    case clang::CK_UncheckedDerivedToBase:
    case clang::CK_BaseToDerived:
      return GoesOn(Subject(subject.pointer ? to->getPointeeType() : to,
                            subject.pointer));
    case clang::CK_BitCast:
      // VisitCastExpr has those of a type of ours.
      if (to->getPointeeType().isConstQualified() ||
          Opened(subject.type) != nullptr) {
        return Keeps(subject);
      }
      return Writes(subject);
    default:
      return Writes(subject);
  }
}

// An operator on the subject, which is its operand `child`.
Step Unary(const clang::UnaryOperator &unary, const Subject &subject) {
  if (unary.getOpcode() == clang::UO_AddrOf) {
    return GoesOn(Subject(subject.type, /*is_pointer=*/true));
  }
  if (unary.getOpcode() == clang::UO_Deref) {
    return GoesOn(Subject(subject.type));
  }
  return Writes(subject);  // ++ and --: the others get its value
}

// The value of a part of ours is read before any operator gets it. So the
// subject is the left side of an assignment, or a pointer.
Step Binary(const clang::BinaryOperator &binary, const Subject &subject) {
  if (binary.isAssignmentOp() && subject.pointer) {
    return HandedAs(binary.getLHS()->getType(), subject);
  }
  if (binary.isAssignmentOp() || binary.isPtrMemOp()) return Writes(subject);
  bool same = binary.getOpcode() == clang::BO_Comma ||
              binary.getType()->isPointerType();
  return same ? GoesOn(subject) : Reads();
}

// The subject is the object of a call of `method`.
Step CalledOn(const clang::CXXMethodDecl &method, const clang::Expr &call,
              const Subject &subject) {
  if (!InLibrary(method)) {
    // Of a struct of C's, its assignment.
    if (Opened(subject.type) == nullptr) return Writes(subject);
    // VisitCallExpr has a defaulted assignment.
    return method.isDefaulted() ? Reads() : Keeps(subject);
  }
  // What it points to has its own facts, and what it holds is const with it.
  if (method.isConst()) return Reads();
  if (!IsAccessor(method) || MakesElement(method)) return Writes(subject);
  QualType result = call.getType();
  if (result->isPointerType()) {
    return GoesOn(Subject(result->getPointeeType(), /*is_pointer=*/true));
  }
  return call.isGLValue() ? GoesOn(Subject(result)) : Writes(subject);
}

Step Argument(const clang::FunctionDecl *_Nullable callee, unsigned argument,
              const Subject &subject) {
  QualType parameter = ParameterOf(callee, argument);
  // None for an ellipsis, or for a function that only a pointer names.
  return parameter.isNull() ? Writes(subject) : HandedAs(parameter, subject);
}

Step Call(const clang::CallExpr &call, const clang::Expr &child,
          const Subject &subject) {
  const clang::FunctionDecl *callee = call.getDirectCallee();
  const auto *method = dyn_cast_or_null<clang::CXXMethodDecl>(callee);
  if (NamesItsArgument(call)) return GoesOn(Subject(call.getType()));
  if (callee != nullptr &&
      callee->getBuiltinID() == clang::Builtin::BIaddressof) {
    return GoesOn(Subject(subject.type, /*is_pointer=*/true));
  }
  bool on_object = isa<clang::CXXOperatorCallExpr>(call) && method != nullptr &&
                   method->isImplicitObjectMemberFunction();
  auto argument = static_cast<unsigned>(llvm::find(call.arguments(), &child) -
                                        call.arg_begin());
  if (!on_object) return Argument(callee, argument, subject);
  return argument == 0 ? CalledOn(*method, call, subject)
                       : Argument(callee, argument - 1, subject);
}

// A part of the subject that is named, or a method, whose call comes next.
Step Member(const clang::MemberExpr &member, const Subject &subject,
            bool whole) {
  if (isa<clang::CXXMethodDecl>(member.getMemberDecl())) return GoesOn(subject);
  const auto *field = dyn_cast<clang::FieldDecl>(member.getMemberDecl());
  if (field == nullptr || field->getType()->isReferenceType()) return Reads();
  // The name of a field of ours has its own facts.
  if (!whole && HasFacts(*field)) return Reads();
  return GoesOn(Subject(member.getType()));
}

// `for (... : subject)`, by what the loop's variable is.
Step Loop(const clang::CXXForRangeStmt &loop, const Subject &subject) {
  QualType variable = loop.getLoopVariable()->getType();
  bool by_value = !variable->isReferenceType();
  if (by_value) return Reads();
  QualType element = variable->getPointeeType();
  // Of a type of ours, the body of the loop names what it writes.
  bool writes = !element.isConstQualified() && Opened(element) == nullptr;
  return writes ? Writes(subject) : Keeps(subject);
}

// A constructor's argument.
Step Constructs(const clang::CXXConstructExpr &construct,
                const clang::Expr &child, const Subject &subject) {
  const clang::CXXConstructorDecl *constructor = construct.getConstructor();
  auto argument = static_cast<unsigned>(
      llvm::find(construct.arguments(), &child) - construct.arg_begin());
  Step step = Argument(constructor, argument, subject);
  bool copies =
      constructor->isCopyOrMoveConstructor() && constructor->isDefaulted();
  if (copies) step.use.kept = false;
  return step;
}

// What the expression around `child` does with the subject, which that names.
class Outside : public clang::ConstStmtVisitor<Outside, Step> {
 public:
  Outside(const clang::Expr &child, const Subject &subject, bool whole)
      : child_(child), subject_(subject), whole_(whole) {}

  // NOLINTBEGIN(bugprone-derived-method-shadowing-base-method): LLVM finds them
  // by their names.
  // NOLINTBEGIN(readability-convert-member-functions-to-static): as above.
  Step VisitCastExpr(const clang::CastExpr *_Nonnull cast) {
    return Cast(*cast, subject_);
  }
  Step VisitUnaryOperator(const clang::UnaryOperator *_Nonnull unary) {
    return Unary(*unary, subject_);
  }
  Step VisitBinaryOperator(const clang::BinaryOperator *_Nonnull binary) {
    return Binary(*binary, subject_);
  }
  Step VisitMemberExpr(const clang::MemberExpr *_Nonnull member) {
    return Member(*member, subject_, whole_);
  }
  Step VisitCallExpr(const clang::CallExpr *_Nonnull call) {
    return Call(*call, child_, subject_);
  }
  Step VisitCXXMemberCallExpr(const clang::CXXMemberCallExpr *_Nonnull call) {
    // By a pointer to a member, `.*` has the subject.
    return call->getCallee() == &child_
               ? CalledOn(*call->getMethodDecl(), *call, subject_)
               : Call(*call, child_, subject_);
  }
  Step VisitCXXConstructExpr(
      const clang::CXXConstructExpr *_Nonnull construct) {
    return Constructs(*construct, child_, subject_);
  }
  Step VisitArraySubscriptExpr(
      const clang::ArraySubscriptExpr *_Nonnull element) {
    return GoesOn(Subject(element->getType()));
  }
  Step VisitAbstractConditionalOperator(
      const clang::AbstractConditionalOperator *_Nonnull /*choice*/) {
    return GoesOn(subject_);
  }
  Step VisitInitListExpr(const clang::InitListExpr *_Nonnull /*list*/) {
    // Which field it is for is not looked for: a reference or a pointer.
    return HandedAs(subject_.type, Subject(subject_.type, /*is_pointer=*/true));
  }
  Step VisitArrayInitLoopExpr(
      const clang::ArrayInitLoopExpr *_Nonnull /*copy*/) {
    return Reads();
  }
  Step VisitStmt(const clang::Stmt *_Nonnull other) {
    if (isa<clang::ParenExpr, clang::ExprWithCleanups,
            clang::MaterializeTemporaryExpr, clang::CXXBindTemporaryExpr,
            clang::ConstantExpr, clang::OpaqueValueExpr>(other)) {
      return GoesOn(subject_);
    }
    // Any other statement evaluates it for its effect alone.
    bool reads = !isa<clang::Expr, clang::AsmStmt, clang::CoreturnStmt>(other);
    return reads ? Reads() : Writes(subject_);
  }
  // NOLINTEND(readability-convert-member-functions-to-static)
  // NOLINTEND(bugprone-derived-method-shadowing-base-method)

 private:
  const clang::Expr &child_;
  const Subject &subject_;
  bool whole_;
};

// What a declaration around the subject, whose initial value it is, does with
// it. `outer` is the last of `nodes`.
Step Initializes(llvm::ArrayRef<clang::DynTypedNode> nodes,
                 const Subject &subject) {
  const clang::DynTypedNode &outer = nodes.back();
  if (const auto *variable = outer.get<clang::VarDecl>()) {
    // The range of a loop is a variable of a statement in the loop.
    constexpr size_t kToLoop = 3;
    const auto *loop =
        nodes.size() < kToLoop
            ? nullptr
            : nodes[nodes.size() - kToLoop].get<clang::CXXForRangeStmt>();
    bool is_range = loop != nullptr && variable->isImplicit();
    return is_range ? Loop(*loop, subject)
                    : HandedAs(variable->getType(), subject);
  }
  const auto *field = outer.get<clang::FieldDecl>();
  if (const auto *member = outer.get<clang::CXXCtorInitializer>()) {
    field = member->getAnyMember();
  }
  return field == nullptr ? Reads() : HandedAs(field->getType(), subject);
}

}  // namespace

bool NamesItsArgument(const clang::CallExpr &call) {
  const clang::FunctionDecl *callee = call.getDirectCallee();
  unsigned builtin = callee == nullptr ? 0 : callee->getBuiltinID();
  return builtin == clang::Builtin::BImove ||
         builtin == clang::Builtin::BIforward ||
         builtin == clang::Builtin::BIas_const;
}

Root RootOf(const clang::Expr &start) {
  const clang::Expr *expr = &start;
  while (const clang::Expr *inner = Inside().Visit(expr)) expr = inner;
  if (isa<clang::CXXThisExpr>(expr)) return Root(Root::Kind::kThis);
  if (const auto *name = dyn_cast<clang::DeclRefExpr>(expr)) {
    return RootNamed(*name);
  }
  bool made = isa<clang::MaterializeTemporaryExpr>(expr);
  return Root(made ? Root::Kind::kTemporary : Root::Kind::kUnknown);
}

namespace {

// Whether the parameter that `argument` of a call goes to is a forwarding
// reference, `T &&`. The argument has a name: it can go to no other `&&`.
bool IsForwarding(const clang::FunctionTemplateDecl &callee,
                  unsigned argument) {
  const clang::FunctionDecl *pattern = callee.getTemplatedDecl();
  // `T &&...`, which takes the arguments from its place on.
  unsigned last = pattern->getNumParams() - 1;
  QualType type = pattern->getParamDecl(std::min(argument, last))->getType();
  if (const auto *pack = type->getAs<clang::PackExpansionType>()) {
    type = pack->getPattern();
  }
  return type->isRValueReferenceType();
}

}  // namespace

bool OnlyForwards(const clang::FunctionDecl &callee, unsigned argument) {
  if (isa<clang::CXXConstructorDecl>(callee)) return true;
  const auto *method = dyn_cast<clang::CXXMethodDecl>(&callee);
  if (method != nullptr &&
      LibraryKind(method->getParent()->getQualifiedNameAsString()) ==
          Library::kCallable) {
    return true;  // to a body of ours, or to a library's that it names
  }
  // An object that stands for a function (std::ranges::swap) says nothing by
  // its parameters.
  bool stands = callee.getOverloadedOperator() == clang::OO_Call;
  const clang::FunctionTemplateDecl *of = callee.getPrimaryTemplate();
  if (!stands && of != nullptr && IsForwarding(*of, argument)) return true;
  return llvm::StringSwitch<bool>(callee.getNameAsString())
      .Cases({"ref", "addressof", "to_address", "WrapUnique"}, true)
      .Default(false);
}

QualType ParameterOf(const clang::FunctionDecl *_Nullable callee,
                     unsigned argument) {
  if (callee == nullptr || argument >= callee->getNumParams()) return {};
  return callee->getParamDecl(argument)->getType();
}

Use UseOf(llvm::ArrayRef<clang::DynTypedNode> nodes, Subject subject,
          bool whole, llvm::function_ref<QualType()> returned) {
  for (;;) {  // up to a statement or a declaration, which ends it
    if (subject.type.isConstQualified() && !whole) return {};
    const auto &child = nodes.back().getUnchecked<clang::Expr>();
    nodes = nodes.drop_back();
    const auto *outer = nodes.back().get<clang::Stmt>();
    Step step;
    if (outer == nullptr) {
      step = Initializes(nodes, subject);
    } else if (isa<clang::ReturnStmt>(outer)) {
      step = HandedAs(returned(), subject);
    } else {
      step = Outside(child, subject, whole).Visit(outer);
    }
    if (!step.goes_on) return step.use;
    subject = step.subject;
  }
}

}  // namespace bedrock
