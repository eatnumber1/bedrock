// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// What crux-llvm is told in place of code it cannot run, each linked over the
// original in the bitcode only (llvm-link --override, bitcode.bzl): the
// product's code is not touched. With the bitcode step's changes, crux's three
// flags or a `config` (crux.bzl) and `last`'s stubs (bitcode.bzl), this is all
// the proofs trust but the tool. Each stub says why it cannot make the decoder
// accept what it should refuse, or the reverse. A stub of Abseil's or libc's
// function has the original's symbol (`__asm__`, the mangled name of the pinned
// Abseil): one that fails to override leaves the original, which crux cannot
// run (the proofs are red) or can (they say more than with the stub).
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

constexpr size_t kOneDigit = 2;  // a digit and the byte after it

// 1. One digit. The digits of a number go into the text of a refusal and
// nowhere else.
void *absl_nonnull OneDigit(void *absl_nonnull buffer) {
  std::span<unsigned char> out =
      SpanOf(static_cast<unsigned char *absl_nonnull>(buffer), kOneDigit);
  out[0] = '0';
  return &out[1];
}

}  // namespace

// The linker resolves these names, as the symbols they override (the `__asm__`
// of each), and each returns the type that its symbol returns.
// NOLINTBEGIN(misc-use-internal-linkage,modernize-use-string-view)
void *absl_nonnull
FastIntToBufferI32(int32_t, void *absl_nonnull buffer) __asm__(
    "_ZN4absl12lts_2026081716numbers_internal15FastIntToBufferEiPc");
void *absl_nonnull
FastIntToBufferU32(uint32_t, void *absl_nonnull buffer) __asm__(
    "_ZN4absl12lts_2026081716numbers_internal15FastIntToBufferEjPc");
void *absl_nonnull
FastIntToBufferI64(int64_t, void *absl_nonnull buffer) __asm__(
    "_ZN4absl12lts_2026081716numbers_internal15FastIntToBufferElPc");
void *absl_nonnull
FastIntToBufferU64(uint64_t, void *absl_nonnull buffer) __asm__(
    "_ZN4absl12lts_2026081716numbers_internal15FastIntToBufferEmPc");
void *absl_nonnull FastIntToBufferI32(int32_t, void *absl_nonnull buffer) {
  return OneDigit(buffer);
}
void *absl_nonnull FastIntToBufferU32(uint32_t, void *absl_nonnull buffer) {
  return OneDigit(buffer);
}
void *absl_nonnull FastIntToBufferI64(int64_t, void *absl_nonnull buffer) {
  return OneDigit(buffer);
}
void *absl_nonnull FastIntToBufferU64(uint64_t, void *absl_nonnull buffer) {
  return OneDigit(buffer);
}

// 2. StrCat of two to four arguments, and the one of five and more: an empty
// string, the same text, which nothing reads.
std::string
StrCatTwo(const void *absl_nonnull, const void *absl_nonnull) __asm__(
    "_ZN4absl12lts_202608176StrCatERKNS0_8AlphaNumES3_");
std::string
StrCatThree(const void *absl_nonnull, const void *absl_nonnull, const void *absl_nonnull) __asm__(
    "_ZN4absl12lts_202608176StrCatERKNS0_8AlphaNumES3_S3_");
std::string
StrCatFour(const void *absl_nonnull, const void *absl_nonnull, const void *absl_nonnull, const void *absl_nonnull) __asm__(
    "_ZN4absl12lts_202608176StrCatERKNS0_8AlphaNumES3_S3_S3_");
std::string CatPiecesOf(std::initializer_list<std::string_view>) __asm__(
    "_ZN4absl12lts_2026081716strings_internal9CatPiecesESt16initializer_"
    "listINSt3__117basic_string_viewIcNS3_11char_traitsIcEEEEE");
std::string StrCatTwo(const void *absl_nonnull, const void *absl_nonnull) {
  return {};
}
std::string StrCatThree(const void *absl_nonnull, const void *absl_nonnull,
                        const void *absl_nonnull) {
  return {};
}
std::string StrCatFour(const void *absl_nonnull, const void *absl_nonnull,
                       const void *absl_nonnull, const void *absl_nonnull) {
  return {};
}
std::string CatPiecesOf(std::initializer_list<std::string_view>) { return {}; }

