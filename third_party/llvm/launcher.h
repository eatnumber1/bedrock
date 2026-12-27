// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How the programs of @llvm_release are started: with the C library that comes
// with them, not the machine's.

// A dynamically linked program names its loader by an absolute path
// (/lib64/ld-linux-x86-64.so.2), so the machine's own is what runs it, and that
// takes the machine's libc. So bin/NAME is the launcher, a static program, for
// each NAME, and the program is bin/real/NAME. The launcher becomes the loader
// in lib/, which is told the program and that all libraries are in lib/.

// It is also the compiler that Bazel runs, in place of toolchains_llvm's
// cc_wrapper.sh, which is a script of the machine's bash.
#ifndef THIRD_PARTY_LLVM_LAUNCHER_H_
#define THIRD_PARTY_LLVM_LAUNCHER_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bedrock {

// What the launcher asks of the file system.
class Files {
 public:
  Files() = default;
  Files(const Files &) = delete;
  Files(Files &&) = delete;
  Files &operator=(const Files &) = delete;
  Files &operator=(Files &&) = delete;
  virtual ~Files();
  virtual bool Exists(const std::string &path) const = 0;
  // The text of a symlink, or nothing where `path` is none.
  virtual std::optional<std::string> Link(const std::string &path) const = 0;
  virtual std::vector<std::string> Lines(const std::string &path) const = 0;
};

// The directory that holds bin/real/ of the program that `path` starts, with
// what it needs: the one above the directory of `path`; or, for a link in
// another repository's bin/ (toolchains_llvm's, whose links are plain files on
// an executor), `repository` beside that one; or that of the file which `path`
// links to. It stays relative where `path` is: the compiler writes its headers'
// paths into the .d file, and Bazel refuses an absolute one. Nothing if there
// is none.
std::optional<std::string> RootOf(std::string_view path,
                                  std::string_view repository,
                                  const Files &files);

// The name in bin/real/ of what is started as `path`.
std::string ProgramOf(std::string_view path);

// The loader's arguments, its own name first, that run ProgramOf(arguments[0])
// of `root` with the rest of `arguments`.
std::vector<std::string> LoaderArguments(
    std::string_view root, const std::vector<std::string> &arguments);

// The file that a compiler run which only parses a header has to leave, empty
// (Bazel's parse_headers), or nothing. A response file (@FILE) is read.
std::optional<std::string> ProcessedHeader(
    const std::vector<std::string> &arguments, const Files &files);

}  // namespace bedrock

#endif  // THIRD_PARTY_LLVM_LAUNCHER_H_
