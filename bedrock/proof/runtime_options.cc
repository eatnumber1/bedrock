// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/runtime_options.h"

#include <cstddef>
#include <string>
#include <string_view>

#include "absl/status/statusor.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

using std::string_view_literals::operator""sv;

// The start of the first instruction, up to the number: movl $N,-0x80(%rbp),
// into rts_opts_enabled, the struct's first field.
constexpr std::string_view kBefore = "\xc7\x45\x80"sv;
// RtsOptsSafeOnly and RtsOptsAll of RtsOptsEnabledEnum.
constexpr char kSafeOnly = 3;
constexpr char kAll = 4;
// The rest of it, then the fields at 8, 32 and 24 bytes from the first:
//   movq $1,-0x78(%rbp)  rts_opts_suggestions = true
//   movq $0,-0x60(%rbp)  keep_cafs = false
//   movq $1,-0x68(%rbp)  rts_hs_main = true
constexpr std::string_view kAfter =
    "\0\0\0\x48\xc7\x45\x88\x01\0\0\0\x48\xc7\x45\xa0\0\0\0\0"
    "\x48\xc7\x45\x98\x01\0\0\0"sv;

}  // namespace

absl::StatusOr<std::string> WithEveryRuntimeOption(std::string program) {
  std::string code(kBefore);
  code += kSafeOnly;
  code += kAfter;
  size_t place = program.find(code);
  if (place == std::string::npos ||
      program.find(code, place + 1) != std::string::npos) {
    return InvalidArgumentErrorBuilder()
           << "not one place where main says which options the runtime takes: "
              "is this crux-llvm built by another GHC, or with -rtsopts?";
  }
  program[place + kBefore.size()] = kAll;
  return program;
}

}  // namespace bedrock