// 3. An error Status with no text. The real one wraps ErrnoToStatus of EIO,
// which is never OK (bedrock/status.cc), and is called on refusals only: a
// refusal stays a refusal, and an accept never reaches it.
absl::Status ProducedErrnoToStatus(int, std::string_view) {
  return InternalErrorBuilder();
}

// Chosen: each call takes one, also with the arguments of an earlier one. A
// proof that makes more calls is red, by a check that says so.
constexpr size_t kMostAnswers = 64;

// What memchr answered once for (s, c, n), and the n bytes as they were then.
struct Answer {
  const unsigned char *absl_nullable s = nullptr;
  int c = 0;
  size_t n = 0;
  size_t k = 0;  // n if it found none
  std::span<const unsigned char> then;
};

// The answers so far. Named proof_ so that llvm-extract keeps its definition
// (crux.bzl).
struct Memo {
  std::array<Answer, kMostAnswers> answers;
  size_t used = 0;
};

extern Memo g_memo __asm__("proof_memchr_memo");
Memo g_memo = {};

void *absl_nonnull Malloc(size_t size) __asm__("malloc");
// crux's own copy, of any length in one step. Not through the copy of (5),
// whose loop has to end: no_builtin keeps clang from making it that one.
void *absl_nonnull CopyAtOnce(void *absl_nonnull to,
                              const void *absl_nonnull from,
                              size_t n) __asm__("memcpy");

namespace {

[[gnu::noinline, clang::no_builtin]] std::span<const unsigned char> CopyOf(
    std::span<const unsigned char> bytes) {
  auto *copy = static_cast<unsigned char *absl_nonnull>(Malloc(bytes.size()));
  CopyAtOnce(copy, bytes.data(), bytes.size());
  return SpanOf(copy, bytes.size());
}

void Assume(bool condition) {
  CrucibleAssume(static_cast<uint8_t>(condition), __FILE__, __LINE__);
}

}  // namespace

// 4. memchr as a contract: for (s, c, n) it answers "found at k", k < n and
// s[k] == c, or "not found". It assumes one thing more, which is so of a memchr
// that returns the first byte equal to c, as C says: for two calls with the
// same arguments, no byte before the one's answer is c where the other found
// it. Each is asked of the bytes as they were at that call, so the two answers
// are the same if nothing wrote to the bytes between, and nothing is said of
// what a write changed. The harness asks for "the first NUL" by calling memchr
// itself, so it and the decoder are told the same. A decoder that took the
// second NUL for the first would be told the same as the harness and not be
// caught: this is the stub that is semantics.
void *absl_nullable ContractMemchr(const void *absl_nonnull s, int c,
                                   size_t n) __asm__("memchr");
void *absl_nullable ContractMemchr(const void *absl_nonnull s, int c,
                                   size_t n) {
  if (n == 0) return nullptr;
  std::span<const unsigned char> bytes =
      SpanOf(static_cast<const unsigned char *absl_nonnull>(s), n);
  auto wanted = static_cast<unsigned char>(c);
  bool found = (CrucibleInt8("found") & 1) != 0;
  size_t k = n;
  if (found) {
    k = static_cast<size_t>(CrucibleInt64("k"));
    Assume(k < n);
    Assume(bytes[k] == wanted);
  }
  for (size_t i = 0; i < g_memo.used; ++i) {
    const Answer &a = g_memo.answers[i];
    if (a.s != bytes.data() || a.c != c || a.n != n) continue;
    if (k < a.k) Assume(a.then[k] != wanted);
    if (a.k < k) Assume(bytes[a.k] != wanted);
  }
  bool has_room = g_memo.used < kMostAnswers;
  CrucibleAssert(static_cast<uint8_t>(has_room),
                 "no more calls of memchr than kMostAnswers", 0);
  Assume(has_room);  // The proof is red already; this keeps that the reason.
  g_memo.answers[g_memo.used++] = {
      .s = bytes.data(), .c = c, .n = n, .k = k, .then = CopyOf(bytes)};
  return found ? const_cast<unsigned char *>(&bytes[k]) : nullptr;
}

