// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TESTONLY_SHARED_TRACE_H_
#define BEDROCK_TESTONLY_SHARED_TRACE_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"

namespace bedrock {

// What the program says to SharedTrace, each on a line of its own in valgrind's
// log: that a request begins, and that it has ended.
inline constexpr std::string_view kFirstRequest = "bedrock: first request";
inline constexpr std::string_view kSecondRequest = "bedrock: second request";
inline constexpr std::string_view kRequestEnd = "bedrock: request end";
// Before the address and the size of a block that malloc gave, with its stack
// in the lines after it, and before the address of one that free takes.
inline constexpr std::string_view kBlockGiven = "bedrock: given";
inline constexpr std::string_view kBlockTaken = "bedrock: taken";

// A block of the heap.
struct HeapBlock {
  uint64_t address = 0;
  uint64_t size = 0;
  // Where it was asked for: the addresses of the calls, the innermost first.
  std::vector<uint64_t> stack = {};
};

// How a request uses a byte.
struct ByteUse {
  // The addresses of the instructions that do.
  absl::btree_set<uint64_t> places = {};
  bool is_read = false;
  bool is_written = false;
  friend bool operator==(const ByteUse &, const ByteUse &) = default;
};
// A byte that one of two requests writes and the other reads or writes.
struct SharedByte {
  // The index of its block. Without one it isn't of the heap.
  std::optional<size_t> block = {};
  // Whether it is malloc's: each request used it for something else, as one
  // gave back what the other got.
  bool is_mallocs = false;
  // In the block, or else its address.
  uint64_t offset = 0;
  ByteUse first = {};
  ByteUse second = {};
};

struct SharedBytes {
  // Those that have a shared byte.
  std::vector<HeapBlock> blocks = {};
  std::vector<SharedByte> bytes = {};
  // What was seen: the loads and stores of each request, and all the blocks
  // that the program got.
  uint64_t first_accesses = 0;
  uint64_t second_accesses = 0;
  uint64_t blocks_given = 0;
};

// Reads the log of valgrind's `--tool=lackey --trace-mem=yes`.
class SharedTrace {
 public:
  // A line of the log. Those of valgrind's own are passed over.
  void Read(std::string_view line);

  // An error if one of the requests has hardly an instruction or didn't end:
  // less was shared then, which would look like a good result.
  absl::StatusOr<SharedBytes> Shared() &&;

 private:
  struct Use {
    // Of the block that had the byte at each use, none for those without.
    absl::btree_set<std::optional<size_t>> blocks;
    ByteUse use;
  };
  struct Request {
    uint64_t instructions = 0;
    uint64_t accesses = 0;
    absl::btree_map<uint64_t, Use> bytes;
  };

  absl::Status Check() const;
  // Whose the byte at `address` is that `first` and `second` use.
  SharedByte Owned(uint64_t address, const Use &first, const Use &second) const;
  void ReadMessage(std::string_view message);
  void ReadAccess(char kind, std::string_view operands);
  std::optional<size_t> BlockAt(uint64_t address) const;

  std::vector<HeapBlock> blocks_;
  // The blocks that the program has now, by address.
  absl::btree_map<uint64_t, size_t> held_;
  // Whether the lines that come may be the stack of the last block.
  bool in_stack_ = false;
  // The address of the last instruction.
  uint64_t place_ = 0;
  Request first_;
  Request second_;
  // The one that runs, or null.
  Request *absl_nullable running_ = nullptr;
};

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_SHARED_TRACE_H_
