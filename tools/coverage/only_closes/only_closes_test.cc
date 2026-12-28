// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Which lines only close what is open (only_closes.h). Proved for every line of
// kLine bytes: it is one if and only if, before the first `//`, there is
// something that closes and nothing but that, blanks, `;` and `,`.
//
// Not covered: a longer line.
#include "tools/coverage/only_closes/only_closes.h"

#include <array>
#include <cstddef>
#include <string_view>

#include "bedrock/proof/proved_test.h"
#include "bedrock/syscalls_proof/any_bytes.h"

namespace bedrock {
namespace {

// chosen: 6, room for a closer, a `;`, a blank, a comment and a byte of it.
constexpr size_t kLine = 6;

bool Closes(char byte) { return byte == '}' || byte == ')' || byte == ']'; }

bool MayStandBeside(char byte) {
  return byte == ' ' || byte == '\t' || byte == ';' || byte == ',';
}

PROOF(OnlyClosesTest, AskedOfEveryLine) {
  std::array<char, kLine> bytes = {};
  FillWithAnyBytes(bytes);
  bool only_closes = OnlyCloses(std::string_view(bytes.data(), bytes.size()));

  size_t code = 0;  // how long the line is without its comment
  while (code < kLine &&
         (code + 1 == kLine || bytes[code] != '/' || bytes[code + 1] != '/')) {
    ++code;
  }
  bool one_closes = false;
  bool another_byte = false;
  for (size_t at = 0; at < code; ++at) {
    one_closes |= Closes(bytes[at]);
    another_byte |= !Closes(bytes[at]) && !MayStandBeside(bytes[at]);
  }
  EXPECT_EQ(only_closes, one_closes && !another_byte);
  bool has_comment = code < kLine;
  SOMETIMES(only_closes && has_comment);
  SOMETIMES(!only_closes && one_closes);
}

}  // namespace
}  // namespace bedrock
