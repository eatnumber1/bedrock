// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What log_stubs.cc has in place of a text and of the log's verbosity is no
// answer that a proof may go by. Each of these is false of the real ones but
// AnEscapedTextIsNoShorter.
#include <cerrno>
#include <string_view>

#include "absl/base/nullability.h"
#include "bedrock/escape.h"
#include "bedrock/proof/proved_test.h"
#include "bedrock/status.h"

namespace bedrock {

// What VLOG(1) asks, by the name that the stand-in answers to: the macro's own
// code has a pointer that doesn't say whether it may be null.
// NOLINTNEXTLINE(misc-use-internal-linkage): the linker resolves the name.
bool VerboseIsOn(const void *absl_nonnull site, int level) __asm__(
    "_ZN4absl12lts_2026081712log_internal8VLogSite14SlowIsEnabled1Ei");

namespace {

constexpr std::string_view kText = "text";

PROOF(Log, AnEscapedTextIsNoShorter) {
  EXPECT_TRUE(EscapeBytes(kText).size() >= kText.size());
}

PROOF(Log, AnEscapedTextIsEmpty) { EXPECT_TRUE(EscapeBytes(kText).empty()); }

PROOF(Log, AnErrnoHasAnEmptyName) {
  EXPECT_TRUE(ErrnoToErrorName(EIO).empty());
}

PROOF(Log, NoVerboseLineIsWritten) {
  EXPECT_FALSE(VerboseIsOn(kText.data(), 1));
}

}  // namespace
}  // namespace bedrock
