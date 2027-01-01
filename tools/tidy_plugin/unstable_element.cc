// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The check bedrock-unstable-element (README.md beside this file): no public
// method lends a reference to an element of a member that moves its elements.
//
// Compiled against LLVM's headers and its C++ library, as checks.cc is.
#include <memory>
#include <vector>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/DeclarationName.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/Stmt.h"
#include "clang/AST/StmtCXX.h"
#include "clang/AST/TemplateBase.h"
#include "clang/AST/Type.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/OperatorKinds.h"
#include "clang/Basic/Specifiers.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/Support/Casting.h"

namespace bedrock {
namespace {

namespace matchers = ::clang::ast_matchers;

using ::clang::CXXRecordDecl;
using ::clang::dyn_cast;
using ::clang::dyn_cast_or_null;
using ::clang::QualType;
using ::clang::TemplateArgument;
using ::clang::ast_matchers::MatchFinder;
using ::clang::tidy::ClangTidyCheck;
using ::clang::tidy::ClangTidyContext;

// What is known of a class of the standard library or of Abseil, and of
// bedrock's own container.
enum class Library {
  kNone,    // it is the program's
  kTable,   // moves its elements, and a walk over it refers to them
  kVector,  // moves its elements
  kValues,  // has its template arguments in it
  kOwner,   // owns what it points at, alone
  kSharer,  // the same with others
  kView,    // refers to what others have
  kPlain,   // has nothing of its template arguments
  kOther,
};

Library LibraryOf(const CXXRecordDecl &record) {
  const clang::DeclContext *outermost = nullptr;
  for (const clang::DeclContext *around = record.getDeclContext();
       !around->isTranslationUnit(); around = around->getParent()) {
    outermost = around;
  }
  const auto *space = dyn_cast_or_null<clang::NamespaceDecl>(outermost);
  bool library =
      space != nullptr && llvm::StringSwitch<bool>(space->getName())
                              .Cases({"std", "absl", "__gnu_cxx"}, true)
                              .Default(false);
  if (!library) {
    bool steady = space != nullptr && space->getName() == "bedrock" &&
                  record.getName() == "SteadyMap";
    return steady ? Library::kTable : Library::kNone;
  }
  // An iterator, say, whatever it is called.
  if (record.getDeclContext()->isRecord()) return Library::kOther;
  return llvm::StringSwitch<Library>(record.getName())
      .Cases({"flat_hash_map", "flat_hash_set", "btree_map", "btree_set",
              "btree_multimap", "btree_multiset"},
             Library::kTable)
      .Case("vector", Library::kVector)
      .Cases({"array", "atomic", "basic_string", "deque", "InlinedVector",
              "list", "map", "node_hash_map", "node_hash_set"},
             Library::kValues)
      .Cases({"optional", "pair", "queue", "set", "StatusOr", "tuple",
              "unordered_map", "unordered_set", "variant"},
             Library::kValues)
      .Case("unique_ptr", Library::kOwner)
      .Cases({"shared_ptr", "weak_ptr"}, Library::kSharer)
      .Cases({"basic_string_view", "FunctionRef", "optional_ref",
              "reference_wrapper", "span", "Span"},
             Library::kView)
      .Cases({"allocator", "char_traits", "default_delete", "duration",
              "equal_to", "hash", "Hash", "less"},
             Library::kPlain)
      .Cases({"coroutine_handle", "ratio", "time_point"}, Library::kPlain)
      .Default(Library::kOther);
}

std::vector<QualType> ArgumentsOf(const CXXRecordDecl &record) {
  std::vector<QualType> types;
  const auto *made = dyn_cast<clang::ClassTemplateSpecializationDecl>(&record);
  if (made == nullptr) return types;
  auto add = [&](const TemplateArgument &argument) {
    if (argument.getKind() == TemplateArgument::Type) {
      types.push_back(argument.getAsType());
    }
  };
  for (const TemplateArgument &argument : made->getTemplateArgs().asArray()) {
    if (argument.getKind() == TemplateArgument::Pack) {
      llvm::for_each(argument.getPackAsArray(), add);
    } else {
      add(argument);
    }
  }
  return types;
}

// The class that `type` is, by its definition if there is one. A template that
// nothing has made yet has none, but has its arguments.
const CXXRecordDecl *_Nullable RecordOf(QualType type) {
  const CXXRecordDecl *record = type->getAsCXXRecordDecl();
  return record != nullptr && record->hasDefinition() ? record->getDefinition()
                                                      : record;
}

std::vector<QualType> BasesOf(const CXXRecordDecl &record) {
  std::vector<QualType> types;
  if (!record.hasDefinition()) return types;
  for (const clang::CXXBaseSpecifier &base : record.bases()) {
    types.push_back(base.getType());
  }
  return types;
}

QualType ElementOf(QualType type) {
  while (const clang::ArrayType *array = type->getAsArrayTypeUnsafe()) {
    type = array->getElementType();
  }
  return type;
}

const clang::Type *_Nonnull Plain(QualType type) {
  return type.getCanonicalType().getTypePtr();
}

bool PointsElsewhere(QualType type) {
  return type->isReferenceType() || type->isPointerType();
}

bool Has(const CXXRecordDecl &record, clang::DeclarationName name) {
  return !record.lookup(name).empty();
}

bool IsAwaitable(QualType type) {
  const CXXRecordDecl *record = RecordOf(type);
  if (record == nullptr) return false;
  clang::ASTContext &context = record->getASTContext();
  return llvm::StringRef(record->getQualifiedNameAsString())
             .starts_with("co::") ||
         Has(*record, &context.Idents.get("promise_type")) ||
         Has(*record, &context.Idents.get("await_ready")) ||
         Has(*record,
             context.DeclarationNames.getCXXOperatorName(clang::OO_Coawait));
}

using Records = llvm::DenseSet<const CXXRecordDecl *>;

// NOLINTBEGIN(misc-no-recursion): a type is made of types, each asked once.

// Whether an object of `record` may be one of several that have what it points
// at: it has a destructor of its own.
bool MayShare(const CXXRecordDecl &record) {
  const clang::CXXDestructorDecl *end =
      record.hasDefinition() ? record.getDestructor() : nullptr;
  return end != nullptr && end->isUserProvided();
}

// `record`, or the template that it is made from: a handle to a `const File` is
// one to a `File`, too.
const clang::Decl *_Nonnull HandleOf(const CXXRecordDecl &record) {
  const auto *made = dyn_cast<clang::ClassTemplateSpecializationDecl>(&record);
  if (made == nullptr) return record.getCanonicalDecl();
  return made->getSpecializedTemplate()->getCanonicalDecl();
}

// What a class has in members that move their elements.
class Moving {
 public:
  explicit Moving(const CXXRecordDecl &record) : class_(record) {
    AddMembers(record);
    record.forallBases([&](const CXXRecordDecl *_Nonnull base) {
      AddMembers(*base);
      return true;
    });
  }

