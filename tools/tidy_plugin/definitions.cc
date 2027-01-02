// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Writes down each function that the files of a library define, as
// tools/style/library_functions.md says, for tools/style_checks.bzl. It is a
// check of clang-tidy's that finds nothing wrong.
//
// As checks.cc, it can have nothing of ours or of Abseil's.
#include <cstddef>
#include <string>
#include <system_error>
#include <vector>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/AST/PrettyPrinter.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/FileEntry.h"
#include "clang/Basic/FileManager.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/ADT/Twine.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/raw_ostream.h"
#include "tools/tidy_plugin/body_words.h"
#include "tools/tidy_plugin/walk.h"

namespace bedrock {
namespace {

// Whether `name` has no class in it that the source gives no name. An unnamed
// namespace has one: no two of a file are different.
bool HasName(llvm::StringRef name) {
  for (llvm::StringRef unnamed : {"(unnamed", "(lambda", "(anonymous"}) {
    for (std::size_t at = name.find(unnamed); at != llvm::StringRef::npos;
         at = name.find(unnamed, at + 1)) {
      if (!name.substr(at).starts_with("(anonymous namespace)")) return false;
    }
  }
  return true;
}

// Whether `declaration` is in a `Guarantee` (bedrock/guarantee.h), which says
// what is to be proven of a function.
bool IsOfGuarantee(const clang::Decl *_Nullable declaration) {
  if (declaration == nullptr) return false;
  for (const clang::DeclContext *in = declaration->getDeclContext();
       in != nullptr; in = in->getParent()) {
    const auto *guarantee =
        llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(in);
    if (guarantee != nullptr &&
        guarantee->getSpecializedTemplate()->getQualifiedNameAsString() ==
            "bedrock::Guarantee") {
      return true;
    }
  }
  return false;
}

// Who uses the functions that no other file can see: in all that clang made of
// the source, also of its templates, and in what clang writes itself.
class Uses : public OwnedCode {
 public:
  struct Use {
    // With none for what is in no function, such as the value of a variable.
    llvm::SetVector<const clang::FunctionDecl *> callers;
    bool has_address_taken = false;
  };
  struct UseOfGuarantee {
    clang::SourceLocation at;
    const clang::FunctionDecl *_Nonnull function;
  };

  Uses() {
    ShouldVisitTemplateInstantiations = true;
    ShouldVisitImplicitCode = true;
  }

  Use Of(const clang::FunctionDecl &function) const {
    return uses_.lookup(function.getCanonicalDecl());
  }

  // Where something else than a guarantee uses a function of one.
  const std::vector<UseOfGuarantee> &OfGuarantees() const {
    return of_guarantees_;
  }

  // Whether `function` is of a guarantee, and nothing but guarantees uses it.
  bool IsGuaranteesAlone(const clang::FunctionDecl &function) const {
    return IsOfGuarantee(&function) &&
           llvm::none_of(of_guarantees_, [&](const UseOfGuarantee &use) {
             return use.function->getCanonicalDecl() ==
                    function.getCanonicalDecl();
           });
  }

  // Whether another function is an alias of `symbol`.
  bool HasAlias(llvm::StringRef symbol) const {
    return aliased_.contains(symbol);
  }

  bool VisitCallExpr(const clang::CallExpr *_Nonnull call) override {
    called_.insert(call->getCallee()->IgnoreParenImpCasts());
    return true;
  }

  bool VisitDeclRefExpr(const clang::DeclRefExpr *_Nonnull name) override {
    Add(name->getDecl(), called_.contains(name), name->getLocation());
    return true;
  }

  bool VisitMemberExpr(const clang::MemberExpr *_Nonnull member) override {
    Add(member->getMemberDecl(), called_.contains(member),
        member->getMemberLoc());
    return true;
  }

  bool VisitCXXConstructExpr(
      const clang::CXXConstructExpr *_Nonnull made) override {
    Add(made->getConstructor(), /*is_call=*/true, made->getLocation());
    return true;
  }

  bool VisitCXXInheritedCtorInitExpr(
      const clang::CXXInheritedCtorInitExpr *_Nonnull made) override {
    Add(made->getConstructor(), /*is_call=*/true, made->getLocation());
    return true;
  }

  bool VisitVarDecl(const clang::VarDecl *_Nonnull variable) override {
    if (const auto *cleanup = variable->getAttr<clang::CleanupAttr>()) {
      Add(cleanup->getFunctionDecl(), /*is_call=*/false,
          variable->getLocation());
    }
    return true;
  }

  bool VisitFunctionDecl(
      const clang::FunctionDecl *_Nonnull function) override {
    if (const auto *alias = function->getAttr<clang::AliasAttr>()) {
      aliased_.insert(alias->getAliasee());
    }
    if (const auto *alias = function->getAttr<clang::IFuncAttr>()) {
      aliased_.insert(alias->getResolver());
    }
    return true;
  }

