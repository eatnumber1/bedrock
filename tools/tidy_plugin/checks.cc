// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The checks of the lint that a matcher (tools/style_matchers) cannot express,
// because the syntax tree has neither macros nor ordinary comments. The pinned
// clang-tidy loads them as a plugin.
//
// This file is compiled against LLVM's headers and its C++ library, so nothing
// of ours or of Abseil's can be linked in.
#include <memory>
#include <utility>
#include <vector>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"
#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/ASTMatchers/ASTMatchFinder.h"
#include "clang/ASTMatchers/ASTMatchers.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Basic/TokenKinds.h"
#include "clang/Lex/Lexer.h"
#include "clang/Lex/MacroInfo.h"
#include "clang/Lex/PPCallbacks.h"
#include "clang/Lex/Preprocessor.h"
#include "clang/Lex/Token.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Casting.h"

namespace bedrock {
namespace {

namespace matchers = ::clang::ast_matchers;

using ::clang::ast_matchers::MatchFinder;
using ::clang::tidy::ClangTidyCheck;
using ::clang::tidy::ClangTidyContext;

// Reports each macro that a file defines, but for a header guard. Which are
// allowed is for the reader of the output (tools/style/verdict.h), so that a
// change of the list runs no clang-tidy again.
class MacroDefinitions : public clang::PPCallbacks {
 public:
  MacroDefinitions(ClangTidyCheck &check, clang::Preprocessor &preprocessor)
      : check_(check), preprocessor_(preprocessor) {}

  void MacroDefined(const clang::Token &name,
                    const clang::MacroDirective *_Nonnull directive) override {
    const clang::SourceManager &sources = preprocessor_.getSourceManager();
    clang::SourceLocation location = name.getLocation();
    if (sources.isWrittenInBuiltinFile(location) ||
        sources.isWrittenInCommandLineFile(location)) {
      return;
    }
    if (defined_.insert(location).second) {
      definitions_.emplace_back(name, directive->getMacroInfo());
    }
  }

  void SourceRangeSkipped(clang::SourceRange range,
                          clang::SourceLocation /*endif*/) override {
    const clang::SourceManager &sources = preprocessor_.getSourceManager();
    if (!sources.isInSystemHeader(range.getBegin())) {
      skipping_.insert(sources.getFileID(range.getBegin()));
    }
  }

  // Which macro is a guard is known when its file ends.
  void EndOfMainFile() override {
    for (const auto &[name, info] : definitions_) {
      if (info->isUsedForHeaderGuard() && info->getNumTokens() == 0) continue;
      Report(name.getLocation(), name.getIdentifierInfo()->getName());
    }
    for (clang::FileID file : skipping_) ReportSkipped(file);
  }

 private:
  void Report(clang::SourceLocation location, llvm::StringRef name) {
    check_.diag(location, "macro '%0' is defined") << name;
  }

  // Reports the definitions of `file` in the branches of an `#if` that this
  // build leaves out, which the preprocessor passes over.
  void ReportSkipped(clang::FileID file) {
    const clang::SourceManager &sources = preprocessor_.getSourceManager();
    clang::Lexer lexer(file, sources.getBufferOrFake(file), sources,
                       preprocessor_.getLangOpts());
    clang::Token before;
    before.startToken();
    clang::Token token;
    bool define = false;
    for (lexer.LexFromRawLexer(token); token.isNot(clang::tok::eof);
         lexer.LexFromRawLexer(token)) {
      bool word = token.is(clang::tok::raw_identifier);
      if (define && word && defined_.insert(token.getLocation()).second) {
        Report(token.getLocation(), token.getRawIdentifier());
      }
      define = word && token.getRawIdentifier() == "define" &&
               before.is(clang::tok::hash) && before.isAtStartOfLine();
      before = token;
    }
  }

  ClangTidyCheck &check_;
  clang::Preprocessor &preprocessor_;
  std::vector<std::pair<clang::Token, const clang::MacroInfo *_Nonnull>>
      definitions_;
  llvm::DenseSet<clang::SourceLocation> defined_;
  llvm::DenseSet<clang::FileID> skipping_;
};

class MacroDefinitionCheck : public ClangTidyCheck {
 public:
  MacroDefinitionCheck(llvm::StringRef name, ClangTidyContext *_Nonnull context)
      : ClangTidyCheck(name, context) {}

  void registerPPCallbacks(
      const clang::SourceManager & /*sources*/,
      clang::Preprocessor *_Nonnull preprocessor,
      clang::Preprocessor *_Nullable /*expander*/) override {
    preprocessor->addPPCallbacks(
        std::make_unique<MacroDefinitions>(*this, *preprocessor));
  }
};

using Line = std::pair<clang::FileID, unsigned>;

Line LineOf(clang::SourceLocation location,
            const clang::SourceManager &sources) {
  clang::SourceLocation written = sources.getExpansionLoc(location);
  return {sources.getFileID(written), sources.getSpellingLineNumber(written)};
}

// Where the comments are: the syntax tree keeps those of documentation alone.
// One that shares a line with code is about that line, and so are the lines
// that go on below it in the same column.
class CommentLines : public clang::CommentHandler {
 public:
  bool HandleComment(clang::Preprocessor &preprocessor,
                     clang::SourceRange comment) override {
    const clang::SourceManager &sources = preprocessor.getSourceManager();
    if (sources.isInSystemHeader(comment.getBegin())) return false;
    llvm::StringRef text = clang::Lexer::getSourceText(
        clang::CharSourceRange::getCharRange(comment), sources,
        preprocessor.getLangOpts());
    // That one is about a check, not about the code.
    if (text.ltrim("/* ").starts_with("NOLINT")) return false;
    Line first = LineOf(comment.getBegin(), sources);
    Line last = LineOf(comment.getEnd(), sources);
    first_.insert(first);
    unsigned column = sources.getSpellingColumnNumber(comment.getBegin());
    auto above = beside_.find({first.first, first.second - 1});
    bool goes_on = above != beside_.end() && above->second == column;
    if (goes_on || !IsAlone(comment, sources)) {
      beside_[last] = column;
    } else {
      above_.insert(last);
    }
    return false;
  }

