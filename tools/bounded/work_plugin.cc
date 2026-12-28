// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Writes down, for each function of an optimized module, how much work it does
// itself and what it calls how often, as LLVM's analyses can prove it. The
// pinned clang loads this as a plugin (bounded_work.bzl), and
// bounded_work.h reads the lines, which PrintWork describes.
//
// This file is compiled against LLVM's headers and its C++ library, so nothing
// of ours or of Abseil's can be linked in.
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "llvm/ADT/APInt.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/Twine.h"
#include "llvm/Analysis/CycleAnalysis.h"
#include "llvm/Analysis/LazyValueInfo.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/Analysis/ScalarEvolution.h"
#include "llvm/Analysis/ScalarEvolutionExpressions.h"
#include "llvm/Analysis/TypeMetadataUtils.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/CFG.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DebugInfoMetadata.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/GlobalVariable.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/IR/InstrTypes.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/Intrinsics.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Metadata.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Plugins/PassPlugin.h"
#include "llvm/Support/Casting.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/Format.h"
#include "llvm/Support/raw_ostream.h"

namespace bedrock {
namespace {

// chosen: the most rounds of one loop, and the most bytes of one copy, that
// count as a constant amount of work. A `for` over an int is no bound.
constexpr uint64_t kMostRounds = uint64_t{1} << 16;
// How many bytes a copy does in a step.
constexpr double kBytesAStep = 16;

std::string Line(const llvm::DILocation &at) {
  return (at.getFilename() + ":" + llvm::Twine(at.getLine())).str();
}

// The line of `instruction`, and if that is of a function in line, the line of
// the function that is compiled.
std::string PlaceOf(const llvm::Instruction &instruction) {
  const llvm::DILocation *at = instruction.getDebugLoc();
  if (at == nullptr) return "(no place)";
  const llvm::DILocation *outermost = at;
  while (outermost->getInlinedAt() != nullptr) {
    outermost = outermost->getInlinedAt();
  }
  if (outermost == at) return Line(*at);
  return Line(*at) + ", in line at " + Line(*outermost);
}

// The functions that a call through a pointer may lead to. The compiler has
// written the type of each virtual table and of each function whose address is
// taken into the module (-fwhole-program-vtables and
// -fexperimental-call-graph-section).
class Targets {
 public:
  using Functions = llvm::SmallVector<const llvm::Function *, 4>;

  explicit Targets(const llvm::Module &module) : module_(module) {
    for (const llvm::Function &function : module) {
      // The uses that LLVM makes for itself do not count, but a callback does.
      if (!function.hasAddressTaken(nullptr, false, true, true, true)) {
        continue;
      }
      llvm::SmallVector<llvm::MDNode *, 2> types;
      function.getMetadata("callgraph", types);
      for (const llvm::MDNode *type : types) {
        for (const llvm::MDOperand &operand : type->operands()) {
          if (const auto *name = llvm::dyn_cast<llvm::MDString>(operand)) {
            by_type_[name->getString()].push_back(&function);
          }
        }
      }
    }
    for (const llvm::GlobalVariable &table : module.globals()) {
      llvm::SmallVector<llvm::MDNode *, 4> types;
      table.getMetadata(llvm::LLVMContext::MD_type, types);
      for (const llvm::MDNode *type : types) {
        const auto *name = llvm::dyn_cast<llvm::MDString>(type->getOperand(1));
        if (name == nullptr) continue;
        const auto *start =
            llvm::mdconst::extract<llvm::ConstantInt>(type->getOperand(0));
        tables_[name->getString()].emplace_back(&table, start->getZExtValue());
      }
    }
  }

  // Nothing if the compiler did not say what the call may lead to.
  std::optional<Functions> Of(const llvm::CallBase &call,
                              const llvm::DominatorTree &dominators) const {
    if (std::optional<Functions> methods = Methods(call, dominators)) {
      return methods;
    }
    const llvm::MDNode *types = call.getMetadata("callee_type");
    if (types == nullptr) return std::nullopt;
    Functions found;
    for (const llvm::MDOperand &type : types->operands()) {
      const auto *node = llvm::cast<llvm::MDNode>(type);
      const auto *name = llvm::cast<llvm::MDString>(node->operands().back());
      auto functions = by_type_.find(name->getString());
      if (functions == by_type_.end()) continue;
      llvm::append_range(found, functions->second);
    }
    return found;
  }

