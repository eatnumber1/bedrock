// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/machine_code/jump_scene.h"

#include <array>
#include <cstddef>
#include <cstdint>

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

void SetUpContext(const Addresses &addresses, uint64_t size, uint64_t link,
                  Memory &memory) {
  memory.buffer.at(kLink) = link;
  memory.buffer.at(kStackStart) = EndOf(addresses.there) - size;
  memory.buffer.at(kStackSize) = size;
}

void SetUpMakecontext(const Addresses &addresses, uint64_t function,
                      uint64_t argument, Cpu &cpu) {
  cpu.At(Register::kRdi) = addresses.buffer;
  cpu.At(Register::kRsi) = function;
  cpu.At(Register::kRdx) = 1;
  cpu.At(Register::kRcx) = argument;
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
