// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The plugin that clang and lld load. It runs SinkAddresses on each function
// after all of LLVM's own passes, and has AddressCheck prove each run: a
// difference ends the compiler.
#include <string>

#include "llvm/ADT/Twine.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/Config/llvm-config.h"
#include "llvm/IR/Analysis.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Pass.h"
#include "llvm/Passes/OptimizationLevel.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/ErrorHandling.h"
#include "tools/sink_addresses/address_check.h"
#include "tools/sink_addresses/sink_addresses.h"

namespace bedrock {
namespace {

class SinkAddressesPass : public llvm::PassInfoMixin<SinkAddressesPass> {
 public:
  static llvm::PreservedAnalyses run(llvm::Function &function,
                                     llvm::FunctionAnalysisManager &analyses) {
    AddressCheck check(function);
    bool changed = SinkAddresses(
        function, analyses.getResult<llvm::LoopAnalysis>(function));
    std::string difference = check.Difference(function);
    if (!changed && difference.empty() && !check.IsUntouched(function)) {
      difference = "the pass said that it changes nothing";
    }
    if (!difference.empty()) {
      llvm::report_fatal_error("SinkAddresses changed what " +
                               function.getName() +
                               " does: " + llvm::Twine(difference));
    }
    if (!changed) return llvm::PreservedAnalyses::all();
    llvm::PreservedAnalyses preserved;
    preserved.preserveSet<llvm::CFGAnalyses>();
    return preserved;
  }
};

// For ThinLTO, where the code of a module is made and not before: the passes of
// the first step would only take the work back.
void Register(llvm::PassBuilder &builder) {
  builder.registerOptimizerLastEPCallback([](llvm::ModulePassManager &passes,
                                             llvm::OptimizationLevel level,
                                             llvm::ThinOrFullLTOPhase phase) {
    if (level == llvm::OptimizationLevel::O0 ||
        phase == llvm::ThinOrFullLTOPhase::ThinLTOPreLink ||
        phase == llvm::ThinOrFullLTOPhase::FullLTOPreLink) {
      return;
    }
    passes.addPass(
        llvm::createModuleToFunctionPassAdaptor(SinkAddressesPass()));
  });
}

}  // namespace
}  // namespace bedrock

extern "C" LLVM_ATTRIBUTE_WEAK llvm::PassPluginLibraryInfo
llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "SinkAddresses", LLVM_VERSION_STRING,
          bedrock::Register};
}
