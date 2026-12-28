// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A coroutine of the same name as one of example.cc. The linker renames one of
// the two, whose work has no maximum.
#include <string_view>

#include "absl/base/nullability.h"
#include "tools/bounded/testonly/task.h"

namespace dcfs::works {
namespace {

[[gnu::noinline]] Task InATwin(std::string_view text) {
  int hash = 0;
  for (char byte : text) hash = hash * 31 + byte;
  co_return hash;
}

// The end of the first one ends all the others.
[[gnu::noinline]] Task InARecursiveTwin(int left) {
  if (left == 0) co_return 0;
  co_return co_await InARecursiveTwin(left - 1);
}

}  // namespace

Task AwaitsTheRecursiveTwin(int left) {
  co_return co_await InARecursiveTwin(left);
}

Task AwaitsOneTwin(std::string_view text) { co_return co_await InATwin(text); }

// A method in example.cc has the second name. In its file LLVM would put the
// first one in place of it.
extern "C" int bedrock_example_hash(const void *absl_nonnull /*self*/,
                                    std::string_view text) {
  int hash = 0;
  for (char byte : text) hash = hash * 31 + byte;
  return hash;
}
extern "C" [[gnu::alias("bedrock_example_hash")]] int bedrock_example_alias(
    const void *absl_nonnull self, std::string_view text);

}  // namespace dcfs::works
