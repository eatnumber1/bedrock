// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_LOG_BUFFER_H_
#define BEDROCK_LOG_BUFFER_H_

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace bedrock {

// Of each buffer of BackgroundLog.
// chosen: a burst of some thousand lines.
inline constexpr size_t kLogRoom = size_t{256} << 10;

// The lines that BackgroundLog has yet to write, one behind the other. It has
// room for `kRoom` bytes and never more.
template <size_t kRoom>
class LogBuffer {
 public:
  // Adds `line`, or counts it as lost. Once one is lost all that come behind it
  // are, so the loss is at the end of the text.
  void Add(std::string_view line) {
    if (lost_ > 0 || line.size() > kRoom - used_) {
      ++lost_;
      return;
    }
    std::ranges::copy(line, std::span(bytes_).subspan(used_).begin());
    used_ += line.size();
  }

  bool empty() const { return used_ == 0 && lost_ == 0; }
  std::string_view text() const { return {bytes_.data(), used_}; }
  uint64_t lost() const { return lost_; }

  void Clear() {
    used_ = 0;
    lost_ = 0;
  }

 private:
  std::array<char, kRoom> bytes_ = {};
  size_t used_ = 0;
  uint64_t lost_ = 0;
};

}  // namespace bedrock

#endif  // BEDROCK_LOG_BUFFER_H_
