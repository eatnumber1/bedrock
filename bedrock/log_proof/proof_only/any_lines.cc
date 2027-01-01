// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// LogBuffer for any number of lines, each of any length, and cleared between
// any two of them.
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "absl/base/nullability.h"
#include "bedrock/equivalence/object.h"
#include "bedrock/log_buffer.h"

namespace bedrock {
namespace {

// As BackgroundLog has it.
using Buffer = LogBuffer<kLogRoom>;

// What the buffer has to hold after the lines since the last Clear(). A claim
// of its byte `any` is one of each byte.
struct Wanted {
  size_t size = 0;
  uint64_t lost = 0;
  char byte = 0;
};

uintptr_t AddressOf(const void *absl_nullable place) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): as a number.
  return reinterpret_cast<uintptr_t>(place);
}

// Whether there can be such a line: it ends before the last address, and only
// an empty one may be nowhere.
bool IsLine(std::string_view line) {
  return (line.data() != nullptr || line.empty()) &&
         line.size() <= UINTPTR_MAX - AddressOf(line.data());
}

void AddOne(Buffer &buffer, std::string_view line, size_t any, Wanted &wanted) {
  if (wanted.lost > 0 || line.size() > kLogRoom - wanted.size) {
    ++wanted.lost;
  } else {
    if (any >= wanted.size && any - wanted.size < line.size()) {
      wanted.byte = line[any - wanted.size];
    }
    wanted.size += line.size();
  }
  buffer.Add(line);
}

}  // namespace

// The names that any_lines.txt has.
extern "C" {
bool AreThere(std::span<const std::string_view> lines);
bool SoFar(const Buffer &buffer, size_t any, const Wanted &wanted);
bool LinesAreKept(std::span<const std::string_view> lines, size_t any);
}

bool AreThere(std::span<const std::string_view> lines) {
  uintptr_t begin = AddressOf(lines.data());
  return begin != 0 && begin % alignof(std::string_view) == 0 &&
         lines.size() <= PTRDIFF_MAX / sizeof(std::string_view) &&
         lines.size_bytes() <= UINTPTR_MAX - begin &&
         bedrock_has_object(lines.data(), lines.size_bytes());
}

// At the start of each turn of the loop.
bool SoFar(const Buffer &buffer, size_t any, const Wanted &wanted) {
  return wanted.size <= kLogRoom && buffer.text().size() == wanted.size &&
         buffer.lost() == wanted.lost &&
         buffer.empty() == (wanted.size == 0 && wanted.lost == 0) &&
         (any >= wanted.size || buffer.text()[any] == wanted.byte);
}

bool LinesAreKept(std::span<const std::string_view> lines, size_t any) {
  Buffer buffer;
  Wanted wanted;
  // By number, as the proof knows no order of the addresses of a caller.
  // NOLINTNEXTLINE(modernize-loop-convert): the same reason.
  for (size_t i = 0; i < lines.size(); ++i) {
    if (IsLine(lines[i])) {
      AddOne(buffer, lines[i], any, wanted);
    } else {
      // What is no line stands for a call of Clear().
      buffer.Clear();
      wanted.size = 0;
      wanted.lost = 0;
    }
  }
  return SoFar(buffer, any, wanted);
}

}  // namespace bedrock