 private:
  // The methods, if it is a virtual call: the compiler tests the type of a
  // table before each. Of several types the one with the fewest methods, since
  // each holds.
  std::optional<Functions> Methods(
      const llvm::CallBase &call, const llvm::DominatorTree &dominators) const {
    const auto *entry = llvm::dyn_cast<llvm::LoadInst>(call.getCalledOperand());
    if (entry == nullptr) return std::nullopt;
    llvm::APInt offset(64, 0);
    const llvm::Value *table =
        entry->getPointerOperand()->stripAndAccumulateConstantOffsets(
            module_.getDataLayout(), offset, true);
    std::optional<Functions> fewest;
    for (const llvm::User *user : table->users()) {
      const auto *test = llvm::dyn_cast<llvm::IntrinsicInst>(user);
      if (test == nullptr ||
          (test->getIntrinsicID() != llvm::Intrinsic::type_test &&
           test->getIntrinsicID() != llvm::Intrinsic::public_type_test) ||
          !dominators.dominates(test, &call)) {
        continue;
      }
      const auto *type =
          llvm::cast<llvm::MetadataAsValue>(test->getArgOperand(1));
      // A type of a file alone has no name.
      const auto *name = llvm::dyn_cast<llvm::MDString>(type->getMetadata());
      if (name == nullptr) continue;
      std::optional<Functions> methods =
          MethodsOf(name->getString(), offset.getZExtValue());
      if (!methods.has_value()) continue;
      if (!fewest.has_value() || methods->size() < fewest->size()) {
        fewest = std::move(methods);
      }
    }
    return fewest;
  }

  // Nothing if one of them can't be known.
  std::optional<Functions> MethodsOf(llvm::StringRef type,
                                     uint64_t offset) const {
    if (IsOfTheLibrary(type)) return std::nullopt;
    Functions methods;
    auto tables = tables_.find(type);
    if (tables == tables_.end()) return methods;
    for (const auto &[table, start] : tables->second) {
      if (IsOnlyABase(table->getName())) continue;
      if (!table->hasInitializer()) return std::nullopt;
      // It changes neither, and takes no const.
      const llvm::Constant *method = llvm::getPointerAtOffset(
          const_cast<llvm::Constant *>(table->getInitializer()), start + offset,
          const_cast<llvm::Module &>(module_));
      if (method == nullptr || method->isNullValue()) continue;
      const auto *function =
          llvm::dyn_cast<llvm::Function>(method->stripPointerCastsAndAliases());
      if (function == nullptr) return std::nullopt;
      if (function->getName() != "__cxa_pure_virtual" &&
          !llvm::is_contained(methods, function)) {
        methods.push_back(function);
      }
    }
    return methods;
  }

  // Whether the C++ library, which has no source here, may have classes of
  // `type` of its own. What its own shared_ptrs let go of is small.
  static bool IsOfTheLibrary(llvm::StringRef type) {
    return (type.starts_with("_ZTSSt") || type.starts_with("_ZTSNSt")) &&
           !type.contains("__shared_count") &&
           !type.contains("__shared_weak_count");
  }

  // Whether `table` is of a class that no object is of itself: the two bases of
  // what a shared_ptr counts with, whose tables only the C++ library has.
  static bool IsOnlyABase(llvm::StringRef table) {
    return table == "_ZTVNSt3__114__shared_countE" ||
           table == "_ZTVNSt3__119__shared_weak_countE";
  }