 private:
  void Add(const clang::Decl *_Nonnull used, bool is_call,
           clang::SourceLocation at) {
    const auto *function = llvm::dyn_cast<clang::FunctionDecl>(used);
    if (function == nullptr) return;
    if (IsOfGuarantee(function) && !IsOfGuarantee(owner())) {
      of_guarantees_.push_back({at, function});
    }
    const clang::FunctionDecl &source = SourceOf(*function);
    if (source.isExternallyVisible()) return;
    Use &use = uses_[source.getCanonicalDecl()];
    if (!is_call) {
      use.has_address_taken = true;
      return;
    }
    const auto *caller = llvm::dyn_cast_or_null<clang::FunctionDecl>(owner());
    use.callers.insert(caller == nullptr ? nullptr : &SourceOf(*caller));
  }

  llvm::DenseSet<const clang::Expr *> called_;
  llvm::DenseMap<const clang::FunctionDecl *, Use> uses_;
  llvm::StringSet<> aliased_;
  std::vector<UseOfGuarantee> of_guarantees_;
};

// Why `function`, which no other file can see, may be called by more than what
// Uses finds, or nothing.
llvm::StringRef HiddenCallers(const clang::FunctionDecl &function) {
  const auto *method = llvm::dyn_cast<clang::CXXMethodDecl>(&function);
  if (method != nullptr && method->isVirtual()) return "it is virtual";
  if (llvm::isa<clang::CXXDestructorDecl>(function)) {
    return "it is a destructor";
  }
  if (function.getDeclName().isAnyOperatorNewOrDelete()) {
    return "it is an operator new or delete";
  }
  if (function.hasAttr<clang::ConstructorAttr>() ||
      function.hasAttr<clang::DestructorAttr>() ||
      function.hasAttr<clang::UsedAttr>()) {
    return "it has an attribute for it";
  }
  const clang::SourceManager &sources =
      function.getASTContext().getSourceManager();
  if (!sources.isInMainFile(sources.getExpansionLoc(function.getLocation()))) {
    return "other files can include it";
  }
  return "";
}

class Definitions : public OwnedCode {
 public:
  Definitions(const clang::ASTContext &context, llvm::StringRef files,
              const Uses &uses, llvm::raw_ostream &out)
      : sources_(context.getSourceManager()),
        policy_(PolicyOf(context)),
        uses_(uses),
        out_(out) {
    llvm::SmallVector<llvm::StringRef> paths;
    files.split(paths, '\n');
    for (llvm::StringRef path : paths) {
      clang::OptionalFileEntryRef file =
          sources_.getFileManager().getOptionalFileRef(path);
      if (!file.has_value()) continue;
      ours_.try_emplace(&file->getFileEntry(), path);
      if (sources_.translateFile(*file).isValid()) {
        out_ << "read " << path << "\n";
      }
    }
  }

  // Nothing asks for a proof of what a guarantee has, so no more may need one.
  void RefuseUsesOfGuarantees() {
    for (const Uses::UseOfGuarantee &use : uses_.OfGuarantees()) {
      Refuse(use.at, "nothing proves " + NameHere(*use.function) +
                         ", which only a Guarantee may use; fix: move the code "
                         "into a function of its own");
    }
  }

  bool VisitFunctionDecl(
      const clang::FunctionDecl *_Nonnull function) override {
    if (!IsDefinition(*function) || !Begin(*function, NameHere(*function))) {
      return true;
    }
    WriteHash(*function);
    std::vector<std::string> symbols;
    if (function->isTemplated()) {
      out_ << "  template\n";
    } else {
      symbols = SymbolsOf(*function);
    }
    for (const std::string &symbol : symbols) {
      out_ << "  symbol " << symbol << "\n";
    }
    if (uses_.IsGuaranteesAlone(*function)) {
      clang::SourceRange range = function->getSourceRange();
      out_ << "  guarantee lines "
           << sources_.getExpansionLineNumber(range.getBegin()) << "-"
           << sources_.getExpansionLineNumber(range.getEnd()) << "\n";
    }
    if (!function->isExternallyVisible()) WriteUses(*function, symbols);
    return true;
  }

  // One in a function is a part of that.
  bool VisitLambdaExpr(const clang::LambdaExpr *_Nonnull lambda) override {
    const auto *function = llvm::dyn_cast_or_null<clang::FunctionDecl>(owner());
    if (function != nullptr && IsDefinition(*function)) return true;
    if (owner() == nullptr || function != nullptr ||
        llvm::isa<clang::ParmVarDecl>(owner())) {
      Refuse(lambda->getBeginLoc(),
             "neither a function of the list nor a variable has this lambda");
      return true;
    }
    std::string name = "a lambda of ";
    llvm::raw_string_ostream text(name);
    owner()->printQualifiedName(text, policy_);
    if (Begin(*owner(), WithFile(*owner(), name))) {
      WriteHash(*owner());
    }
    return true;
  }

 private:
  // The path of the library's file that has `location`, or none.
  llvm::StringRef FileOf(clang::SourceLocation location) const {
    clang::FileID file = sources_.getFileID(sources_.getExpansionLoc(location));
    return ours_.lookup(sources_.getFileEntryForID(file));
  }

