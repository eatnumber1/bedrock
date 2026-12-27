// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_PROOF_NARROW_INTEGERS_H_
#define BEDROCK_PROOF_NARROW_INTEGERS_H_

#include <string>
#include <string_view>

namespace bedrock {

// The text of an LLVM module (llvm-dis) with each integer of 2 to 7 bits in
// memory as one of 8. Clang keeps the point where a coroutine waits in as few
// bits as it needs, and crux-llvm 0.12 ends with a panic on a load or a store
// of less than a byte.
//
// It lies in a byte of its own either way, so no offset moves. A store writes
// the other bits as 0, as LLVM's own code does, and a load drops them: the
// program must not, and here does not get caught if it does, load what was
// written as something else. What is not understood stays as it is, and crux
// refuses it.
std::string WidenNarrowIntegers(std::string_view module);

}  // namespace bedrock

// Code in namespace dcfs writes these names unqualified.
namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): they moved out of dcfs.
using namespace bedrock;
}  // namespace dcfs

#endif  // BEDROCK_PROOF_NARROW_INTEGERS_H_
