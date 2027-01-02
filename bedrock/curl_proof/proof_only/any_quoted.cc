// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What any_quoted.txt proves of CurlQuoted: nothing in it is undefined, for a
// text of any size. QuoteForCurl is there by its guarantee alone.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/statusor.h"
// The prover needs the code of CurlQuoted in the program that it reads.
// NOLINTNEXTLINE(bugprone-suspicious-include): the library has no source here.
#include "bedrock/curl.cc"
#include "bedrock/curl_quote.h"
#include "bedrock/equivalence/object.h"
#include "bedrock/proof/guaranteed.h"

template struct bedrock::StandInFor<&bedrock::QuoteForCurl>;

// The names that any_quoted.txt has.
extern "C" {
bool AShortTextIsQuoted(std::string_view text);
bool ALongTextIsQuoted(std::string_view text);
bool GivesItself(const void *absl_nonnull builder,
                 const void *absl_nonnull text, const void *absl_nonnull same);
bool GivesABlock(size_t size, const void *absl_nullable block);
}

namespace {

// chosen: what absl::FixedArray has on the stack, with CurlQuotedSize. Apart,
// since the prover does not follow an address that is there or on the heap.
constexpr size_t kLongestOnTheStack = 127;

uintptr_t AddressOf(const void *absl_nullable place) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): as a number.
  return reinterpret_cast<uintptr_t>(place);
}

// Whether the text is there and set: none goes past the end of the addresses.
// And whether its quoted form can be there: no object is larger than
// PTRDIFF_MAX.
bool IsText(std::string_view text) {
  return text.empty() ||
         (text.data() != nullptr && text.size() <= (PTRDIFF_MAX - 2) / 2 &&
          text.size() <= UINTPTR_MAX - AddressOf(text.data()) &&
          bedrock_is_set(text.data(), text.size()));
}

// So that the answer is used. That it is one is claimed, not which.
bool IsAnAnswer(const absl::StatusOr<std::string> &quoted) {
  return quoted.ok() == quoted.status().ok();
}

}  // namespace

bool AShortTextIsQuoted(std::string_view text) {
  if (!IsText(text) || text.size() > kLongestOnTheStack) return true;
  return IsAnAnswer(bedrock::CurlQuoted(text));
}
bool ALongTextIsQuoted(std::string_view text) {
  if (!IsText(text) || text.size() <= kLongestOnTheStack) return true;
  return IsAnAnswer(bedrock::CurlQuoted(text));
}

// What `builder << text` returns.
bool GivesItself(const void *absl_nonnull builder,
                 const void *absl_nonnull /*text*/,
                 const void *absl_nonnull same) {
  return same == builder;
}
// What `new` returns: no block goes past the end of the addresses.
bool GivesABlock(size_t size, const void *absl_nullable block) {
  return block != nullptr && size <= UINTPTR_MAX - AddressOf(block);
}
