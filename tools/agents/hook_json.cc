// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/agents/hook_json.h"

#include <string>
#include <string_view>

#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "simdjson.h"

namespace bedrock {

std::string JsonString(std::string_view text) {
  bool valid = simdjson::validate_utf8(text);
  std::string out = "\"";
  for (char c : text) {
    auto byte = static_cast<unsigned char>(c);
    if (c == '"' || c == '\\') {
      absl::StrAppend(&out, "\\", std::string_view(&c, 1));
    } else if (c == '\n') {
      absl::StrAppend(&out, "\\n");
    } else if (absl::ascii_iscntrl(byte)) {
      absl::StrAppendFormat(&out, "\\u%04x", byte);
    } else if (!valid && !absl::ascii_isascii(byte)) {
      out.push_back('?');
    } else {
      out.push_back(c);
    }
  }
  out.push_back('"');
  return out;
}

}  // namespace bedrock
