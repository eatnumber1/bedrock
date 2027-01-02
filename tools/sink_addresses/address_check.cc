// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/sink_addresses/address_check.h"

#include <string>
#include <utility>
#include <vector>

#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/InstrTypes.h"
#include "llvm/IR/Instruction.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Metadata.h"
#include "llvm/IR/Type.h"
#include "llvm/IR/Use.h"
#include "llvm/IR/Value.h"
#include "llvm/IR/Verifier.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/raw_ostream.h"

namespace bedrock {
namespace {

AddressCheck::Metadata MetadataOf(const llvm::Instruction &instruction) {
  AddressCheck::Metadata all;
  instruction.getAllMetadata(all);
  return all;
}

// What isSameOperationAs leaves out of these classes, and is no operand.
bool SameKind(const llvm::Instruction &before, const llvm::Instruction &now) {
  if (const auto *call = llvm::dyn_cast<llvm::CallInst>(&before);
      call != nullptr && call->getTailCallKind() !=
                             llvm::cast<llvm::CallInst>(now).getTailCallKind()) {
    return false;
  }
  if (const auto *call = llvm::dyn_cast<llvm::CallBase>(&before)) {
    return call->getFunctionType() ==
           llvm::cast<llvm::CallBase>(now).getFunctionType();
  }
  if (const auto *variable = llvm::dyn_cast<llvm::AllocaInst>(&before)) {
    const auto &other = llvm::cast<llvm::AllocaInst>(now);
    return variable->isUsedWithInAlloca() == other.isUsedWithInAlloca() &&
           variable->isSwiftError() == other.isSwiftError();
  }
  if (const auto *pad = llvm::dyn_cast<llvm::LandingPadInst>(&before)) {
    return pad->isCleanup() ==
           llvm::cast<llvm::LandingPadInst>(now).isCleanup();
  }
  return true;
}

bool SameButForOperands(const llvm::Instruction &before,
                        const llvm::Instruction &now) {
  return before.isSameOperationAs(&now) && SameKind(before, now) &&
         before.getRawSubclassOptionalData() ==
             now.getRawSubclassOptionalData() &&
         before.getFastMathFlagsOrNone() == now.getFastMathFlagsOrNone();
}

std::string At(llvm::StringRef what, const llvm::Instruction &instruction) {
  std::string text;
  llvm::raw_string_ostream(text) << what << ":" << instruction;
  return text;
}

// Each block, and each instruction with its operands, by address.
std::vector<const llvm::Value *_Nonnull> AllOf(const llvm::Function &function) {
  std::vector<const llvm::Value *_Nonnull> all;
  for (const llvm::BasicBlock &block : function) {
    all.push_back(&block);
    for (const llvm::Instruction &instruction : block) {
      all.push_back(&instruction);
      for (const llvm::Use &operand : instruction.operands()) {
        all.push_back(operand.get());
      }
    }
  }
  return all;
}

// What stands for an operand in a copy.
llvm::Value &InPlaceOf(llvm::Value &operand, llvm::BasicBlock &any_block) {
  llvm::Type *type = operand.getType();
  if (type->isLabelTy()) return any_block;
  if (type->isTokenTy()) {
    return *llvm::ConstantTokenNone::get(type->getContext());
  }
  if (type->isMetadataTy()) return operand;
  return *llvm::PoisonValue::get(type);
}

}  // namespace

bool IsConstantOffset(const llvm::Value &value) {
  const auto *offset = llvm::dyn_cast<llvm::GetElementPtrInst>(&value);
  return offset != nullptr && offset->hasAllConstantIndices();
}

void AddressCheck::DeleteValue::operator()(
    llvm::Instruction *_Nonnull instruction) const {
  instruction->deleteValue();
}

AddressCheck::Numbers AddressCheck::NumbersOf(const llvm::Function &function) {
  Numbers numbers;
  for (const llvm::BasicBlock &block : function) {
    numbers.try_emplace(&block, numbers.size());
  }
  for (const llvm::BasicBlock &block : function) {
    for (const llvm::Instruction &instruction : block) {
      if (IsConstantOffset(instruction)) continue;
      numbers.try_emplace(&instruction, numbers.size());
    }
  }
  return numbers;
}

std::vector<AddressCheck::Operand> AddressCheck::OperandsOf(
    const llvm::Instruction &instruction, const Numbers &numbers) {
  std::vector<Operand> operands;
  auto add = [&](const llvm::Value *_Nonnull value) {
    std::vector<Step> steps;
    while (IsConstantOffset(*value)) {
      const auto &offset = *llvm::cast<llvm::GetElementPtrInst>(value);
      steps.emplace_back(offset.getSourceElementType(),
                         offset.getNoWrapFlags().getRaw(),
                         std::vector<const llvm::Value *>(offset.idx_begin(),
                                                          offset.idx_end()));
      value = offset.getPointerOperand();
    }
    auto number = numbers.find(value);
    bool outside = number == numbers.end();
    operands.emplace_back(outside ? 0 : number->second,
                          outside ? value : nullptr, std::move(steps));
  };
  for (const llvm::Use &operand : instruction.operands()) add(operand.get());
  if (const auto *phi = llvm::dyn_cast<llvm::PHINode>(&instruction)) {
    for (const llvm::BasicBlock *block : phi->blocks()) add(block);
  }
  return operands;
}

AddressCheck::AddressCheck(const llvm::Function &function)
    : any_block_(llvm::BasicBlock::Create(function.getContext())),
      all_(AllOf(function)) {
  Numbers numbers = NumbersOf(function);
  for (const llvm::BasicBlock &block : function) {
    for (const llvm::Instruction &instruction : block) {
      if (IsConstantOffset(instruction)) continue;
      Kept &kept = kept_.emplace_back();
      kept.copy.reset(instruction.clone());
      kept.operands = OperandsOf(instruction, numbers);
      kept.metadata = MetadataOf(instruction);
      // LLVM finds a store by its DIAssignID, too.
      for (auto [kind, node] : kept.metadata) {
        kept.copy->setMetadata(kind, nullptr);
      }
      for (llvm::Use &operand : kept.copy->operands()) {
        operand.set(&InPlaceOf(*operand, *any_block_));
      }
    }
  }
}

std::string AddressCheck::Difference(const llvm::Function &function) const {
  Numbers numbers = NumbersOf(function);
  if (numbers.size() - function.size() != kept_.size()) {
    return "another number of instructions";
  }
  // Each block ends with the only instruction that can end one. So the same
  // instructions are in the same blocks.
  auto before = kept_.begin();
  for (const llvm::BasicBlock &block : function) {
    for (const llvm::Instruction &now : block) {
      if (IsConstantOffset(now)) continue;
      if (!SameButForOperands(*before->copy, now) ||
          before->metadata != MetadataOf(now)) {
        return At("another instruction", now);
      }
      if (before->operands != OperandsOf(now, numbers)) {
        return At("another operand", now);
      }
      ++before;
    }
  }
  // That each address is calculated before it is used.
  std::string broken;
  llvm::raw_string_ostream out(broken);
  llvm::verifyFunction(function, &out);
  return broken;
}

bool AddressCheck::IsUntouched(const llvm::Function &function) const {
  return all_ == AllOf(function);
}

}  // namespace bedrock
