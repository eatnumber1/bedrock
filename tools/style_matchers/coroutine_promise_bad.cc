// Known-bad input of coroutine_promise.query: promise types and awaiters.
#include <coroutine>

namespace dcfs {

struct Promise;

struct ByAlias {
  using promise_type = Promise;  // HIT
};

struct Nested {
  struct promise_type {  // HIT
    Nested get_return_object();
    std::suspend_never initial_suspend() noexcept;
    std::suspend_never final_suspend() noexcept;
    void return_void();
    void unhandled_exception();
  };
};

template <typename T>
struct Template {
  using promise_type = T;  // HIT
  bool await_ready() const { return true; }  // HIT
  void await_suspend(std::coroutine_handle<>) const {}
  void await_resume() const {}
};

bool InstantiatesTheTemplate() { return Template<Promise>().await_ready(); }

struct Awaitable {
  std::suspend_never operator co_await() const { return {}; }  // HIT
};

struct Outside {};
std::suspend_never operator co_await(Outside) { return {}; }  // HIT

}  // namespace dcfs

template <>  // HIT
struct std::coroutine_traits<int, dcfs::Outside> {
  using promise_type = dcfs::Nested::promise_type;  // HIT
};
