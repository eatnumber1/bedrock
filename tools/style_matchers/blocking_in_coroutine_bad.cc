// Known-bad input of blocking_in_coroutine.query: a call that may block, in
// the body of a coroutine.
#include <unistd.h>

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <future>
#include <mutex>
#include <thread>

#include "absl/algorithm/container.h"
#include "absl/synchronization/blocking_counter.h"
#include "absl/synchronization/mutex.h"
#include "absl/synchronization/notification.h"
#include "absl/time/clock.h"
#include "absl/time/time.h"
#include "tools/style_matchers/testonly/coroutines.h"

namespace dcfs {

using LockAlias = absl::MutexLock;

namespace syscalls {
int flock(int fd);
}  // namespace syscalls

co::Task SystemCalls(int fd) {
  int total = bedrock::syscalls::read(fd);  // HIT
  total += syscalls::flock(fd);  // HIT
  total += bedrock::RunProgram("true");  // HIT
  auto &kept = bedrock::syscalls::read;  // HIT
  total += co_await co::syscalls::read(bedrock::syscalls::read(fd));  // HIT
  co_return total + kept(fd);
}

co::Task Libc(FILE *file) {
  sleep(1);  // HIT
  ::usleep(1);  // HIT
  std::fflush(file);  // HIT
  co_return 0;
}

co::Task AbseilWaits(absl::Mutex &mutex, absl::Notification &done,
                     absl::BlockingCounter &counter, absl::CondVar &changed) {
  absl::SleepFor(absl::Seconds(1));  // HIT
  mutex.lock();  // HIT
  changed.Wait(&mutex);  // HIT
  mutex.unlock();
  { absl::MutexLock lock(mutex); }  // HIT
  { LockAlias lock(mutex); }  // HIT
  { absl::ReaderMutexLock lock(mutex); }  // HIT
  done.WaitForNotification();  // HIT
  counter.Wait();  // HIT
  co_return 0;
}

co::Task StandardWaits(std::mutex &mutex, std::condition_variable &changed,
                       std::thread &thread, std::future<int> &answer) {
  mutex.lock();  // HIT
  mutex.unlock();
  { std::scoped_lock lock(mutex); }  // HIT
  std::unique_lock<std::mutex> lock(mutex);  // HIT
  changed.wait(lock);  // HIT
  lock.unlock();
  lock.lock();  // HIT
  std::atomic<int> value = 0;
  value.wait(1);  // HIT
  thread.join();  // HIT
  co_return answer.get();  // HIT
}

// Only what is in a lambda for Blocking runs elsewhere: its other arguments
// run here, and so does a lambda for somebody else.
co::Task Lambdas(int fd) {
  int total = co_await co::syscalls::read(
      bedrock::syscalls::read(fd));  // HIT
  absl::c_for_each("ab", [&](char) {
    total += bedrock::syscalls::read(fd);  // HIT
  });
  auto call = [&] { return bedrock::syscalls::read(fd); };  // HIT
  total += co_await co::Blocking(call);
  total += co_await co::OnRing(
      "read", [&](int &entry) { entry = bedrock::syscalls::read(fd); },  // HIT
      [] { return 0; });
  co_return total;
}

template <typename Descriptor>
co::Task Template(Descriptor fd) {
  co_return bedrock::syscalls::read(fd);  // HIT
}

int Instantiates() {
  Template(1);
  auto lambda = [](int fd) -> co::Task {
    co_return bedrock::syscalls::read(fd);  // HIT
  };
  lambda(1);
  return 0;
}

}  // namespace dcfs
