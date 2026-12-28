// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_BACKGROUND_LOG_H_
#define BEDROCK_BACKGROUND_LOG_H_

#include <sys/types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

#include "absl/base/log_severity.h"
#include "absl/base/nullability.h"
#include "absl/base/thread_annotations.h"
#include "absl/log/globals.h"
#include "absl/log/log_entry.h"
#include "absl/log/log_sink.h"
#include "absl/status/statusor.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/fd.h"
#include "bedrock/log_buffer.h"
#include "bedrock/not_held.h"
#include "bedrock/thread.h"

namespace bedrock {

// While it lives, a LOG that would have gone to stderr is copied, and a thread
// of this writes it. For a program whose threads run coroutines, where one full
// pipe would hold up every request. What finds no room is lost, and a line in
// its place says how much. bedrock/background_log.md says what else it does,
// and what is lost when the process dies.
//
// main has one at most, after absl::InitializeLog, without which LOG writes to
// stderr itself as well. A library has none: how its program logs is not its to
// say.
class BackgroundLog final : public absl::LogSink {
 public:
  // `to` outlives this.
  static absl::StatusOr<absl_nonnull std::unique_ptr<BackgroundLog>> Start(
      const FileDescriptor &to);
  BackgroundLog(const BackgroundLog &) = delete;
  BackgroundLog &operator=(const BackgroundLog &) = delete;
  BackgroundLog(BackgroundLog &&) = delete;
  BackgroundLog &operator=(BackgroundLog &&) = delete;
  // Writes what is left.
  ~BackgroundLog() override;

  void Send(const absl::LogEntry &entry) override
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);
  // Waits until all that was logged before is written.
  void Flush() override ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);

 private:
  // chosen: a burst of some thousand lines.
  static constexpr size_t kRoom = size_t{256} << 10;
  using Buffer = LogBuffer<kRoom>;

  explicit BackgroundLog(const FileDescriptor &to);
  // Puts it in the place of stderr. Between the two steps a line may come
  // twice.
  void Install();

  bool HasWork() const ABSL_SHARED_LOCKS_REQUIRED(mutex_) {
    return ending_ || !filling_->empty();
  }
  // Waits until there is something to write, and gives it for `empty`. False
  // once this ends and there is no more.
  bool Take(Buffer *absl_nonnull &empty) ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);
  // The thread's.
  void Run() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_);
  // Writes the lines of `text`, and how many are lost: `lost` and what cannot
  // be written. Gives how many are yet to be told of.
  uint64_t Write(std::string_view text, uint64_t lost) const;
  // Writes one line at once, on the thread that logs it.
  void WriteNow(const absl::LogEntry &entry) const;

  const FileDescriptor &to_;
  pid_t process_;
  absl::LogSeverityAtLeast least_ = absl::StderrThreshold();
  std::optional<absl::ScopedStderrThreshold> no_stderr_;

  std::array<Buffer, 2> buffers_;
  // Held only for a copy of one line, or to swap the buffers.
  absl::Mutex mutex_;
  Buffer *absl_nonnull filling_ ABSL_GUARDED_BY(mutex_) = &buffers_.front();
  bool ending_ ABSL_GUARDED_BY(mutex_) = false;
  // How many buffers the thread has taken, and has written.
  uint64_t taken_ ABSL_GUARDED_BY(mutex_) = 0;
  uint64_t written_ ABSL_GUARDED_BY(mutex_) = 0;

  std::optional<Thread> thread_;
};

}  // namespace bedrock

#endif  // BEDROCK_BACKGROUND_LOG_H_
