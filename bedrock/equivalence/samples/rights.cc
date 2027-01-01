// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Rights that exist once (README.md): a block is made, and then it is sent or
// put back, once. Nothing here has a body of what does that.
#include <cstddef>

#include "absl/base/nullability.h"
#include "bedrock/equivalence/object.h"

namespace bedrock {

namespace {

struct Block {
  size_t size;
  Block *absl_nullable next;
};

}  // namespace

extern "C" {
// A new block, or null.
Block *absl_nullable block_make(size_t size);
// Takes the block, unless it returns an error.
int block_send(Block *absl_nonnull block);
void block_put(Block *absl_nullable block);
// It takes nothing, and the specification says so.
void block_look(const Block *absl_nonnull block);

// The names that rights.txt has.
bool WasNotSent(const Block *absl_nonnull block, int error);
bool IsHeld(const Block *absl_nonnull block);
bool IsSentOrPutOnce(size_t size);
bool IsSentOrPutOnceAfterAnyTries(size_t size, size_t most);
bool IsTakenFromTheCaller(Block *absl_nonnull block, size_t most);
}

bool WasNotSent(const Block *absl_nonnull /*block*/, int error) {
  return error != 0;
}

bool IsHeld(const Block *absl_nonnull block) {
  return bedrock_has_right("put", block);
}

namespace {

// A send of our own, which leaves the block to the caller if that fails.
int SendOnce(Block *absl_nonnull block) {
  block_look(block);
  return block_send(block);
}

// Sends the block, and puts it back if each of `most` tries fails.
void SendOrPut(Block *absl_nonnull block, size_t most) {
  for (size_t i = 0; i < most; ++i) {
    if (SendOnce(block) == 0) return;
  }
  block_put(block);
}

}  // namespace

bool IsSentOrPutOnce(size_t size) {
  Block *block = block_make(size);
  if (block == nullptr) return true;
  int error = SendOnce(block);
  if (error != 0) block_put(block);
  return true;
}

bool IsSentOrPutOnceAfterAnyTries(size_t size, size_t most) {
  Block *block = block_make(size);
  if (block != nullptr) SendOrPut(block, most);
  return true;
}

// Of a block that whoever calls it has.
bool IsTakenFromTheCaller(Block *absl_nonnull block, size_t most) {
  SendOrPut(block, most);
  return true;
}

}  // namespace bedrock
