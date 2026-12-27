// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// guest_inputs NAME=FILE...: writes the archive that puts each FILE at /in/NAME
// of a guest (guest_files.h) to standard output, not compressed.
#include <cstddef>
#include <cstdio>
#include <ios>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>

#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/guest_files.h"

namespace {

constexpr int kUsageStatus = 2;

}  // namespace

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  absl::btree_map<std::string, std::string> files;
  for (std::string_view argument :
       dcfs::SpanOf(argv, static_cast<size_t>(argc)).subspan(1)) {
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
  std::cout.write(archive->data(),
                  static_cast<std::streamsize>(archive->size()));
  if (!std::cout.flush()) {
    absl::FPrintF(stderr, "guest_inputs: cannot write the archive\n");
    return 1;
  }
  return 0;
}