  const llvm::Module &module_;
  llvm::StringMap<std::vector<const llvm::Function *>> by_type_;
  llvm::StringMap<
      std::vector<std::pair<const llvm::GlobalVariable *, uint64_t>>>
      tables_;
};

// What a call does to the coroutine whose frame it gets.
enum class ToCoroutine {
  kNothing,  // It is another call.
  kResume,
  kDestroy,
};

// Whether `callee` is one of the first two words of the frame `frame`, which
// say where its coroutine goes on and how it is destroyed.
ToCoroutine OfFrame(const llvm::Value &callee, const llvm::Value &frame,
                    const llvm::DataLayout &layout) {
  if (const auto *function = llvm::dyn_cast<llvm::Function>(&callee)) {
    // Another one is a call that Read counts.
    return function->getName().starts_with("__NoopCoro_")
               ? ToCoroutine::kResume
               : ToCoroutine::kNothing;
  }
  const auto *load = llvm::dyn_cast<llvm::LoadInst>(&callee);
  if (load == nullptr) return ToCoroutine::kNothing;
  llvm::APInt offset(64, 0);
  llvm::APInt of_frame(64, 0);
  const llvm::Value *from =
      load->getPointerOperand()->stripAndAccumulateConstantOffsets(
          layout, offset, true);
  const llvm::Value *base =
      frame.stripAndAccumulateConstantOffsets(layout, of_frame, true);
  offset -= of_frame;
  if (from != base) return ToCoroutine::kNothing;
  if (offset == 0) return ToCoroutine::kResume;
  return offset == sizeof(void *) ? ToCoroutine::kDestroy
                                  : ToCoroutine::kNothing;
}

ToCoroutine Both(ToCoroutine one, ToCoroutine other) {
  return one == other ? one : ToCoroutine::kNothing;
}

ToCoroutine DoesTo(const llvm::CallBase &call, const llvm::DataLayout &layout) {
  // A pointer of the program has its type.
  if (call.getMetadata("callee_type") != nullptr || call.arg_size() != 1 ||
      !call.getType()->isVoidTy()) {
    return ToCoroutine::kNothing;
  }
  const llvm::Value &callee = *call.getCalledOperand();
  const llvm::Value &frame = *call.getArgOperand(0);
  if (const auto *either = llvm::dyn_cast<llvm::SelectInst>(&callee)) {
    const auto *frames = llvm::dyn_cast<llvm::SelectInst>(&frame);
    bool together =
        frames != nullptr && frames->getCondition() == either->getCondition();
    return Both(OfFrame(*either->getTrueValue(),
                        together ? *frames->getTrueValue() : frame, layout),
                OfFrame(*either->getFalseValue(),
                        together ? *frames->getFalseValue() : frame, layout));
  }
  const auto *merged = llvm::dyn_cast<llvm::PHINode>(&callee);
  if (merged == nullptr) return OfFrame(callee, frame, layout);
  const auto *frames = llvm::dyn_cast<llvm::PHINode>(&frame);
  bool together =
      frames != nullptr && frames->getParent() == merged->getParent();
  std::optional<ToCoroutine> all;
  for (const llvm::BasicBlock *from : merged->blocks()) {
    ToCoroutine one = OfFrame(
        *merged->getIncomingValueForBlock(from),
        together ? *frames->getIncomingValueForBlock(from) : frame, layout);
    all = Both(all.value_or(one), one);
  }
  return all.value_or(ToCoroutine::kNothing);
}

// Reads one function and prints what it finds.
class Reader {
 public:
  Reader(llvm::Function &function, const Targets &targets,
         llvm::FunctionAnalysisManager &analyses, llvm::raw_ostream &out)
      : function_(function),
        targets_(targets),
        layout_(function.getParent()->getDataLayout()),
        loops_(analyses.getResult<llvm::LoopAnalysis>(function)),
        evolution_(analyses.getResult<llvm::ScalarEvolutionAnalysis>(function)),
        values_(analyses.getResult<llvm::LazyValueAnalysis>(function)),
        dominators_(analyses.getResult<llvm::DominatorTreeAnalysis>(function)),
        cycles_(analyses.getResult<llvm::CycleAnalysis>(function)),
        out_(out) {}

  void Read() {
    FindDying();
    for (const llvm::Cycle *cycle : cycles_.toplevel_cycles()) Read(*cycle);
    for (const llvm::Loop *loop : loops_.getLoopsInPreorder()) Read(*loop);
    for (llvm::BasicBlock &block : function_) {
      if (dying_.contains(&block)) continue;
      double times = TimesOf(block);
      for (llvm::Instruction &instruction : block) {
        steps_ += times;
        ReadMade(instruction, times);
        if (auto *call = llvm::dyn_cast<llvm::CallBase>(&instruction)) {
          Read(*call, times);
        }
      }
    }
    out_ << "function\t" << function_.getName() << "\t"
         << llvm::format("%.0f", steps_) << "\n";
    if (const llvm::DISubprogram *program = function_.getSubprogram()) {
      out_ << "file\t" << program->getUnit()->getFilename() << "\n";
    }
    out_ << lines_;
  }

 private:
  // The blocks from which every way ends the process.
  void FindDying() {
    for (bool changed = true; changed;) {
      changed = false;
      for (const llvm::BasicBlock &block : function_) {
        if (dying_.contains(&block)) continue;
        bool dies = llvm::isa<llvm::UnreachableInst>(block.getTerminator()) ||
                    (llvm::succ_size(&block) > 0 &&
                     llvm::all_of(llvm::successors(&block),
                                  [&](const llvm::BasicBlock *next) {
                                    return dying_.contains(next);
                                  }));
        if (!dies) continue;
        dying_.insert(&block);
        changed = true;
      }
    }
  }

