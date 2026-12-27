// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// by_value_test.cc's proof for a module that is `ready` (crux.bzl), with
// nothing in it that crux-llvm needs rewritten.
#include <cstdint>

#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proof_only/own_argument.h"

int main() {
  auto value = static_cast<uint32_t>(bedrock::CrucibleInt64("value"));
  bedrock::Large large{.values = {value}};
  uint32_t changed = bedrock::ChangeBoth(large, large.values.data());
  bedrock::CrucibleAssert(static_cast<uint8_t>(changed == value + 1),
                          "the function's own", 0);
  bedrock::CrucibleAssert(static_cast<uint8_t>(large.values[0] == value + 2),
                          "the caller's own", 0);
  return 0;
}
