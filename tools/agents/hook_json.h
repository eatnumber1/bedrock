// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TOOLS_AGENTS_HOOK_JSON_H_
#define BEDROCK_TOOLS_AGENTS_HOOK_JSON_H_

#include <string>
#include <string_view>

namespace bedrock {

// `text` as a JSON string. In a text that is not UTF-8, as a process may have
// for its name, each byte that is not ASCII becomes `?`.
std::string JsonString(std::string_view text);

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_AGENTS_HOOK_JSON_H_
