// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/cpu_set.h"

#include <sched.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "bedrock/proof/proved_test.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

// Whether the kernel's bit for `cpu` is set.
bool Has(const cpu_set_t &set, uint32_t cpu) {
  // Of an element of CpuSetWords.
  constexpr uint32_t kBits = 8 * sizeof(uint64_t);
  uint64_t word = std::bit_cast<CpuSetWords>(set).at(cpu / kBits);
  return (word >> (cpu % kBits) & 1) != 0;
}

PROVED_TEST(CpuSetTest, ASetOfOneHasThatCpuAlone) {
  auto cpu = static_cast<int>(Any32("cpu"));
  uint32_t any = Any32UpTo("any", CPU_SETSIZE - 1);
  cpu_set_t set = CpuSetOf(cpu);
  EXPECT_EQ(Has(set, any), std::cmp_equal(any, cpu));
  SOMETIMES(Has(set, any));
  SOMETIMES(cpu < 0);
  SOMETIMES(cpu >= CPU_SETSIZE);
}

PROVED_TEST(CpuSetTest, SetsHaveACpuInCommonThatIsInBoth) {
  uint32_t word = Any32UpTo("word", CpuSetWords().size() - 1);
  CpuSetWords words = {};
  words.at(word) = Any64("bits");
  auto set = std::bit_cast<cpu_set_t>(words);
  uint32_t cpu = Any32UpTo("cpu", CPU_SETSIZE - 1);
  EXPECT_EQ(HaveACpuInCommon(set, CpuSetOf(static_cast<int>(cpu))),
            Has(set, cpu));
  SOMETIMES(Has(set, cpu));
}

}  // namespace
}  // namespace bedrock
