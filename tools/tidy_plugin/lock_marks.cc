// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/tidy_plugin/lock_marks.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/OperationKinds.h"
#include "clang/AST/Type.h"
#include "clang/Basic/OperatorKinds.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/Casting.h"

namespace bedrock {
namespace {

using ::clang::dyn_cast;
using ::llvm::dyn_cast_or_null;

std::string Name(const clang::Decl &decl) {
  return llvm::utohexstr(reinterpret_cast<uintptr_t>(decl.getCanonicalDecl()));
}

bool RefersElsewhere(clang::QualType type) {
  return type->isReferenceType() || type->isAnyPointerType();
}

// Names locks in the terms of `caller`, if there is one: the parameters and the
// object of `callee` are what it gives them.
class Namer {
 public:
  Namer(const clang::FunctionDecl *_Nullable callee,
        const CallOf *_Nullable call)
      : callee_(callee), call_(call) {}

  // NOLINTBEGIN(misc-no-recursion): the syntax tree is a tree.

  // The object that `callee` is called on, or its own.
  Lock Object() const {
    // What a lambda names is what the function around it does.
    const auto *method = dyn_cast_or_null<clang::CXXMethodDecl>(callee_);
    bool lambda = method != nullptr && method->getParent()->isLambda();
    if (call_ == nullptr || lambda) return {"this", true, nullptr};
    // One that is being made has no name yet, and nobody else has it.
    if (call_->object == nullptr) return {"new", true, nullptr};
    return Namer(nullptr, nullptr).Of(*call_->object);
  }

  Lock Of(const clang::Expr &written) const {
    const clang::Expr &expression = *written.IgnoreUnlessSpelledInSource();
    if (const auto *unary = dyn_cast<clang::UnaryOperator>(&expression)) {
      // `&mutex_` and `*mutex_` name the lock that `mutex_` does.
      bool same = unary->getOpcode() == clang::UO_AddrOf ||
                  unary->getOpcode() == clang::UO_Deref;
      return same ? Of(*unary->getSubExpr()) : Lock();
    }
    if (llvm::isa<clang::CXXThisExpr>(expression)) return Object();
    if (const auto *name = dyn_cast<clang::DeclRefExpr>(&expression)) {
      return OfVariable(*name->getDecl());
    }
    if (const auto *member = dyn_cast<clang::MemberExpr>(&expression)) {
      return OfMember(*member);
    }
    if (const auto *call = dyn_cast<clang::CallExpr>(&expression)) {
      return OfResult(*call);
    }
    return {};
  }

 private:
  static Lock Below(Lock whole, const std::string &part, bool own,
                    const clang::ValueDecl *_Nullable last) {
    if (!whole.known()) return {};
    return {std::move(whole.path) + "." + part, whole.own && own, last};
  }

  // A smart pointer's operator, or a method that gives the lock.
  Lock OfResult(const clang::CallExpr &called) const {
    if (const auto *call = dyn_cast<clang::CXXOperatorCallExpr>(&called)) {
      bool follows =
          call->getOperator() == clang::OO_Arrow ||
          (call->getOperator() == clang::OO_Star && call->getNumArgs() == 1);
      return follows ? Below(Of(*call->getArg(0)), "*", false, nullptr)
                     : Lock();
    }
    if (const auto *call = dyn_cast<clang::CXXMemberCallExpr>(&called)) {
      const clang::CXXMethodDecl *method = call->getMethodDecl();
      if (method == nullptr || call->getNumArgs() != 0) return {};
      return Below(Of(*call->getImplicitObjectArgument()), Name(*method), false,
                   method);
    }
    return {};
  }

  Lock OfVariable(const clang::ValueDecl &decl) const {
    const auto *parameter = dyn_cast<clang::ParmVarDecl>(&decl);
    if (parameter != nullptr && callee_ != nullptr && call_ != nullptr &&
        IsOfCallee(*parameter)) {
      unsigned index = parameter->getFunctionScopeIndex();
      // An inherited constructor gives on what nothing in the tree names.
      if (index >= call_->arguments.size()) return {};
      return Namer(nullptr, nullptr).Of(*call_->arguments.at(index));
    }
    const auto *variable = dyn_cast<clang::VarDecl>(&decl);
    bool own = variable != nullptr && variable->hasLocalStorage() &&
               !RefersElsewhere(variable->getType());
    if (parameter == nullptr) return {Name(decl), own, &decl};
    // Each declaration of a function has parameters of its own.
    const auto *function = dyn_cast<clang::Decl>(parameter->getDeclContext());
    return {Name(*function) + "#" +
                llvm::utostr(parameter->getFunctionScopeIndex()),
            own, &decl};
  }

