// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What threads that use bedrock's tables at once share, and whether
// ExpectSharedMemory finds and names what is shared of each kind of memory. No
// proof tried: it is valgrind that sees what a program does.
#include "bedrock/testonly/shared_memory.h"

#include <sched.h>
#include <sys/mman.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/base/thread_annotations.h"
#include "absl/container/flat_hash_map.h"
#include "absl/functional/any_invocable.h"
#include "absl/log/check.h"
#include "absl/status/statusor.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/cpu_set.h"
#include "bedrock/fd.h"
#include "bedrock/not_held.h"
#include "bedrock/per_cpu.h"
#include "bedrock/sharded.h"
#include "bedrock/span_of.h"
#include "bedrock/steady_map.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

struct Used {
  uint64_t key = 0;
  uint64_t times = 0;
};

// What two threads use, in each kind of memory.
struct Uses {
  Sharded<SteadyMap<uint64_t, Used>> table;
  std::vector<Used> list = std::vector<Used>(2);
  // So many that no two CPUs have the same.
  PerCpu<Used> copies = PerCpu<Used>(CPU_SETSIZE);
};

// A table that requests put entries into.
class Growing {
 public:
  Growing() {
    // chosen: so many that the table stays as it is.
    constexpr size_t kRoom = 100;
    absl::MutexLock lock(mutex_);
    table_.reserve(kRoom);
  }
  // Puts an entry there, and takes it out again.
  void Insert(uint64_t key) ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    table_.try_emplace(key);
    table_.erase(key);
  }

 private:
  absl::Mutex mutex_;
  absl::flat_hash_map<uint64_t, Used> table_ ABSL_GUARDED_BY(mutex_);
};

std::atomic<uint64_t> g_uses = 0;

constexpr size_t kPage = 4096;
// chosen: enough for a request.
constexpr int kTimes = 200;

ABSL_ATTRIBUTE_NOINLINE void Add(uint64_t &times) { ++times; }

void AddOften(uint64_t &times) {
  for (int i = 0; i < kTimes; ++i) Add(times);
}

void Use(Uses &uses, uint64_t key) {
  auto &shard = uses.table.Of(key);
  absl::MutexLock lock(shard.mutex);
  AddOften(shard.value[key].times);
}

struct Unmap {
  void operator()(uint64_t *absl_nonnull page) const {
    CHECK_OK(syscalls::munmap(page, kPage));
  }
};
struct Free {
  // As a library of C has it.
  // NOLINTNEXTLINE(cppcoreguidelines-no-malloc)
  void operator()(uint64_t *absl_nonnull block) const { std::free(block); }
};

absl_nonnull std::unique_ptr<uint64_t, Unmap> Mapped() {
  absl::StatusOr<void *absl_nonnull> page =
      syscalls::mmap(nullptr, kPage, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, FileDescriptor(), 0);
  CHECK_OK(page);
  return std::unique_ptr<uint64_t, Unmap>(static_cast<uint64_t *>(*page));
}

absl_nonnull std::unique_ptr<uint64_t, Free> Plain() {
  return std::unique_ptr<uint64_t, Free>(
      // NOLINTNEXTLINE(cppcoreguidelines-no-malloc): as a library of C does.
      static_cast<uint64_t *>(std::calloc(2, sizeof(uint64_t))));
}

// Adds to the second word there.
void AddToSecond(uint64_t *absl_nonnull words) {
  AddOften(SpanOf(words, 2)[1]);
}

// Keeps this thread on the CPU at `index` of those that it may use.
void StayOnCpu(int index) {
  absl::StatusOr<cpu_set_t> usable = syscalls::sched_getaffinity(0);
  CHECK_OK(usable);
  int cpu = 0;
  for (; cpu < CPU_SETSIZE; ++cpu) {
    if (HaveACpuInCommon(*usable, CpuSetOf(cpu)) && index-- == 0) break;
  }
  CHECK_LT(cpu, CPU_SETSIZE) << "each of the two threads needs its own CPU";
  CHECK_OK(syscalls::sched_setaffinity(0, CpuSetOf(cpu)));
}

// By the pair's name: what a thread does, which the number is of.
using Requests =
    absl::flat_hash_map<std::string_view, absl::AnyInvocable<void(uint64_t)>>;

void Share(std::string_view pair) {
  auto uses = std::make_unique<Uses>();
  auto growing = std::make_unique<Growing>();
  auto mapped = Mapped();
  auto plain = Plain();
  AnswerInTurn([&](int thread) -> absl::AnyInvocable<void()> {
    if (pair == "cpu+cpu") StayOnCpu(thread);
    Requests requests;
    requests["cpu+cpu"] = [&](uint64_t) {
      PerCpuLock used(uses->copies);
      AddOften(used->times);
    };
    requests["table+table"] = [&](uint64_t key) { Use(*uses, key); };
    requests["key+key"] = [&](uint64_t) { Use(*uses, 0); };
    requests["list+list"] = [&](uint64_t) {
      AddOften(uses->list.back().times);
    };
    requests["variable+variable"] = [](uint64_t) {
      for (int i = 0; i < kTimes; ++i) ++g_uses;
    };
    requests["insert+insert"] = [&](uint64_t key) { growing->Insert(key); };
    requests["mapped+mapped"] = [&](uint64_t) { AddToSecond(mapped.get()); };
    requests["plain+plain"] = [&](uint64_t) { AddToSecond(plain.get()); };
    return [request = std::move(requests.at(pair)),
            key = static_cast<uint64_t>(thread)]() mutable { request(key); };
  });
}

TEST(SharedMemoryTest, IsWhatTheListSays) {
  constexpr std::array<std::string_view, 8> kPairs = {
      "cpu+cpu",       "table+table", "key+key",           "insert+insert",
      "mapped+mapped", "list+list",   "variable+variable", "plain+plain"};
  ExpectSharedMemory(kPairs, Share);
}

}  // namespace
}  // namespace bedrock
