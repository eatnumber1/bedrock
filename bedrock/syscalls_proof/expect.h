// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the proofs of the wrappers give them, and how they look at what came of
// it (libc_calls.h).
#ifndef BEDROCK_SYSCALLS_PROOF_EXPECT_H_
#define BEDROCK_SYSCALLS_PROOF_EXPECT_H_

#include <bits/types/struct_iovec.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "bedrock/fd.h"
#include "bedrock/proof/crucible.h"  // IWYU pragma: keep (a proof's build)
#include "bedrock/proof/proved_test.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/syscalls_proof/libc_calls.h"
#include "gtest/gtest.h"

namespace bedrock {

inline int AnyInt(const void *absl_nonnull name) {
  return static_cast<int>(Any32(name));
}
inline int64_t AnyLong(const void *absl_nonnull name) {
  return static_cast<int64_t>(Any64(name));
}

// A name of one byte, any but a NUL, with another byte behind it, and as the
// call should get it (LibcCall).
class AnyName {
 public:
  explicit AnyName(const void *absl_nonnull name)
      : bytes_{static_cast<char>(1 + Any32UpTo(name, kMostByte - 1)), 'x'} {}
  std::string_view view() const { return {bytes_.data(), 1}; }
  uint64_t text() const { return static_cast<unsigned char>(bytes_[0]); }

 private:
  static constexpr uint32_t kMostByte = 255;
  std::array<char, 2> bytes_;
};

// Any number of bytes, each any and set, which a call may read or fill.
struct AnyRoom {
  explicit AnyRoom(const void *absl_nonnull name)
      : count(Any64(name)), bytes(::malloc(count)) {
#ifdef BEDROCK_PROOF  // no other build runs the body of a PROOF
    if (count != 0) CrucibleHavocMemory(bytes, count);
#endif
  }
  // The same for a call that takes characters.
  std::span<char> all() const {
    return SpanOf(static_cast<char *>(bytes), count);
  }
  size_t count;
  void *absl_nonnull bytes;
};

// Up to two of them, for a call that takes several.
struct AnyParts {
  AnyParts()
      : count(static_cast<int>(Any32UpTo("parts", 2))),
        first("first part"),
        second("second part"),
        both({{{.iov_base = first.bytes, .iov_len = first.count},
               {.iov_base = second.bytes, .iov_len = second.count}}}) {}
  const struct iovec *absl_nonnull data() const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return both.data();
  }
  int count;
  AnyRoom first;
  AnyRoom second;
  std::array<struct iovec, 2> both;
};

// Any descriptor, which the test does not own.
struct AnyDescriptor {
  explicit AnyDescriptor(const void *absl_nonnull name)
      : number(AnyInt(name)), borrowed(number) {}
  const FileDescriptor &get() const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return borrowed.get();
  }
  int number;
  BorrowedFd borrowed;
};

inline void ExpectCall(const absl::Status &status, const LibcCall &expected) {
  EXPECT_EQ(g_libc.calls, 1);
  EXPECT_TRUE(g_libc.last.function == expected.function);
  for (size_t i = 0; i < kMostArguments; ++i) {
    EXPECT_EQ(g_libc.last.arguments[i], expected.arguments[i]);
  }
  EXPECT_EQ(StatusToErrno(status), g_libc.error);
  SOMETIMES(status.ok());
  SOMETIMES(!status.ok());
}

// Each looks at one wrapper's answer, and forgets the call.
inline void ExpectDone(const absl::Status &status, const LibcCall &expected) {
  ExpectCall(status, expected);
  EXPECT_EQ(g_libc.closes, 0);
  g_libc = {};
}

// `answered` is what the caller finds the answer to be, where there is one.
inline void ExpectAnswer(const absl::Status &status, bool answered,
                         const LibcCall &expected) {
  if (status.ok()) EXPECT_TRUE(answered);
  ExpectDone(status, expected);
}

// A text of up to two bytes.
inline void ExpectText(const absl::StatusOr<std::string> &text,
                       std::string_view wanted, const LibcCall &expected) {
  ExpectDone(text.status(), expected);
  if (text.ok()) EXPECT_EQ(text->size(), wanted.size());
  for (size_t i = 0; i < 2; ++i) {
    if (text.ok() && i < wanted.size()) EXPECT_EQ((*text)[i], wanted[i]);
  }
}

template <typename T>
void ExpectNumber(const absl::StatusOr<T> &answer, const LibcCall &expected) {
  ExpectCall(answer.status(), expected);
  if (answer.ok()) EXPECT_EQ(static_cast<int64_t>(*answer), g_libc.answer);
  EXPECT_EQ(g_libc.closes, 0);
  g_libc = {};
}

template <typename Descriptor>
void ExpectDescriptor(absl::StatusOr<Descriptor> opened,
                      const LibcCall &expected) {
  ExpectCall(opened.status(), expected);
  EXPECT_EQ(g_libc.closes, 0);
  bool ok = opened.ok();
  if (ok) *opened = Descriptor();
  EXPECT_EQ(g_libc.closes, static_cast<int>(ok));
  if (ok) EXPECT_EQ(g_libc.closed, g_libc.answer);
  g_libc = {};
}

template <typename T>
void ExpectFilled(const absl::StatusOr<T> &answer, const LibcCall &expected) {
  ExpectCall(answer.status(), expected);
  if (answer.ok()) {
    auto first = Load<uint64_t>(
        SpanOf(reinterpret_cast<const char *>(&*answer), sizeof(T)));
    EXPECT_EQ(first, g_libc.filled);
  }
  EXPECT_EQ(g_libc.closes, 0);
  g_libc = {};
}

}  // namespace bedrock

#endif  // BEDROCK_SYSCALLS_PROOF_EXPECT_H_
