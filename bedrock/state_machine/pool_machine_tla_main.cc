// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes a run of PoolMachine (PoolRuns) as TLA+: NAME.tla to --module and
// NAME.cfg to --config, for the --run NAME.
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_format.h"
#include "bedrock/proof/named_arguments.h"
#include "bedrock/span_of.h"
#include "bedrock/state_machine/pool_machine.h"
#include "bedrock/state_machine/state_machine.h"
#include "bedrock/state_machine/tla.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"

namespace {

absl::Status Write(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(
      bedrock::NamedArguments arguments,
      bedrock::ParseNamedArguments(args, {"run", "module", "config"}));
  for (const bedrock::PoolRun &run : bedrock::PoolRuns()) {
    if (run.name != arguments.Get("run")) continue;
    bedrock::PoolMachine machine(run.options);
    ASSIGN_OR_RETURN(
        bedrock::TlaModule tla,
        bedrock::MachineTla(run.name, machine, bedrock::PoolMachine::Start(),
                            machine.Claims(), run.states));
    RETURN_IF_ERROR(
        bedrock::WriteStringToFile(arguments.Get("module"), tla.module));
    return bedrock::WriteStringToFile(arguments.Get("config"), tla.config);
  }
  return bedrock::InvalidArgumentErrorBuilder()
         << "no run of the pool is called " << arguments.Get("run");
}

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> args =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::Status written =
      Write(std::vector<std::string>(args.begin(), args.end()));
  if (!written.ok()) {
    absl::FPrintF(stderr, "%s\n", written.ToString());
    return 1;
  }
  return 0;
}
