// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The assembly in the functions of a program, as C that does the same.
//
// A program is linked with a library such as stand_ins/x86_64.c, which has for
// each text that it knows
//   bedrock_assembly_NAME   nothing but the text, as the program has it, and a
//                           parameter for each operand, in their order
//   bedrock_stand_in_NAME   C that is given, and gives back, what the text is
// This is for what is said of one program, never for a comparison of two
// (README.md, "Stand-ins for assembly").
#ifndef BEDROCK_EQUIVALENCE_STAND_INS_H_
#define BEDROCK_EQUIVALENCE_STAND_INS_H_

#include <string_view>

#include "absl/status/status.h"
#include "bedrock/equivalence/ir.h"

namespace bedrock {

// What the names of the two begin with.
inline constexpr std::string_view kAssemblyOf = "bedrock_assembly_";
inline constexpr std::string_view kStandInOf = "bedrock_stand_in_";

// Makes calls of the stand-ins of all assembly in `program` that has one: with
// the same text, and operands and a result of the same types. The rest stays.
// Module::stand_ins has the NAME of each that is called. What is not called is
// no longer in `program`.
absl::Status UseStandIns(Module &program);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_STAND_INS_H_
