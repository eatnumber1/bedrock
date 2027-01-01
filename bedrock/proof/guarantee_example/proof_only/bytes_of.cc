// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/guarantee_example/proof_only/bytes_of.h"

#include <cstdint>
#include <span>
#include <string_view>

#include "bedrock/span_of.h"

namespace bedrock {

std::span<const uint8_t> BytesOf(std::string_view text) { return BlobOf(text); }

}  // namespace bedrock
