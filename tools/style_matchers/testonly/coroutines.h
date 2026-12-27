// What the examples of blocking calls in coroutines call, for
// blocking_in_coroutine.query and //tools/blocking: stand-ins for ringwork's `co` and for bedrock's wrappers.
#ifndef TOOLS_STYLE_MATCHERS_TESTONLY_COROUTINES_H_
#define TOOLS_STYLE_MATCHERS_TESTONLY_COROUTINES_H_

#include <coroutine>
#include <string_view>

#include "absl/functional/function_ref.h"
#include "bedrock/blocking.h"

namespace co {

class Task {
 public:
  struct promise_type {
    Task get_return_object() { return {}; }
    std::suspend_never initial_suspend() noexcept { return {}; }
    std::suspend_never final_suspend() noexcept { return {}; }
    void return_value(int) {}
    void unhandled_exception() {}
  };

  bool await_ready() const { return true; }
  void await_suspend(std::coroutine_handle<>) const {}
  int await_resume() const { return 0; }
};

class Blocking : public Task {
 public:
  explicit Blocking(absl::FunctionRef<int()>) {}
  Blocking(int &, absl::FunctionRef<int()>) {}
};

class OnRing : public Task {
 public:
  OnRing(std::string_view, absl::FunctionRef<void(int &)>,
         absl::FunctionRef<int()>) {}
};

namespace syscalls {
Task read(int fd);
}  // namespace syscalls

}  // namespace co

namespace bedrock {

int RunProgram(std::string_view program);

namespace syscalls {
int read(int fd);
unsigned int getuid();
}  // namespace syscalls

}  // namespace bedrock

#endif  // TOOLS_STYLE_MATCHERS_TESTONLY_COROUTINES_H_
