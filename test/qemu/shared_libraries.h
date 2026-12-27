// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_SHARED_LIBRARIES_H_
#define TEST_QEMU_SHARED_LIBRARIES_H_

// The shared libraries that a program of a guest needs, found in the tree that
// the program was built against and not on this machine.

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"

namespace dcfs {

// The libraries that the dynamic section of `file` names (DT_NEEDED), none if
// it is no ELF64 file.
absl::StatusOr<std::vector<std::string>> NeededLibraries(std::string_view file);

// The path of the loader that `file` asks for (PT_INTERP); nothing if it is
// static or no ELF64 file.
absl::StatusOr<std::optional<std::string>> Interpreter(std::string_view file);

// A library, and the file that names it.
struct LibraryNeed {
  std::string wanter;
  std::string library;
};

// Adds the libraries that the file `contents` needs, its loader among them.
absl::Status AddNeeds(std::string_view wanter, std::string_view contents,
                      std::vector<LibraryNeed> &needs);

struct SharedLibrary {
  std::string path;  // in the tree
  std::string contents;
};

// The libraries of `needs`, and those that they need in turn, but for the ones
// in `found`, which each is added to. A library that is in none of the
// `directories` of `tree` is an error.
absl::StatusOr<std::vector<SharedLibrary>> LibraryClosure(
    std::string_view tree, std::span<const std::string_view> directories,
    std::vector<LibraryNeed> needs, absl::btree_set<std::string> &found);

}  // namespace dcfs

#endif  // TEST_QEMU_SHARED_LIBRARIES_H_
