// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/sink_addresses/sink_addresses.h"

#include <utility>
#include <vector>

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/iterator_range.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/CFG.h"
#include "llvm/IR/Constant.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/InstrTypes.h"
#include "llvm/IR/Instruction.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/Use.h"
#include "llvm/Support/Casting.h"
#include "llvm/Transforms/Utils/Local.h"
#include "tools/sink_addresses/address_check.h"

namespace bedrock {
namespace {

// Most intrinsics are no call in the end.
bool IsCall(const llvm::Instruction &instruction) {
  const auto *call = llvm::dyn_cast<llvm::CallBase>(&instruction);
  return call != nullptr && !llvm::isa<llvm::IntrinsicInst>(call) &&
         !call->isInlineAsm();
}

// Whether the use is a read from the address, or a write to it.
bool IsAccess(const llvm::Use &use) {
  return use.get() == llvm::getLoadStorePointerOperand(use.getUser());
}

// The instruction that a use has to be calculated before.
llvm::Instruction &PlaceOf(const llvm::Use &use) {
  if (auto *phi = llvm::dyn_cast<llvm::PHINode>(use.getUser())) {
    return *phi->getIncomingBlock(use)->getTerminator();
  }
  return *llvm::cast<llvm::Instruction>(use.getUser());
}

// The places that a call lies before, on some way from `start` that does not
// come to the block of `start` again.
class AfterCall {
 public:
  explicit AfterCall(const llvm::Instruction &start) : start_(start) {
    const llvm::BasicBlock *home = start.getParent();
    std::vector<std::pair<const llvm::BasicBlock *, bool>> ways;
    auto leave = [&](const llvm::BasicBlock *_Nonnull block, bool called) {
      for (const llvm::BasicBlock *next : llvm::successors(block)) {
        if (next != home) ways.emplace_back(next, called);
      }
    };
    leave(home, llvm::any_of(llvm::make_range(start.getIterator(), home->end()),
                             IsCall));
    while (!ways.empty()) {
      auto [block, called] = ways.back();
      ways.pop_back();
      auto [seen, first] = after_call_.try_emplace(block, called);
      if (!first && (seen->second || !called)) continue;
      seen->second = called;
      leave(block, called || llvm::any_of(*block, IsCall));
    }
  }

  bool operator()(const llvm::Instruction &place) const {
    const llvm::BasicBlock *block = place.getParent();
    if (block == start_.getParent()) {
      return start_.comesBefore(&place) &&
             llvm::any_of(
                 llvm::make_range(start_.getIterator(), place.getIterator()),
                 IsCall);
    }
    auto way = after_call_.find(block);
    if (way == after_call_.end()) return false;
    return way->second ||
           llvm::any_of(llvm::make_range(block->begin(), place.getIterator()),
                        IsCall);
  }

 private:
  const llvm::Instruction &start_;
  // The blocks that a way comes to, and whether one has a call.
  llvm::DenseMap<const llvm::BasicBlock *, bool> after_call_;
};

// Whether the use can't have an address of its own, or that would be calculated
// more often than now.
bool IsCostly(const llvm::Use &use, unsigned depth,
              const llvm::LoopInfo &loops) {
  const llvm::Instruction &place = PlaceOf(use);
  const auto *phi = llvm::dyn_cast<llvm::PHINode>(use.getUser());
  // Two ways from one block have to have the same value.
  if (phi != nullptr && llvm::count(phi->blocks(), place.getParent()) > 1) {
    return true;
  }
  // A call costs more.
  if (IsCall(*llvm::cast<llvm::Instruction>(use.getUser()))) return false;
  return loops.getLoopDepth(place.getParent()) > depth;
}

// Whether something else uses what the address is calculated from after a call,
// so that it is held over that call in any case.
bool HasHeldBase(const llvm::GetElementPtrInst &address,
                 const AfterCall &after_call) {
  const llvm::Value &base = *address.getPointerOperand();
  return llvm::any_of(base.uses(), [&](const llvm::Use &use) {
    const auto *user = llvm::cast<llvm::Instruction>(use.getUser());
    if (user == &address) return false;
    if (!IsConstantOffset(*user)) return after_call(PlaceOf(use));
    return llvm::any_of(user->uses(), [&](const llvm::Use &next) {
      return after_call(PlaceOf(next));
    });
  });
}

// The uses that get an address of their own.
llvm::SmallVector<llvm::Use *> UsesToMove(llvm::GetElementPtrInst &address,
                                          const llvm::LoopInfo &loops) {
  const llvm::BasicBlock *home = address.getParent();
  unsigned depth = loops.getLoopDepth(home);
  llvm::SmallVector<llvm::Use *> uses;
  for (llvm::Use &use : address.uses()) {
    if (!IsAccess(use)) uses.push_back(&use);
  }
  if (uses.empty()) return uses;
  AfterCall after_call(address);
  auto is_far = [&](const llvm::Use *_Nonnull use) {
    return after_call(PlaceOf(*use));
  };
  bool over_a_call = llvm::any_of(uses, is_far);
  // A loop keeps its own steps, unless it has a call.
  bool moves_near = depth == 0 || over_a_call;
  llvm::erase_if(uses, [&](const llvm::Use *_Nonnull use) {
    return !is_far(use) && (!moves_near || PlaceOf(*use).getParent() == home);
  });
  // It would be calculated more often, or twice and held all the same.
  if (llvm::any_of(uses, [&](const llvm::Use *_Nonnull use) {
        return IsCostly(*use, depth, loops);
      })) {
    uses.clear();
  }
  // Nor is a register saved if the address stays and alone needs its base.
  if (over_a_call && uses.size() < address.getNumUses() &&
      !HasHeldBase(address, after_call)) {
    uses.clear();
  }
  return uses;
}

}  // namespace

bool SinkAddresses(llvm::Function &function, const llvm::LoopInfo &loops) {
  if (llvm::none_of(llvm::instructions(function), IsCall)) return false;
  std::vector<llvm::GetElementPtrInst *> addresses;
  for (llvm::BasicBlock &block : function) {
    for (llvm::Instruction &instruction : block) {
      if (!IsConstantOffset(instruction)) continue;
      auto &address = llvm::cast<llvm::GetElementPtrInst>(instruction);
      if (!llvm::isa<llvm::Constant, llvm::AllocaInst>(
              address.getPointerOperand())) {
        addresses.push_back(&address);
      }
    }
  }
  bool changed = false;
  for (llvm::GetElementPtrInst *address : addresses) {
    for (llvm::Use *use : UsesToMove(*address, loops)) {
      llvm::Instruction *own = address->clone();
      own->insertBefore(PlaceOf(*use).getIterator());
      use->set(own);
      changed = true;
    }
    if (!address->use_empty()) continue;
    changed = true;
    llvm::salvageDebugInfo(*address);
    address->eraseFromParent();
  }
  return changed;
}

}  // namespace bedrock
