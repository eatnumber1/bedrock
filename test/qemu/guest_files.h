// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef TEST_QEMU_GUEST_FILES_H_
#define TEST_QEMU_GUEST_FILES_H_

// The files that a build step gives a guest and takes from it (guest_run.bzl).

#include <string>
#include <string_view>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/statusor.h"

namespace dcfs {

// The archive that puts each file of `files`, a relative path to its contents,
// at /in/<path> of the guest that the kernel unpacks it in, with mode 0755. A
// path that is absolute or has an empty, "." or ".." component is an error.
absl::StatusOr<std::string> GuestInputsArchive(
    const absl::btree_map<std::string, std::string> &files);

// The contents of the files `names` in `tar`, which the guest wrote of its
// /out; they point into `tar`. The files in it have to be exactly those, each a
// regular file: the error names one that is missing, or that nothing asked for.
absl::StatusOr<absl::btree_map<std::string, std::string_view>> GuestOutputs(
    std::string_view tar, const absl::btree_set<std::string> &names);

}  // namespace dcfs

#endif  // TEST_QEMU_GUEST_FILES_H_
