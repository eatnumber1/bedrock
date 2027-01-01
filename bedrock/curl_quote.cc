// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/curl_quote.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

namespace bedrock {
namespace {

// The bytes written into `out`, as far as there is room.
struct Quoted {
  std::span<char> out;
  size_t size = 0;
  bool full = false;

  void Add(char c) {
    if (size == out.size()) {
      full = true;
      return;
    }
    out[size++] = c;
  }
};

}  // namespace

std::optional<size_t> QuoteForCurl(std::string_view text, std::span<char> out) {
  Quoted quoted{.out = out};
  quoted.Add('"');
  // `text` is what is left of it, which is all that the proof needs to know.
  for (; !text.empty(); text.remove_prefix(1)) {
    char c = text.front();
    if (c == '\0') return std::nullopt;
    char letter = c;
    switch (c) {
      case '\n':
        letter = 'n';
        break;
      case '\r':
        letter = 'r';
        break;
      case '\t':
        letter = 't';
        break;
      case '\v':
        letter = 'v';
        break;
      default:
        break;
    }
    if (letter != c || c == '\\' || c == '"') quoted.Add('\\');
    quoted.Add(letter);
  }
  quoted.Add('"');
  if (quoted.full) return std::nullopt;
  return quoted.size;
}

}  // namespace bedrock
