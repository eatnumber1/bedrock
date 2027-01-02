// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A text as a quoted value of curl's configuration (curl(1), "-K, --config").
#ifndef BEDROCK_CURL_QUOTE_H_
#define BEDROCK_CURL_QUOTE_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "bedrock/equivalence/object.h"
#include "bedrock/guarantee.h"

namespace bedrock {

// The most that the quoted form of a text of `size` bytes takes.
constexpr size_t CurlQuotedSize(size_t size) { return (2 * size) + 2; }

// Writes `text` into `out` between double quotes, with '\' and '"' after a
// '\', and line feeds, carriage returns, tabs and vertical tabs as \n, \r, \t
// and \v, so that the value stays on its line. Returns the length, or nullopt
// for a text with a NUL, which curl cannot carry, or if `out` is too short.
std::optional<size_t> QuoteForCurl(std::string_view text, std::span<char> out);

// Proved by //bedrock/curl_proof:quote. Which bytes it wrote is not said, but
// that each of them is set.
template <>
struct Guarantee<&QuoteForCurl> {
  // That both are in memory: no object is larger than PTRDIFF_MAX, and none
  // goes past the end of the addresses. And that the text is set.
  static bool Requires(std::string_view text, std::span<char> out) {
    return IsThere(text) && IsThere(out) && IsSet(text);
  }
  static std::array<Bytes, 1> Changes(std::string_view /*text*/,
                                      std::span<char> out) {
    return {{{.first = out.data(), .size = out.size()}}};
  }
  static bool Allows(std::string_view /*text*/, std::span<char> out,
                     std::optional<size_t> answer) {
    return !answer.has_value() ||
           (*answer <= out.size() && IsSet(out.first(*answer)));
  }

 private:
  static bool IsThere(std::span<const char> bytes) {
    if (bytes.empty()) return true;
    // Only the number of the address says where the addresses end.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): a number.
    auto begin = reinterpret_cast<uintptr_t>(bytes.data());
    return begin != 0 && bytes.size() <= PTRDIFF_MAX &&
           bytes.size() <= UINTPTR_MAX - begin &&
           bedrock_has_object(bytes.data(), bytes.size());
  }
  static bool IsSet(std::span<const char> bytes) {
    return bytes.empty() || bedrock_is_set(bytes.data(), bytes.size());
  }
};

}  // namespace bedrock

#endif  // BEDROCK_CURL_QUOTE_H_
