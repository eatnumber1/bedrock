// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Coroutines whose work has no maximum, each in its own way, and coroutines
// whose work has one (BUILD.bazel).
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <streambuf>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/functional/function_ref.h"
#include "absl/log/check.h"
#include "tools/bounded/testonly/task.h"

namespace dcfs {

namespace works {

// The loop is in the coroutine.
Task InItself(std::string_view text) {
  int hash = 0;
  for (char byte : text) hash = hash * 31 + byte;
  co_return hash;
}

[[gnu::noinline]] int Helper(std::string_view text) {
  int hash = 0;
  for (char byte : text) hash = hash * 31 + byte;
  return hash;
}
Task InAHelper(std::string_view text) { co_return Helper(text); }

[[gnu::noinline]] int Late(std::string_view text) {
  int hash = 0;
  for (char byte : text) hash = hash * 31 + byte;
  return hash;
}
Task Zero() { co_return 0; }
Task AfterAWait(std::string_view text) {
  int first = co_await Zero();
  co_return first + Late(text);
}

Task InACopy(std::string_view from, std::string &to) {
  std::ranges::copy(from, to.begin());
  co_return 0;
}

[[gnu::noinline]] int Depth(std::span<const size_t> next, size_t at) {
  return at == 0 ? 0 : 1 + Depth(next, next[at]) % 7;
}
Task InARecursion(std::span<const size_t> next) { co_return Depth(next, 1); }

[[gnu::noinline]] int Twice(absl::FunctionRef<int()> call) {
  return call() + call();
}
[[gnu::noinline]] int CalledBack(std::string_view text) {
  int hash = 0;
  for (char byte : text) hash = hash * 31 + byte;
  return hash;
}
Task InACallback(std::string_view text) {
  co_return Twice([text] { return CalledBack(text); });
}

class Hasher {
 public:
  virtual ~Hasher() = default;
  virtual int HashOf(std::string_view text) const = 0;
};
class Short final : public Hasher {
 public:
  int HashOf(std::string_view text) const override {
    return static_cast<int>(text.size());
  }
};
class Long final : public Hasher {
 public:
  int HashOf(std::string_view text) const override {
    int hash = 0;
    for (char byte : text) hash = hash * 31 + byte;
    return hash;
  }
};
// Which one it is, only the caller knows.
Task InAVirtualMethod(const Hasher &hasher, std::string_view text) {
  co_return hasher.HashOf(text);
}
std::unique_ptr<Hasher> MakeHasher(bool is_long) {
  if (is_long) return std::make_unique<Long>();
  return std::make_unique<Short>();
}

// It looks like the frame of a coroutine: its first word is a function.
struct Request {
  void (*absl_nonnull run)(Request *absl_nonnull);
  int left;
};
void CountDown(Request *absl_nonnull request) {
  while (request->left > 0) request->left -= request->left % 3 + 1;
}
Task InAFunctionPointer(Request &request) {
  request.run(&request);
  co_return 0;
}
Request MakeRequest(int left) { return {.run = &CountDown, .left = left}; }

// It grows, and then all that is in it moves.
Task InAVectorThatGrows(std::vector<int> &numbers) {
  numbers.reserve(numbers.size() + 1);
  co_return 0;
}

// Two ways into one cycle, which LLVM does not call a loop.
[[gnu::noinline]] int Jump(int left, bool inside, volatile int &sink) {
  if (inside) goto middle;
top:
  sink = left;
middle:
  sink = left + 1;
  left = sink;
  if (left > 0) goto top;
  return left;
}
Task InACycle(int left, bool inside, int &sink) {
  co_return Jump(left, inside, sink);
}

// Nobody has said what it does.
extern "C" int bedrock_example_unread(int number);
Task InAFunctionWithoutSource(int number) {
  co_return bedrock_example_unread(number);
}

// Nothing in the program has this type.
Task InAFunctionFromElsewhere(void *absl_nonnull address, int number) {
  co_return reinterpret_cast<int (*)(int, Request *absl_nullable)>(address)(
      number, nullptr);
}

// The C++ library has buffers of its own, which nobody can read here.
Task InAClassOfTheLibrary(std::streambuf &buffer) {
  co_return buffer.pubsync();
}

Task InAssembly() {
  asm volatile("rep movsb");
  co_return 0;
}

// The argument is copied by the call.
struct Large {
  std::array<int, 1 << 20> numbers;
};
[[gnu::noinline]] int First(const Large *absl_nonnull other, Large large,
                            int at) {
  return large.numbers[static_cast<size_t>(at)] +
         other->numbers[static_cast<size_t>(at)];
}
Task InAnArgument(int at) {
  static Large large;
  co_return First(&large, large, at);
}

// The method is another name of a function (example_twin.cc).
class Named {
 public:
  virtual ~Named() = default;
  virtual int Length(std::string_view text) const {
    return static_cast<int>(text.size());
  }
};
class Renamed final : public Named {
 public:
  ~Renamed() override;
  int Length(std::string_view text) const
      __asm__("bedrock_example_alias") override;
};
Renamed::~Renamed() = default;
Task InAnAlias(const Named &named, std::string_view text) {
  co_return named.Length(text);
}
std::unique_ptr<Named> MakeNamed(bool renamed) {
  if (renamed) return std::make_unique<Renamed>();
  return std::make_unique<Named>();
}

// What it runs does its work before this goes on.
Task InATaskThatItRuns(Task &other) {
  other.Run();
  co_return 0;
}

// The end of the first one ends all the others.
Task InTasksThatEndTogether(int left) {
  if (left == 0) co_return 0;
  co_return co_await InTasksThatEndTogether(left - 1);
}

// More rounds than a loop may have, also when each does several numbers.
Task InALongLoop(std::span<const int, 1 << 24> numbers) {
  int sum = 0;
  for (int number : numbers) sum = sum * 31 + number;
  co_return sum;
}

namespace {
[[gnu::noinline]] Task InATwin(std::string_view text) {
  co_return static_cast<int>(text.size());
}
[[gnu::noinline]] Task InARecursiveTwin(int left) { co_return left; }
}  // namespace
Task AwaitsTheOtherRecursiveTwin(int left) {
  co_return co_await InARecursiveTwin(left);
}
Task AwaitsTheOtherTwin(std::string_view text) {
  co_return co_await InATwin(text);
}

// Each loop has a maximum, and together they do too much.
Task InManyShortLoops(std::span<uint32_t, 4096> sums) {
  for (uint32_t i = 1; i < sums.size(); ++i) {
    for (uint32_t j = 1; j < sums.size(); ++j) {
      sums[j] = sums[j - 1] * (sums[i] | 1) + (sums[j] >> 1);
    }
  }
  co_return 0;
}

}  // namespace works

namespace passes {

constexpr size_t kMost = 4096;

// A check gives the loop its maximum.
Task AfterACheck(std::string_view text) {
  if (text.size() > kMost) co_return -1;
  int hash = 0;
  for (char byte : text) hash = hash * 31 + byte;
  co_return hash;
}

Task OfAFixedSize(std::span<const int, 64> numbers) {
  int sum = 0;
  for (int number : numbers) sum = sum * 31 + number;
  co_return sum;
}

Task ACopyWithAMaximum(std::string_view from, std::string &to) {
  if (from.size() > kMost) co_return -1;
  std::ranges::copy(from, to.begin());
  co_return 0;
}

// What it does before the process ends keeps no other coroutine waiting.
Task ACheckThatFails(int number) {
  CHECK_GT(number, 0) << "not positive";
  co_return number;
}

Task AwaitsAnother(std::string_view text) {
  co_return co_await AfterACheck(text) + 1;
}

}  // namespace passes
}  // namespace dcfs
