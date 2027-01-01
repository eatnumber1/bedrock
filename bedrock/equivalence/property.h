// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// A property of one program, as a comparison of two: a function that returns
// whether the property holds does the same as one that returns true. Unlike a
// new version, which may do what the old one did, it may do nothing undefined.
#ifndef BEDROCK_EQUIVALENCE_PROPERTY_H_
#define BEDROCK_EQUIVALENCE_PROPERTY_H_

#include <string_view>

#include "absl/status/statusor.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"

namespace bedrock {

// Whether each function of `spec.proved` returns true whenever it returns. All
// that they call is followed into. A proof stops at the starts of loops alone,
// where it knows no more than what `spec` holds there. Of a text in assembly
// that `spec` names it follows into what stands in for it (stand_ins.h).
absl::StatusOr<Report> Prove(std::string_view program, Spec spec,
                             Solver &solver, const CompareOptions &options);
absl::StatusOr<Report> Prove(const Module &program, Spec spec, Solver &solver,
                             const CompareOptions &options);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_PROPERTY_H_
