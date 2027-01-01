// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the facts of shared_state.cc say of types: which are opened, what each
// is made of, and the names of both.
#ifndef BEDROCK_TOOLS_TIDY_PLUGIN_SHARED_STATE_TYPES_H_
#define BEDROCK_TOOLS_TIDY_PLUGIN_SHARED_STATE_TYPES_H_

#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "clang/AST/ASTContext.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/Mangle.h"
#include "clang/AST/PrettyPrinter.h"
#include "clang/AST/Type.h"
#include "clang/Basic/SourceLocation.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/StringSet.h"

namespace bedrock {

// What a type of std:: or absl:: is made of. They are not opened, so each that
// a shared object may have is named here; any other is refused.
enum class Library {
  kUnknown,
  kLock,      // it guards itself, and has no value that another reads
  kAtomic,    // it has a value, and guards it
  kValue,     // it owns what it holds, by value: its type arguments
  kOwner,     // it owns what it points to: its first argument
  kView,      // it points to what another owns
  kCallable,  // what it captured is unknown
};

Library LibraryKind(llvm::StringRef name);

// The methods that hand out a part of what the object holds and change nothing
// themselves, also where the object is not const.
bool IsAccessor(const clang::FunctionDecl &method);

// A map's [] makes the element that it does not find.
bool MakesElement(const clang::CXXMethodDecl &method);

bool InLibrary(const clang::Decl &decl);

// A struct as C has them, in no namespace: one value, like an integer.
bool IsOfC(const clang::CXXRecordDecl &record);

// A type that is followed into its fields, which are then what is judged.
const clang::CXXRecordDecl *_Nullable Opened(clang::QualType type);

// Whether `field` is judged by itself: one of a type that is opened.
bool HasFacts(const clang::FieldDecl &field);

// What is known of the library's type `type`, or of the elements of an array.
Library KindOf(clang::QualType type);

// The lines, each a kind and its operands with tabs between. Sorted, so that
// the order of the traversal is nobody's input.
class Facts {
 public:
  void Add(std::initializer_list<llvm::StringRef> words) {
    lines_.insert(llvm::join(words, "\t"));
  }
  void Add(const std::string &line) { lines_.insert(line); }
  // With an end, by which one tells that it has all of them.
  std::string Text() const;

 private:
  llvm::StringSet<> lines_;
};

// The names of the facts, the same in every file that sees the declaration.
class Names {
 public:
  explicit Names(const clang::ASTContext &context);

  std::string Record(const clang::CXXRecordDecl &record);

  std::string Field(const clang::FieldDecl &field);

  std::string Variable(const clang::VarDecl &variable);

  // What the linker calls it.
  std::string Symbol(const clang::VarDecl &variable);

  // By its mangled name, which tells overloads apart.
  std::string Function(const clang::FunctionDecl &function);

  std::string Place(clang::SourceLocation location) const;

 private:
  // The file, for a name that another file may have too.
  std::string Where(const clang::NamedDecl &decl) const;

  // The file of `location`, below the directory in which clang-tidy runs.
  llvm::StringRef File(clang::SourceLocation location) const;

  const clang::ASTContext &context_;
  llvm::SmallString<0> directory_;
  clang::ASTNameGenerator mangler_;
  clang::PrintingPolicy policy_;
  llvm::DenseMap<const clang::FunctionDecl *, std::string> functions_;
};

// What a declared type is made of, as words of a fact: `value NAME` and
// `pointee NAME` are records to open, `is KIND` is what cannot be followed.
class TypeParts {
 public:
  explicit TypeParts(Names &names) : names_(names) {}

  // What is in an object of `type` itself.
  void Content(clang::QualType type);

  // What is in an object that one of `type` points to.
  void Pointee(clang::QualType type);

  std::string Text() const;

  // The records that are in the object itself.
  std::vector<std::string> Values() const;

 private:
  // What is in an object of a library, or of C's.
  void Inside(const clang::CXXRecordDecl &record);

  // What is in the type arguments of a library's type, or behind them if it has
  // pointers to such: what it holds, and a comparison or a deleter of ours.
  void Arguments(const clang::CXXRecordDecl &record, bool points);
  void Argument(const clang::TemplateArgument &argument, bool points);

  // How the library's container does its work, and no part of what it holds.
  static bool IsPolicy(clang::QualType type);

  void Is(llvm::StringRef kind) { Word("is", kind.str()); }
  void Word(llvm::StringRef kind, const std::string &name);

  Names &names_;
  bool behind_ = false;  // a pointer leads to what is looked at
  llvm::DenseSet<std::pair<const clang::Decl *, unsigned>> seen_;
  std::vector<std::string> words_;  // each a kind and a name
};

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TIDY_PLUGIN_SHARED_STATE_TYPES_H_
