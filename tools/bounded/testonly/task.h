// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TOOLS_BOUNDED_TESTONLY_TASK_H_
#define TOOLS_BOUNDED_TESTONLY_TASK_H_

#include <coroutine>

namespace dcfs {

// A task that is run by whoever awaits it, as co::Co is.
class Task {
 public:
  struct promise_type {
    struct Final {
      bool await_ready() const noexcept { return false; }
      std::coroutine_handle<> await_suspend(
          std::coroutine_handle<promise_type> ended) const noexcept {
        std::coroutine_handle<> next = ended.promise().waiter;
        return next ? next : std::noop_coroutine();
      }
      void await_resume() const noexcept {}
    };

    promise_type() = default;

    Task get_return_object() {
      return Task(std::coroutine_handle<promise_type>::from_promise(*this));
    }
    std::suspend_always initial_suspend() const noexcept { return {}; }
    Final final_suspend() const noexcept { return {}; }
    void return_value(int answer) { value = answer; }
    void unhandled_exception() {}

    int value = 0;
    std::coroutine_handle<> waiter;
  };

  explicit Task(std::coroutine_handle<promise_type> handle) : handle_(handle) {}
  Task(const Task &) = delete;
  Task &operator=(const Task &) = delete;
  Task(Task &&) = delete;
  Task &operator=(Task &&) = delete;
  ~Task() { handle_.destroy(); }

  bool await_ready() const { return false; }
  std::coroutine_handle<> await_suspend(std::coroutine_handle<> waiter) {
    handle_.promise().waiter = waiter;
    return handle_;
  }
  int await_resume() const { return handle_.promise().value; }

  // Runs it until it waits, as a function that it calls would.
  void Run() { handle_.resume(); }

 private:
  std::coroutine_handle<promise_type> handle_;
};

}  // namespace dcfs

#endif  // TOOLS_BOUNDED_TESTONLY_TASK_H_
