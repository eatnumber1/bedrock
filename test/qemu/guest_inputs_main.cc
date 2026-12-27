// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// guest_inputs OUT NAME=FILE...: writes the archive that puts each FILE at
// /in/NAME of a guest (guest_files.h) to OUT, compressed with gzip.
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/guest_files.h"
#include "test/qemu/gzip_member.h"

namespace {

constexpr int kUsageStatus = 2;

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments =
      dcfs::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  if (arguments.empty()) {
    absl::FPrintF(stderr, "guest_inputs: want OUT NAME=FILE...\n");
    return kUsageStatus;
  }
  absl::btree_map<std::string, std::string> files;
  for (std::string_view argument : arguments.subspan(1)) {
    size_t equals = argument.find('=');
    if (equals == std::string_view::npos) {
      absl::FPrintF(stderr, "guest_inputs: want NAME=FILE, not %s\n", argument);
      return kUsageStatus;
    }
    absl::StatusOr<std::string> contents =
        dcfs::ReadFileToString(argument.substr(equals + 1));
    if (!contents.ok()) {
      absl::FPrintF(stderr, "guest_inputs: %s\n", contents.status().ToString());
      return 1;
    }
    files[argument.substr(0, equals)] = *std::move(contents);
  }
  absl::StatusOr<std::string> archive = dcfs::GuestInputsArchive(files);
  if (!archive.ok()) {
    absl::FPrintF(stderr, "guest_inputs: %s\n", archive.status().ToString());
    return 1;
  }
  absl::StatusOr<std::string> member = dcfs::GzipMember(*archive);
  if (!member.ok()) {
    absl::FPrintF(stderr, "guest_inputs: %s\n", member.status().ToString());
    return 1;
  }
  if (absl::Status written =
          dcfs::WriteStringToFile(arguments.front(), *member);
      !written.ok()) {
    absl::FPrintF(stderr, "guest_inputs: %s\n", written.ToString());
    return 1;
  }
  return 0;
}
