// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_SINK_ADDRESSES_ADDRESS_CHECK_H_
#define BEDROCK_TOOLS_SINK_ADDRESSES_ADDRESS_CHECK_H_

#include <cstddef>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/Instruction.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Metadata.h"
#include "llvm/IR/Type.h"
#include "llvm/IR/Value.h"

namespace bedrock {

// Whether `value` is an address and a constant number of bytes. Such an
// instruction only calculates, and gives the same wherever it stands: "in
// bounds" is said of an object that may have ended, too (LLVM's language
// reference, getelementptr). So no program can see where it stands or how often
// it is there.
bool IsConstantOffset(const llvm::Value &value);

// Proves that what a pass did to a function changed nothing but where constant
// offsets are calculated. It knows nothing of the pass.
//
//   const AddressCheck check(function);
//   ... change `function` ...
//   std::string difference = check.Difference(function);
//
// It compares all other instructions, in order. Each has to be what it was, and
// so has each operand. An operand that is a constant offset is written out for
// this: what it starts from, and each step to it.
class AddressCheck {
 public:
  explicit AddressCheck(const llvm::Function &function);

  // Each by its kind.
  using Metadata = llvm::SmallVector<std::pair<unsigned, llvm::MDNode *>>;

  // The first difference, or nothing if there is none.
  std::string Difference(const llvm::Function &function) const;

  // For a function without a Difference: whether each constant offset is where
  // it was, too, so that what LLVM knows of the function still holds.
  bool IsUntouched(const llvm::Function &function) const;

 private:
  // The type that is indexed, the flags and the indices of one constant offset.
  // LLVM has each type and each constant once.
  using Step = std::tuple<const llvm::Type *_Nonnull, unsigned,
                          std::vector<const llvm::Value *_Nonnull>>;

  // Blocks and instructions have numbers: an address may be that of another one
  // by now.
  using Numbers = llvm::DenseMap<const llvm::Value *_Nonnull, size_t>;

  // What an operand starts from, by its number, or by its address if it is from
  // outside of the body, and the steps from there, the last one first.
  using Operand =
      std::tuple<size_t, const llvm::Value *_Nullable, std::vector<Step>>;

  struct DeleteValue {
    void operator()(llvm::Instruction *_Nonnull instruction) const;
  };

  // An instruction as it was. In the copy nothing stands for an operand, and it
  // has no metadata, so that neither LLVM nor the pass finds it by these.
  struct Kept {
    _Nullable std::unique_ptr<llvm::Instruction, DeleteValue> copy;
    std::vector<Operand> operands;
    Metadata metadata;
  };

  static Numbers NumbersOf(const llvm::Function &function);
  static std::vector<Operand> OperandsOf(const llvm::Instruction &instruction,
                                         const Numbers &numbers);

  // In place of each block that a copy names.
  _Nonnull std::unique_ptr<llvm::BasicBlock> any_block_;
  std::vector<Kept> kept_;
  std::vector<const llvm::Value *_Nonnull> all_;
};

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SINK_ADDRESSES_ADDRESS_CHECK_H_
