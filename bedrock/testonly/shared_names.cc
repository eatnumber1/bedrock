// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/testonly/shared_names.h"

#include <fcntl.h>

// include-cleaner looks for WIFEXITED in <stdlib.h>.
// NOLINTNEXTLINE(modernize-deprecated-headers): the macros' header
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/log/check.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/environment.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/debug_types.h"
#include "bedrock/testonly/instruction_pins.h"
#include "bedrock/testonly/shared_places.h"
#include "bedrock/testonly/shared_record.h"
#include "bedrock/testonly/shared_trace.h"
#include "bedrock/testonly/test_argument.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;

// The arguments that shared_memory_test.bzl and shared_memory_guest.bzl set:
// the files' paths.
constexpr std::string_view kList = "shared_list";
constexpr std::string_view kDwarfdump = "dwarfdump";
constexpr std::string_view kSymbolizer = "symbolizer";
// Those of a guest's alone. The records have a comma between them.
constexpr std::string_view kRecords = "shared_records";
constexpr std::string_view kProgram = "shared_program";

// What the program that `argv` names prints.
absl::StatusOr<std::string> Output(const std::vector<std::string> &argv) {
  ASSIGN_OR_RETURN(ProgramRun run,
                   RunProgram(argv.front(), argv, Capture::kStdout));
  if (!WIFEXITED(run.wait_status) || WEXITSTATUS(run.wait_status) != 0) {
    return InternalErrorBuilder() << argv.front() << " failed";
  }
  return std::move(run.output);
}

absl::StatusOr<std::string> Symbols(
    std::string_view program, std::string_view prefix,
    const absl::btree_set<uint64_t> &addresses) {
  std::vector<std::string> argv = {TestArgument(kSymbolizer), "--addresses",
                                   absl::StrCat("--obj=", program)};
  // Without one it reads them from its input.
  if (addresses.empty()) return "";
  for (uint64_t address : addresses) {
    argv.push_back(absl::StrCat(prefix, "0x", absl::Hex(address)));
  }
  return Output(argv);
}

struct Unmap {
  size_t size;
  void operator()(void *absl_nonnull text) const {
    CHECK_OK(syscalls::munmap(text, size));
  }
};
using MappedText = std::unique_ptr<void, Unmap>;

// The debug information of `program` as text. That of a large program is more
// than a gigabyte, so it is a file, of which the kernel keeps what it has room
// for.
absl::StatusOr<absl_nonnull MappedText> DebugText(std::string_view program) {
  std::string path = absl::StrCat(::testing::TempDir(), "/debug_info");
  RETURN_IF_ERROR(Output({TestArgument(kDwarfdump), "--debug-info", "-o", path,
                          std::string(program)})
                      .status());
  ASSIGN_OR_RETURN(FileDescriptor file,
                   BackingOpenat(DirFd::kCwd, path, O_RDONLY));
  ASSIGN_OR_RETURN(off_t bytes, FileSize(path));
  auto size = static_cast<size_t>(bytes);
  ASSIGN_OR_RETURN(
      void *absl_nonnull text,
      syscalls::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, file, 0));
  return MappedText(text, Unmap{size});
}

}  // namespace

absl::StatusOr<std::vector<NamedRecord>> NameRecords(
    const std::vector<SharedRecord> &records, std::string_view program) {
  AskedAddresses asked;
  for (const SharedRecord &record : records) {
    for (const SharedBytes &shared : record.orders) {
      AddAddresses(shared, asked);
    }
  }
  ASSIGN_OR_RETURN(std::string code, Symbols(program, "", asked.code));
  ASSIGN_OR_RETURN(std::string data, Symbols(program, "DATA ", asked.data));
  ASSIGN_OR_RETURN(auto variables, ParseVariables(data));
  ASSIGN_OR_RETURN(MappedText dump, DebugText(program));
  SourcePlaces places = ParseSourcePlaces(code);
  DebugTypes types(std::string_view(static_cast<const char *>(dump.get()),
                                    dump.get_deleter().size));
  std::vector<NamedRecord> named;
  for (const SharedRecord &record : records) {
    NamedRecord &one = named.emplace_back();
    one.pair = record.pair;
    for (size_t order = 0; order < kOrders; ++order) {
      ASSIGN_OR_RETURN(
          one.orders.at(order),
          PlacesOf(record.orders.at(order), places, variables, types),
          _ << record.pair);
    }
  }
  return named;
}

absl::StatusOr<std::vector<NamedRecord>> ReadNamedRecords() {
  std::string paths = TestArgument(kRecords);
  std::vector<SharedRecord> records;
  for (std::string_view path : absl::StrSplit(paths, ',')) {
    ASSIGN_OR_RETURN(std::string text, ReadFileToString(path));
    ASSIGN_OR_RETURN(SharedRecord record, ParseSharedRecord(text), _ << path);
    records.push_back(std::move(record));
  }
  return NameRecords(records, TestArgument(kProgram));
}

void ExpectSharedList(const std::vector<NamedRecord> &records) {
  absl::btree_map<std::string, std::string> rows;
  for (const NamedRecord &record : records) {
    rows.merge(
        RowsOf(record.pair, record.orders.front(), record.orders.back()));
  }
  std::string path = TestArgument(kList);
  ASSERT_OK_AND_ASSIGN(std::string text, ReadFileToString(path));
  std::vector<std::string> failures =
      CompareSharedList(ParseSharedList(text), rows);
  if (failures.empty()) return;
  std::string outputs = ReadEnvironment().at("TEST_UNDECLARED_OUTPUTS_DIR");
  EXPECT_THAT(WriteStringToFile(absl::StrCat(outputs, "/", NameOf(path)),
                                RenderSharedList(text, rows)),
              IsOk());
  ADD_FAILURE() << absl::StrJoin(failures, "\n") << "\n"
                << HowToCopy(outputs, path);
}

}  // namespace bedrock
