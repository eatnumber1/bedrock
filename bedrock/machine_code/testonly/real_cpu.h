// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_MACHINE_CODE_TESTONLY_REAL_CPU_H_
#define BEDROCK_MACHINE_CODE_TESTONLY_REAL_CPU_H_

#include <sys/types.h>

#include <cstdint>
#include <span>
#include <utility>

#include "absl/base/attributes.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/x86_64.h"

namespace bedrock {

// A child that runs the machine code of a GlibcCode on the CPU of this machine,
// one instruction at a time (ptrace(2)).
class RealCpu {
 public:
  static absl::StatusOr<RealCpu> Start();
  ~RealCpu();
  RealCpu(RealCpu &&other) noexcept
      : words_(std::exchange(other.words_, {})),
        pid_(std::exchange(other.pid_, 0)) {}
  RealCpu &operator=(RealCpu &&) = delete;
  RealCpu(const RealCpu &) = delete;
  RealCpu &operator=(const RealCpu &) = delete;

  // Where its memory is.
  Addresses addresses() const;

  // Runs `glibc` from `cpu` and `memory` on, here and as Step does, until the
  // code is left. An error if the two are not the same after an instruction.
  // What `cpu` has of x87, MXCSR and the signal mask is that of a new child, or
  // what the last run left.
  absl::StatusOr<Outcome> RunBoth(const GlibcCode &glibc, Memory &memory,
                                  Cpu &cpu);

 private:
  RealCpu(std::span<uint64_t> words ABSL_ATTRIBUTE_LIFETIME_BOUND, pid_t pid)
      : words_(words), pid_(pid) {}

  std::span<uint64_t> WordsOf(const Region &region) const;
  absl::Status SetRegisters(const Cpu &cpu) const;
  absl::Status StepOnce() const;
  absl::Status Compare(std::span<const Region> regions, const Cpu &cpu) const;

  // The memory that the child shares.
  std::span<uint64_t> words_;
  pid_t pid_;  // 0 once moved from
};

}  // namespace bedrock

#endif  // BEDROCK_MACHINE_CODE_TESTONLY_REAL_CPU_H_
