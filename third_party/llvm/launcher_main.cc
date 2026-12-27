// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// bin/NAME of @llvm_release (launcher.h). llvm.bzl compiles this file and
// launcher.cc when it fetches the release, with the release's own clang, before
// there is any toolchain: so they use nothing but the standard library.

// LAUNCHER_REPOSITORY is the directory's name of @llvm_release.
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "third_party/llvm/launcher.h"

namespace {

class RealFiles : public bedrock::Files {
 public:
  bool Exists(const std::string &path) const override {
    return access(path.c_str(), F_OK) == 0;
  }

  std::optional<std::string> Link(const std::string &path) const override {
    std::error_code error;
    std::filesystem::path target = std::filesystem::read_symlink(path, error);
    if (error) return std::nullopt;
    return target.string();
  }

  std::vector<std::string> Lines(const std::string &path) const override {
    std::ifstream file(path);
    std::vector<std::string> lines;
    for (std::string line; std::getline(file, line);) lines.push_back(line);
    return lines;
  }
};

// Where the shell found a program that was started by its name alone.
std::string Started(const std::string &name, const bedrock::Files &files) {
  if (name.find('/') != std::string::npos) return name;
  const char *path = std::getenv("PATH");
  std::string rest = path == nullptr ? "" : path;
  while (!rest.empty()) {
    size_t colon = rest.find(':');
    std::string file = rest.substr(0, colon) + "/" + name;
    if (files.Exists(file)) return file;
    rest = colon == std::string::npos ? "" : rest.substr(colon + 1);
  }
  return name;
}

}  // namespace

int main(int argc, char **argv) {
  RealFiles files;
  std::vector<std::string> arguments(argv, argv + argc);
  if (arguments.empty()) return 2;
  std::string started = Started(arguments[0], files);
  std::optional<std::string> root =
      bedrock::RootOf(started, LAUNCHER_REPOSITORY, files);
  if (!root.has_value()) {
    std::fprintf(stderr,
                 "%s: bin/real/%s is not beside it; fix: make "
                 "@llvm_release//:bin an input of the action\n",
                 started.c_str(), bedrock::ProgramOf(started).c_str());
    return 2;
  }
  if (std::optional<std::string> processed =
          bedrock::ProcessedHeader(arguments, files)) {
    std::ofstream(*processed).flush();
  }
  arguments[0] = started;
  std::vector<std::string> all = bedrock::LoaderArguments(*root, arguments);
  std::vector<char *> pointers;
  pointers.reserve(all.size() + 1);
  for (std::string &argument : all) pointers.push_back(argument.data());
  pointers.push_back(nullptr);
  execv(pointers[0], pointers.data());
  std::fprintf(stderr, "%s: cannot run %s: %s\n", started.c_str(), pointers[0],
               std::strerror(errno));
  return 2;
}