  bool empty() const { return members_.empty(); }

  bool IsMember(const clang::ValueDecl &decl) const {
    return members_.contains(&decl);
  }

  // Whether an object of `type` may refer to an element, or into one. Another
  // object of the class has elements of its own.
  bool IsReferredTo(QualType type) const {
    Records seen = {&class_};
    return Refers(type, seen);
  }

 private:
  void AddMembers(const CXXRecordDecl &record) {
    for (const clang::Decl *decl : record.decls()) {
      const auto *value = dyn_cast<clang::DeclaratorDecl>(decl);
      bool member = value != nullptr &&
                    llvm::isa<clang::FieldDecl, clang::VarDecl>(value);
      Records seen;
      if (member && FindContainers(value->getType(), seen)) {
        members_.insert(value);
      }
    }
  }

  // Finds the containers in `type` that a method could change, and what is in
  // their elements.
  bool FindContainers(QualType type, Records &seen) {
    type = ElementOf(type);
    // What never changes moves nothing.
    if (type.isConstQualified()) return false;
    const CXXRecordDecl *record = RecordOf(type);
    if (record == nullptr || !seen.insert(record).second) return false;
    Library library = LibraryOf(*record);
    if (library == Library::kView) return false;
    if (library == Library::kNone) return FindInOwn(*record, seen);
    bool found = library == Library::kTable || library == Library::kVector;
    if (library == Library::kTable) parts_.insert(Plain(type));
    for (QualType argument : ArgumentsOf(*record)) {
      if (found) AddPart(argument);
      found |= FindContainers(argument, seen);
    }
    return found;
  }

  // The same in a class of the program's, also where its own methods alone
  // reach: one may lend what is no element there, a whole vector or a shard,
  // and who has that can lend an element of it.
  bool FindInOwn(const CXXRecordDecl &record, Records &seen) {
    bool found = false;
    for (const clang::FieldDecl *field : record.fields()) {
      found |= FindContainers(field->getType(), seen);
    }
    for (QualType base : BasesOf(record)) found |= FindContainers(base, seen);
    return found;
  }

