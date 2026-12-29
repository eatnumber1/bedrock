// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/background_log.h"

#include <sys/poll.h>

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/base/log_severity.h"
#include "absl/base/nullability.h"
#include "absl/base/thread_annotations.h"
#include "absl/log/log_entry.h"
#include "absl/log/log_sink_registry.h"
#include "absl/memory/memory.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/blocking.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/thread.h"

namespace bedrock {
namespace {

// Gives what could not be written.
std::string_view WriteAll(const FileDescriptor &to,
                          std::string_view text ABSL_ATTRIBUTE_LIFETIME_BOUND) {
  while (!text.empty()) {
    absl::StatusOr<size_t> wrote =
        syscalls::write(to, text.data(), text.size());
    if (wrote.ok()) {
      text.remove_prefix(*wrote);
      continue;
    }
    std::array<int, 2> passing = {EAGAIN, EINTR};
    if (!absl::c_linear_search(passing, StatusToErrno(wrote.status()))) break;
    // Whoever has the other end may have made it non-blocking.
    if (!syscalls::poll(to, POLLOUT, /*timeout_ms=*/-1).ok()) {
      continue;  // The next write says what is wrong.
    }
  }
  return text;
}

}  // namespace

BackgroundLog::BackgroundLog(const FileDescriptor &to)
    : to_(to), process_(syscalls::getpid()) {}

absl::StatusOr<absl_nonnull std::unique_ptr<BackgroundLog>>
BackgroundLog::Start(const FileDescriptor &to) {
  absl_nonnull std::unique_ptr<BackgroundLog> log =
      absl::WrapUnique(new BackgroundLog(to));
  ASSIGN_OR_RETURN(
      Thread thread,
      Thread::Start({.name = "log"}, [&self = *log] { self.Run(); }));
  log->thread_.emplace(std::move(thread));
  log->Install();
  return log;
}

void BackgroundLog::Install() {
  absl::AddLogSink(this);
  no_stderr_.emplace(absl::LogSeverityAtLeast::kInfinity);
}

BackgroundLog::~BackgroundLog() {
  // Null if it never started.
  if (!thread_.has_value()) return;
  no_stderr_.reset();
  // Waits for the LOGs that are under way.
  absl::RemoveLogSink(this);
  absl::MutexLock lock(mutex_);
  ending_ = true;
}

void BackgroundLog::Send(const absl::LogEntry &entry) {
  if (entry.log_severity() < least_) return;
  if (syscalls::getpid() != process_) {
    WriteNow(entry);
  } else if (entry.log_severity() == absl::LogSeverity::kFatal) {
    Flush();
    WriteNow(entry);
  } else {
    BlockOnPurpose("a lock that is held only to copy a line", [&] {
      absl::MutexLock lock(mutex_);
      filling_->Add(entry.text_message_with_prefix_and_newline());
    });
  }
}

void BackgroundLog::WriteNow(const absl::LogEntry &entry) const {
  // LOG(FATAL) sends its line first, and then the same entry with the stack.
  WriteAll(to_, entry.stacktrace().empty()
                    ? entry.text_message_with_prefix_and_newline()
                    : entry.stacktrace());
}

void BackgroundLog::Flush() {
  if (syscalls::getpid() != process_) return;
  absl::MutexLock lock(mutex_);
  uint64_t last = taken_ + (filling_->empty() ? 0 : 1);
  auto written = [&]() ABSL_SHARED_LOCKS_REQUIRED(mutex_) {
    return written_ >= last;
  };
  mutex_.Await(absl::Condition(&written));
}

bool BackgroundLog::Take(Buffer *absl_nonnull &empty) {
  absl::MutexLock lock(mutex_);
  mutex_.Await(absl::Condition(this, &BackgroundLog::HasWork));
  if (filling_->empty()) return false;
  std::swap(empty, filling_);
  ++taken_;
  return true;
}

uint64_t BackgroundLog::Write(std::string_view text, uint64_t lost) const {
  std::string_view rest = WriteAll(to_, text);
  lost += static_cast<uint64_t>(absl::c_count(rest, '\n'));
  if (lost == 0) return 0;
  bool told = WriteAll(to_, absl::StrCat(rest.empty() ? "" : "\n", lost,
                                         " lines of the log are lost\n"))
                  .empty();
  return told ? 0 : lost;
}

void BackgroundLog::Run() {
  Buffer *writing = &buffers_.back();
  uint64_t lost = 0;
  while (Take(writing)) {
    lost = Write(writing->text(), lost + writing->lost());
    writing->Clear();
    absl::MutexLock lock(mutex_);
    ++written_;
  }
}

}  // namespace bedrock
