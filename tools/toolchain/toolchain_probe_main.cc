// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The program of //tools/toolchain:cc_toolchain_probe:
//
//   toolchain_probe CC AR LIB CLANG SOURCE PROGRAM TOOL...
//
// It prints what toolchain_hermetic.h and toolchain_test.cc read. A TOOL with
// no
// '/' is one beside AR. LIB is a library of the release's lib/ and CLANG the
// compiler of its bin/: a loaded file's real path is compared with their real
// directories. The link makes PROGRAM of SOURCE, which this writes.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "tools/toolchain/toolchain_hermetic.h"

namespace dcfs {
namespace {

std::string DirectoryOf(std::string_view path) {
  return std::string(path.substr(0, path.rfind('/')));
}

// Runs `argv` with the variables of `environment` too.
ProgramRun Run(
    const std::vector<std::string> &argv,
    std::span<const std::pair<std::string, std::string>> environment = {}) {
  absl::StatusOr<ProgramRun> run = RunProgram(
      argv.front(), argv, Capture::kOutput, {.environment = environment});
  if (run.ok()) return *std::move(run);
  return {.wait_status = -1, .output = run.status().ToString()};
}

// Runs `argv` with the loader's log in its output.
ProgramRun RunLogged(const std::vector<std::string> &argv) {
  std::vector<std::pair<std::string, std::string>> environment = {
      {"LD_DEBUG", "libs"}};
  return Run(argv, environment);
}

// The loader's log, each file followed by its real path.
std::string Records(std::string_view log) {
  return AddRealPaths(log, [](std::string_view path) {
    absl::StatusOr<std::string> real = syscalls::realpath(path);
    return real.ok() ? *real : std::string();
  });
}

void PrintVersion(const std::string &compiler) {
  ProgramRun run = Run({compiler, "--version"});
  absl::PrintF("== version\nCC=%s\n%s", compiler, run.output);
}

void PrintIncludes(const std::string &compiler) {
  ProgramRun run = Run({compiler, "-E", "-v", "-x", "c++", "/dev/null"});
  absl::PrintF("== include\n");
  bool is_in_list = false;
  for (std::string_view line : absl::StrSplit(run.output, '\n')) {
    if (line == "End of search list.") break;
    if (is_in_list) absl::PrintF("%s\n", line);
    if (line == "#include <...> search starts here:") is_in_list = true;
  }
}

void PrintFiles(const std::string &compiler) {
  absl::PrintF("== files\n");
  for (std::string_view name :
       {"libc.a", "libm.a", "crt1.o", "crti.o", "crtn.o"}) {
    ProgramRun run = Run({compiler, absl::StrCat("-print-file-name=", name)});
    absl::PrintF("%s=%s\n", name, absl::StripAsciiWhitespace(run.output));
  }
}

void PrintConfig(const std::string &compiler) {
  ProgramRun run =
      Run({compiler, "-v", "-x", "c++", "-fsyntax-only", "/dev/null"});
  absl::PrintF("== config\n");
  for (std::string_view line : absl::StrSplit(run.output, '\n')) {
    if (absl::ConsumePrefix(&line, "Configuration file: ")) {
      absl::PrintF("%s\n", line);
    }
  }
}

absl::Status PrintRoots(const std::string &library, const std::string &clang) {
  ASSIGN_OR_RETURN(std::string real_library, syscalls::realpath(library));
  ASSIGN_OR_RETURN(std::string real_clang, syscalls::realpath(clang));
  absl::PrintF("== roots\nlib_real=%s\nbin_real=%s\n",
               DirectoryOf(real_library), DirectoryOf(real_clang));
  return absl::OkStatus();
}

// The records of the link of `program`, and of each of `tools`.
absl::Status PrintRuns(const std::string &compiler, const std::string &source,
                       const std::string &program,
                       std::string_view tool_directory,
                       std::span<const std::string> tools) {
  RETURN_IF_ERROR(WriteStringToFile(source, "int main(void) { return 0; }\n"));
  ProgramRun link = RunLogged(
      {compiler, "-fuse-ld=lld", "-rtlib=compiler-rt", source, "-o", program});
  // A status as wait(2) gives it: 0 is success.
  std::string statuses = absl::StrCat("clang rc=", link.wait_status, "\n");
  std::string log;
  for (const std::string &tool : tools) {
    std::string path = absl::StrContains(tool, '/')
                           ? tool
                           : absl::StrCat(tool_directory, "/", tool);
    ProgramRun run = RunLogged({path, "--version"});
    absl::StrAppend(&statuses, path.substr(path.rfind('/') + 1),
                    " rc=", run.wait_status, "\n");
    absl::StrAppend(&log, run.output);
  }
  absl::PrintF("== tools\n%s== linker\n%s== loaded\n%s== link\n%s== end\n",
               statuses, Records(link.output), Records(log),
               syscalls::stat(program).ok() ? "LINK-OK\n" : "");
  return absl::OkStatus();
}

// The first of `arguments`, which loses it.
std::string TakeFirst(std::span<const std::string> &arguments) {
  std::string first = arguments.front();
  arguments = arguments.subspan(1);
  return first;
}

absl::Status Probe(std::span<const std::string> arguments) {
  constexpr size_t kFixedArguments = 6;  // all before the tools
  if (arguments.size() <= kFixedArguments) {
    return InvalidArgumentErrorBuilder()
           << "usage: CC AR LIB CLANG SOURCE PROGRAM TOOL...";
  }
  std::string compiler = TakeFirst(arguments);
  std::string archiver = TakeFirst(arguments);
  std::string library = TakeFirst(arguments);
  std::string clang = TakeFirst(arguments);
  std::string source = TakeFirst(arguments);
  std::string program = TakeFirst(arguments);
  PrintVersion(compiler);
  PrintIncludes(compiler);
  PrintFiles(compiler);
  PrintConfig(compiler);
  RETURN_IF_ERROR(PrintRoots(library, clang));
  return PrintRuns(compiler, source, program, DirectoryOf(archiver), arguments);
}

}  // namespace
}  // namespace dcfs

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch: style 1.2).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  // The one place argv gets a length (bedrock/span_of.h).
  std::span<char *absl_nonnull> argv_span =
      dcfs::SpanOf(argv, static_cast<size_t>(argc));
  std::vector<std::string> arguments(argv_span.begin() + 1, argv_span.end());
  absl::Status status = dcfs::Probe(arguments);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "toolchain_probe: %v\n", status);
  return 1;
}
