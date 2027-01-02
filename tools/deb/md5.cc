// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// source: RFC 1321, whose names (A to D, T, the rounds) this has.
#include "tools/deb/md5.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "absl/strings/escaping.h"

namespace dcfs {
namespace {

// source: RFC 1321, 3.1: blocks of 64 bytes, of which the last one ends with
// the length in 8.
constexpr size_t kBlock = 64;
// source: as above.
constexpr size_t kLength = 8;
// source: a byte of RFC 1321, 2.
constexpr int kBitsOfByte = 8;
// source: RFC 1321, 3.4: four rounds of 16 steps.
constexpr size_t kSteps = 64;
// source: as above.
constexpr size_t kStepsInRound = 16;

// A, B, C and D.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-magic-numbers): there are four.
using State = std::array<uint32_t, 4>;
// source: as above, 3.3.
constexpr State kStart = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};

struct Round {
  // The word of the block that step i takes: first + i * factor, modulo 16.
  size_t first;
  size_t factor;
  // How far each step turns the sum, over and over.
  State turns;
};
// source: RFC 1321, 3.4.
constexpr std::array<Round, kSteps / kStepsInRound> kRounds = {
    {{.first = 0, .factor = 1, .turns = {7, 12, 17, 22}},
     {.first = 1, .factor = 5, .turns = {5, 9, 14, 20}},
     {.first = 5, .factor = 3, .turns = {4, 11, 16, 23}},
     {.first = 0, .factor = 7, .turns = {6, 10, 15, 21}}}};

// T of RFC 1321, 3.4: the whole part of 2^32 * |sin(step)|.
std::array<uint32_t, kSteps> SineTable() {
  // source: as above, 2^32.
  constexpr double kScale = 4294967296.0;
  std::array<uint32_t, kSteps> table{};
  for (size_t i = 0; i < kSteps; ++i) {
    table[i] = static_cast<uint32_t>(
        kScale * std::abs(std::sin(static_cast<double>(i + 1))));
  }
  return table;
}

// The bytes of `number`, the lowest first.
std::string LittleEndian(uint64_t number, size_t bytes) {
  std::string text;
  for (size_t i = 0; i < bytes; ++i) {
    text.push_back(static_cast<char>(static_cast<uint8_t>(number)));
    number >>= kBitsOfByte;
  }
  return text;
}

uint32_t WordAt(std::string_view block, size_t index) {
  uint32_t word = 0;
  for (size_t i = 0; i < sizeof(word); ++i) {
    char byte = block[(index * sizeof(word)) + sizeof(word) - 1 - i];
    word = (word << kBitsOfByte) | static_cast<unsigned char>(byte);
  }
  return word;
}

// The round's function of B, C and D: F, G, H and I of RFC 1321, 3.4.
uint32_t Mixed(size_t round, const State &state) {
  auto [a, b, c, d] = state;
  switch (round) {
    case 0:
      return (b & c) | (~b & d);
    case 1:
      return (b & d) | (c & ~d);
    case 2:
      return b ^ c ^ d;
    default:
      return c ^ (b | ~d);
  }
}

void AddBlock(std::string_view block,
              const std::array<uint32_t, kSteps> &sine_table, State &state) {
  State next = state;
  for (size_t step = 0; step < kSteps; ++step) {
    auto [a, b, c, d] = next;
    const Round &round = kRounds[step / kStepsInRound];
    size_t word = (round.first + (step * round.factor)) % kStepsInRound;
    uint32_t sum = a + Mixed(step / kStepsInRound, next) + WordAt(block, word) +
                   sine_table[step];
    uint32_t turn = round.turns[step % round.turns.size()];
    next = {d, b + std::rotl(sum, static_cast<int>(turn)), b, c};
  }
  for (size_t i = 0; i < state.size(); ++i) state[i] += next[i];
}

}  // namespace

std::string Md5Hex(std::string_view text) {
  // A bit that is set, zeros, and the length in bits.
  std::string padded(text);
  padded.push_back('\x80');
  while (padded.size() % kBlock != kBlock - kLength) padded.push_back('\0');
  padded += LittleEndian(text.size() * kBitsOfByte, kLength);

  std::array<uint32_t, kSteps> sine_table = SineTable();
  State state = kStart;
  for (size_t at = 0; at < padded.size(); at += kBlock) {
    AddBlock(std::string_view(padded).substr(at, kBlock), sine_table, state);
  }
  std::string sum;
  for (uint32_t word : state) sum += LittleEndian(word, sizeof(word));
  return absl::BytesToHexString(sum);
}

}  // namespace dcfs
