// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/guarantee_example/proof_only/place_of.h"

#include <array>
#include <bit>
#include <cstdint>
#include <string_view>

#include "bedrock/proof/guarantee_example/proof_only/bytes_of.h"

namespace bedrock {

bool IsItsPlace(int value) {
  auto text = std::bit_cast<std::array<char, sizeof(value)>>(value);
  return BytesOf(std::string_view(text.data(), text.size())).data() ==
         reinterpret_cast<const uint8_t *>(text.data());
}

}  // namespace bedrock
