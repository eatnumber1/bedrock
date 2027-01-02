// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What quote_size.txt, quote_frame.txt and quote_sets.txt prove of
// QuoteForCurl: its guarantee (curl_quote.h), for a text and a buffer of any
// size. Here is only what its loop keeps.
#include <cstddef>
#include <span>
#include <string_view>

#include "absl/base/nullability.h"
// The invariants are of Quoted, which only that file has.
// NOLINTNEXTLINE(bugprone-suspicious-include): its type is in no header.
#include "bedrock/curl_quote.cc"
#include "bedrock/curl_quote.h"
#include "bedrock/equivalence/object.h"
#include "bedrock/proof/guaranteed.h"

template struct bedrock::ClaimsOf<&bedrock::QuoteForCurl>;

// The names that the specifications have.
extern "C" {
bool StaysInRoom(const bedrock::Quoted &quoted, const std::string_view &text,
                 const std::span<char> &out);
bool LeavesThePlace(const bedrock::Quoted &quoted, const std::string_view &text,
                    const std::span<char> &out,
                    const std::byte *absl_nonnull place, std::byte was);
bool LeavesThePlaceSet(const bedrock::Quoted &quoted,
                       const std::string_view &text, const std::span<char> &out,
                       const std::byte *absl_nonnull place);
}

// `place` and `was` are those of ChangesNoMore (bedrock/proof/guaranteed.h).
bool LeavesThePlace(const bedrock::Quoted &quoted, const std::string_view &text,
                    const std::span<char> &out,
                    const std::byte *absl_nonnull place, std::byte was) {
  return LeavesThePlaceSet(quoted, text, out, place) && *place == was;
}
// The same of SetsWhatItChanges.
bool LeavesThePlaceSet(const bedrock::Quoted &quoted,
                       const std::string_view &text, const std::span<char> &out,
                       const std::byte *absl_nonnull place) {
  return StaysInRoom(quoted, text, out) && bedrock_is_set(place, 1);
}
bool StaysInRoom(const bedrock::Quoted &quoted, const std::string_view &text,
                 const std::span<char> &out) {
  // `full` is a bool, which the loop could have left as any byte.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  return *reinterpret_cast<const unsigned char *>(&quoted.full) <= 1 &&
         quoted.out.data() == out.data() && quoted.out.size() == out.size() &&
         quoted.size <= out.size() &&
         (quoted.size == 0 || bedrock_is_set(out.data(), quoted.size)) &&
         bedrock::Guarantee<&bedrock::QuoteForCurl>::Requires(text, out);
}
