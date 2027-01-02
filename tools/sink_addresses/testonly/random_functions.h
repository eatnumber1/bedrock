// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The functions of random_functions_main, compiled twice.
#ifndef BEDROCK_TOOLS_SINK_ADDRESSES_TESTONLY_RANDOM_FUNCTIONS_H_
#define BEDROCK_TOOLS_SINK_ADDRESSES_TESTONLY_RANDOM_FUNCTIONS_H_

#include <array>
#include <cstddef>
#include <cstdint>

namespace bedrock {

inline constexpr size_t kPlaces = 6;

struct Part {
  Part *_Nonnull next;
  uint64_t *_Nullable kept;
  std::array<uint64_t, kPlaces> places;
};

// Notes the place, and changes what is there.
void Use(uint64_t *_Nonnull place);

// Calls the function of this number, if there is one. Returns whether there is.
bool CallPlain(int number, Part *_Nonnull part, uint64_t n);
bool CallSunk(int number, Part *_Nonnull part, uint64_t n);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_SINK_ADDRESSES_TESTONLY_RANDOM_FUNCTIONS_H_
