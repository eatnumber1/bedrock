// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_TIDY_PLUGIN_TYPES_WITHIN_H_
#define BEDROCK_TOOLS_TIDY_PLUGIN_TYPES_WITHIN_H_

#include "clang/AST/DeclCXX.h"
#include "clang/AST/TemplateBase.h"
#include "clang/AST/Type.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/SmallPtrSet.h"

namespace bedrock {

// Looks for classes of one kind in types: the class itself, its bases, the
// elements of an array, and a template's arguments, which are the one way to
// see into a vector.
class TypesWithin {
 public:
  enum class Kind {
    kSought,
    kOther,
    kClosed,  // nothing in it counts
  };

  TypesWithin() = default;
  TypesWithin(const TypesWithin &) = delete;
  TypesWithin &operator=(const TypesWithin &) = delete;
  TypesWithin(TypesWithin &&) = delete;
  TypesWithin &operator=(TypesWithin &&) = delete;
  virtual ~TypesWithin();

  bool IsIn(clang::QualType type);

 private:
  // Of a class, which has its definition if there is one.
  virtual Kind KindOf(const clang::CXXRecordDecl &record) const = 0;

  // A class may be an argument of its own base: these were asked about.
  using Seen = llvm::SmallPtrSetImpl<const clang::CXXRecordDecl *>;

  bool Search(clang::QualType type, Seen &seen);
  bool Search(llvm::ArrayRef<clang::TemplateArgument> arguments, Seen &seen);

  // Those asked about before, with all that was looked at for them.
  llvm::DenseSet<const clang::CXXRecordDecl *> without_;
};

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TIDY_PLUGIN_TYPES_WITHIN_H_
