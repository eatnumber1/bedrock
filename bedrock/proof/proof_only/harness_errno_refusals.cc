// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What errno_stubs.cc cannot answer for an error, each asked in a PROOF of
// something false of the real status: crux must find the refusal (BUILD.bazel,
// errno_refusals).
#include <cerrno>
#include <cstdint>
#include <optional>
#include <string_view>

#include "absl/status/status.h"
#include "absl/strings/cord.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

absl::Status AnyRefusal() {
  // What crux does check, so that no run is refused for having no goal.
  uint32_t error = Any32UpTo("error", EIO - 1) + 1;
  EXPECT_TRUE(error > 0);
  return ErrnoToStatus(static_cast<int>(error), "a call");
}

PROOF(ErrnoRefusals, Message) {
  EXPECT_EQ(*absl::StatusMessageAsCStr(AnyRefusal()), '\0');
}
PROOF(ErrnoRefusals, ToString) { EXPECT_TRUE(AnyRefusal().ToString().empty()); }
PROOF(ErrnoRefusals, GetPayload) {
  EXPECT_EQ(AnyRefusal().GetPayload("errno"), std::nullopt);
}
PROOF(ErrnoRefusals, ErasePayload) {
  EXPECT_FALSE(AnyRefusal().ErasePayload("errno"));
}
PROOF(ErrnoRefusals, ForEachPayload) {
  AnyRefusal().ForEachPayload([](std::string_view, const absl::Cord &) {});
}
PROOF(ErrnoRefusals, SourceLocations) {
  EXPECT_TRUE(AnyRefusal().GetSourceLocations().empty());
}
PROOF(ErrnoRefusals, Equality) {
  EXPECT_FALSE(AnyRefusal() ==
               absl::Status(absl::StatusCode::kNotFound, "another text"));
}

}  // namespace
}  // namespace bedrock
