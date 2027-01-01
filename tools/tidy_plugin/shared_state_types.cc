// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/tidy_plugin/shared_state_types.h"

#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "clang/AST/ASTContext.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/PrettyPrinter.h"
#include "clang/AST/TemplateBase.h"
#include "clang/AST/Type.h"
#include "clang/AST/TypeBase.h"
#include "clang/Basic/OperatorKinds.h"
#include "clang/Basic/SourceLocation.h"
#include "clang/Basic/SourceManager.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/STLForwardCompat.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/raw_ostream.h"

namespace bedrock {

using ::clang::dyn_cast;
using ::clang::QualType;

Library LibraryKind(llvm::StringRef name) {
  return llvm::StringSwitch<Library>(name)
      .Cases({"std::mutex", "std::shared_mutex", "std::recursive_mutex"},
             Library::kLock)
      .Cases({"std::condition_variable", "std::once_flag"}, Library::kLock)
      .Cases({"absl::Mutex", "absl::CondVar", "absl::once_flag"},
             Library::kLock)
      // Of LOG_EVERY_N, LOG_FIRST_N and VLOG: atomics, whose values only say
      // whether a line goes to the log.
      .Cases({"absl::log_internal::LogEveryNState",
              "absl::log_internal::LogFirstNState",
              "absl::log_internal::LogEveryPow2State",
              "absl::log_internal::LogEveryNSecState",
              "absl::log_internal::VLogSite"},
             Library::kLock)
      .Cases({"std::atomic", "std::atomic_flag", "absl::Notification"},
             Library::kAtomic)
      .Cases({"absl::BlockingCounter", "absl::flags_internal::Flag"},
             Library::kAtomic)
      .Cases({"std::basic_string", "std::vector", "std::deque", "std::list"},
             Library::kValue)
      .Cases({"std::map", "std::set", "std::multimap", "std::multiset"},
             Library::kValue)
      .Cases({"std::unordered_map", "std::unordered_set", "std::array"},
             Library::kValue)
      .Cases({"std::pair", "std::tuple", "std::optional", "std::variant"},
             Library::kValue)
      .Cases({"std::bitset", "std::monostate", "std::priority_queue"},
             Library::kValue)
      .Cases({"std::chrono::duration", "std::chrono::time_point"},
             Library::kValue)
      .Cases({"absl::flat_hash_map", "absl::flat_hash_set"}, Library::kValue)
      .Cases({"absl::node_hash_map", "absl::node_hash_set"}, Library::kValue)
      .Cases({"absl::btree_map", "absl::btree_set"}, Library::kValue)
      .Cases({"absl::btree_multimap", "absl::btree_multiset"}, Library::kValue)
      .Cases({"absl::InlinedVector", "absl::FixedArray"}, Library::kValue)
      .Cases({"absl::Time", "absl::Duration", "absl::Status", "absl::Cord"},
             Library::kValue)
      .Cases({"absl::StatusOr", "absl::NoDestructor", "absl::uint128"},
             Library::kValue)
      .Cases({"std::unique_ptr", "std::shared_ptr"}, Library::kOwner)
      .Cases({"std::basic_string_view", "std::span", "absl::Span"},
             Library::kView)
      .Cases({"std::reference_wrapper", "absl::optional_ref"}, Library::kView)
      .Cases({"std::function", "absl::AnyInvocable", "absl::FunctionRef"},
             Library::kCallable)
      .Case("std::move_only_function", Library::kCallable)
      .Default(Library::kUnknown);
}

bool IsAccessor(const clang::FunctionDecl &method) {
  if (method.isOverloadedOperator()) {
    return method.getOverloadedOperator() == clang::OO_Star ||
           method.getOverloadedOperator() == clang::OO_Arrow ||
           method.getOverloadedOperator() == clang::OO_Subscript;
  }
  return llvm::StringSwitch<bool>(method.getNameAsString())
      .Cases({"value", "at", "front", "back", "data", "get"}, true)
      .Default(false);
}

bool MakesElement(const clang::CXXMethodDecl &method) {
  return method.getOverloadedOperator() == clang::OO_Subscript &&
         method.getParent()->getName().contains("map");
}

bool InLibrary(const clang::Decl &decl) {
  const clang::DeclContext *context = decl.getDeclContext();
  const clang::NamespaceDecl *outermost = nullptr;
  for (; context != nullptr; context = context->getParent()) {
    if (const auto *space = dyn_cast<clang::NamespaceDecl>(context)) {
      outermost = space;
    }
  }
  return outermost != nullptr &&
         (outermost->getName() == "std" || outermost->getName() == "absl");
}

bool IsOfC(const clang::CXXRecordDecl &record) {
  return record.getDeclContext()->getRedeclContext()->isTranslationUnit() &&
         record.hasDefinition() && record.isCLike();
}

const clang::CXXRecordDecl *_Nullable Opened(QualType type) {
  const clang::CXXRecordDecl *record =
      type.getNonReferenceType()->getAsCXXRecordDecl();
  bool opens = record != nullptr && !InLibrary(*record) && !IsOfC(*record);
  return opens ? record : nullptr;
}

bool HasFacts(const clang::FieldDecl &field) {
  const auto &record = llvm::cast<clang::CXXRecordDecl>(*field.getParent());
  return !InLibrary(record) && !IsOfC(record);
}

Library KindOf(QualType type) {
  while (const clang::ArrayType *array = type->getAsArrayTypeUnsafe()) {
    type = array->getElementType();
  }
  if (type->isAtomicType()) return Library::kAtomic;
  const clang::CXXRecordDecl *record = type->getAsCXXRecordDecl();
  if (record == nullptr || !InLibrary(*record)) return Library::kUnknown;
  return LibraryKind(record->getQualifiedNameAsString());
}

std::string Facts::Text() const {
  std::vector<llvm::StringRef> lines;
  for (const auto &line : lines_) lines.push_back(line.getKey());
  llvm::sort(lines);
  return llvm::join(lines, "\n") + "\nend\t" + llvm::utostr(lines.size()) +
         "\n";
}

Names::Names(const clang::ASTContext &context)
    : context_(context),
      mangler_(const_cast<clang::ASTContext &>(context)),
      policy_(context.getPrintingPolicy()) {
  // If it fails, no path begins with what this has.
  std::error_code error = llvm::sys::fs::current_path(directory_);
  static_cast<void>(error);
  directory_ += '/';
  policy_.SuppressTagKeyword = true;
  policy_.PrintAsCanonical = true;
  policy_.AnonymousTagNameStyle =
      llvm::to_underlying(clang::PrintingPolicy::AnonymousTagMode::Plain);
}

std::string Names::Record(const clang::CXXRecordDecl &record) {
  if (record.isLambda()) return "a lambda at " + Place(record.getLocation());
  std::string name =
      QualType(context_.getCanonicalTagType(&record)).getAsString(policy_);
  return name + Where(record);
}

std::string Names::Field(const clang::FieldDecl &field) {
  std::string name = field.getName().str();
  if (name.empty()) name = "(" + llvm::utostr(field.getFieldIndex()) + ")";
  return Record(*llvm::cast<clang::CXXRecordDecl>(field.getParent())) +
         "::" + name;
}

std::string Names::Variable(const clang::VarDecl &variable) {
  const auto *function =
      dyn_cast<clang::FunctionDecl>(variable.getDeclContext());
  if (function != nullptr) {
    return function->getQualifiedNameAsString() +
           "()::" + variable.getName().str() + Where(*function);
  }
  std::string name;
  llvm::raw_string_ostream out(name);
  variable.printQualifiedName(out, policy_);
  return name + Where(variable);
}

std::string Names::Symbol(const clang::VarDecl &variable) {
  return mangler_.getName(&variable);
}

std::string Names::Function(const clang::FunctionDecl &function) {
  const clang::FunctionDecl *first = function.getCanonicalDecl();
  auto [found, added] = functions_.try_emplace(first);
  if (added) {
    found->second = mangler_.getName(first) + Where(*first);
  }
  return functions_.lookup(first);
}

std::string Names::Place(clang::SourceLocation location) const {
  const clang::SourceManager &sources = context_.getSourceManager();
  clang::SourceLocation written = sources.getExpansionLoc(location);
  return (File(written) + ":" +
          llvm::utostr(sources.getSpellingLineNumber(written)) + ":" +
          llvm::utostr(sources.getSpellingColumnNumber(written)))
      .str();
}

std::string Names::Where(const clang::NamedDecl &decl) const {
  if (decl.isExternallyVisible()) return "";
  return "@" + File(decl.getLocation()).str();
}

llvm::StringRef Names::File(clang::SourceLocation location) const {
  const clang::SourceManager &sources = context_.getSourceManager();
  llvm::StringRef file = sources.getFilename(sources.getExpansionLoc(location));
  file.consume_front(directory_);
  file.consume_front("./");
  return file;
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as the type is written, and
// into a struct of C's or of a library once.
void TypeParts::Content(QualType type) {
  type = type.getCanonicalType();
  while (const clang::ArrayType *array = type->getAsArrayTypeUnsafe()) {
    type = array->getElementType();
  }
  const clang::CXXRecordDecl *record = type->getAsCXXRecordDecl();
  if (type->isPointerOrReferenceType()) {
    Pointee(type->getPointeeType());
  } else if (const auto *atomic = type->getAs<clang::AtomicType>()) {
    Content(atomic->getValueType());
  } else if (Opened(type) != nullptr) {
    Word(behind_ ? "pointee" : "value", names_.Record(*record));
  } else if (record != nullptr) {
    Inside(*record);
  } else if (!type->isScalarType()) {
    Is("opaque");
  }
}

void TypeParts::Inside(const clang::CXXRecordDecl &record) {
  if (record.getName() == "_IO_FILE") return;  // libc's own, inside
  // A struct of C's may have a pointer to its own kind.
  if (!seen_.insert({record.getCanonicalDecl(), behind_}).second) return;
  if (!InLibrary(record)) {
    for (const clang::FieldDecl *field : record.fields()) {
      Content(field->getType());
    }
    return;
  }
  switch (LibraryKind(record.getQualifiedNameAsString())) {
    case Library::kUnknown:
      Is("opaque");
      break;
    case Library::kCallable:
      Is("callable");
      break;
    case Library::kLock:
    case Library::kAtomic:
    case Library::kValue:
      Arguments(record, /*points=*/false);
      break;
    case Library::kOwner:
    case Library::kView:
      Arguments(record, /*points=*/true);
      break;
  }
}

void TypeParts::Pointee(QualType type) {
  type = type.getCanonicalType();
  if (type->isFunctionType()) return;
  if (type->isVoidType()) {
    Is("void");
    return;
  }
  // No field of a type of ours has the verdict on it, if it needs one.
  bool has_value = KindOf(type) != Library::kLock;
  if (Opened(type) == nullptr && has_value) Is("pointer");
  bool was_behind = std::exchange(behind_, true);
  Content(type);
  behind_ = was_behind;
}

void TypeParts::Arguments(const clang::CXXRecordDecl &record, bool points) {
  const auto *of = dyn_cast<clang::ClassTemplateSpecializationDecl>(&record);
  if (of == nullptr) return;
  for (const clang::TemplateArgument &argument :
       of->getTemplateArgs().asArray()) {
    Argument(argument, points);
  }
}

void TypeParts::Argument(const clang::TemplateArgument &argument, bool points) {
  if (argument.getKind() == clang::TemplateArgument::Pack) {
    for (const clang::TemplateArgument &inner : argument.pack_elements()) {
      Argument(inner, points);
    }
    return;
  }
  if (argument.getKind() != clang::TemplateArgument::Type) return;
  QualType type = argument.getAsType();
  if (IsPolicy(type)) return;
  if (points) {
    Pointee(type);
  } else {
    Content(type);
  }
}
// NOLINTEND(misc-no-recursion)

std::string TypeParts::Text() const { return llvm::join(words_, "\t"); }

std::vector<std::string> TypeParts::Values() const {
  std::vector<std::string> values;
  for (llvm::StringRef word : words_) {
    if (word.consume_front("value\t")) values.push_back(word.str());
  }
  return values;
}

bool TypeParts::IsPolicy(QualType type) {
  const clang::CXXRecordDecl *record = type->getAsCXXRecordDecl();
  if (record == nullptr || !InLibrary(*record)) return false;
  return llvm::StringSwitch<bool>(record->getName())
      .Cases({"less", "greater", "hash", "equal_to", "allocator"}, true)
      .Cases({"char_traits", "default_delete", "ratio", "Hash"}, true)
      .Cases({"StringHash", "StringEq", "StringHashEq", "Eq", "HashEq"}, true)
      .Cases({"BasicStringHash", "BasicStringEq"}, true)
      .Cases({"StringBtreeDefaultLess", "StringBtreeDefaultGreater"}, true)
      .Cases({"steady_clock", "system_clock"}, true)
      .Default(false);
}

void TypeParts::Word(llvm::StringRef kind, const std::string &name) {
  std::string word = (kind + "\t" + name).str();
  if (!llvm::is_contained(words_, word)) words_.push_back(word);
}

}  // namespace bedrock
