// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The CPU a program sees by cpuid, in one line: under valgrind it is the
// synthetic CPU valgrind answers with, which glibc picks its
// string functions by.
#ifndef BEDROCK_TESTONLY_SYNTHETIC_CPU_H_
#define BEDROCK_TESTONLY_SYNTHETIC_CPU_H_

#include <string>
#include <string_view>

namespace bedrock {

// The brand string, the feature words of leaf 1 (eax, ecx, edx) and of leaf 7
// (ebx, ecx, edx), as `BRAND leaf1=EAX,ECX,EDX leaf7=EBX,ECX,EDX` in hex.
std::string SyntheticCpu();

// The CPU that valgrind shows the program: it answers cpuid itself, the same on
// every host that has AVX2. glibc picks its string functions by it.
inline constexpr std::string_view kValgrindCpu =
    "Intel(R) Core(TM) i7-4910MQ CPU @ 2.90GHz leaf1=306c3,7ffafbff,bfebfbff "
    "leaf7=427aa,0,0";

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_SYNTHETIC_CPU_H_
