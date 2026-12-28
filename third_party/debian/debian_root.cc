// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Runs a program where the machine's own programs are not:
//
//   debian_root TREE PROGRAM ARGUMENT...
//
// TREE is a debian_tree. The program, and all that it starts, has a root
// directory of its own: TREE/usr is at /usr, with /bin, /sbin, /lib and /lib64
// linked into it, and /etc and /opt are empty. So /bin/sh, which C libraries
// and scripts name, is the tree's, as is the loader. The machine's other
// directories are where they were: Bazel's files are in them.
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
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/span_of.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/whole_file.h"

namespace {

// Where a program that did not start exits (the shells' convention).
constexpr int kNotStarted = 127;

// Where the new root is made: a directory that each machine has, and which the
// new root does not take over.
constexpr std::string_view kNewRoot = "/etc";

std::string InNewRoot(std::string_view path) {
  return absl::StrCat(kNewRoot, path);
}

absl::Status Bind(const std::string &from, const std::string &to) {
  RETURN_IF_ERROR(bedrock::MakeDirectory(to)).SetPrepend() << to << ": ";
  RETURN_IF_ERROR(bedrock::BackingMount(from.c_str(), to, nullptr,
                                        MS_BIND | MS_REC, nullptr))
          .SetPrepend()
      << from << " at " << to << ": ";
  return absl::OkStatus();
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

// Whether the machine's directory /`name` holds programs, or what they load or
// are told: /lib32 and /libx32 are in this.
bool IsLeftOut(std::string_view name) {
  return name.starts_with("lib") || name == "bin" || name == "etc" ||
         name == "opt" || name == "sbin" || name == "usr";
}

// The machine's other directories, in the new root.
absl::Status KeepTheRest() {
  ASSIGN_OR_RETURN(std::vector<std::string> names, bedrock::ListDirectory("/"));
  for (const std::string &name : names) {
    if (IsLeftOut(name)) continue;
    std::string path = absl::StrCat("/", name);
    ASSIGN_OR_RETURN(struct stat attributes,
                     bedrock::BackingFstatat(bedrock::DirFd::kCwd, path,
                                             AT_SYMLINK_NOFOLLOW));
    if (S_ISLNK(attributes.st_mode)) {
      ASSIGN_OR_RETURN(std::string target, bedrock::syscalls::readlink(path));
      RETURN_IF_ERROR(bedrock::BackingSymlinkat(target, bedrock::DirFd::kCwd,
                                                InNewRoot(path)));
    } else if (S_ISDIR(attributes.st_mode)) {
      RETURN_IF_ERROR(Bind(path, InNewRoot(path)));
    }
  }
  return absl::OkStatus();
}

absl::Status EnterNewRoot(std::string_view tree) {
  ASSIGN_OR_RETURN(std::string here, bedrock::syscalls::getcwd());
  RETURN_IF_ERROR(bedrock::BackingMount("none", kNewRoot, "tmpfs", 0, nullptr))
          .SetPrepend()
      << "a new root: ";
  RETURN_IF_ERROR(Bind(absl::StrCat(tree, "/usr"), InNewRoot("/usr")));
  for (std::string_view name : {"bin", "sbin", "lib", "lib64"}) {
    RETURN_IF_ERROR(bedrock::BackingSymlinkat(
        absl::StrCat("usr/", name), bedrock::DirFd::kCwd,
        InNewRoot(absl::StrCat("/", name))));
  }
  RETURN_IF_ERROR(bedrock::MakeDirectory(InNewRoot("/etc")));
  RETURN_IF_ERROR(bedrock::MakeDirectory(InNewRoot("/opt")));
  RETURN_IF_ERROR(KeepTheRest());
  RETURN_IF_ERROR(bedrock::syscalls::chroot(kNewRoot));
  RETURN_IF_ERROR(bedrock::syscalls::chdir(here)).SetPrepend()
      << here << " is not in the new root; "
      << "fix: give Bazel an --output_user_root elsewhere: ";
  return absl::OkStatus();
}

absl::Status Run(std::string_view tree, std::span<const std::string> argv) {
  RETURN_IF_ERROR(EnterNamespaces());
  RETURN_IF_ERROR(EnterNewRoot(tree));
  RETURN_IF_ERROR(bedrock::syscalls::execv(argv.front(), argv)).SetPrepend()
      << argv.front() << ": ";
  return absl::OkStatus();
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
