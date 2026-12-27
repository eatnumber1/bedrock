// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A proof of a coroutine: crux-llvm follows it from one wait to the next.
#include <coroutine>
#include <cstdint>
#include <utility>

#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace examples {
namespace {

// Gives a number each time that it is resumed.
class Numbers {
 public:
  // The language gives the names, and calls each function on the promise.
  // NOLINTBEGIN(readability-identifier-naming,readability-convert-member-functions-to-static)
  struct promise_type {
    uint32_t given = 0;
    Numbers get_return_object() {
      return Numbers(std::coroutine_handle<promise_type>::from_promise(*this));
    }
    std::suspend_always initial_suspend() const noexcept { return {}; }
    std::suspend_always final_suspend() const noexcept { return {}; }
    std::suspend_always yield_value(uint32_t number) {
      given = number;
      return {};
    }
    void return_void() const {}
    void unhandled_exception() const {}
  };
  // NOLINTEND(readability-identifier-naming,readability-convert-member-functions-to-static)

  Numbers(const Numbers &) = delete;
  Numbers &operator=(const Numbers &) = delete;
  Numbers(Numbers &&) = delete;
  Numbers &operator=(Numbers &&) = delete;
  ~Numbers() { handle_.destroy(); }

  // Whether there is another number, which is then given().
  bool Next() {
    handle_.resume();
    return !handle_.done();
  }
  uint32_t given() const { return handle_.promise().given; }

 private:
  explicit Numbers(std::coroutine_handle<promise_type> handle)
      : handle_(handle) {}

  std::coroutine_handle<promise_type> handle_;
};

// The one of two that is lower, then the other, then their distance.
Numbers Sorted(uint32_t a, uint32_t b) {
  if (b < a) std::swap(a, b);
  co_yield a;
  co_yield b;
  co_yield b - a;
}

PROVED_TEST(CountTest, ACoroutineKeepsItsValuesWhileItWaits) {
  uint32_t a = bedrock::Any32("a");
  uint32_t b = bedrock::Any32("b");
  Numbers numbers = Sorted(a, b);
  EXPECT_TRUE(numbers.Next());
  uint32_t low = numbers.given();
  EXPECT_TRUE(low == a || low == b);
  SOMETIMES(low != a);
  // Dropped here, it is destroyed where it waits.
  if (!bedrock::Either("goes on")) return;
  EXPECT_TRUE(numbers.Next());
  uint32_t high = numbers.given();
  EXPECT_TRUE(low <= high);
  EXPECT_TRUE(numbers.Next());
  EXPECT_EQ(numbers.given(), high - low);
  EXPECT_FALSE(numbers.Next());
}

}  // namespace
}  // namespace examples
