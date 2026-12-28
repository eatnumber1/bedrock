// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The sets of CPUs of sched_setaffinity(2). The CPU_ macros of <sched.h> index
// a set in a way that -Wunsafe-buffer-usage refuses.
#ifndef BEDROCK_CPU_SET_H_
#define BEDROCK_CPU_SET_H_

#include <sched.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace bedrock {

// The array of unsigned long, of 64 bits here, that sched_setaffinity(2)
// documents.
using CpuSetWords = std::array<uint64_t, sizeof(cpu_set_t) / sizeof(uint64_t)>;

// `cpu` alone. Empty for one that a set cannot hold: below 0, or CPU_SETSIZE
// and more.
inline cpu_set_t CpuSetOf(int cpu) {
  // Of an element of CpuSetWords.
  constexpr size_t kWordBits = 8 * sizeof(uint64_t);
  CpuSetWords words = {};
  if (cpu >= 0 && cpu < CPU_SETSIZE) {
    auto bit = static_cast<size_t>(cpu);
    words.at(bit / kWordBits) = uint64_t{1} << (bit % kWordBits);
  }
  return std::bit_cast<cpu_set_t>(words);
}

// Whether `set` has a CPU that `other` has too.
inline bool HaveACpuInCommon(const cpu_set_t &set, const cpu_set_t &other) {
  auto words = std::bit_cast<CpuSetWords>(set);
  auto others = std::bit_cast<CpuSetWords>(other);
  uint64_t common = 0;
  for (size_t i = 0; i < words.size(); ++i) {
    common |= words.at(i) & others.at(i);
  }
  return common != 0;
}

}  // namespace bedrock

#endif  // BEDROCK_CPU_SET_H_