  // Whether a comment of its own ends on the line above `range`, or one is on
  // the last line of `range`.
  bool Explain(clang::SourceRange range,
               const clang::SourceManager &sources) const {
    auto [file, line] = LineOf(range.getBegin(), sources);
    return above_.contains({file, line - 1}) ||
           first_.contains(LineOf(range.getEnd(), sources));
  }

 private:
  // Whether nothing else is on the lines of `comment`.
  static bool IsAlone(clang::SourceRange comment,
                      const clang::SourceManager &sources) {
    auto [file, begin] = sources.getDecomposedLoc(comment.getBegin());
    unsigned end = sources.getFileOffset(comment.getEnd());
    llvm::StringRef text = sources.getBufferData(file);
    llvm::StringRef before = text.take_front(begin).rsplit('\n').second;
    llvm::StringRef after = text.drop_front(end).split('\n').first;
    return before.trim().empty() && after.trim().empty();
  }

  // The lines on which a comment begins.
  llvm::DenseSet<Line> first_;
  // The last lines of the comments that have their lines to themselves.
  llvm::DenseSet<Line> above_;
  // The last lines of the others, and the column of each.
  llvm::DenseMap<Line, unsigned> beside_;
};

// The numbers of a test are mostly inputs that it made up.
constexpr llvm::StringLiteral kTests = "(^|/)(test|testonly)/|_test[.](cc|h)$";

// The literals that need no name (.clang-tidy, avoid-magic-numbers) need no
// source either.
constexpr unsigned kLargestPlainNumber = 2;

bool IsPlain(const clang::Expr &literal) {
  const auto *integer = llvm::dyn_cast<clang::IntegerLiteral>(&literal);
  return integer != nullptr && integer->getValue().ule(kLargestPlainNumber);
}

// Reports a constant whose value has a number in it and that no comment
// explains: the comment says where the number comes from. A number out of a
// macro has its name there.
class ConstantCommentCheck : public ClangTidyCheck {
 public:
  ConstantCommentCheck(llvm::StringRef name, ClangTidyContext *_Nonnull context)
      : ClangTidyCheck(name, context) {}

  void registerPPCallbacks(
      const clang::SourceManager & /*sources*/,
      clang::Preprocessor *_Nonnull preprocessor,
      clang::Preprocessor *_Nullable /*expander*/) override {
    preprocessor->addCommentHandler(&comments_);
  }

  void registerMatchers(MatchFinder *_Nonnull finder) override {
    auto constant =
        matchers::anyOf(matchers::isConstexpr(),
                        matchers::hasType(matchers::isConstQualified()));
    auto elsewhere = matchers::anyOf(
        matchers::parmVarDecl(), matchers::isImplicit(),
        matchers::isInstantiated(), matchers::isExpansionInSystemHeader(),
        matchers::isExpansionInFileMatching(kTests));
    auto number = matchers::expr(
        matchers::anyOf(matchers::integerLiteral(), matchers::floatLiteral()));
    finder->addMatcher(
        matchers::varDecl(
            constant, matchers::unless(elsewhere),
            matchers::hasInitializer(matchers::findAll(number.bind("number"))))
            .bind("constant"),
        this);
  }

  void check(const MatchFinder::MatchResult &result) override {
    const auto *constant = result.Nodes.getNodeAs<clang::VarDecl>("constant");
    const auto *number = result.Nodes.getNodeAs<clang::Expr>("number");
    if (constant->getBeginLoc().isMacroID() ||
        number->getBeginLoc().isMacroID() || IsPlain(*number) ||
        comments_.Explain(constant->getSourceRange(), *result.SourceManager)) {
      return;
    }
    // Once, however many numbers it has.
    if (reported_.insert(constant->getLocation()).second) {
      diag(constant->getLocation(), "no comment says where %0 comes from")
          << constant;
    }
  }

 private:
  CommentLines comments_;
  llvm::DenseSet<clang::SourceLocation> reported_;
};

class Checks : public clang::tidy::ClangTidyModule {
 public:
  void addCheckFactories(
      clang::tidy::ClangTidyCheckFactories &factories) override {
    factories.registerCheck<MacroDefinitionCheck>("bedrock-macro-definition");
    factories.registerCheck<ConstantCommentCheck>("bedrock-constant-comment");
  }
};

// clang-tidy finds the module in this list when it has loaded the plugin.
const clang::tidy::ClangTidyModuleRegistry::Add<Checks> kChecks(
    "bedrock", "What the matchers of bedrock cannot see.");

}  // namespace
}  // namespace bedrock
