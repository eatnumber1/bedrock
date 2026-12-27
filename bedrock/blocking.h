// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_BLOCKING_H_
#define BEDROCK_BLOCKING_H_

#include <cstddef>
#include <cstdint>
#include <utility>

#if __has_feature(realtime_sanitizer)
#include <sanitizer/rtsan_interface.h>
#include <sys/resource.h>
#endif

namespace bedrock {

// Why a call may block its thread: a literal, and not an empty one.
class BlockingReason {
 public:
  template <size_t kSize>
    requires(kSize > 1)
  // NOLINTNEXTLINE(google-explicit-constructor): one writes the literal.
  consteval BlockingReason(const char (& /*reason*/)[kSize]) {}
};

#if __has_feature(realtime_sanitizer)
// BlockOnPurpose's: while it lives, RealtimeSanitizer is off and the thread's
// waits are on purpose.
class BlockingOnPurpose {
 public:
  BlockingOnPurpose() = default;
  BlockingOnPurpose(const BlockingOnPurpose &) = delete;
  BlockingOnPurpose &operator=(const BlockingOnPurpose &) = delete;
  // Not added to `waits_`, which has the waits of a BlockOnPurpose in this one
  // already.
  ~BlockingOnPurpose() { waits_ = waits_before_ + WaitsOfThread() - before_; }

  static int64_t waits() { return waits_; }

 private:
  // How often this thread has given its CPU up to wait.
  static int64_t WaitsOfThread() {
    struct rusage usage = {};
    getrusage(RUSAGE_THREAD, &usage);
    return usage.ru_nvcsw;
  }

  static inline thread_local int64_t waits_ = 0;
  __rtsan::ScopedDisabler disabler_;
  int64_t waits_before_ = waits_;
  int64_t before_ = WaitsOfThread();
};
#endif

// Makes `call`, which may block, in a coroutine, and gives what it gives:
//
//   BlockOnPurpose("the file is in the page cache: it was written just now",
//                  [&] { return syscalls::pread(fd, buffer, size, 0); });
//
// Every other coroutine of the thread waits meanwhile, so the reason says why
// that is fine. This is the one exemption from the checks that find such calls:
// the lint (docs/rules/style/no-blocking-in-coroutines.md), the test that
// follows the calls of a coroutine (tools/blocking) and RealtimeSanitizer.
// Without such a reason, `co_await co::Blocking(call)`.
template <typename Call>
decltype(auto) BlockOnPurpose(BlockingReason /*reason*/, Call &&call) {
#if __has_feature(realtime_sanitizer)
  BlockingOnPurpose on_purpose;
#endif
  return std::forward<Call>(call)();
}

// How often this thread has waited in BlockOnPurpose, by the kernel's count of
// voluntary context switches, for a test that counts the waits of a coroutine.
// Always 0 without RealtimeSanitizer.
inline int64_t WaitsOnPurpose() {
#if __has_feature(realtime_sanitizer)
  return BlockingOnPurpose::waits();
#else
  return 0;
#endif
}

}  // namespace bedrock

#endif  // BEDROCK_BLOCKING_H_
