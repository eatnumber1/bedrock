// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Writes down each function that the files of a library define: its name, and
// in lines below it where it is, what the linker calls it, and whether it is a
// template or private to its file. It is a check of clang-tidy's that finds
// nothing wrong.
//
// As checks.cc, it can have nothing of ours or of Abseil's.
#include <string>
#include <system_error>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"
#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DynamicRecursiveASTVisitor.h"
#include "clang/AST/PrettyPrinter.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/FileEntry.h"
#include "clang/Basic/FileManager.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/Twine.h"
#include "llvm/Support/raw_ostream.h"
#include "tools/tidy_plugin/walk.h"

namespace bedrock {
namespace {

class Definitions : public clang::ConstDynamicRecursiveASTVisitor {
 public:
  Definitions(const clang::ASTContext &context, llvm::StringRef files,
              llvm::raw_ostream &out)
      : sources_(context.getSourceManager()),
        policy_(PolicyOf(context)),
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

  bool VisitFunctionDecl(
      const clang::FunctionDecl *_Nonnull function) override {
    if (!IsDefinition(*function) || !Begin(*function, NameHere(*function))) {
      return true;
    }
    if (function->isTemplated()) {
      out_ << "  template\n";
    } else {
      for (const std::string &symbol : SymbolsOf(*function)) {
        out_ << "  symbol " << symbol << "\n";
      }
    }
    if (!function->isExternallyVisible()) out_ << "  private\n";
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
    out_ << "function " << name << "\n  at " << PlaceOf(location) << "\n";
    return true;
  }

  const clang::SourceManager &sources_;
  clang::PrintingPolicy policy_;
  llvm::raw_ostream &out_;
  llvm::DenseMap<const clang::FileEntry *, llvm::StringRef> ours_;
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
    Definitions definitions(*result.Context, files_, out);
    definitions.TraverseDecl(program);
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