  // What is in an element. What one points at stays where it is, but may end
  // with the element; only for a sole owner is that known to come later.
  void AddPart(QualType type) {
    type = ElementOf(type);
    if (!parts_.insert(Plain(type)).second) return;
    const CXXRecordDecl *record = RecordOf(type);
    if (record == nullptr) return;
    Library library = LibraryOf(*record);
    if (library == Library::kOwner || library == Library::kView ||
        library == Library::kPlain) {
      return;
    }
    if (library != Library::kNone) {
      llvm::for_each(ArgumentsOf(*record),
                     [&](QualType argument) { AddPart(argument); });
      return;
    }
    bool shares = MayShare(*record);
    if (shares) handles_.insert(HandleOf(*record));
    for (const clang::FieldDecl *field : record->fields()) {
      QualType part = field->getType();
      AddPart(part);
      if (shares && part->isPointerType()) AddPart(part->getPointeeType());
    }
    for (QualType base : BasesOf(*record)) AddPart(base);
  }

  // Whether what a pointer to `type` points at may be in an element.
  bool IsPart(QualType type) const {
    for (type = ElementOf(type);; type = type->getPointeeType()) {
      if (type->isVoidType() || parts_.contains(Plain(type))) return true;
      if (!PointsElsewhere(type)) break;
    }
    // A table's own pair of a key and a value.
    const CXXRecordDecl *record = RecordOf(type);
    return record != nullptr && record->getName() == "pair" &&
           HasPart(*record, true);
  }

  // Of an argument of a library's template that refers to what it is made for.
  bool IsPartWithin(QualType type, bool numbers) const {
    if (!numbers && !PointsElsewhere(type) && RecordOf(type) == nullptr) {
      return false;
    }
    if (type->isFunctionType()) return false;
    if (IsPart(type)) return true;
    const CXXRecordDecl *record = RecordOf(type);
    return record != nullptr && HasPart(*record, numbers);
  }

  bool HasPart(const CXXRecordDecl &record, bool numbers) const {
    return llvm::any_of(ArgumentsOf(record), [&](QualType argument) {
      return IsPartWithin(argument, numbers);
    });
  }

  bool Refers(QualType type, Records &seen) const {
    type = ElementOf(type);
    if (PointsElsewhere(type)) return IsPart(type->getPointeeType());
    const CXXRecordDecl *record = RecordOf(type);
    if (record == nullptr || !seen.insert(record).second) return false;
    auto refers = [&](QualType part) { return Refers(part, seen); };
    switch (LibraryOf(*record)) {
      case Library::kTable:
      case Library::kVector:
      case Library::kValues:
        return llvm::any_of(ArgumentsOf(*record), refers);
      case Library::kOwner:
      case Library::kSharer:
      case Library::kPlain:
        return false;
      case Library::kView:
        return HasPart(*record, true);
      case Library::kOther: {
        const auto *whole = dyn_cast<CXXRecordDecl>(record->getDeclContext());
        return HasPart(*record, false) ||
               (whole != nullptr && HasPart(*whole, true));
      }
      case Library::kNone:
        break;
    }
    // What a handle of an element points at stays while the handle does.
    bool handle = handles_.contains(HandleOf(*record));
    return (IsAwaitable(type) && llvm::any_of(ArgumentsOf(*record), refers)) ||
           llvm::any_of(record->fields(),
                        [&](const clang::FieldDecl *_Nonnull field) {
                          QualType part = field->getType();
                          return !(handle && part->isPointerType()) &&
                                 refers(part);
                        }) ||
           llvm::any_of(BasesOf(*record), refers);
  }

