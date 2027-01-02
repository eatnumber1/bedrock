// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Judges the output of one crux-llvm run, by verdict.h: the arguments are the
// mode, the file, and for `found` what the disproved check must name; for a
// proof, the ends that it has to come to.
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/verdict.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"

namespace {

constexpr size_t kWithoutWhat = 3;  // the program, the mode, the file
constexpr size_t kWithWhat = 4;     // and what is found
constexpr size_t kMode = 1;
constexpr size_t kFile = 2;
constexpr int kUsage = 2;

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  std::string_view mode = args.size() > kMode ? args[kMode] : "";
  bool is_proof = mode == "valid" || mode == "merged";
  if (args.size() < kWithoutWhat || (!is_proof && args.size() > kWithWhat)) {
    absl::PrintF(
        "usage: verdict_main valid|merged|empty|found CRUX_OUTPUT "
        "[WHAT]; valid|merged take more than one\n");
    return kUsage;
  }
  absl::StatusOr<std::string> text = bedrock::ReadFileToString(args[kFile]);
  if (!text.ok()) {
    absl::PrintF("%s\n", text.status().ToString());
    return kUsage;
  }
  std::vector<std::string_view> named(args.begin() + kWithoutWhat, args.end());
  bedrock::Verdict verdict =
      is_proof ? bedrock::JudgeEnds(mode, *text, named)
               : bedrock::Judge(mode, *text, named.empty() ? "" : named[0]);
  absl::PrintF("%s\n", verdict.report);
  return verdict.green ? 0 : 1;
}
