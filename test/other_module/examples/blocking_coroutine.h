// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef OTHER_MODULE_EXAMPLES_BLOCKING_COROUTINE_H_
#define OTHER_MODULE_EXAMPLES_BLOCKING_COROUTINE_H_

#include <coroutine>

namespace other {

// The least that a coroutine can return. ringwork has the real ones.
struct Started {
  // The language gives the names, and calls each function on the promise.
  // NOLINTBEGIN(readability-identifier-naming,readability-convert-member-functions-to-static)
  struct promise_type {
    Started get_return_object() { return {}; }
    std::suspend_never initial_suspend() noexcept { return {}; }
    std::suspend_never final_suspend() noexcept { return {}; }
    void return_void() {}
    void unhandled_exception() {}
  };
  // NOLINTEND(readability-identifier-naming,readability-convert-member-functions-to-static)
};

// Blocks in a function that it calls.
Started Saves(int size);

// Blocks as well, and says why.
Started SavesOnPurpose(int size);

}  // namespace other

#endif  // OTHER_MODULE_EXAMPLES_BLOCKING_COROUTINE_H_
