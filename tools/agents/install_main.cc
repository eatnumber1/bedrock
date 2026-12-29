// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// bazel run @bedrock//tools/agents:install
// Installs the guard in the main checkout of the checkout it is run in. Its
// argument is the guard.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/environment.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "tools/agents/agent_checkout.h"
#include "tools/agents/installed_guard.h"

namespace bedrock {
namespace {

absl::StatusOr<std::string> Install(std::string_view program) {
  ASSIGN_OR_RETURN(auto environment, ReadEnvironment());
  const std::string &workspace = environment["BUILD_WORKSPACE_DIRECTORY"];
  if (workspace.empty()) {
    return FailedPreconditionErrorBuilder() << "run this with `bazel run`";
  }
  ASSIGN_OR_RETURN(std::string text, ReadFileToString(program));
  ASSIGN_OR_RETURN(std::string pin, PinOf(workspace));
  std::string main = CheckoutOf(workspace).main;
  if (main.empty()) {
    return FailedPreconditionErrorBuilder()
           << "cannot identify the main checkout";
  }
  RETURN_IF_ERROR(InstallGuard(main, text, pin));
  return main;
}

}  // namespace
}  // namespace bedrock

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch: style 1.2).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  constexpr size_t kArguments = 2;  // its name is the first
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  if (args.size() != kArguments) {
    absl::FPrintF(stderr, "usage: install GUARD\n");
    return 1;
  }
  absl::StatusOr<std::string> main = bedrock::Install(args[1]);
  if (!main.ok()) {
    absl::FPrintF(stderr, "install: %s\n", main.status().ToString());
    return 1;
  }
  absl::PrintF("installed %s/%s/%s\n", *main, bedrock::kGuardDirectory,
               bedrock::kGuardName);
  return 0;
}
