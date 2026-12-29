// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/machine_code/proof_only/proof_scene.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

// Whether `size` bytes at `address` go past the last address.
bool Wraps(uint64_t address, uint64_t size) { return address + size < address; }

// Whether the two share no byte. Without `&&`, as each would be a path.
bool Apart(uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size) {
  return static_cast<bool>(static_cast<int>(a + a_size <= b) |
                           static_cast<int>(b + b_size <= a));
}

// More than any C library is long.
constexpr uint64_t kProgramBytes = uint64_t{1} << 24;

// The registers that a call gives back as they were (System V ABI for AMD64,
// 3.2.1), but for the stack pointer.
constexpr std::array kKept = {Register::kRbx, Register::kRbp, Register::kR12,
                              Register::kR13, Register::kR14, Register::kR15};

}  // namespace

void Assume(bool condition) {
  CrucibleAssume(condition ? 1 : 0, __FILE__, __LINE__);
}

void Anything(std::span<uint64_t> words) {
  for (uint64_t &word : words) word = Any64("word");
}

Addresses AnyAddresses() {
  Addresses at = {.program = Any64("program"),
                  .buffer = Any64("buffer"),
                  .here = Any64("here"),
                  .there = Any64("there"),
                  .thread = Any64("thread"),
                  .guard = Any64("guard")};
  std::array starts = {at.program, at.buffer, at.here,
                       at.there,   at.thread, at.guard};
  std::array sizes = {kProgramBytes,          sizeof(Memory::buffer),
                      sizeof(Stack),          sizeof(Stack),
                      sizeof(Memory::thread), sizeof(Memory::guard)};
  for (size_t i = 0; i < starts.size(); ++i) {
    Assume(!Wraps(starts.at(i), sizes.at(i)));
    for (size_t j = 0; j < i; ++j) {
      Assume(Apart(starts.at(i), sizes.at(i), starts.at(j), sizes.at(j)));
    }
  }
  return at;
}

// Same and SameKept are not optimized: clang makes vectors of what they do, and
// crux ends at the lanes that it does not use.
[[clang::optnone, gnu::noinline]] bool Same(std::span<const uint64_t> a,
                                            std::span<const uint64_t> b,
                                            size_t from) {
  uint64_t different = 0;
  for (size_t i = from; i < a.size(); ++i) different |= a[i] ^ b[i];
  return different == 0;
}

[[clang::optnone, gnu::noinline]] bool SameKept(const Cpu &a, const Cpu &b) {
  uint64_t different = 0;
  for (Register kept : kKept) {
    auto number = static_cast<size_t>(kept);
    different |= a.registers.at(number) ^ b.registers.at(number);
  }
  return different == 0;
}

bool IsOutside(const Addresses &at, uint64_t place) {
  return place - at.program >= kProgramBytes;
}

}  // namespace bedrock