  const CXXRecordDecl &class_;
  llvm::DenseSet<const clang::ValueDecl *> members_;
  // The types of the elements and of what is in them, without qualifiers.
  llvm::DenseSet<const clang::Type *> parts_;
  // The classes in the elements that may share what they point at.
  llvm::DenseSet<const clang::Decl *> handles_;
};
// NOLINTEND(misc-no-recursion)

// The signatures by which a method may call what it gets as `type`.
std::vector<const clang::FunctionProtoType *> CallsOf(QualType type) {
  std::vector<const clang::FunctionProtoType *> calls;
  auto add = [&](QualType called) {
    const auto *call = called->getAs<clang::FunctionProtoType>();
    if (call != nullptr) calls.push_back(call);
  };
  type = type.getNonReferenceType();
  if (type->isPointerType()) add(type->getPointeeType());
  const CXXRecordDecl *record = RecordOf(type);
  if (record == nullptr) return calls;
  llvm::for_each(ArgumentsOf(*record), add);
  clang::ASTContext &context = record->getASTContext();
  for (const clang::NamedDecl *found : record->lookup(
           context.DeclarationNames.getCXXOperatorName(clang::OO_Call))) {
    // A base's, by `using`, is behind its name here.
    found = found->getUnderlyingDecl();
    if (const auto *many = dyn_cast<clang::FunctionTemplateDecl>(found)) {
      for (const clang::FunctionDecl *call : many->specializations()) {
        add(call->getType());
      }
    } else if (const auto *call = dyn_cast<clang::FunctionDecl>(found)) {
      add(call->getType());
    }
  }
  return calls;
}

bool AnyChild(const clang::Stmt &whole,
              llvm::function_ref<bool(const clang::Stmt &)> is) {
  return llvm::any_of(whole.children(),
                      [&](const clang::Stmt *_Nullable child) {
                        return child != nullptr && is(*child);
                      });
}

// What the code of one method does with the members that move their elements.
class Code {
 public:
  Code(const clang::CXXMethodDecl &method, const Moving &moving)
      : class_(*method.getParent()), moving_(moving) {
    const clang::Stmt *body = method.getBody();
    if (const auto *pauses = dyn_cast<clang::CoroutineBodyStmt>(body)) {
      body = pauses->getBody();
    }
    touches_ = Touches(*body);
    gives_ = touches_ && GivesAny(*body);
  }

  // Whether it may reach an element.
  bool touches() const { return touches_; }
  // Whether what it returns may be one.
  bool gives() const { return gives_; }

 private:
  // NOLINTBEGIN(misc-no-recursion): the syntax tree is a tree.
  bool Touches(const clang::Stmt &part) const {
    if (llvm::isa<clang::CXXThisExpr>(part)) return true;
    if (const auto *name = dyn_cast<clang::DeclRefExpr>(&part)) {
      return moving_.IsMember(*name->getDecl());
    }
    if (const auto *member = dyn_cast<clang::MemberExpr>(&part)) {
      const clang::Expr &whole = *member->getBase()->IgnoreParenImpCasts();
      return moving_.IsMember(*member->getMemberDecl()) ||
             (!llvm::isa<clang::CXXThisExpr>(whole) && Touches(whole));
    }
    if (const auto *call = dyn_cast<clang::CallExpr>(&part)) {
      const auto *method =
          dyn_cast_or_null<clang::CXXMethodDecl>(call->getDirectCallee());
      if (method != nullptr && MayLend(*method)) return true;
    }
    if (const auto *lambda = dyn_cast<clang::LambdaExpr>(&part)) {
      return Touches(*lambda->getBody()) ||
             llvm::any_of(lambda->capture_inits(),
                          [&](const clang::Expr *_Nonnull captured) {
                            return !llvm::isa<clang::CXXThisExpr>(captured) &&
                                   Touches(*captured);
                          });
    }
    return AnyChild(part,
                    [&](const clang::Stmt &child) { return Touches(child); });
  }

  bool GivesAny(const clang::Stmt &part) const {
    // Their returns are not this method's.
    if (llvm::isa<clang::LambdaExpr>(part)) return false;
    const clang::Expr *given = nullptr;
    if (const auto *end = dyn_cast<clang::ReturnStmt>(&part)) {
      given = end->getRetValue();
    } else if (const auto *last = dyn_cast<clang::CoreturnStmt>(&part)) {
      given = last->getOperand();
    }
    if (given != nullptr) return Gives(*given);
    return AnyChild(part,
                    [&](const clang::Stmt &child) { return GivesAny(child); });
  }

  bool Gives(const clang::Expr &given) const {
    const clang::Expr *object = given.IgnoreParenImpCasts();
    if (const auto *unary = dyn_cast<clang::UnaryOperator>(object)) {
      object = unary->getSubExpr()->IgnoreParenImpCasts();
    }
    if (llvm::isa<clang::CXXThisExpr>(object)) return false;
    return Touches(given) || HasReference(given);
  }

  // Whether a variable is in it that the method may have set to an element.
  bool HasReference(const clang::Stmt &part) const {
    const auto *name = dyn_cast<clang::DeclRefExpr>(&part);
    if (name != nullptr && llvm::isa<clang::VarDecl>(name->getDecl()) &&
        moving_.IsReferredTo(name->getDecl()->getType())) {
      return true;
    }
    return AnyChild(
        part, [&](const clang::Stmt &child) { return HasReference(child); });
  }
  // NOLINTEND(misc-no-recursion)

