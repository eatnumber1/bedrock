// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes the programs of guarantees.h:
//   guarantees_main claims PROGRAM.ll OUT.ll
//   guarantees_main proven PROGRAM.ll OUT.txt PROOF...
//   guarantees_main use PROGRAM.ll SPEC OUT.ll OUT.txt PROOF...
//   guarantees_main private FUNCTIONS OUT.txt REPORT...
// where a PROOF is its program, and the specification and the report of each
// claim, FUNCTIONS is a LIBRARY_functions.txt of the lint, and a REPORT is what
// `proven` wrote (private_functions.h).
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_format.h"
#include "bedrock/equivalence/cut.h"
#include "bedrock/equivalence/guarantees.h"
#include "bedrock/equivalence/private_functions.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"

namespace bedrock {
namespace {

// source: a PROOF above: the program, and two files for each claim.
constexpr size_t kOfProof = 1 + (2 * kClaims.size());

absl::StatusOr<std::vector<ProofOfGuarantee>> ReadProofs(
    std::span<const std::string> files) {
  if (files.size() % kOfProof != 0) {
    return InvalidArgumentErrorBuilder()
           << files.size() << " files of proofs, each of " << kOfProof;
  }
  std::vector<ProofOfGuarantee> proofs;
  for (; !files.empty(); files = files.subspan(kOfProof)) {
    ProofOfGuarantee &proof = proofs.emplace_back();
    ASSIGN_OR_RETURN(proof.program, ReadFileToString(files[0]));
    for (size_t i = 0; i < kClaims.size(); ++i) {
      ProofOfGuarantee::Claim &claim = proof.claims.at(i);
      ASSIGN_OR_RETURN(claim.spec, ReadFileToString(files[1 + (2 * i)]));
      ASSIGN_OR_RETURN(claim.report, ReadFileToString(files[2 + (2 * i)]));
    }
  }
  return proofs;
}

// source: how all but `use` are called, above, without what there may be many
// of.
constexpr size_t kTwoFiles = 2;
// source: the same of `use`.
constexpr size_t kOfUse = 4;

absl::Status Run(std::string_view command, std::span<const std::string> files) {
  if (command == "claims" && files.size() == kTwoFiles) {
    ASSIGN_OR_RETURN(std::string program, ReadFileToString(files[0]));
    ASSIGN_OR_RETURN(std::string named, NameClaims(program));
    return WriteStringToFile(files[1], named);
  }
  if (command == "proven" && files.size() >= kTwoFiles) {
    ASSIGN_OR_RETURN(std::string program, ReadFileToString(files[0]));
    ASSIGN_OR_RETURN(auto proofs, ReadProofs(files.subspan(kTwoFiles)));
    ASSIGN_OR_RETURN(std::string report, ProvenIn(program, proofs));
    return WriteStringToFile(files[1], report);
  }
  if (command == "private" && files.size() >= kTwoFiles) {
    ASSIGN_OR_RETURN(std::string functions, ReadFileToString(files[0]));
    std::vector<std::string> reports;
    for (const std::string &file : files.subspan(kTwoFiles)) {
      ASSIGN_OR_RETURN(reports.emplace_back(), ReadFileToString(file));
    }
    ASSIGN_OR_RETURN(std::string carried, CarriedBy(functions, reports));
    return WriteStringToFile(files[1], carried);
  }
  if (command == "use" && files.size() >= kOfUse) {
    ASSIGN_OR_RETURN(std::string program, ReadFileToString(files[0]));
    ASSIGN_OR_RETURN(std::string spec, ReadFileToString(files[1]));
    ASSIGN_OR_RETURN(auto proofs, ReadProofs(files.subspan(kOfUse)));
    ASSIGN_OR_RETURN(Cut over, UseGuarantees(program, spec, proofs));
    std::span<const std::string> outputs = files.subspan(kTwoFiles);
    RETURN_IF_ERROR(WriteStringToFile(outputs[0], over.program));
    return WriteStringToFile(outputs[1], over.spec);
  }
  return InvalidArgumentErrorBuilder()
         << "usage: claims PROGRAM.ll OUT.ll, or proven PROGRAM.ll OUT.txt "
            "PROOF..., or use PROGRAM.ll SPEC OUT.ll OUT.txt PROOF..., or "
            "private FUNCTIONS OUT.txt REPORT...";
}

}  // namespace
}  // namespace bedrock

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> given =
      bedrock::SpanOf(argv, static_cast<size_t>(argc)).subspan(1);
  std::string_view command;
  if (!given.empty()) {
    command = given[0];
    given = given.subspan(1);
  }
  std::vector<std::string> files(given.begin(), given.end());
  absl::Status status = bedrock::Run(command, files);
  if (status.ok()) return 0;
  absl::FPrintF(stderr, "guarantees: %s\n", status.ToString());
  return 1;
}
