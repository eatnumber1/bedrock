// What the examples of blocking calls in coroutines call, for
// the matchers of coroutines and //tools/blocking: stand-ins for ringwork's
// `co` and for bedrock's wrappers.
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

template <typename T>
class Co : public Task {};
template <typename T>
class ShieldedCo : public Task {};
template <typename T>
class CancellableCo : public Task {};
template <typename... T>
class CoGroup : public Task {};
template <typename T>
class NextValue : public Task {};
class IsCancelled : public Task {};

// A coroutine that is awaited before what it refers to goes, as co::Co is.
template <typename T>
class [[clang::coro_return_type, clang::coro_lifetimebound]] Bound {
 public:
  struct promise_type {
    Bound get_return_object() { return Bound(); }
    std::suspend_never initial_suspend() noexcept { return {}; }
    std::suspend_never final_suspend() noexcept { return {}; }
    void return_value(T) {}
    void unhandled_exception() {}
  };

  Bound() = default;
  Bound(const Bound &) = delete;
  Bound &operator=(const Bound &) = delete;
};

// What runs one for code that is no coroutine, as co::Request does.
class Start {
 public:
  explicit Start(Bound<int>) {}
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
