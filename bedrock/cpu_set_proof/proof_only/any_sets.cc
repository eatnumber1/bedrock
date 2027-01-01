// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What cpu_set.h says of any two sets and any CPU.
#include <sched.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

#include "absl/base/nullability.h"
#include "bedrock/cpu_set.h"
#include "bedrock/equivalence/object.h"

namespace bedrock {
namespace {

// Of an element of CpuSetWords.
constexpr uint32_t kBits = 8 * sizeof(uint64_t);

// Whether the kernel's bit for `cpu` is set. A span has no way to an abort.
bool Of(const CpuSetWords &words, uint32_t cpu) {
  return (std::span(words)[cpu / kBits] >> (cpu % kBits) & 1) != 0;
}

bool Has(const cpu_set_t &set, uint32_t cpu) {
  return Of(std::bit_cast<CpuSetWords>(set), cpu);
}

bool IsPlace(const cpu_set_t *absl_nullable set) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): as a number.
  auto address = reinterpret_cast<uintptr_t>(set);
  return address != 0 && address % alignof(cpu_set_t) == 0 &&
         address <= UINTPTR_MAX - sizeof(cpu_set_t) && HasObject(set);
}

}  // namespace

// The names that any_sets.txt has.
extern "C" {
bool IsOfASet(uint32_t any);
bool ASetOfOneHasThatCpuAlone(int cpu, uint32_t any);
bool AreThere(const cpu_set_t *absl_nullable set,
              const cpu_set_t *absl_nullable other);
bool InCommonIsInBoth(const cpu_set_t *absl_nonnull set,
                      const cpu_set_t *absl_nonnull other, uint32_t any,
                      uint32_t one);
bool SoFar(const cpu_set_t &set, const cpu_set_t &other,
           const CpuSetWords &words, const CpuSetWords &others, size_t i,
           uint64_t common, uint32_t any, uint32_t one);
}

bool IsOfASet(uint32_t any) { return any < CPU_SETSIZE; }

bool ASetOfOneHasThatCpuAlone(int cpu, uint32_t any) {
  return Has(CpuSetOf(cpu), any) == std::cmp_equal(any, cpu);
}

bool AreThere(const cpu_set_t *absl_nullable set,
              const cpu_set_t *absl_nullable other) {
  return IsPlace(set) && IsPlace(other);
}

// Two sets that both have `any` have one in common. Unless `one` is 0, the
// second has that alone, and there is one in common only if the first has it.
bool InCommonIsInBoth(const cpu_set_t *absl_nonnull set,
                      const cpu_set_t *absl_nonnull other, uint32_t any,
                      uint32_t one) {
  cpu_set_t second = one != 0 ? CpuSetOf(static_cast<int>(any)) : *other;
  bool in_common = HaveACpuInCommon(*set, second);
  bool in_both = Has(*set, any) && Has(second, any);
  return one != 0 ? in_common == in_both : in_common || !in_both;
}

// At the start of each turn of the loop of HaveACpuInCommon().
bool SoFar(const cpu_set_t &set, const cpu_set_t &other,
           const CpuSetWords &words, const CpuSetWords &others, size_t i,
           uint64_t common, uint32_t any, uint32_t one) {
  uint32_t cpu = any % CPU_SETSIZE;
  size_t word = cpu / kBits;
  uint64_t both = std::span(words)[word] & std::span(others)[word];
  // A question for each word: of all at once, the solver finds no answer.
  for (size_t at = 0; one != 0 && at < words.size(); ++at) {
    uint64_t bit = uint64_t{at == word} << (cpu % kBits);
    if (std::span(others)[at] != bit) return false;
  }
  return Has(set, cpu) == Of(words, cpu) &&
         Has(other, cpu) == Of(others, cpu) &&
         (word >= i || (both & ~common) == 0) &&
         (one == 0 || both != 0 || common == 0);
}

}  // namespace bedrock