  std::string PlaceOf(clang::SourceLocation location) const {
    return (FileOf(location) + ":" +
            llvm::Twine(sources_.getExpansionLineNumber(location)))
        .str();
  }

  void Refuse(clang::SourceLocation location, const llvm::Twine &why) {
    if (FileOf(location).empty()) return;
    out_ << "refused " << PlaceOf(location) << ": " << why << "\n";
  }

  // Each file may have its own of a name that no other file can see.
  std::string WithFile(const clang::NamedDecl &declaration,
                       const std::string &name) const {
    if (declaration.isExternallyVisible()) return name;
    return (name + " in " + FileOf(declaration.getLocation())).str();
  }

  std::string NameHere(const clang::FunctionDecl &function) const {
    return WithFile(function, NameOf(function, policy_));
  }

  // Writes the name and the place of a definition of the library's, and
  // returns whether it did.
  bool Begin(const clang::NamedDecl &declaration, const std::string &name) {
    clang::SourceLocation location = declaration.getLocation();
    if (FileOf(location).empty()) return false;
    if (!HasName(name)) {
      Refuse(location, "a class without a name is in that of " + name);
      return false;
    }
    auto [known, is_new] = named_.try_emplace(name, &declaration);
    if (!is_new) {
      if (known->second != &declaration) {
        Refuse(location, "another function here has the name " + name);
      }
      return false;
    }
    out_ << "function " << name << "\n  at " << PlaceOf(location) << "\n";
    return true;
  }

  void WriteHash(const clang::ValueDecl &definition) {
    std::string hash = HashOfWords(definition);
    if (hash.empty()) {
      Refuse(definition.getLocation(), "a part of it is in another file");
    } else {
      out_ << "  body " << hash << "\n";
    }
  }

  void WriteUses(const clang::FunctionDecl &function,
                 const std::vector<std::string> &symbols) {
    out_ << "  private\n";
    if (function.getLocation().isMacroID()) out_ << "  macro\n";
    if (function.getFriendObjectKind() != clang::Decl::FOK_None) {
      out_ << "  friend\n";
    }
    Uses::Use use = uses_.Of(function);
    if (use.has_address_taken) out_ << "  address taken\n";
    llvm::StringRef hidden = HiddenCallers(function);
    for (const clang::FunctionDecl *caller : use.callers) {
      if (caller != nullptr && IsDefinition(*caller) &&
          !FileOf(caller->getLocation()).empty()) {
        out_ << "  called by " << NameHere(*caller) << "\n";
      } else if (hidden.empty()) {
        hidden = "code that is in no function of the library calls it";
      }
    }
    if (llvm::any_of(symbols, [&](const std::string &symbol) {
          return uses_.HasAlias(symbol);
        })) {
      hidden = "it has an alias";
    }
    if (!hidden.empty()) out_ << "  callers unknown: " << hidden << "\n";
  }

  const clang::SourceManager &sources_;
  clang::PrintingPolicy policy_;
  const Uses &uses_;
  llvm::raw_ostream &out_;
  llvm::DenseMap<const clang::FileEntry *, llvm::StringRef> ours_;
  llvm::StringMap<const clang::NamedDecl *> named_;
};

// Its options are `Output`, the file to write, without which it does nothing,
// and `Files`, those of the library, a line for each.
class DefinitionsCheck : public clang::tidy::ClangTidyCheck {
 public:
  DefinitionsCheck(llvm::StringRef name,
                   clang::tidy::ClangTidyContext *_Nonnull context)
      : ClangTidyCheck(name, context),
        output_(Options.get("Output", "")),
        files_(Options.get("Files", "")) {}

  void registerMatchers(
      clang::ast_matchers::MatchFinder *_Nonnull finder) override {
    if (output_.empty()) return;
    finder->addMatcher(
        clang::ast_matchers::translationUnitDecl().bind("program"), this);
  }

  void check(
      const clang::ast_matchers::MatchFinder::MatchResult &result) override {
    // `out` ends clang-tidy with an error if it cannot write all.
    std::error_code error;
    llvm::raw_fd_ostream out(output_, error);
    const clang::Decl *program = result.Context->getTranslationUnitDecl();
    Uses uses;
    uses.TraverseDecl(program);
    Definitions definitions(*result.Context, files_, uses, out);
    // What clang could not read is not in its tree.
    if (result.Context->getDiagnostics().hasUncompilableErrorOccurred()) {
      out << "refused: clang cannot read all of this\n";
    }
    definitions.TraverseDecl(program);
    definitions.RefuseUsesOfGuarantees();
  }

 private:
  const std::string output_;
  const std::string files_;
};

class Module : public clang::tidy::ClangTidyModule {
 public:
  void addCheckFactories(
      clang::tidy::ClangTidyCheckFactories &factories) override {
    factories.registerCheck<DefinitionsCheck>("bedrock-definitions");
  }
};

const clang::tidy::ClangTidyModuleRegistry::Add<Module> kModule(
    "bedrock-definitions", "Lists the functions that a library defines.");

}  // namespace
}  // namespace bedrock
