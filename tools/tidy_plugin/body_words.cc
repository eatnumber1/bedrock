// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/tidy_plugin/body_words.h"

#include <optional>
#include <string>

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/DynamicRecursiveASTVisitor.h"
#include "clang/AST/Expr.h"
#include "clang/AST/ExprCXX.h"
#include "clang/Basic/LangOptions.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Basic/TokenKinds.h"
#include "clang/Lex/Lexer.h"
#include "clang/Lex/Token.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/Format.h"
#include "llvm/Support/raw_ostream.h"
#include "tools/tidy_plugin/walk.h"

namespace bedrock {
namespace {

// Where a function names itself.
class UsesOfItself : public clang::ConstDynamicRecursiveASTVisitor {
 public:
  explicit UsesOfItself(const clang::FunctionDecl &function)
      : function_(function),
        sources_(function.getASTContext().getSourceManager()) {
    TraverseDecl(&function);
  }

  bool Contains(clang::SourceLocation word) const {
    return words_.contains(word);
  }

  bool VisitDeclRefExpr(const clang::DeclRefExpr *_Nonnull use) override {
    Add(*use->getDecl(), use->getLocation());
    return true;
  }
  bool VisitMemberExpr(const clang::MemberExpr *_Nonnull use) override {
    Add(*use->getMemberDecl(), use->getMemberLoc());
    return true;
  }
  // In a template it may still be any of those that have the name.
  bool VisitOverloadExpr(const clang::OverloadExpr *_Nonnull use) override {
    for (const clang::NamedDecl *named : use->decls()) {
      Add(*named, use->getNameLoc());
    }
    return true;
  }

 private:
  void Add(const clang::NamedDecl &named, clang::SourceLocation word) {
    const clang::FunctionDecl *used = named.getAsFunction();
    if (used != nullptr && SourceOf(*used).getCanonicalDecl() ==
                               SourceOf(function_).getCanonicalDecl()) {
      words_.insert(sources_.getSpellingLoc(word));
    }
  }

  const clang::FunctionDecl &function_;
  const clang::SourceManager &sources_;
  llvm::DenseSet<clang::SourceLocation> words_;
};

// The words of parts of a source, one on each line.
class Words {
 public:
  explicit Words(const clang::ASTContext &context)
      : sources_(context.getSourceManager()),
        language_(context.getLangOpts()) {}

  // `own` is null, or has the words that stand for the function itself.
  void Add(clang::SourceRange range, const UsesOfItself *_Nullable own) {
    if (range.isInvalid()) return;
    auto [file, begin] =
        sources_.getDecomposedLoc(sources_.getExpansionLoc(range.getBegin()));
    auto [last_file, last] = sources_.getDecomposedLoc(
        sources_.getExpansionRange(range.getEnd()).getEnd());
    if (file != last_file) {
      are_in_two_files_ = true;
      return;
    }
    clang::SourceLocation start = sources_.getLocForStartOfFile(file);
    llvm::StringRef text = sources_.getBufferData(file);
    clang::Lexer lexer(start, language_, text.begin(),
                       text.substr(begin).begin(), text.end());
    for (;;) {
      clang::Token word = {};
      lexer.LexFromRawLexer(word);
      unsigned at = sources_.getFileOffset(word.getLocation());
      if (word.is(clang::tok::eof) || at > last) return;
      bool is_own = own != nullptr && own->Contains(word.getLocation());
      words_ += is_own ? "(itself)" : text.substr(at, word.getLength());
      words_ += '\n';
    }
  }

  std::string Hash() const {
    if (are_in_two_files_) return "";
    // source: each has 4 of the 64 bits.
    constexpr unsigned kDigits = 16;
    std::string hash;
    llvm::raw_string_ostream(hash)
        << llvm::format_hex_no_prefix(llvm::xxh3_64bits(words_), kDigits);
    return hash;
  }

 private:
  const clang::SourceManager &sources_;
  const clang::LangOptions &language_;
  std::string words_;
  bool are_in_two_files_ = false;
};

}  // namespace

std::string HashOfWords(const clang::ValueDecl &definition) {
  const clang::ASTContext &context = definition.getASTContext();
  Words words(context);
  // A macro has the name, and maybe more.
  if (definition.getLocation().isMacroID()) {
    words.Add(definition.getSourceRange(), nullptr);
    return words.Hash();
  }
  const auto *function = llvm::dyn_cast<clang::FunctionDecl>(&definition);
  std::optional<UsesOfItself> uses;
  clang::SourceLocation name = definition.getLocation();
  if (function != nullptr) {
    uses.emplace(*function);
    name = function->getNameInfo().getEndLoc();
    if (const auto *made_of = function->getDescribedFunctionTemplate()) {
      words.Add(made_of->getTemplateParameters()->getSourceRange(), &*uses);
    }
    words.Add(function->getReturnTypeSourceRange(), &*uses);
  }
  clang::SourceLocation behind = clang::Lexer::getLocForEndOfToken(
      name, 0, context.getSourceManager(), context.getLangOpts());
  words.Add({behind, definition.getEndLoc()}, uses ? &*uses : nullptr);
  return words.Hash();
}

}  // namespace bedrock
