// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs a program where the machine's own programs are not:
//
//   debian_root TREE PROGRAM ARGUMENT...
//
// TREE is a debian_tree. The program, and all that it starts, has TREE/usr at
// /usr, /bin, /sbin, /lib and /lib64, and nothing in /etc and /opt. So /bin/sh,
// which C libraries and scripts name, is the tree's, as is the loader. The rest
// of the machine's files are where they were: Bazel's are among them.
//
// It takes a mount namespace in a user namespace, so it needs no privilege, but
// a machine that lets a user have these: where Bazel's own sandbox works, this
// does. There is no other way of running the program when it does not.
//
// No testonly: programs are built with the headers of a kernel.
#include <fcntl.h>
#include <sched.h>
#include <sys/mount.h>  // IWYU pragma: keep (MS_* macros)
#include <sys/stat.h>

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
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/whole_file.h"

namespace {

// Where a program that did not start exits (the shells' convention).
constexpr int kNotStarted = 127;

absl::StatusOr<struct stat> Attributes(std::string_view path, int flags = 0) {
  ASSIGN_OR_RETURN(struct stat attributes,
                   bedrock::BackingFstatat(bedrock::DirFd::kCwd, path, flags),
                   _.SetPrepend() << path << ": ");
  return attributes;
}

absl::StatusOr<bool> IsSameFile(std::string_view one, std::string_view other) {
  ASSIGN_OR_RETURN(struct stat a, Attributes(one));
  ASSIGN_OR_RETURN(struct stat b, Attributes(other));
  return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

// The user and the group stay who they are.
absl::Status EnterNamespaces() {
  std::string user = absl::StrCat(bedrock::syscalls::geteuid());
  std::string group = absl::StrCat(bedrock::syscalls::getegid());
  RETURN_IF_ERROR(bedrock::syscalls::unshare(CLONE_NEWUSER | CLONE_NEWNS))
          .SetPrepend()
      << "this machine allows no user namespace: ";
  RETURN_IF_ERROR(bedrock::WriteStringToFile("/proc/self/setgroups", "deny"));
  RETURN_IF_ERROR(bedrock::WriteStringToFile(
      "/proc/self/uid_map", absl::StrCat(user, " ", user, " 1")));
  return bedrock::WriteStringToFile("/proc/self/gid_map",
                                    absl::StrCat(group, " ", group, " 1"));
}

// Puts the tree's `directory` where the machine's is.
absl::Status Cover(std::string_view tree, std::string_view directory) {
  std::string ours = absl::StrCat(tree, "/usr", directory);
  // Most systems have a link into /usr here, which is covered first.
  ASSIGN_OR_RETURN(struct stat machines,
                   Attributes(directory, AT_SYMLINK_NOFOLLOW));
  if (!S_ISLNK(machines.st_mode)) {
    RETURN_IF_ERROR(bedrock::BackingMount(ours.c_str(), directory, nullptr,
                                          MS_BIND | MS_REC, nullptr))
            .SetPrepend()
        << "covering " << directory << ": ";
  }
  ASSIGN_OR_RETURN(bool covered, IsSameFile(directory, ours));
  if (covered) return absl::OkStatus();
  return bedrock::FailedPreconditionErrorBuilder()
         << directory << " is not the tree's " << ours;
}

absl::Status CoverMachine(std::string_view tree) {
  ASSIGN_OR_RETURN(std::string here, bedrock::syscalls::getcwd());
  std::string usr = absl::StrCat(tree, "/usr");
  RETURN_IF_ERROR(bedrock::BackingMount(usr.c_str(), "/usr", nullptr,
                                        MS_BIND | MS_REC, nullptr))
          .SetPrepend()
      << "covering /usr with " << usr << ": ";
  for (std::string_view directory : {"/bin", "/sbin", "/lib", "/lib64"}) {
    RETURN_IF_ERROR(Cover(tree, directory));
  }
  for (std::string_view directory : {"/etc", "/opt"}) {
    absl::StatusOr<struct stat> machines = Attributes(directory);
    if (absl::IsNotFound(machines.status())) continue;
    RETURN_IF_ERROR(machines.status());
    RETURN_IF_ERROR(
        bedrock::BackingMount("none", directory, "tmpfs", 0, nullptr))
            .SetPrepend()
        << "covering " << directory << ": ";
  }
  absl::StatusOr<bool> visible = IsSameFile(".", here);
  if (visible.ok() && *visible) return absl::OkStatus();
  return bedrock::FailedPreconditionErrorBuilder()
         << here << " is below a directory that the tree covers; "
         << "fix: give Bazel an --output_user_root elsewhere";
}

absl::Status Run(std::string_view tree, std::span<const std::string> argv) {
  RETURN_IF_ERROR(EnterNamespaces());
  RETURN_IF_ERROR(CoverMachine(tree));
  return bedrock::syscalls::execv(argv.front(), argv);
}

}  // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  if (arguments.size() < 2) {
    absl::FPrintF(stderr, "usage: debian_root TREE PROGRAM ARGUMENT...\n");
    return kNotStarted;
  }
  std::vector<std::string> program(arguments.begin() + 1, arguments.end());
  absl::Status status = Run(arguments.front(), program);
  absl::FPrintF(stderr, "debian_root: %s\n", status.ToString());
  return kNotStarted;
}
