// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What any_timeout.txt proves of PollMilliseconds, for any timeout.
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "bedrock/equivalence/object.h"
#include "bedrock/guarantee.h"
#include "bedrock/poll_timeout.h"

using absl::time_internal::MakeDuration;
using bedrock::Guarantee;
using bedrock::syscalls::PollMilliseconds;

// An absl::StatusBuilder, whose members are private.
// NOLINTBEGIN(misc-use-internal-linkage): in an anonymous namespace, what is
// said of it would have no name for the specs.
struct BuilderParts {
  const void *absl_nullable first;
  const void *absl_nullable owned;
};
// NOLINTEND(misc-use-internal-linkage)

namespace {

bool KeepsItsGuarantee(absl::Duration timeout) {
  return Guarantee<&PollMilliseconds>::Allows(timeout,
                                              PollMilliseconds(timeout));
}

// source: absl's status.h. The raw code is the same as the code, without the
// choice between all codes.
constexpr int kInternal = static_cast<int>(absl::StatusCode::kInternal);

// source: those of a second.
constexpr uint32_t kMilliseconds = 1000;
// source: absl's duration.cc. A Duration counts in quarters of a nanosecond,
// and one that never ends has a number of seconds and one of ticks that no
// other has.
constexpr uint32_t kTicksOfAMillisecond = 4'000'000;
constexpr uint32_t kTicksOfASecond = kMilliseconds * kTicksOfAMillisecond;
constexpr int64_t kNeverEnds = std::numeric_limits<int64_t>::max();
constexpr uint32_t kNoTicks = std::numeric_limits<uint32_t>::max();

// source: poll(2) has its milliseconds in an int, so this many seconds and
// ticks are the most of them.
constexpr int64_t kMostSeconds =
    std::numeric_limits<int>::max() / kMilliseconds;
constexpr uint32_t kMostOver =
    std::numeric_limits<int>::max() % kMilliseconds * kTicksOfAMillisecond;

// Whether poll() can wait this long.
bool HasNumber(int64_t seconds, uint32_t ticks) {
  if (seconds < 0) return false;
  if (seconds < kMostSeconds) return true;
  if (seconds == kMostSeconds) return ticks <= kMostOver;
  return seconds == kNeverEnds && ticks == kNoTicks;
}

// source: absl::status_internal::StatusRep, which is private: two numbers of 32
// bits, a string and a pointer.
constexpr size_t kSizeOfStatusRep =
    (2 * sizeof(int32_t)) + sizeof(std::string) + sizeof(void *);

int64_t NumberOf(int64_t seconds, uint32_t ticks) {
  if (seconds == kNeverEnds) return -1;
  return (seconds * kMilliseconds) + (ticks / kTicksOfAMillisecond);
}

}  // namespace

// The names that any_timeout.txt has. `seconds` and `ticks` are the two numbers
// that a Duration is made of.
extern "C" {
bool IsDuration(int64_t seconds, uint32_t ticks);
bool ANegativeOneKeepsIt(int64_t seconds, uint32_t ticks);
bool AShortOneKeepsIt(int64_t seconds, uint32_t ticks);
bool ALongOneKeepsIt(int64_t seconds, uint32_t ticks);
bool AllowsOneNumber(int64_t seconds, uint32_t ticks, int number);
bool IsStatus(const uintptr_t *absl_nullable error);
bool ErrorIsThere(const uintptr_t *absl_nonnull error);
bool AllowsOneError(int64_t seconds, uint32_t ticks,
                    const absl::StatusOr<int> *absl_nonnull error);
bool IsNeverCalled(const void *absl_nonnull error);
bool DeletesNone(const void *absl_nonnull deleter,
                 const void *absl_nonnull owned);
bool IsInternalNow(const uintptr_t *absl_nonnull made,
                   const BuilderParts *absl_nonnull builder);
}

bool IsDuration(int64_t seconds, uint32_t ticks) {
  if (ticks < kTicksOfASecond) return true;
  return ticks == kNoTicks && (seconds == kNeverEnds ||
                               seconds == std::numeric_limits<int64_t>::min());
}

bool ANegativeOneKeepsIt(int64_t seconds, uint32_t ticks) {
  if (seconds >= 0) return true;
  return KeepsItsGuarantee(MakeDuration(seconds, ticks));
}

bool AShortOneKeepsIt(int64_t seconds, uint32_t ticks) {
  if (seconds < 0 || seconds > kMostSeconds) return true;
  return KeepsItsGuarantee(MakeDuration(seconds, ticks));
}

bool ALongOneKeepsIt(int64_t seconds, uint32_t ticks) {
  if (seconds <= kMostSeconds) return true;
  return KeepsItsGuarantee(MakeDuration(seconds, ticks));
}

// That the guarantee leaves no choice, so one that would allow too much is seen
// here, not by a caller: a number is only allowed where there is one, and is
// this one; an error only where there is no number, and is an internal one.
bool AllowsOneNumber(int64_t seconds, uint32_t ticks, int number) {
  bool is_the_one =
      HasNumber(seconds, ticks) && number == NumberOf(seconds, ticks);
  absl::Duration timeout = MakeDuration(seconds, ticks);
  return !Guarantee<&PollMilliseconds>::Allows(timeout, number) || is_the_one;
}

bool AllowsOneError(int64_t seconds, uint32_t ticks,
                    const absl::StatusOr<int> *absl_nonnull error) {
  if (error->ok()) return true;
  bool is_the_one =
      !HasNumber(seconds, ticks) && error->status().raw_code() == kInternal;
  absl::Duration timeout = MakeDuration(seconds, ticks);
  return !Guarantee<&PollMilliseconds>::Allows(timeout, *error) || is_the_one;
}

// Of what ends the program where a value is asked of an error: a call of it is
// a failure of the proof.
bool IsNeverCalled(const void *absl_nonnull /*error*/) { return false; }

// The same of what a builder owns: the error has it by then.
bool DeletesNone(const void *absl_nonnull /*deleter*/,
                 const void *absl_nonnull /*owned*/) {
  return false;
}

// What a Status, and so a StatusOr, begins with: a number with what it is, or
// the address of that. It is called `error` for AllowsOneError.
bool IsStatus(const uintptr_t *absl_nullable error) {
  if (error == nullptr) return false;
  if (std::bit_cast<uintptr_t>(error) % alignof(uintptr_t) != 0) return false;
  bool is_number = *error % 2 == 1;
  bool is_address = *error != 0 && *error % alignof(uint64_t) == 0;
  return is_number || is_address;
}

// That all of it is there, and what it is the address of.
bool ErrorIsThere(const uintptr_t *absl_nonnull error) {
  if (!bedrock_has_object(error, sizeof(absl::StatusOr<int>))) return false;
  return *error % 2 == 1 ||
         bedrock_has_object(std::bit_cast<const void *>(*error),
                            kSizeOfStatusRep);
}

// After it, a StatusOr<int> was made of the builder of an internal error, and
// the builder owns nothing any more.
bool IsInternalNow(const uintptr_t *absl_nonnull made,
                   const BuilderParts *absl_nonnull builder) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): as it begins.
  const auto &status = *reinterpret_cast<const absl::Status *>(made);
  if (!IsStatus(made)) return false;
  if (builder->owned != nullptr) return false;
  return status.raw_code() == kInternal;
}
