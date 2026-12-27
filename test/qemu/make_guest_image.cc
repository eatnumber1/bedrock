// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// make_guest_image --sysroot TREE --out IMAGE [OPTION...] [FILE...]: writes the
// initramfs of a guest (guest_image.h), as the rules guest_initramfs and
// qemu_cc_test ask for it. An option adds one part, PATH being its place in the
// image:
//   --directory PATH      an empty directory
//   --file PATH=FILE      a file
//   --text PATH=TEXT      a file that holds TEXT
//   --program PATH=FILE   a program of the test
//   --link PATH=NAME      another name of the program /bin/NAME
//   --debian PATH=TREE    a program of a Debian tree, at its path there
// A FILE goes to /tests if its name ends in .sh, and to /bin if it is in a
// directory guest_bin.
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
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/guest_image.h"
#include "test/qemu/gzip_member.h"

namespace dcfs {
namespace {

struct Options {
  std::string out;
  GuestImageParts parts;
};

absl::Status AddOperand(const std::string &file, GuestImageParts &parts) {
  std::string name = file.substr(file.rfind('/') + 1);
  if (absl::EndsWith(name, ".sh")) {
    parts.files.emplace_back(absl::StrCat("tests/", name), file);
    return absl::OkStatus();
  }
  if (absl::EndsWith(file, absl::StrCat("/guest_bin/", name))) {
    parts.files.emplace_back(absl::StrCat("bin/", name), file);
    return absl::OkStatus();
  }
  return InvalidArgumentErrorBuilder()
         << file << " is neither a script (*.sh) nor in a guest_bin directory";
}

absl::Status TakeOption(std::string_view option, std::string value,
                        Options &options) {
  GuestImageParts &parts = options.parts;
  if (option == "--sysroot") {
    parts.sysroot = std::move(value);
    return absl::OkStatus();
  }
  if (option == "--out") {
    options.out = std::move(value);
    return absl::OkStatus();
  }
  if (option == "--directory") {
    parts.directories.push_back(std::move(value));
    return absl::OkStatus();
  }
  size_t equals = value.find('=');
  if (equals == std::string::npos) {
    return InvalidArgumentErrorBuilder()
           << option << " wants PATH=VALUE, not '" << value << "'";
  }
  GuestImageParts::Placed placed(value.substr(0, equals),
                                 value.substr(equals + 1));
  if (option == "--file") {
    parts.files.push_back(std::move(placed));
  } else if (option == "--text") {
    parts.texts.push_back(std::move(placed));
  } else if (option == "--program") {
    parts.programs.push_back(std::move(placed));
  } else if (option == "--link") {
    parts.links.push_back(std::move(placed));
  } else if (option == "--debian") {
    parts.debian_programs.push_back(std::move(placed));
  } else {
    return InvalidArgumentErrorBuilder() << "no option " << option;
  }
  return absl::OkStatus();
}

absl::StatusOr<Options> ParseArguments(std::span<const std::string> arguments) {
  Options options;
  for (size_t i = 0; i < arguments.size(); ++i) {
    const std::string &argument = arguments[i];
    if (!absl::StartsWith(argument, "--")) {
      RETURN_IF_ERROR(AddOperand(argument, options.parts));
      continue;
    }
    if (++i == arguments.size()) {
      return InvalidArgumentErrorBuilder() << argument << " wants a value";
    }
    RETURN_IF_ERROR(TakeOption(argument, arguments[i], options));
  }
  if (options.out.empty() || options.parts.sysroot.empty()) {
    return InvalidArgumentErrorBuilder() << "want --sysroot and --out";
  }
  return options;
}

absl::Status Run(std::span<const std::string> arguments) {
  ASSIGN_OR_RETURN(Options options, ParseArguments(arguments));
  ASSIGN_OR_RETURN(std::string archive, GuestImage(options.parts));
  ASSIGN_OR_RETURN(std::string image, GzipMember(archive));
  return WriteStringToFile(options.out, image);
}

}  // namespace
}  // namespace dcfs

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch: style 1.2).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      dcfs::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  absl::Status status =
      dcfs::Run(std::vector<std::string>(given.begin(), given.end()));
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "make_guest_image: %s\n", status.ToString());
  return 1;
}
