// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Coroutines that call something that blocks further down, each in its own
// way, and coroutines that do not block (BUILD.bazel).
#include <unistd.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_map.h"
#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"
#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/synchronization/mutex.h"
#include "absl/time/clock.h"
#include "absl/time/time.h"
#include "bedrock/blocking.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "tools/style_matchers/testonly/coroutines.h"

// Not libc's, which never waits.
int log(const char *text) { return fsync(text[0]); }

namespace {
int time(int fd, int) { return fsync(fd); }
}  // namespace

namespace dcfs::blocks {

int Deeper(int fd) { return fsync(fd); }
int Helper(int fd) { return Deeper(fd) + 1; }

co::Task InAHelper(int fd) { co_return Helper(fd); }

int Twice(absl::FunctionRef<int()> call) { return call() + call(); }

// Nobody calls the lambda by its name.
co::Task InACallback(int fd) {
  co_return Twice([fd] { return Helper(fd); });
}

class Waiter {
 public:
  virtual ~Waiter() = default;
  virtual int Wait() { return static_cast<int>(sleep(1)); }
};

// The table of a class that it makes has the method.
co::Task InAVirtualMethod() {
  auto waiter = std::make_unique<Waiter>();
  co_return waiter->Wait();
}

co::Task InTheRingsPreparation(int fd) {
  co_return co_await co::OnRing(
      "fsync", [fd](int &entry) { entry = Helper(fd); }, [] { return 0; });
}

co::Task InAnotherCoroutine(int fd) { co_return co_await InAHelper(fd); }

int Increment(absl::Mutex &mutex, int &value) {
  absl::MutexLock lock(mutex);
  return ++value;
}

co::Task InALock(absl::Mutex &mutex, int &value) {
  co_return Increment(mutex, value);
}

co::Task InANamesakeOfLibc(const char *text) { co_return ::log(text); }

co::Task InAHiddenNamesakeOfLibc(int fd) { co_return time(fd, 0); }

}  // namespace dcfs::blocks

namespace dcfs::passes {

using blocks::Helper;

co::Task Elsewhere(int fd, int &writer) {
  int total = co_await co::Blocking([fd] { return Helper(fd); });
  total += co_await co::Blocking(writer, [fd] { return Helper(fd); });
  co_return total +
      co_await co::OnRing(
          "fsync", [](int &entry) { entry = 1; }, [fd] { return Helper(fd); });
}

co::Task OnPurpose(int fd) {
  co_return bedrock::BlockOnPurpose("the example says so",
                                    [fd] { return Helper(fd); });
}

// A process that ends need not mind who waits for it.
co::Task WhileItDies(int fd) {
  if (fd < 0) {
    LOG(FATAL) << "no descriptor" << Helper(fd);
  }
  CHECK_NE(fd, 1) << Helper(fd);
  co_return fd;
}

// Not seen: whoever made the object is no coroutine.
co::Task ThroughAPointer(blocks::Waiter &waiter) { co_return waiter.Wait(); }

absl::StatusOr<int> Parse(std::string_view text) {
  std::vector<std::string> words = absl::StrSplit(text, ' ');
  if (words.empty()) {
    return InvalidArgumentErrorBuilder() << "no words in " << text;
  }
  return static_cast<int>(words.size());
}

co::Task OrdinaryCode(std::string text) {
  absl::flat_hash_map<std::string, int> sizes;
  absl::btree_map<std::string, int> sorted;
  sizes[text] = 1;
  sorted[absl::StrCat(text, "b")] = 2;
  absl::StatusOr<int> words = Parse(text);
  if (!words.ok()) {
    LOG(ERROR) << words.status();
    co_return 0;
  }
  std::string formatted = absl::StrFormat("%d %s", *words, text);
  // Shared with the callback only to show that a std::shared_ptr's own code
  // passes.
  auto shared = std::make_shared<std::string>(std::move(formatted));
  absl::AnyInvocable<int()> size = [shared] {
    return static_cast<int>(shared->size());
  };
  if (absl::Now() > absl::UnixEpoch() + absl::Seconds(1)) {
    co_return size();
  }
  co_return sizes[text] + sorted[text];
}

}  // namespace dcfs::passes
