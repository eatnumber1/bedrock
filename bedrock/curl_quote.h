// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A text as a quoted value of curl's configuration (curl(1), "-K, --config").
#ifndef BEDROCK_CURL_QUOTE_H_
#define BEDROCK_CURL_QUOTE_H_

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

namespace bedrock {

// The most that the quoted form of a text of `size` bytes takes.
constexpr size_t CurlQuotedSize(size_t size) { return (2 * size) + 2; }

// Writes `text` into `out` between double quotes, with '\' and '"' after a
// '\', and line feeds, carriage returns, tabs and vertical tabs as \n, \r, \t
// and \v, so that the value stays on its line. Returns the length, or nullopt
// for a text with a NUL, which curl cannot carry, or if `out` is too short.
std::optional<size_t> QuoteForCurl(std::string_view text, std::span<char> out);

}  // namespace bedrock

#endif  // BEDROCK_CURL_QUOTE_H_
