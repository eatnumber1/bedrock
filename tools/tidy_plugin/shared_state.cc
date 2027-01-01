// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The facts of one file for the check that what requests share is guarded
// (tools/shared_state): its types, its variables, what it writes and what it
// calls. Nothing is judged here, for a field may be written in any file.
//
// They go to the file that the option Output names, and
// //tools/shared_state:facts reads them. They are no diagnostic, which a
// comment could suppress; the check does nothing without the option. Like
// checks.cc, this is compiled against LLVM's headers alone.
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"
#include "clang/AST/ASTConcept.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/ASTTypeTraits.h"
#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/ExprConcepts.h"
#include "clang/AST/OperationKinds.h"
#include "clang/AST/RecordLayout.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/AST/Stmt.h"
#include "clang/AST/StmtCXX.h"
#include "clang/AST/Type.h"
#include "clang/AST/TypeBase.h"
#include "clang/AST/TypeLoc.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/DiagnosticIDs.h"
#include "clang/Basic/DiagnosticSema.h"
#include "clang/Basic/SourceLocation.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/raw_ostream.h"
#include "tools/tidy_plugin/shared_state_types.h"
#include "tools/tidy_plugin/shared_state_uses.h"

namespace bedrock {
namespace {

using ::clang::dyn_cast;
using ::clang::dyn_cast_or_null;
using ::clang::isa;
using ::clang::QualType;
using ::clang::tidy::ClangTidyCheck;
using ::clang::tidy::ClangTidyContext;

// The caller, in a fact, of what a body of std:: or absl:: does. Of those only
// the calls are facts: what it writes was handed to it (HandOver), or it got
// at it by an object of the library that holds it (WriteUnnamed).
constexpr llvm::StringLiteral kLibrary = "a library";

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

  bool TraverseConstructorInitializer(
      clang::CXXCtorInitializer *_Nonnull initializer) {
    nodes_.push_back(clang::DynTypedNode::create(*initializer));
    bool go_on = Base::TraverseConstructorInitializer(initializer);
    nodes_.pop_back();
    return go_on;
  }

  // With each conversion, which the list as it was written lacks.
  bool TraverseInitListExpr(clang::InitListExpr *_Nonnull list) {
    return TraverseSynOrSemInitListExpr(list);
  }

  // What is never evaluated.
  bool TraverseDecltypeTypeLoc(clang::DecltypeTypeLoc /*type*/,
                               bool /*traverse_qualifier*/ = true) {
    return true;
  }
  bool TraverseUnaryExprOrTypeTraitExpr(
      clang::UnaryExprOrTypeTraitExpr *_Nonnull /*expr*/) {
    return true;
  }
  bool TraverseCXXNoexceptExpr(clang::CXXNoexceptExpr *_Nonnull /*expr*/) {
    return true;
  }
  bool TraverseRequiresExpr(clang::RequiresExpr *_Nonnull /*expr*/) {
    return true;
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
    const auto *method = dyn_cast<clang::CXXMethodDecl>(function);
    bool any_time = (method != nullptr && method->isVirtual()) ||
                    isa<clang::CXXDestructorDecl>(function) ||
                    isa<clang::CoroutineBodyStmt>(function->getBody());
    if (any_time) facts_.Add({"any-time", name});
    return true;
  }

  bool VisitLambdaExpr(clang::LambdaExpr *_Nonnull lambda) {
    const clang::FunctionTemplateDecl *generic =
        lambda->getDependentCallOperator();
    if (generic == nullptr) return true;
    return llvm::all_of(generic->specializations(),
                        [&](clang::FunctionDecl *_Nonnull instance) {
                          return TraverseDecl(instance);
                        });
  }

  bool VisitMemberExpr(clang::MemberExpr *_Nonnull member) {
    const clang::ValueDecl *decl = member->getMemberDecl();
    if (const auto *method = dyn_cast<clang::CXXMethodDecl>(decl)) {
      const clang::DynTypedNode &around = nodes_[nodes_.size() - 2];
      NoteFunction(*method, around.get<clang::CXXMemberCallExpr>() != nullptr);
      return true;
    }
    if (const auto *variable = dyn_cast<clang::VarDecl>(decl)) {
      UseVariable(*variable, *member);
      return true;
    }
    const auto *field = dyn_cast<clang::FieldDecl>(decl);
    if (field != nullptr && HasFacts(*field)) {
      UseField(*field, *member, RootOf(*member->getBase()));
    }
    return true;
  }

