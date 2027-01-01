// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/stack_unwinder.h"

#include <libunwind.h>
#include <sys/ucontext.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "absl/base/nullability.h"
#include "absl/debugging/stacktrace.h"

namespace bedrock {
namespace {

uintptr_t Register(unw_cursor_t &frame, unw_regnum_t name) {
  unw_word_t value = 0;
  unw_get_reg(&frame, name, &value);
  return value;
}

// Where the function of `frame` begins. 0 if the tables do not have it.
uintptr_t FunctionOf(unw_cursor_t &frame) {
  unw_proc_info_t function = {};
  unw_get_proc_info(&frame, &function);
  return function.start_ip;
}

// Mends `frame`, which a signal interrupted before its instruction at `pc`.
// libunwind takes `pc` for a return address, and so unwinds by the tables' row
// for the instruction before. That is the wrong one where a row begins, as
// after a function has made room on its stack. One more is right, in a frame
// that libunwind does not know to be interrupted.
void TakeRowOfInterruptedInstruction(unw_cursor_t &frame, uintptr_t pc) {
  unw_context_t registers;
  unw_getcontext(&registers);
  unw_cursor_t mended;
  unw_init_local(&mended, &registers);
  // First, as it may move the stack pointer.
  unw_set_reg(&mended, UNW_REG_IP, pc + 1);
  for (unw_regnum_t name = UNW_X86_64_RAX; name <= UNW_X86_64_R15; ++name) {
    unw_set_reg(&mended, name, Register(frame, name));
  }
  // Not if one more is the next function.
  if (FunctionOf(mended) == FunctionOf(frame)) frame = mended;
}

// Goes to the frame that called `frame`. False if there is none.
bool GoToCaller(unw_cursor_t &frame) {
  uintptr_t pc_before = Register(frame, UNW_REG_IP);
  bool found = unw_step(&frame) > 0;
  uintptr_t pc = Register(frame, UNW_REG_IP);
  // An interrupted frame is one even if the tables do not have its function.
  if (unw_is_signal_frame(&frame) > 0 && pc != pc_before) {
    TakeRowOfInterruptedInstruction(frame, pc);
    return true;
  }
  return found;
}

// `context` is the ucontext_t of a signal handler.
std::optional<uintptr_t> InterruptedPc(const void *absl_nullable context) {
  if (context == nullptr) return std::nullopt;
  return static_cast<uintptr_t>(
      static_cast<const ucontext_t *>(context)->uc_mcontext.gregs[REG_RIP]);
}

struct Trace {
  std::span<void *absl_nullable> pcs;
  std::span<int> sizes;  // empty if nobody asks for them
  size_t depth = 0;
  uintptr_t stack_pointer = 0;  // of the last frame
};

// False if there is no room.
bool AddFrame(Trace &trace, unw_cursor_t &frame) {
  // The stack pointer at this frame's call, which is where the frame that it
  // called begins, and so where that one's size ends.
  uintptr_t stack_pointer = Register(frame, UNW_REG_SP);
  if (trace.depth > 0 && !trace.sizes.empty()) {
    trace.sizes[trace.depth - 1] =
        static_cast<int>(stack_pointer - trace.stack_pointer);
  }
  trace.stack_pointer = stack_pointer;
  if (trace.depth == trace.pcs.size()) return false;
  trace.pcs[trace.depth] =
      // NOLINTNEXTLINE(performance-no-int-to-ptr): the two libraries' types.
      reinterpret_cast<void *>(Register(frame, UNW_REG_IP));
  if (!trace.sizes.empty()) trace.sizes[trace.depth] = 0;  // if it is the last
  ++trace.depth;
  return true;
}

// An absl::SetStackUnwinder() function. Abseil counts this function in
// `skip_count`, but not its own, which calls this one.
int UnwindByTables(void *absl_nullable *absl_nonnull pcs,
                   int *absl_nullable sizes, int max_depth, int skip_count,
                   const void *absl_nullable context,
                   int *absl_nullable min_dropped_frames) {
  size_t room = static_cast<size_t>(max_depth);
  Trace trace = {.pcs = {pcs, room},
                 .sizes = {sizes, sizes == nullptr ? 0 : room}};
  std::optional<uintptr_t> interrupted = InterruptedPc(context);
  unw_context_t registers;
  unw_getcontext(&registers);
  unw_cursor_t frame;
  unw_init_local(&frame, &registers);
  bool fits = true;
  while (fits && GoToCaller(frame)) {
    if (skip_count > 0) {
      --skip_count;
      continue;
    }
    // Abseil writes the interrupted function in a line of its own. Its address
    // here may be one more (above).
    if (interrupted && Register(frame, UNW_REG_IP) - *interrupted <= 1) {
      continue;
    }
    fits = AddFrame(trace, frame);
  }
  if (min_dropped_frames != nullptr) *min_dropped_frames = fits ? 0 : 1;
  return static_cast<int>(trace.depth);
}

}  // namespace

void UnwindStacksByTables() {
  // libunwind's first trace looks _dl_find_object(3) up, under the loader's
  // lock, and allocates if there is none, as in a static program. Not in a
  // crash: here.
  void *pc = nullptr;
  UnwindByTables(&pc, nullptr, 1, 0, nullptr, nullptr);
  absl::SetStackUnwinder(UnwindByTables);
}

}  // namespace bedrock
