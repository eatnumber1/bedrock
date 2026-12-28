// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// dpkg_status PACKAGES CONTROLS OUT: writes a tar with /var/lib/dpkg/status of
// the PACKAGES packages whose control files the tar CONTROLS has
// (debian_packages.bzl).
#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "third_party/debian/dpkg_status.h"
#include "third_party/debian/tar_entries.h"

namespace {

absl::Status Run(std::string_view count, std::string_view controls,
                 std::string_view out) {
  constexpr mode_t kReadable = 0644;
  // The time that rules_distroless gives the file: 2023, in January.
  constexpr int64_t kTime = 1672560000;
  size_t packages = 0;
  if (!absl::SimpleAtoi(count, &packages)) {
    return bedrock::InvalidArgumentErrorBuilder() << "PACKAGES is a number";
  }
  ASSIGN_OR_RETURN(std::string tar, bedrock::ReadFileToString(controls));
  ASSIGN_OR_RETURN(std::string list, dcfs::DpkgStatus(tar, packages));
  dcfs::TarEntry entry;
  entry.name = "./var/lib/dpkg/status";
  entry.mode = kReadable;
  entry.mtime = kTime;
  entry.contents = list;
  ASSIGN_OR_RETURN(std::string text, dcfs::WriteTar(std::span(&entry, 1)));
  return bedrock::WriteStringToFile(out, text);
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  constexpr size_t kArguments = 3;
  if (arguments.size() != kArguments) {
    absl::FPrintF(stderr, "usage: dpkg_status PACKAGES CONTROLS OUT\n");
    return 2;
  }
  absl::Status status = Run(arguments[0], arguments[1], arguments[2]);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "dpkg_status: %s\n", status.ToString());
  return 1;
}