  bool VisitDeclRefExpr(clang::DeclRefExpr *_Nonnull name) {
    const clang::ValueDecl *decl = name->getDecl();
    if (const auto *function = dyn_cast<clang::FunctionDecl>(decl)) {
      NoteFunction(*function, IsCallee(*name));
    } else if (const auto *variable = dyn_cast<clang::VarDecl>(decl)) {
      UseVariable(*variable, *name);
    } else if (const auto *field = dyn_cast<clang::FieldDecl>(decl)) {
      // A pointer to a member, whose use can name any object.
      facts_.Add({"writes", "a pointer to a member", names_.Field(*field)});
    } else if (const auto *binding = dyn_cast<clang::BindingDecl>(decl)) {
      UseBinding(*binding, *name);
    }
    return true;
  }

  bool VisitCXXConstructExpr(clang::CXXConstructExpr *_Nonnull construct) {
    const clang::CXXConstructorDecl *constructor = construct->getConstructor();
    NoteFunction(*constructor, /*called=*/true);
    HandOver(*constructor, llvm::ArrayRef<clang::Expr *>(
                               construct->getArgs(), construct->getNumArgs()));
    return true;
  }

  bool VisitCXXInheritedCtorInitExpr(
      clang::CXXInheritedCtorInitExpr *_Nonnull construct) {
    NoteFunction(*construct->getConstructor(), /*called=*/true);
    return true;
  }

  bool VisitCallExpr(clang::CallExpr *_Nonnull call) {
    const clang::FunctionDecl *callee = call->getDirectCallee();
    llvm::ArrayRef<clang::Expr *> arguments(call->getArgs(),
                                            call->getNumArgs());
    const auto *method = dyn_cast_or_null<clang::CXXMethodDecl>(callee);
    const clang::Expr *object = nullptr;
    if (method != nullptr && method->isImplicitObjectMemberFunction()) {
      if (const auto *member = dyn_cast<clang::CXXMemberCallExpr>(call)) {
        object = member->getImplicitObjectArgument();
      } else {  // an operator's
        object = arguments.front();
        arguments = arguments.drop_front();
      }
    }
    if (object != nullptr && method->isDefaulted() && !method->isConst()) {
      WriteWhole(*object, "assigns");
      HandOver(*method, arguments);
      return true;
    }
    if (object != nullptr && !method->isConst() && !method->isPureVirtual() &&
        IsUnseen(*method)) {
      Hand(*method, *object);
    }
    // By a pointer: NoteFunction has what such a one may write.
    if (callee == nullptr) return true;
    // What takes it then is what may change it.
    if (!NamesItsArgument(*call)) HandOver(*callee, arguments);
    return true;
  }

  // What it does is in its text. An operand is the object or a pointer to it.
  bool VisitAsmStmt(clang::AsmStmt *_Nonnull assembly) {
    for (const clang::Stmt *operand : assembly->children()) {
      WriteWhole(*llvm::cast<clang::Expr>(operand), "assembly");
    }
    return true;
  }

  // By references and pointers, whose objects have names elsewhere.
  bool VisitAtomicExpr(clang::AtomicExpr *_Nonnull atomic) {
    for (const clang::Stmt *operand : atomic->children()) {
      WriteWhole(*llvm::cast<clang::Expr>(operand), "atomic");
    }
    return true;
  }

  bool VisitCastExpr(clang::CastExpr *_Nonnull cast) {
    if (cast->getCastKind() == clang::CK_PointerToIntegral) {
      // By the number anyone can write it, such as the kernel.
      WriteWhole(*cast->getSubExpr(), "casts");
      return true;
    }
    QualType from = cast->getSubExpr()->getType();
    QualType to = cast->getType();
    if (from->isPointerType() && to->isPointerType()) {
      from = from->getPointeeType();
      to = to->getPointeeType();
    } else if (!cast->getSubExpr()->isGLValue() || !cast->isGLValue()) {
      return true;
    }
    if (to.isConstQualified()) return true;
    clang::CastKind kind = cast->getCastKind();
    bool no_more_const = from.isConstQualified();
    bool bytes = kind == clang::CK_BitCast || kind == clang::CK_LValueBitCast;
    if (!bytes && !no_more_const) return true;
    if (OpenedIn(from) != nullptr) {
      WriteWhole(*cast->getSubExpr(), "casts");
    } else if (no_more_const && !IsPrivate(RootOf(*cast->getSubExpr()))) {
      AddFact(Root(), {"unconst", Caller(), to.getAsString()});
    }
    return true;
  }

  // NOLINTEND(misc-no-recursion)
  // NOLINTEND(readability-convert-member-functions-to-static)
  // NOLINTEND(bugprone-derived-method-shadowing-base-method)

