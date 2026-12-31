// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest/flush_devices.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/functional/function_ref.h"
#include "absl/strings/match.h"
#include "absl/strings/str_split.h"
#include "bedrock/mountinfo.h"

namespace dcfs {

bool KernelIsSmp(std::string_view version) {
  std::vector<std::string_view> words =
      absl::StrSplit(version, absl::ByAsciiWhitespace(), absl::SkipEmpty());
  return absl::c_linear_search(words, "SMP");
}

std::vector<std::string> DevicesToFlush(
    std::string_view mountinfo,
    absl::FunctionRef<FlushMountDevice(std::string_view, std::string_view)>
        device_of) {
  std::vector<std::string> devices;
  std::vector<std::string> seen;
  for (std::string_view line :
       absl::StrSplit(mountinfo, '\n', absl::SkipEmpty())) {
    std::optional<MountinfoLine> mount = ParseMountinfoLine(line);
    if (!mount.has_value()) continue;
    if (!absl::StartsWith(mount->source, "/dev/")) continue;
    FlushMountDevice device = device_of(mount->source, mount->device);
    if (absl::c_linear_search(seen, device.major_minor) ||
        device.is_device_mapper) {
      continue;
    }
    seen.push_back(device.major_minor);
    devices.emplace_back(mount->source);
  }
  return devices;
}

}  // namespace dcfs
