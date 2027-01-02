// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_BYTES_OF_H_
#define BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_BYTES_OF_H_

#include <cstdint>
#include <span>
#include <string_view>

#include "bedrock/guarantee.h"

namespace bedrock {

// BlobOf, but not in line, so that a caller's proof is over its stand-in.
std::span<const uint8_t> BytesOf(std::string_view text);

template <>
struct Guarantee<&BytesOf> {
  static bool Requires(std::string_view) { return true; }
  static bool Allows(std::string_view text, std::span<const uint8_t> answer) {
    return answer.data() == reinterpret_cast<const uint8_t *>(text.data()) &&
           answer.size() == text.size();
  }
};

}  // namespace bedrock

#endif  // BEDROCK_PROOF_GUARANTEE_EXAMPLE_PROOF_ONLY_BYTES_OF_H_