  // Says what waited for the whole file: whether a local's address was kept.
  void Finish() {
    for (const auto &[local, fact] : of_locals_) {
      if (kept_.contains(local)) facts_.Add(fact);
    }
  }

 private:
  // Whether the function that `name` names is what the call around it calls:
  // what is called is the pointer that the name is cast to.
  bool IsCallee(const clang::DeclRefExpr &name) const {
    // The name itself, the cast and then the call.
    constexpr size_t kToCall = 3;
    const auto *call = nodes_[nodes_.size() - kToCall].get<clang::CallExpr>();
    return call != nullptr && call->getCallee()->IgnoreImpCasts() == &name;
  }

  // The function whose code is being visited, as the facts name it. What is in
  // no function has a name that none has.
  struct Around {
    explicit Around(std::string named) : name(std::move(named)) {}

    const clang::FunctionDecl *_Nullable function = nullptr;
    std::string name;
  };

  Around InLambda(const clang::FunctionDecl *_Nonnull body,
                  clang::SourceLocation where) {
    Around around("a lambda at " + names_.Place(where));
    around.function = body;
    facts_.Add({"any-time", around.name});
    return around;
  }

  Around InFunction(const clang::FunctionDecl *_Nonnull function) {
    const auto *method = dyn_cast<clang::CXXMethodDecl>(function);
    if (method != nullptr && method->getParent()->isLambda()) {
      return InLambda(function, function->getBeginLoc());
    }
    Around around(names_.Function(*function));
    around.function = function;
    return around;
  }

  Around Function() {
    for (size_t i = nodes_.size(); i > 0; --i) {
      const auto *decl = nodes_[i - 1].get<clang::Decl>();
      if (decl == nullptr) continue;
      const auto *function = dyn_cast<clang::FunctionDecl>(decl);
      if (InLibrary(*decl)) {
        Around around(kLibrary.str());
        around.function = function;
        return around;
      }
      if (function != nullptr) return InFunction(function);
      if (isa<clang::FieldDecl>(decl)) return Around("a field's default");
    }
    return Around("the start of the program");
  }

  std::string Caller() { return Function().name; }

  void NoteFunction(const clang::FunctionDecl &function, bool called) {
    if (InLibrary(function) || function.getBuiltinID() != 0) return;
    std::string name = names_.Function(function);
    facts_.Add({called ? "calls" : "names", Caller(), name});
    if (called || !IsUnseen(function)) return;
    for (const clang::ParmVarDecl *parameter : function.parameters()) {
      QualType type = parameter->getType();
      if (!type->isPointerOrReferenceType()) continue;
      type = type->getPointeeType();
      const clang::CXXRecordDecl *record = Opened(type);
      if (record == nullptr || type.isConstQualified()) continue;
      // It is the writer, whenever it is called by the pointer.
      facts_.Add({"hands", name, names_.Record(*record), name});
    }
  }

  // A guard, as a word of a declaration.
  template <typename Attribute>
  static llvm::StringRef Guard(const clang::ValueDecl &decl) {
    const auto *by = decl.getAttr<Attribute>();
    if (by == nullptr) return "unguarded";
    return llvm::all_of(by->args(), IsMutex) ? "guarded" : "misguarded";
  }

  static bool IsMutex(const clang::Expr *_Nonnull lock) {
    return KindOf(TypeOfLock(*lock)) == Library::kLock;
  }

  static QualType TypeOfLock(const clang::Expr &lock) {
    QualType type = lock.IgnoreParenImpCasts()->getType();
    return type->isPointerType() ? type->getPointeeType() : type;
  }

  // Each that is not the library's: the project says which of them are locks.
  template <typename Attribute>
  void NoteLocks(const std::string &name, const clang::ValueDecl &decl) {
    const auto *by = decl.getAttr<Attribute>();
    if (by == nullptr) return;
    for (const clang::Expr *lock : by->args()) {
      if (IsMutex(lock)) continue;
      const clang::CXXRecordDecl *record =
          TypeOfLock(*lock)->getAsCXXRecordDecl();
      facts_.Add({"guard", name,
                  record == nullptr ? "no class" : names_.Record(*record)});
    }
  }

