// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/agents/installed_guard.h"

#include <sys/types.h>

#include <cerrno>
#include <string>
#include <string_view>

#include "absl/base/no_destructor.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/whole_file.h"
#include "re2/re2.h"
#include "tools/agents/agent_checkout.h"

namespace bedrock {
namespace {

// Puts `text` at `path` in one step: a hook may run the file at any time.
absl::Status ReplaceFile(const std::string &path, std::string_view text,
                         mode_t mode) {
  std::string scratch = absl::StrCat(path, ".new");
  RETURN_IF_ERROR(WriteStringToFile(scratch, text));
  RETURN_IF_ERROR(syscalls::chmod(scratch, mode));
  return syscalls::rename(scratch, path);
}

// OK if the checkout `root` pins the bedrock of `pin`.
absl::Status CheckPin(std::string_view root, std::string_view pin) {
  ASSIGN_OR_RETURN(std::string now, PinOf(root));
  if (now == pin) return absl::OkStatus();
  return FailedPreconditionErrorBuilder()
         << "it was built from another bedrock than " << root
         << "/MODULE.bazel pins";
}

}  // namespace

absl::StatusOr<std::string> PinOf(std::string_view root) {
  static const absl::NoDestructor<RE2> kPin(
      R"re((?m)(^\w+_override\([^)]*\bmodule_name = "bedrock"[^)]*\)))re");
  std::string path = absl::StrCat(root, "/MODULE.bazel");
  ASSIGN_OR_RETURN(std::string text, ReadFileToString(path));
  std::string pin;
  if (RE2::PartialMatch(text, *kPin, &pin)) return pin;
  return FailedPreconditionErrorBuilder()
         << path << " has no override of the module bedrock";
}

absl::Status InstallGuard(std::string_view main, std::string_view program,
                          std::string_view pin) {
  RETURN_IF_ERROR(CheckPin(main, pin));
  std::string directory = absl::StrCat(main, "/", kGuardDirectory);
  RETURN_IF_ERROR(OkIfErrno(MakeDirectory(directory), EEXIST));
  // A guard that runs between the two says that it is out of date.
  constexpr mode_t kProgram = 0755;  // chosen: whoever may read it may run it
  constexpr mode_t kText = 0644;     // chosen: the usual mode of a file
  RETURN_IF_ERROR(
      ReplaceFile(absl::StrCat(directory, "/", kGuardName), program, kProgram));
  return ReplaceFile(absl::StrCat(directory, "/", kPinName), pin, kText);
}

absl::Status CheckIsCurrent(std::string_view program) {
  std::string directory = PathFrom(program, "..");
  ASSIGN_OR_RETURN(std::string pin,
                   ReadFileToString(absl::StrCat(directory, "/", kPinName)));
  return CheckPin(PathFrom(directory, ".."), pin);
}

}  // namespace bedrock
