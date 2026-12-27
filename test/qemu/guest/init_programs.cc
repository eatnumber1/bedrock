// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest/init_programs.h"

#include <fcntl.h>
#include <sys/stat.h>

#include <cerrno>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/guest/init_tools.h"

namespace dcfs {
namespace {

constexpr std::string_view kPrograms = "/usr/local/bin";
constexpr std::string_view kLibraries = "/opt/dcfs-libs";
// Where the initramfs has the libraries of its programs (guest_image.cc).
constexpr std::string_view kImageLibraries = "/usr/lib";
constexpr std::string_view kLoaderPrefix = "ld-linux";
constexpr mode_t kProgramMode = 0755;

// What a guest runs itself, beside the test's programs, and the name that puts
// a command in the cgroup of the test's cost (cost_report.cc).
constexpr std::string_view kGuestPrograms[] = {
    "testutil", "kernel_oops", "cost_report", "mem_sampler", "drop_caches"};
constexpr std::string_view kCostExec = "cost_exec";

std::string BaseName(std::string_view path) {
  return std::string(path.substr(path.rfind('/') + 1));
}

absl::Status Copy(const InitTools &tools, std::vector<std::string> argv,
                  const std::string &target) {
  argv.push_back(target);
  if (tools.Run(argv) == 0) return absl::OkStatus();
  return InternalErrorBuilder()
         << "cp into " << target << ": rootfs margin too small";
}

absl::Status WriteProgram(const std::string &path, std::string_view text) {
  RETURN_IF_ERROR(WriteStringToFile(path, text));
  return BackingFchmodat(DirFd::kCwd, path, kProgramMode, 0);
}

// `ln -sf`.
absl::Status Link(std::string_view target, const std::string &path) {
  RETURN_IF_ERROR(OkIfErrno(BackingUnlinkat(DirFd::kCwd, path, 0), ENOENT));
  return BackingSymlinkat(target, DirFd::kCwd, path);
}

// Copies the libraries of the initramfs to `target`: the loader's name.
absl::StatusOr<std::string> CopyLibraries(const InitTools &tools,
                                          const std::string &target) {
  ASSIGN_OR_RETURN(std::vector<std::string> tree, ListTree(kImageLibraries));
  std::vector<std::string> copy = {"cp"};
  std::string loader;
  for (std::string &path : tree) {
    ASSIGN_OR_RETURN(struct stat st,
                     BackingFstatat(DirFd::kCwd, path, AT_SYMLINK_NOFOLLOW));
    if (!S_ISREG(st.st_mode)) continue;
    std::string name = BaseName(path);
    if (absl::StartsWith(name, kLoaderPrefix)) loader = name;
    copy.push_back(std::move(path));
  }
  if (loader.empty()) {
    return NotFoundErrorBuilder()
           << "the initramfs of a sanitizer build has no loader";
  }
  RETURN_IF_ERROR(MakeDirectories(target));
  RETURN_IF_ERROR(Copy(tools, std::move(copy), target));
  return loader;
}

}  // namespace

std::vector<std::string> TestPrograms::Names() const {
  std::vector<std::string> names = programs;
  for (const auto &[path, program] : links) names.push_back(BaseName(path));
  return names;
}

absl::StatusOr<TestPrograms> ParsePrograms(std::string_view text) {
  constexpr size_t kProgramWords = 2;
  constexpr size_t kLinkWords = 3;
  TestPrograms programs;
  for (std::string_view line : absl::StrSplit(text, '\n', absl::SkipEmpty())) {
    std::vector<std::string> words = absl::StrSplit(line, ' ');
    if (words.size() == kProgramWords && words[0] == "program") {
      programs.programs.push_back(words[1]);
    } else if (words.size() == kLinkWords && words[0] == "link") {
      programs.links.emplace_back(words[1], words[2]);
    } else {
      return InvalidArgumentErrorBuilder()
             << "/programs: '" << line << "' is no program and no link";
    }
  }
  return programs;
}

std::string LoaderScript(std::string_view loader, std::string_view name,
                         std::string_view program) {
  // --argv0: a program may read the name it was started by.
  return absl::StrCat("#!/bin/sh\nexec ", kLibraries, "/", loader, " --argv0 ",
                      name, " --library-path ", kLibraries, " ", kPrograms, "/",
                      program, ".real \"$@\"\n");
}

absl::Status InstallPrograms(const InitTools &tools,
                             const TestPrograms &programs,
                             const std::string &root, bool sanitized) {
  std::string bin = absl::StrCat(root, kPrograms);
  std::string tests = absl::StrCat(root, "/tests");
  for (const std::string &directory :
       {bin, tests, absl::StrCat(root, "/sbin")}) {
    RETURN_IF_ERROR(MakeDirectories(directory));
  }
  std::vector<std::string> names = programs.programs;
  names.insert(names.end(), std::begin(kGuestPrograms),
               std::end(kGuestPrograms));
  std::vector<std::string> copy = {"cp"};
  for (const std::string &name : names) {
    copy.push_back(absl::StrCat("/bin/", name));
  }
  RETURN_IF_ERROR(Copy(tools, std::move(copy), bin));
  RETURN_IF_ERROR(Copy(tools, {"cp", "-a", "/tests/."}, tests));

  std::string loader;
  if (sanitized) {
    ASSIGN_OR_RETURN(loader,
                     CopyLibraries(tools, absl::StrCat(root, kLibraries)));
    for (const std::string &name : names) {
      std::string path = absl::StrCat(bin, "/", name);
      RETURN_IF_ERROR(syscalls::rename(path, absl::StrCat(path, ".real")));
      RETURN_IF_ERROR(WriteProgram(path, LoaderScript(loader, name, name)));
    }
  }
  std::vector<std::pair<std::string, std::string>> links = programs.links;
  links.emplace_back(absl::StrCat("bin/", kCostExec), "cost_report");
  for (const auto &[link, program] : links) {
    std::string name = BaseName(link);
    std::string path = absl::StrCat(bin, "/", name);
    RETURN_IF_ERROR(
        loader.empty()
            ? Link(program, path)
            : WriteProgram(path, LoaderScript(loader, name, program)));
    if (absl::StartsWith(link, "sbin/")) {
      RETURN_IF_ERROR(Link(absl::StrCat(kPrograms, "/", name),
                           absl::StrCat(root, "/", link)));
    }
  }
  return absl::OkStatus();
}

}  // namespace dcfs