// 5. A copy and a move, for those of libc++'s containers whose length is a
// value (crux-llvm refuses a copy of no bytes from null, which an empty vector
// does). A move to a place behind the source's start has its last byte first:
// the two may overlap, as where a node of a tree moves its values up by one.
// (One of no bytes may be from null, which crux does not compare.) A copy
// between two that overlap is undefined in C, and crux ends with it: libc's may
// have any byte first. Onto itself it is allowed, as clang makes one of an
// assignment.
void Copy(void *absl_nonnull d, const void *absl_nonnull s,
          size_t n) __asm__("proof_memcpy_n");
void Move(void *absl_nonnull d, const void *absl_nonnull s,
          size_t n) __asm__("proof_memmove_n");
void Copy(void *absl_nonnull d, const void *absl_nonnull s, size_t n) {
  std::span<unsigned char> to =
      SpanOf(static_cast<unsigned char *absl_nonnull>(d), n);
  std::span<const unsigned char> from =
      SpanOf(static_cast<const unsigned char *absl_nonnull>(s), n);
  // Not vectorized: that would first ask how far the two are apart, which is
  // undefined for pointers into different objects, and the tool says so.
  bool overlaps = false;
#pragma clang loop vectorize(disable) interleave(disable) unroll(disable)
  for (size_t i = 0; i < n; ++i) {
    to[i] = from[i];
    if (i != 0) overlaps |= &from[i] == d || &to[i] == s;
  }
  CrucibleAssert(static_cast<uint8_t>(!overlaps), "a memcpy that overlaps", 0);
}
void Move(void *absl_nonnull d, const void *absl_nonnull s, size_t n) {
  if (n == 0) return;
  std::span<unsigned char> to =
      SpanOf(static_cast<unsigned char *absl_nonnull>(d), n);
  std::span<const unsigned char> from =
      SpanOf(static_cast<const unsigned char *absl_nonnull>(s), n);
  // Whether the destination is a byte of the source behind its first. Asked for
  // each byte: of `d <= s` crux knows nothing where the two are in different
  // objects, and would follow both ways of each copy.
  bool is_ahead = false;
#pragma clang loop vectorize(disable) interleave(disable) unroll(disable)
  for (size_t i = 1; i < n && !is_ahead; ++i) is_ahead = &from[i] == d;
#pragma clang loop vectorize(disable) interleave(disable)
  for (size_t i = 0; i < n && !is_ahead; ++i) to[i] = from[i];
  if (!is_ahead) return;
#pragma clang loop vectorize(disable) interleave(disable)
  for (size_t left = n; left > 0; --left) to[left - 1] = from[left - 1];
}

// 6. libc++'s output stream, for the text streamed into a refusal: the base of
// a stream and its locale are left as they are, and each write finds a stream
// that is not good (the sentry's first byte is its answer) and writes nothing.
// The stream belongs to the StatusBuilder of an error, whose code is set before
// it and which no text makes OK.
void IosBaseInit(void *absl_nonnull ios, void *absl_nullable buffer) __asm__(
    "_ZNSt3__18ios_base4initEPv");
void IosBaseDestroy(void *absl_nonnull ios) __asm__("_ZNSt3__18ios_baseD2Ev");
void StreamEnd(
    void *absl_nonnull stream,
    const void *absl_nonnull
        table) __asm__("_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED2Ev");
void StreamBaseEnd(void *absl_nonnull ios) __asm__(
    "_ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev");
void LocaleInit(void *absl_nonnull locale) __asm__("_ZNSt3__16localeC1Ev");
void LocaleDestroy(void *absl_nonnull locale) __asm__("_ZNSt3__16localeD1Ev");
void SentryInit(bool *absl_nonnull sentry, void *absl_nonnull stream) __asm__(
    "_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryC1ERS3_");
void SentryDestroy(void *absl_nonnull sentry) __asm__(
    "_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryD1Ev");
void IosBaseInit(void *absl_nonnull, void *absl_nullable) {}
void IosBaseDestroy(void *absl_nonnull) {}
void StreamEnd(void *absl_nonnull, const void *absl_nonnull) {}
void StreamBaseEnd(void *absl_nonnull) {}
void LocaleInit(void *absl_nonnull) {}
void LocaleDestroy(void *absl_nonnull) {}
void SentryInit(bool *absl_nonnull sentry, void *absl_nonnull) {
  *sentry = false;
}
void SentryDestroy(void *absl_nonnull) {}

// NOLINTEND(misc-use-internal-linkage,modernize-use-string-view)

}  // namespace bedrock
