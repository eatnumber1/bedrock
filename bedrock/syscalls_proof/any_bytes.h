// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A buffer of any bytes, for a proof that reads it at offsets that are values
// themselves. Bytes that come from proved_test.h's Any64 will not do for that:
// crux-llvm 0.12 finds no value for such a read of what several stores wrote.
#ifndef BEDROCK_SYSCALLS_PROOF_ANY_BYTES_H_
#define BEDROCK_SYSCALLS_PROOF_ANY_BYTES_H_

#include <span>

namespace bedrock {

void FillWithAnyBytes(std::span<char> bytes);

}  // namespace bedrock

#endif  // BEDROCK_SYSCALLS_PROOF_ANY_BYTES_H_
