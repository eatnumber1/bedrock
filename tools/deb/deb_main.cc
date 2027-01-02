// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Writes a Debian package for the rule deb_package (deb.bzl):
//   deb OUT [--field NAME VALUE | --file PATH MODE SOURCE
//            | --script NAME SOURCE | --conffile PATH]...
// MODE is octal. SOURCE is the file with the contents.
#include <sys/types.h>

#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"
#include "tools/deb/deb.h"

namespace {

using bedrock::InvalidArgumentErrorBuilder;
using bedrock::ReadFileToString;
using Arguments = std::span<const std::string>;

absl::StatusOr<dcfs::DebFile> ReadDebFile(std::string_view path,
                                          std::string_view mode,
                                          std::string_view source) {
  dcfs::DebFile file;
  file.path = path;
  for (char digit : mode) {
    if (digit < '0' || digit > '7') {
      return InvalidArgumentErrorBuilder() << "Not an octal mode: " << mode;
    }
    // source: chmod(1), which writes a mode so.
    constexpr mode_t kOctal = 010;
    file.mode = (file.mode * kOctal) + static_cast<mode_t>(digit - '0');
  }
  ASSIGN_OR_RETURN(file.contents, ReadFileToString(source));
  return file;
}

// Takes an option and its values off the front of `arguments`.
absl::Status TakeOption(Arguments &arguments, dcfs::DebPackage &package) {
  const std::string &option = arguments[0];
  size_t values = 0;
  // What --file has, the most of all.
  constexpr size_t kFileValues = 3;
  if (option == "--field" && arguments.size() > 2) {
    values = 2;
    package.fields.emplace_back(arguments[1], arguments[2]);
  } else if (option == "--file" && arguments.size() > kFileValues) {
    values = kFileValues;
    ASSIGN_OR_RETURN(dcfs::DebFile file, ReadDebFile(arguments[1], arguments[2],
                                                     arguments[kFileValues]));
    package.files.push_back(file);
  } else if (option == "--script" && arguments.size() > 2) {
    values = 2;
    ASSIGN_OR_RETURN(std::string text, ReadFileToString(arguments[2]));
    package.scripts.emplace_back(arguments[1], text);
  } else if (option == "--conffile" && arguments.size() > 1) {
    values = 1;
    package.conffiles.emplace_back(arguments[1]);
  } else {
    return InvalidArgumentErrorBuilder()
           << "No such option, or too few values: " << option;
  }
  arguments = arguments.subspan(1 + values);
  return absl::OkStatus();
}

absl::Status Run(Arguments arguments) {
  if (arguments.empty()) {
    return InvalidArgumentErrorBuilder() << "OUT is needed";
  }
  const std::string &out = arguments[0];
  arguments = arguments.subspan(1);
  dcfs::DebPackage package;
  while (!arguments.empty()) RETURN_IF_ERROR(TakeOption(arguments, package));
  ASSIGN_OR_RETURN(std::string deb, dcfs::WriteDeb(package));
  return bedrock::WriteStringToFile(out, deb);
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> words =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::Status status =
      Run(std::vector<std::string>(words.begin(), words.end()));
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "deb: %s\n", status.ToString());
  return 1;
}