  bool IsOfCallee(const clang::ParmVarDecl &parameter) const {
    const auto *function = dyn_cast<clang::Decl>(parameter.getDeclContext());
    return function->getCanonicalDecl() == callee_->getCanonicalDecl();
  }

  Lock OfMember(const clang::MemberExpr &member) const {
    const clang::ValueDecl &decl = *member.getMemberDecl();
    if (!llvm::isa<clang::FieldDecl>(decl)) return OfVariable(decl);
    const clang::Expr &whole = *member.getBase();
    bool through = member.isArrow() &&
                   !llvm::isa<clang::CXXThisExpr>(whole.IgnoreImpCasts());
    return Below(Of(whole), Name(decl),
                 !through && !RefersElsewhere(decl.getType()), &decl);
  }
  // NOLINTEND(misc-no-recursion)

  const clang::FunctionDecl *_Nullable callee_;
  const CallOf *_Nullable call_;
};

// The operand of `!mutex`, which is an operator of the mutex's class.
const clang::Expr *_Nullable Negated(const clang::Expr &expression) {
  const clang::Expr *written = expression.IgnoreUnlessSpelledInSource();
  if (const auto *call = dyn_cast<clang::CXXOperatorCallExpr>(written)) {
    return call->getOperator() == clang::OO_Exclaim ? call->getArg(0) : nullptr;
  }
  const auto *unary = dyn_cast<clang::UnaryOperator>(written);
  return unary != nullptr && unary->getOpcode() == clang::UO_LNot
             ? unary->getSubExpr()
             : nullptr;
}

template <typename Attribute>
void AddChanges(const clang::FunctionDecl &function, const Namer &namer,
                std::vector<LockMark> &marks) {
  for (const auto *attribute : function.specific_attrs<Attribute>()) {
    for (const clang::Expr *lock : attribute->args()) {
      marks.push_back({Asks::kChanges, namer.Of(*lock)});
    }
    // Then the object is the lock.
    if (attribute->args_size() == 0) {
      marks.push_back({Asks::kChanges, namer.Object()});
    }
  }
}

}  // namespace

Lock LockOf(const clang::Expr &expression,
            const clang::Expr *_Nullable object) {
  CallOf whole = {object, {}};
  return Namer(nullptr, object == nullptr ? nullptr : &whole).Of(expression);
}

std::vector<LockMark> MarksOf(const clang::FunctionDecl &function,
                              const CallOf *_Nullable call) {
  // It has the marks of all before it.
  const clang::FunctionDecl &last = *function.getMostRecentDecl();
  Namer namer(&function, call);
  std::vector<LockMark> marks;
  for (const auto *needs :
       last.specific_attrs<clang::RequiresCapabilityAttr>()) {
    for (const clang::Expr *lock : needs->args()) {
      if (const clang::Expr *absent = Negated(*lock)) {
        marks.push_back({Asks::kNotHeld, namer.Of(*absent)});
      } else {
        marks.push_back({needs->isShared() ? Asks::kHeldShared : Asks::kHeld,
                         namer.Of(*lock)});
      }
    }
  }
  for (const auto *excludes : last.specific_attrs<clang::LocksExcludedAttr>()) {
    for (const clang::Expr *lock : excludes->args()) {
      marks.push_back({Asks::kExcluded, namer.Of(*lock)});
    }
  }
  AddChanges<clang::AcquireCapabilityAttr>(last, namer, marks);
  AddChanges<clang::TryAcquireCapabilityAttr>(last, namer, marks);
  AddChanges<clang::ReleaseCapabilityAttr>(last, namer, marks);
  return marks;
}

bool Covers(const std::vector<LockMark> &offered, const LockMark &asked) {
  return llvm::any_of(offered, [&](const LockMark &mark) {
    if (!asked.lock.known() || mark.lock.path != asked.lock.path) return false;
    return mark.asks == asked.asks ||
           (mark.asks == Asks::kHeld && asked.asks == Asks::kHeldShared) ||
           (mark.asks == Asks::kNotHeld && asked.asks == Asks::kExcluded);
  });
}

}  // namespace bedrock
