// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/machine_code/jump_scene.h"

#include <array>
#include <cstddef>

#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/x86_64.h"

namespace bedrock {

std::array<Region, kRegions> Memory::At(const Addresses &addresses,
                                 const GlibcCode &glibc) {
  return {{
      {.base = addresses.buffer, .words = buffer},
      {.base = addresses.here, .words = here},
      {.base = addresses.there, .words = there},
      {.base = addresses.thread, .words = thread},
      {.base = addresses.guard, .words = guard},
      {.base = addresses.program + glibc.guard_address, .words = guard_address},
  }};
}

void SetUpThread(const Addresses &addresses, Memory &memory) {
  memory.thread.at(kSelf) = addresses.thread;
  memory.thread.at(kFeatures) &= ~kShadowStack;
  memory.thread.at(kCleanup) = 0;
  memory.guard_address.front() = addresses.guard;
}

Outcome RunUntilReturn(const GlibcCode &glibc, const Addresses &addresses,
                       Memory &memory, Cpu &cpu) {
  std::array<Region, kRegions> regions = memory.At(addresses, glibc);
  Program program = {.base = addresses.program, .code = glibc.code};
  Outcome outcome = Outcome::kDone;
  for (size_t i = 0; i < kMostSteps && outcome == Outcome::kDone; ++i) {
    outcome = Step(program, regions, cpu);
  }
  return outcome;
}

}  // namespace bedrock
