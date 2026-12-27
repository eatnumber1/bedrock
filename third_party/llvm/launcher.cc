// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "third_party/llvm/launcher.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bedrock {
namespace {

// More links than this in a row are a loop, as the kernel's own limit says
// (path_resolution(7)).
constexpr int kMostLinks = 40;

// The directory of `path`, without a slash at its end, and "." where it names
// none.
std::string DirectoryOf(std::string_view path) {
  size_t slash = path.rfind('/');
  if (slash == std::string_view::npos) return ".";
  if (slash == 0) return "/";
  return std::string(path.substr(0, slash));
}

std::string NameOf(std::string_view path) {
  return std::string(path.substr(path.rfind('/') + 1));
}

// `directory` one up, by its text alone.
std::string Above(std::string_view directory) {
  if (directory == ".") return "..";
  std::string name = NameOf(directory);
  if (name == "." || name == "..") return std::string(directory) + "/..";
  return DirectoryOf(directory);
}

// Whether `program` is the compiler under one of its names. clang-23, with the
// release's number, is the file that the others link to.
bool IsDriver(std::string_view program) {
  constexpr std::string_view kName = "clang";
  if (!program.starts_with(kName)) return false;
  std::string_view rest = program.substr(kName.size());
  return rest.empty() || rest == "++" || rest == "-cpp" || rest == "-cl" ||
         (rest.starts_with('-') &&
          rest.find_first_not_of("0123456789", 1) == std::string_view::npos);
}

}  // namespace

Files::~Files() = default;

std::string ProgramOf(std::string_view path) {
  std::string name = NameOf(path);
  return name == "cc_wrapper.sh" ? "clang" : name;
}

std::optional<std::string> RootOf(std::string_view path,
                                  std::string_view repository,
                                  const Files &files) {
  std::string here(path);
  std::string program = "/bin/real/" + ProgramOf(path);
  for (int links = 0; links <= kMostLinks; ++links) {
    std::string root = Above(DirectoryOf(here));
    if (files.Exists(root + program)) return root;
    std::string beside = Above(root) + "/" + std::string(repository);
    if (files.Exists(beside + program)) return beside;
    std::optional<std::string> target = files.Link(here);
    if (!target.has_value()) return std::nullopt;
    here =
        target->starts_with('/') ? *target : DirectoryOf(here) + "/" + *target;
  }
  return std::nullopt;
}

std::vector<std::string> LoaderArguments(
    std::string_view root, const std::vector<std::string> &arguments) {
  std::string base(root);
  std::string program = ProgramOf(arguments[0]);
  std::vector<std::string> all = {
      base + "/lib/ld-linux-x86-64.so.2",
      "--inhibit-cache",  // /etc/ld.so.cache is the machine's
      "--library-path",
      base + "/lib",
      "--argv0",
      base + "/bin/" + program,
      base + "/bin/real/" + program,
  };
  // A driver finds its .cfg file, its headers and the linker beside the file
  // that /proc/self/exe names, which is the loader; with this, beside argv[0].
  bool driver = IsDriver(program);
  bool frontend = arguments.size() > 1 && arguments[1].starts_with("-cc1");
  if (driver && !frontend) all.emplace_back("-no-canonical-prefixes");
  all.insert(all.end(), arguments.begin() + 1, arguments.end());
  return all;
}

std::optional<std::string> ProcessedHeader(
    const std::vector<std::string> &arguments, const Files &files) {
  std::vector<std::string> all;
  for (const std::string &argument : arguments) {
    if (argument.starts_with('@')) {
      std::vector<std::string> more = files.Lines(argument.substr(1));
      all.insert(all.end(), more.begin(), more.end());
    } else {
      all.push_back(argument);
    }
  }
  for (size_t i = 0; i + 1 < all.size(); ++i) {
    if (all[i] == "-o" && all[i + 1].ends_with(".h.processed")) {
      return all[i + 1];
    }
  }
  return std::nullopt;
}

}  // namespace bedrock
