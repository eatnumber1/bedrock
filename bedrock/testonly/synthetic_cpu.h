// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The CPU a program sees by cpuid, in one line: under valgrind it is the
// synthetic CPU valgrind answers with, which glibc picks its
// string functions by.
#ifndef BEDROCK_TESTONLY_SYNTHETIC_CPU_H_
#define BEDROCK_TESTONLY_SYNTHETIC_CPU_H_

#include <string>

namespace bedrock {

// The brand string, the feature words of leaf 1 (eax, ecx, edx) and of leaf 7
// (ebx, ecx, edx), as `BRAND leaf1=EAX,ECX,EDX leaf7=EBX,ECX,EDX` in hex.
std::string SyntheticCpu();

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_SYNTHETIC_CPU_H_
