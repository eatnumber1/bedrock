// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Writes a Debian binary package: deb(5). The same contents give the same
// bytes, on any machine and at any time.
#ifndef DCFS_TOOLS_DEB_DEB_H_
#define DCFS_TOOLS_DEB_DEB_H_

#include <sys/types.h>

#include <string>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"

namespace dcfs {

// A file that the package installs, as root's.
struct DebFile {
  std::string path;  // where it goes, from the root: "/usr/bin/tool"
  mode_t mode = 0;
  std::string contents;
};

struct DebPackage {
  // The fields of the control file (deb-control(5)), name and value, in their
  // order. A value may have more lines than one, as a Description has: they are
  // put into the form that the file wants. Installed-Size is added.
  std::vector<std::pair<std::string, std::string>> fields;
  std::vector<DebFile> files;
  // The maintainer scripts (deb-postinst(5) and the like): the name, such as
  // "postinst", and the text.
  std::vector<std::pair<std::string, std::string>> scripts;
  // The paths of those files that dpkg asks about before it replaces what the
  // administrator changed (deb-conffiles(5)).
  std::vector<std::string> conffiles;
};

// The bytes of the .deb. The tars in it are not compressed, which dpkg takes
// since 1.17.6 (deb(5)).
absl::StatusOr<std::string> WriteDeb(const DebPackage &package);

}  // namespace dcfs

#endif  // DCFS_TOOLS_DEB_DEB_H_
