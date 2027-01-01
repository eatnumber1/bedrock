// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What owned.txt proves of a std::unique_ptr: that it frees the block that it
// owns, once, unless another owns it by then.
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

#include "absl/base/nullability.h"
#include "bedrock/equivalence/object.h"

// The names that owned.txt has.
extern "C" {
// It has no body, and needs the block to be there still.
void use(const int *absl_nonnull block);

bool IsNewBlock(size_t size, const void *absl_nullable made);
bool TheDestructorFrees(int value);
bool ResetFreesWhatWasThere(int value);
bool ResetOfNothingFreesNothing();
bool AMoveHasOneOwner(int value);
bool AMoveAssignmentFreesWhatWasThere(int value);
bool AMoveToItselfFreesNothing(int value);
bool ReleaseLeavesItToTheCaller(int value);
}

// What the operator new that is called for `size` bytes returns.
bool IsNewBlock(size_t size, const void *absl_nullable made) {
  if (std::bit_cast<uintptr_t>(made) % __STDCPP_DEFAULT_NEW_ALIGNMENT__ != 0) {
    return false;
  }
  return made != nullptr && bedrock_has_object(made, size);
}

bool TheDestructorFrees(int value) {
  auto owner = std::make_unique<int>(value);
  use(owner.get());
  return true;
}

bool ResetFreesWhatWasThere(int value) {
  auto owner = std::make_unique<int>(value);
  auto next = std::make_unique<int>(value);
  // NOLINTNEXTLINE(misc-uniqueptr-reset-release): it is of reset() alone.
  owner.reset(next.release());
  use(owner.get());
  owner.reset();
  return owner == nullptr;
}

bool ResetOfNothingFreesNothing() {
  std::unique_ptr<int> owner;
  owner.reset();
  return owner == nullptr;
}

bool AMoveHasOneOwner(int value) {
  auto from = std::make_unique<int>(value);
  std::unique_ptr<int> to = std::move(from);
  use(to.get());
  // NOLINTNEXTLINE(bugprone-use-after-move): it says that it has none.
  return from == nullptr;
}

bool AMoveAssignmentFreesWhatWasThere(int value) {
  auto from = std::make_unique<int>(value);
  auto to = std::make_unique<int>(value);
  to = std::move(from);
  use(to.get());
  // NOLINTNEXTLINE(bugprone-use-after-move): it says that it has none.
  return from == nullptr;
}

bool AMoveToItselfFreesNothing(int value) {
  auto owner = std::make_unique<int>(value);
  std::unique_ptr<int> &same = owner;
  owner = std::move(same);
  use(owner.get());
  return true;
}

bool ReleaseLeavesItToTheCaller(int value) {
  auto owner = std::make_unique<int>(value);
  std::unique_ptr<int> next(owner.release());
  use(next.get());
  return owner == nullptr;
}
