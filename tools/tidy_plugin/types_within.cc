// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/tidy_plugin/types_within.h"

#include "clang/AST/DeclCXX.h"
#include "clang/AST/DeclTemplate.h"
#include "clang/AST/TemplateBase.h"
#include "clang/AST/Type.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/Support/Casting.h"

namespace bedrock {

using ::clang::QualType;
using ::clang::TemplateArgument;

TypesWithin::~TypesWithin() = default;

bool TypesWithin::IsIn(QualType type) {
  // How many fit without an allocation.
  constexpr unsigned kOnStack = 8;
  llvm::SmallPtrSet<const clang::CXXRecordDecl *, kOnStack> seen;
  if (Search(type, seen)) return true;
  without_.insert(seen.begin(), seen.end());
  return false;
}

// NOLINTBEGIN(misc-no-recursion): a type is made of types, each asked once.
bool TypesWithin::Search(QualType type, Seen &seen) {
  while (const clang::ArrayType *array = type->getAsArrayTypeUnsafe()) {
    type = array->getElementType();
  }
  const clang::CXXRecordDecl *record = type->getAsCXXRecordDecl();
  if (record == nullptr) return false;
  if (record->hasDefinition()) record = record->getDefinition();
  if (without_.contains(record) || !seen.insert(record).second) return false;
  Kind kind = KindOf(*record);
  if (kind != Kind::kOther) return kind == Kind::kSought;
  if (record->hasDefinition()) {
    for (const clang::CXXBaseSpecifier &base : record->bases()) {
      if (Search(base.getType(), seen)) return true;
    }
  }
  const auto *made =
      llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(record);
  return made != nullptr && Search(made->getTemplateArgs().asArray(), seen);
}

bool TypesWithin::Search(llvm::ArrayRef<TemplateArgument> arguments,
                         Seen &seen) {
  for (const TemplateArgument &argument : arguments) {
    bool found = false;
    if (argument.getKind() == TemplateArgument::Pack) {
      found = Search(argument.getPackAsArray(), seen);
    } else if (argument.getKind() == TemplateArgument::Type) {
      found = Search(argument.getAsType(), seen);
    }
    if (found) return true;
  }
  return false;
}
// NOLINTEND(misc-no-recursion)

}  // namespace bedrock
