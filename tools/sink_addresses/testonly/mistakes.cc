// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// In place of sink_addresses.cc: makes the mistake that the function is named
// after, and with `unsaid_` before it also says that it changed nothing.
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/InstrTypes.h"
#include "llvm/IR/Instruction.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Type.h"
#include "llvm/IR/Use.h"
#include "llvm/IR/Value.h"
#include "llvm/Support/Casting.h"
#include "tools/sink_addresses/sink_addresses.h"

namespace bedrock {
namespace {

// The first instruction of this class.
template <typename T>
T &First(llvm::Function &function) {
  return *llvm::cast<T>(&*llvm::find_if(
      llvm::instructions(function),
      [](const llvm::Instruction &any) { return llvm::isa<T>(any); }));
}

// Makes the mistake in an address, if there is one of that name.
bool MakeInAddress(llvm::StringRef mistake, llvm::Function &f) {
  using llvm::GetElementPtrInst;
  using llvm::Instruction;
  if (mistake == "none") {
    auto &address = First<GetElementPtrInst>(f);
    llvm::Use &use = *address.use_begin();
    Instruction *own = address.clone();
    own->insertBefore(llvm::cast<Instruction>(use.getUser())->getIterator());
    use.set(own);
  } else if (mistake == "another_number_of_bytes") {
    auto &address = First<GetElementPtrInst>(f);
    address.setOperand(
        1, llvm::ConstantInt::get(address.getOperand(1)->getType(), 1));
  } else if (mistake == "another_base") {
    First<GetElementPtrInst>(f).setOperand(0, f.getArg(1));
  } else if (mistake == "another_type") {
    First<GetElementPtrInst>(f).setSourceElementType(
        llvm::Type::getInt16Ty(f.getContext()));
  } else if (mistake == "another_promise") {
    First<GetElementPtrInst>(f).setIsInBounds(true);
  } else if (mistake == "no_step") {
    auto &address = First<GetElementPtrInst>(f);
    address.replaceAllUsesWith(address.getPointerOperand());
  } else if (mistake == "calculated_too_late") {
    auto &address = First<GetElementPtrInst>(f);
    address.moveBefore(address.getParent()->getTerminator()->getIterator());
  } else {
    return false;
  }
  return true;
}

// Makes the mistake in what is no address, if there is one of that name.
bool MakeElsewhere(llvm::StringRef mistake, llvm::Function &f) {
  using llvm::BasicBlock;
  using llvm::CallInst;
  if (mistake == "a_call_less") {
    First<CallInst>(f).eraseFromParent();
  } else if (mistake == "a_call_twice") {
    auto &call = First<CallInst>(f);
    call.clone()->insertBefore(call.getIterator());
  } else if (mistake == "another_order") {
    auto &store = First<llvm::StoreInst>(f);
    store.moveBefore(First<CallInst>(f).getIterator());
  } else if (mistake == "the_other_way") {
    First<llvm::CondBrInst>(f).swapSuccessors();
  } else if (mistake == "from_the_other_way") {
    auto &phi = First<llvm::PHINode>(f);
    BasicBlock *first = phi.getIncomingBlock(0);
    phi.setIncomingBlock(0, phi.getIncomingBlock(1));
    phi.setIncomingBlock(1, first);
  } else if (mistake == "another_argument") {
    First<CallInst>(f).setArgOperand(0, f.getArg(1));
  } else if (mistake == "another_overflow") {
    First<llvm::BinaryOperator>(f).setHasNoSignedWrap(true);
  } else if (mistake == "another_access") {
    First<llvm::StoreInst>(f).setVolatile(true);
  } else if (mistake == "without_what_is_known") {
    First<CallInst>(f).setMetadata("known", nullptr);
  } else {
    return false;
  }
  return true;
}

// Makes the mistake in what an instruction has beside its operands, if there is
// one of that name.
bool MakeBesideOperands(llvm::StringRef mistake, llvm::Function &f) {
  using llvm::CallInst;
  if (mistake == "another_case") {
    First<llvm::SwitchInst>(f).case_begin()->setValue(
        llvm::ConstantInt::get(llvm::Type::getInt32Ty(f.getContext()), 0));
  } else if (mistake == "another_rounding") {
    First<llvm::FPBinaryOperator>(f).setHasAllowReassoc(true);
  } else if (mistake == "another_kind_of_tail") {
    First<CallInst>(f).setTailCallKind(CallInst::TCK_None);
  } else if (mistake == "a_variable_for_arguments") {
    First<llvm::AllocaInst>(f).setUsedWithInAlloca(true);
  } else if (mistake == "a_variable_for_errors") {
    First<llvm::AllocaInst>(f).setSwiftError(true);
  } else if (mistake == "no_cleanup") {
    First<llvm::LandingPadInst>(f).setCleanup(false);
  } else if (mistake == "another_kind_of_call") {
    auto &call = First<CallInst>(f);
    call.mutateFunctionType(llvm::FunctionType::get(
        call.getType(), call.getFunctionType()->params(),
        /*isVarArg=*/true));
  } else {
    return false;
  }
  return true;
}

}  // namespace

bool SinkAddresses(llvm::Function &function, const llvm::LoopInfo & /*loops*/) {
  llvm::StringRef mistake = function.getName();
  bool says_it = !mistake.consume_front("unsaid_");
  bool changed =
      MakeInAddress(mistake, function) || MakeElsewhere(mistake, function) ||
      MakeBesideOperands(mistake, function);
  return changed && says_it;
}

}  // namespace bedrock