  // A public method of the class is checked itself, but not for what it gives
  // to a function.
  bool MayLend(const clang::CXXMethodDecl &called) const {
    const CXXRecordDecl &of = *called.getParent();
    if (of.getCanonicalDecl() != class_.getCanonicalDecl() &&
        !class_.isDerivedFrom(&of)) {
      return false;
    }
    return called.getAccess() != clang::AS_public ||
           llvm::any_of(called.parameters(),
                        [](const clang::ParmVarDecl *_Nonnull parameter) {
                          return !CallsOf(parameter->getType()).empty();
                        });
  }

  const CXXRecordDecl &class_;
  const Moving &moving_;
  bool touches_;
  bool gives_;
};

class UnstableElementCheck : public ClangTidyCheck {
 public:
  UnstableElementCheck(llvm::StringRef name, ClangTidyContext *_Nonnull context)
      : ClangTidyCheck(name, context) {}

  void registerMatchers(MatchFinder *_Nonnull finder) override {
    finder->addMatcher(
        matchers::cxxMethodDecl(matchers::isDefinition(), matchers::isPublic())
            .bind("method"),
        this);
    finder->addMatcher(
        matchers::cxxRecordDecl(matchers::isDefinition()).bind("record"), this);
  }

  void check(const MatchFinder::MatchResult &result) override {
    const clang::ast_matchers::BoundNodes &nodes = result.Nodes;
    if (const auto *method = nodes.getNodeAs<clang::CXXMethodDecl>("method")) {
      const CXXRecordDecl &record = *method->getParent();
      // What a template stands for is known where it is used. `Method() &&` is
      // the last use of its object.
      bool judged = !method->isDependentContext() && !record.isLambda() &&
                    record.isLocalClass() == nullptr && method->hasBody() &&
                    method->getRefQualifier() != clang::RQ_RValue;
      if (judged) CheckMethod(*method);
    } else {
      CheckBases(*nodes.getNodeAs<CXXRecordDecl>("record"));
    }
  }

 private:
  void CheckMethod(const clang::CXXMethodDecl &method) {
    // A container lends. Who has one as a member must not.
    if (LibraryOf(*method.getParent()) != Library::kNone) return;
    const Moving &moving = MovingOf(*method.getParent());
    if (moving.empty()) return;
    Code code(method, moving);
    if (!code.touches()) return;
    if (code.gives() && moving.IsReferredTo(method.getReturnType())) {
      Report(method, "returns");
    }
    for (const clang::ParmVarDecl *parameter : method.parameters()) {
      QualType type = parameter->getType();
      if (MaySet(type) && moving.IsReferredTo(type->getPointeeType())) {
        Report(method, "sets an argument to");
      }
      if (llvm::any_of(CallsOf(type),
                       [&](const clang::FunctionProtoType *_Nonnull call) {
                         return IsAwaitable(call->getReturnType()) &&
                                llvm::any_of(
                                    call->param_types(), [&](QualType given) {
                                      return moving.IsReferredTo(given);
                                    });
                       })) {
        Report(method, "gives a coroutine");
      }
    }
  }

  // Of an argument that is a pointer itself. A method sets others, too, but a
  // request, say, has many things that it could refer to.
  static bool MaySet(QualType type) {
    return PointsElsewhere(type) && type->getPointeeType()->isPointerType() &&
           !type->getPointeeType().isConstQualified();
  }

  void Report(const clang::CXXMethodDecl &method, llvm::StringRef does) {
    diag(method.getLocation(),
         "%0 %1 a reference to an element of a container that moves its "
         "elements; give a copy, or a handle that the element has")
        << &method << does;
  }

  // Everything public of such a base lends.
  void CheckBases(const CXXRecordDecl &record) {
    if (record.isDependentContext()) return;
    for (const clang::CXXBaseSpecifier &base : record.bases()) {
      Library library = LibraryOf(*RecordOf(base.getType()));
      if (library == Library::kTable || library == Library::kVector) {
        diag(record.getLocation(),
             "%0 is a container that moves its elements, and lends them")
            << &record;
      }
    }
  }

  const Moving &MovingOf(const CXXRecordDecl &record) {
    std::unique_ptr<Moving> &known = moving_[&record];
    if (known == nullptr) known = std::make_unique<Moving>(record);
    return *known;
  }

  llvm::DenseMap<const CXXRecordDecl *, std::unique_ptr<Moving>> moving_;
};

class UnstableElementModule : public clang::tidy::ClangTidyModule {
 public:
  void addCheckFactories(
      clang::tidy::ClangTidyCheckFactories &factories) override {
    factories.registerCheck<UnstableElementCheck>("bedrock-unstable-element");
  }
};

const clang::tidy::ClangTidyModuleRegistry::Add<UnstableElementModule> kModule(
    "bedrock-unstable-element", "References that a container's growth ends.");

}  // namespace
}  // namespace bedrock
