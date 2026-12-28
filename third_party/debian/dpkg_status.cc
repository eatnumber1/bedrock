// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "third_party/debian/dpkg_status.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/strip.h"
#include "bedrock/status.h"
#include "third_party/debian/tar_entries.h"

namespace dcfs {

absl::StatusOr<std::string> DpkgStatus(std::string_view controls,
                                       size_t packages) {
  ASSIGN_OR_RETURN(std::vector<TarEntry> entries, ReadTar(controls));
  std::string list;
  size_t listed = 0;
  for (const TarEntry &entry : entries) {
    if (absl::StripPrefix(entry.name, "./") != "control") continue;
    // The first field is the package's name, and its status comes next.
    std::string_view fields = absl::StripSuffix(entry.contents, "\n");
    size_t first = fields.find('\n');
    if (entry.kind != TarKind::kFile || !fields.starts_with("Package: ") ||
        first == std::string_view::npos) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "a control file that does not start with its package: "
             << fields.substr(0, first);
    }
    absl::StrAppend(&list, fields.substr(0, first),
                    "\nStatus: install ok installed", fields.substr(first),
                    "\n\n");
    ++listed;
  }
  if (listed != packages) {
    return bedrock::InvalidArgumentErrorBuilder()
           << listed << " control files of " << packages << " packages";
  }
  return list;
}

}  // namespace dcfs
