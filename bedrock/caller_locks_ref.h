// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_CALLER_LOCKS_REF_H_
#define BEDROCK_CALLER_LOCKS_REF_H_

#include <concepts>
#include <type_traits>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/functional/function_ref.h"

namespace bedrock {

template <typename Signature>
class CallerLocksRef;

// An absl::FunctionRef for a method that calls it before it returns, or before
// its co_await ends, and so under its caller's locks. It may be given a lambda
// that is marked as needing the lock that guards the object, where the lint
// refuses it elsewhere (tools/tidy_plugin/README.md, bedrock-unseen-lock-call).
// Nothing checks that the method neither keeps it nor calls it on another
// thread.
template <typename Result, typename... Arguments>
class CallerLocksRef<Result(Arguments...)> {
 public:
  template <typename Call>
    requires(!std::same_as<std::remove_cvref_t<Call>, CallerLocksRef> &&
             std::is_invocable_r_v<Result, Call &, Arguments...>)
  // NOLINTNEXTLINE(google-explicit-constructor): as of an absl::FunctionRef
  CallerLocksRef(const Call &call ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : call_(call) {}

  Result operator()(Arguments... arguments) const {
    return call_(std::forward<Arguments>(arguments)...);
  }

 private:
  absl::FunctionRef<Result(Arguments...)> call_;
};

}  // namespace bedrock

#endif  // BEDROCK_CALLER_LOCKS_REF_H_