  void AddProblem(llvm::StringRef kind, const llvm::Instruction &at) {
    lines_ += ("problem\t" + kind + "\t" + PlaceOf(at) + "\n").str();
  }

  // A cycle that has two ways in is no loop to LLVM, so nothing counts it.
  void Read(const llvm::Cycle &cycle) {
    if (!cycle.isReducible()) {
      AddProblem("cycle", *cycle.getHeader()->getTerminator());
    }
    for (const llvm::Cycle *inner : cycle.children()) Read(*inner);
  }

  void Read(const llvm::Loop &loop) {
    if (RoundsOf(loop).has_value()) return;
    const llvm::Instruction *at = loop.getHeader()->getTerminator();
    for (const llvm::BasicBlock *block : loop.blocks()) {
      for (const llvm::Instruction &instruction : *block) {
        if (instruction.getDebugLoc() == loop.getStartLoc()) at = &instruction;
      }
    }
    AddProblem("loop", *at);
  }

  // At most how often it goes round, if that is no more than kMostRounds.
  std::optional<uint64_t> RoundsOf(const llvm::Loop &loop) {
    const llvm::SCEV *most = evolution_.getConstantMaxBackedgeTakenCount(&loop);
    if (const auto *constant = llvm::dyn_cast<llvm::SCEVConstant>(most)) {
      if (constant->getAPInt().ult(kMostRounds)) {
        return constant->getAPInt().getZExtValue() + 1;
      }
    }
    const llvm::SCEV *symbolic =
        evolution_.getSymbolicMaxBackedgeTakenCount(&loop);
    if (llvm::isa<llvm::SCEVCouldNotCompute>(symbolic)) return std::nullopt;
    llvm::APInt range = RangeMax(symbolic, &loop);
    if (range.ult(kMostRounds)) return range.getZExtValue() + 1;
    return std::nullopt;
  }

  // The most that `value` can be, by what is checked before the loops around.
  llvm::APInt RangeMax(const llvm::SCEV *value, const llvm::Loop *loop) {
    for (; loop != nullptr; loop = loop->getParentLoop()) {
      value = evolution_.applyLoopGuards(value, loop);
    }
    return evolution_.getUnsignedRangeMax(value);
  }

  double TimesOf(const llvm::BasicBlock &block) {
    double times = 1;
    for (const llvm::Loop *loop = loops_.getLoopFor(&block); loop != nullptr;
         loop = loop->getParentLoop()) {
      times *= static_cast<double>(RoundsOf(*loop).value_or(1));
    }
    return times;
  }

  // Whoever makes a coroutine writes into its frame how it is destroyed.
  void ReadMade(const llvm::User &user, double times) {
    for (const llvm::Value *operand : user.operand_values()) {
      const auto *constant = llvm::dyn_cast<llvm::Constant>(operand);
      if (constant == nullptr) continue;
      if (!llvm::isa<llvm::GlobalValue>(constant)) {
        ReadMade(*constant, times);  // Such as a vector of two functions.
        continue;
      }
      if (constant->getName().contains(".destroy") ||
          constant->getName().contains(".cleanup")) {
        llvm::raw_string_ostream(lines_)
            << "makes\t" << llvm::format("%.0f", times) << "\t"
            << constant->getName() << "\n";
      }
    }
  }