  void Declare(const clang::FieldDecl &field) {
    QualType type = field.getType();
    std::string how = IsConst(type) ? "const" : "plain";
    if (field.isMutable()) how = "mutable";
    Declared("field", names_.Field(field), how, field);
    const clang::RecordDecl &record = *field.getParent();
    const clang::ASTRecordLayout &layout = context_.getASTRecordLayout(&record);
    uint64_t size = field.isBitField() ? field.getBitWidthValue()
                                       : context_.getTypeSize(type);
    Lies(names_.Field(field),
         names_.Record(llvm::cast<clang::CXXRecordDecl>(record)),
         layout.getFieldOffset(field.getFieldIndex()), size,
         static_cast<uint64_t>(context_.toBits(layout.getSize())));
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
    // That of another file, which has the type.
    if (variable.getType()->isIncompleteType()) return;
    uint64_t size = context_.getTypeSize(variable.getType());
    Lies(names_.Variable(variable), names_.Symbol(variable), 0, size, size);
  }

  // Where it is in `record`, in bits.
  void Lies(const std::string &name, const std::string &record, uint64_t offset,
            uint64_t size, uint64_t record_size) {
    facts_.Add({"lies", name, record, llvm::utostr(offset), llvm::utostr(size),
                llvm::utostr(record_size)});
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
    NoteLocks<clang::GuardedByAttr>(name, decl);
    NoteLocks<clang::PtGuardedByAttr>(name, decl);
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

  void UseField(const clang::FieldDecl &field, const clang::Expr &name,
                const Root &root) {
    NoteGuard(field, name);
    if (root.kind == Root::Kind::kLocal) KeepIfKept(*root.local, name);
    if (field.getType()->isReferenceType()) return;
    Use use = UseHere(name);
    if (!use.writes || IsOwn(root)) return;
    AddFact(root, {"writes", Caller(), names_.Field(field)});
    WriteUnnamed(use.type, root);
  }

  // Types of ours are judged by their fields: a use of an object of `type` that
  // is not known to read writes each of them, also those of what it holds.
  void WriteUnnamed(QualType type, const Root &root) {
    TypeParts parts(names_);
    parts.Content(type);
    for (const std::string &record : parts.Values()) {
      AddFact(root, {"whole", Caller(), record, "uses"});
    }
  }

  // That of an object of `type`, or of each in an array.
  const clang::CXXRecordDecl *_Nullable OpenedIn(QualType type) const {
    return Opened(context_.getBaseElementType(type));
  }

  void UseVariable(const clang::VarDecl &variable, const clang::Expr &name) {
    if (variable.hasLocalStorage()) {
      // An object of ours that it refers to changes only by a call, a cast,
      // assembly or an atomic operation, whose visitors take any expression.
      if (!variable.getType()->isReferenceType()) KeepIfKept(variable, name);
      return;
    }
    if (InLibrary(variable)) return;
    NoteGuard(variable, name);
    // What the program uses and no file of it defines: the C library's.
    Declare(variable);
    if (variable.getType()->isReferenceType()) return;
    Use use = UseHere(name);
    if (!use.writes) return;
    facts_.Add({"writes", Caller(), names_.Variable(variable)});
    WriteUnnamed(use.type, Root());
  }

  void UseBinding(const clang::BindingDecl &binding, const clang::Expr &name) {
    // Of an array or a tuple, what it is made from has the facts.
    const auto *member =
        dyn_cast<clang::MemberExpr>(binding.getBinding()->IgnoreImplicit());
    if (member == nullptr) return;
    const auto &field = llvm::cast<clang::FieldDecl>(*member->getMemberDecl());
    if (HasFacts(field)) UseField(field, name, RootOf(name));
  }

  // Notes that the local is not its function's alone, when a reference or a
  // pointer to what is visited, a part of it, goes on.
  void KeepIfKept(const clang::VarDecl &local, const clang::Expr &name) {
    if (kept_.contains(&local)) return;
    Use use = UseHere(name, /*whole=*/true);
    if (use.kept && HasFields(use.type)) kept_.insert(&local);
  }

  // Whether a pointer to an object of `type` can be one to a field of ours.
  static bool HasFields(QualType type) {
    return type->isRecordType() || type->isArrayType();
  }

  void NoteGuard(const clang::ValueDecl &decl, const clang::Expr &name) {
    if (!decl.hasAttr<clang::GuardedByAttr>() &&
        !decl.hasAttr<clang::PtGuardedByAttr>()) {
      return;
    }
    Around around = Function();
    // Clang looks at no lock in a constructor or a destructor.
    bool own = MakesOrEnds(around);
    bool is_this = false;
    if (const auto *member = dyn_cast<clang::MemberExpr>(&name)) {
      is_this = RootOf(*member->getBase()).kind == Root::Kind::kThis;
    }
    bool off = context_.getDiagnostics().isIgnored(
        clang::diag::warn_variable_requires_lock, name.getExprLoc());
    bool unchecked =
        off || around.function == nullptr ||
        around.function->hasAttr<clang::NoThreadSafetyAnalysisAttr>() ||
        (own && !is_this);
    if (!unchecked) return;
    const auto *field = dyn_cast<clang::FieldDecl>(&decl);
    facts_.Add({"unchecked", around.name,
                field != nullptr
                    ? names_.Field(*field)
                    : names_.Variable(llvm::cast<clang::VarDecl>(decl))});
  }

  // Whether the function being visited makes or ends the object of `root`.
  bool IsOwn(const Root &root) {
    if (root.kind == Root::Kind::kTemporary) return true;
    Around around = Function();
    // HandOver has what a defaulted one does, where it is called, and what the
    // library does where that is the caller.
    if (around.function != nullptr && around.function->isDefaulted()) {
      return true;
    }
    return root.kind == Root::Kind::kThis && MakesOrEnds(around);
  }

  static bool MakesOrEnds(const Around &around) {
    return llvm::isa_and_nonnull<clang::CXXConstructorDecl,
                                 clang::CXXDestructorDecl>(around.function);
  }

  static bool IsPrivate(const Root &root) {
    return root.kind == Root::Kind::kTemporary ||
           root.kind == Root::Kind::kLocal;
  }

  void AddFact(const Root &root, std::initializer_list<llvm::StringRef> fact) {
    if (llvm::ArrayRef<llvm::StringRef>(fact)[1] == kLibrary) return;
    if (root.kind == Root::Kind::kLocal) {
      of_locals_.emplace_back(root.local, llvm::join(fact, "\t"));
    } else {
      facts_.Add(fact);
    }
  }

  // Each field of the object that `object` names is written, by no name.
  void WriteWhole(const clang::Expr &object, const std::string &how) {
    QualType type = object.getType();
    if (type->isPointerType()) type = type->getPointeeType();
    const clang::CXXRecordDecl *record = OpenedIn(type);
    if (record == nullptr) return;
    Root root = RootOf(object);
    if (IsOwn(root)) return;
    AddFact(root, {"whole", Caller(), names_.Record(*record), how});
  }

  // No file of ours defines it, as far as this one tells.
  static bool IsUnseen(const clang::FunctionDecl &function) {
    return !function.isDefined() && function.getBuiltinID() == 0;
  }

  // Whether a function can change the object by what it gets of it.
  static bool IsMutableAccess(const clang::Expr &argument, QualType parameter) {
    QualType type = parameter.isNull() ? argument.getType() : parameter;
    bool refers = type->isPointerOrReferenceType();
    return refers && !type->getPointeeType().isConstQualified();
  }

  // What a function does with what it gets, where its body says nothing of it.
  void HandOver(const clang::FunctionDecl &callee,
                llvm::ArrayRef<clang::Expr *> arguments) {
    bool library = InLibrary(callee);
    bool defaulted = callee.isDefaulted();
    if (!library && !defaulted && !IsUnseen(callee)) return;
    for (unsigned i = 0; i < arguments.size(); ++i) {
      if (!IsMutableAccess(*arguments[i], ParameterOf(&callee, i))) continue;
      if (defaulted) {
        WriteWhole(*arguments[i], "moves");
      } else if (!library) {
        Hand(callee, *arguments[i]);
      } else if (arguments[i]->isXValue() || !OnlyForwards(callee, i)) {
        // What it forwards to may be a defaulted one, called in the library.
        WriteWhole(*arguments[i],
                   "hands to " + callee.getQualifiedNameAsString());
      }
    }
  }

  void Hand(const clang::FunctionDecl &callee, const clang::Expr &object) {
    QualType type = object.getType();
    if (type->isPointerType()) type = type->getPointeeType();
    const clang::CXXRecordDecl *record = OpenedIn(type);
    if (record == nullptr) return;
    Root root = RootOf(object);
    if (root.kind == Root::Kind::kTemporary) return;
    AddFact(root, {"hands", Caller(), names_.Record(*record),
                   names_.Function(callee)});
  }

  // --- What is around a name ---

  Use UseHere(const clang::Expr &name, bool whole = false) {
    return UseOf(nodes_, Subject(name.getType()), whole,
                 [this] { return Function().function->getReturnType(); });
  }

  clang::ASTContext &context_;
  Names names_;
  Facts &facts_;
  // From the file down to what is visited.
  std::vector<clang::DynTypedNode> nodes_;
  llvm::DenseSet<const clang::VarDecl *> kept_;
  std::vector<std::pair<const clang::VarDecl *, std::string>> of_locals_;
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
    visitor.Finish();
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