  void Read(llvm::CallBase &call, double times) {
    for (unsigned i = 0; i < call.arg_size(); ++i) {
      if (!call.isByValArgument(i)) continue;
      uint64_t size =
          layout_.getTypeAllocSize(call.getParamByValType(i)).getFixedValue();
      if (size > kMostRounds) AddProblem("bytes", call);
      steps_ += times * static_cast<double>(size) / kBytesAStep;
    }
    if (call.isInlineAsm()) {
      const auto *code = llvm::cast<llvm::InlineAsm>(call.getCalledOperand());
      // Without instructions it only stops the compiler, and pause waits.
      if (!code->getAsmString().empty() && code->getAsmString() != "pause") {
        AddProblem("asm", call);
      }
      return;
    }
    if (auto *memory = llvm::dyn_cast<llvm::MemIntrinsic>(&call)) {
      AddBytes(*memory->getLength(), call, times);
      return;
    }
    const auto *callee = llvm::dyn_cast<llvm::Function>(
        call.getCalledOperand()->stripPointerCastsAndAliases());
    if (callee != nullptr) {
      if (callee->isIntrinsic()) return;
      if (callee->isDeclaration() && IsOfBytes(callee->getName())) {
        AddBytes(*call.getArgOperand(2), call, times);
        return;
      }
      AddCall({callee}, call, times);
      return;
    }
    ToCoroutine does = DoesTo(call, layout_);
    // It counts where the coroutine was made (ReadMade).
    if (does == ToCoroutine::kDestroy) return;
    if (does == ToCoroutine::kResume) {
      // As the last thing it hands the thread over: that one is judged on its
      // own, and how often they do so is for their library to limit. If not, it
      // does the work of the other too.
      if (!call.isMustTailCall()) AddProblem("resume", call);
      return;
    }
    std::optional<Targets::Functions> functions =
        targets_.Of(call, dominators_);
    if (!functions.has_value() || functions->empty()) {
      AddProblem("pointer", call);
      return;
    }
    AddCall(*functions, call, times);
  }

  // libc's functions whose third argument is how many bytes they read.
  static bool IsOfBytes(llvm::StringRef name) {
    return llvm::is_contained(
        {"memcpy", "memmove", "memset", "memcmp", "bcmp", "memchr", "strncmp"},
        name);
  }

  void AddBytes(llvm::Value &size, llvm::CallBase &call, double times) {
    llvm::APInt most = RangeMax(evolution_.getSCEV(&size),
                                loops_.getLoopFor(call.getParent()));
    if (most.ugt(kMostRounds)) {
      most = llvm::APIntOps::umin(
          most, values_.getConstantRange(&size, &call, true).getUnsignedMax());
    }
    if (most.ugt(kMostRounds)) {
      AddProblem("bytes", call);
      return;
    }
    steps_ += times * static_cast<double>(most.getZExtValue()) / kBytesAStep;
  }

  void AddCall(llvm::ArrayRef<const llvm::Function *> functions,
               const llvm::CallBase &call, double times) {
    llvm::raw_string_ostream line(lines_);
    line << "call\t" << llvm::format("%.0f", times) << "\t" << PlaceOf(call);
    for (const llvm::Function *function : functions) {
      line << "\t" << function->getName();
    }
    line << "\n";
  }

  llvm::Function &function_;
  const Targets &targets_;
  const llvm::DataLayout &layout_;
  llvm::LoopInfo &loops_;
  llvm::ScalarEvolution &evolution_;
  llvm::LazyValueInfo &values_;
  const llvm::DominatorTree &dominators_;
  const llvm::CycleInfo &cycles_;
  llvm::raw_ostream &out_;
  llvm::DenseSet<const llvm::BasicBlock *> dying_;
  double steps_ = 0;
  std::string lines_;
};

// Prints for each function, with tabs between the fields:
//
//   function SYMBOL STEPS
//   file PATH
//   makes TIMES SYMBOL
//   problem KIND PLACE
//   call TIMES PLACE SYMBOL...
//
// STEPS is at most how many instructions one call runs, less what it calls.
// `makes` names what destroys a coroutine that the function makes.
class PrintWork : public llvm::PassInfoMixin<PrintWork> {
 public:
  // Also where the module says not to optimize.
  static bool isRequired() { return true; }

  llvm::PreservedAnalyses run(llvm::Module &module,
                              llvm::ModuleAnalysisManager &analyses) {
    auto &of_functions =
        analyses.getResult<llvm::FunctionAnalysisManagerModuleProxy>(module)
            .getManager();
    Targets targets(module);
    for (llvm::Function &function : module) {
      if (function.isDeclaration()) continue;
      Reader(function, targets, of_functions, llvm::outs()).Read();
    }
    return llvm::PreservedAnalyses::all();
  }
};

}  // namespace
}  // namespace bedrock

extern "C" LLVM_ATTRIBUTE_WEAK llvm::PassPluginLibraryInfo
llvmGetPassPluginInfo() {
  return {LLVM_PLUGIN_API_VERSION, "bedrock-work", "1",
          [](llvm::PassBuilder &builder) {
            builder.registerPipelineStartEPCallback(
                [](llvm::ModulePassManager &passes, llvm::OptimizationLevel) {
                  passes.addPass(bedrock::PrintWork());
                });
          }};
}
