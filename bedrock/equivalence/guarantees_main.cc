// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// Writes what guarantees.h and library_proofs.h (`list`) say:
//   guarantees_main claims PROGRAM.ll OUT.ll
//   guarantees_main proven PROGRAM.ll OUT.txt PROOF...
//   guarantees_main use PROGRAM.ll SPEC OUT.ll OUT.txt PROOF...
//   guarantees_main crux LIST CRUX_OUTPUT REPLACED OUT.txt
//   guarantees_main list FUNCTIONS OUT.txt REPORT... TARGET=REPORT...
// A PROOF is its program, and the specification and the report of each claim.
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
#include "bedrock/equivalence/library_proofs.h"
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

// source: how `claims`, `proven` and `list` are called, above, without what
// there may be many of.
constexpr size_t kTwoFiles = 2;
// source: the same of `use` and `crux`.
constexpr size_t kFourFiles = 4;

absl::StatusOr<std::string> List(const std::string &functions,
                                 std::span<const std::string> reports) {
  ASSIGN_OR_RETURN(std::string text, ReadFileToString(functions));
  std::vector<std::string> guarantees;
  std::vector<ClaimReport> claims;
  for (const std::string &report : reports) {
    size_t equals = report.find('=');
    if (equals == std::string::npos) {
      ASSIGN_OR_RETURN(guarantees.emplace_back(), ReadFileToString(report));
      continue;
    }
    ClaimReport &claim = claims.emplace_back();
    claim.target = report.substr(0, equals);
    ASSIGN_OR_RETURN(claim.report, ReadFileToString(report.substr(equals + 1)));
  }
  return LibraryProofs(text, guarantees, claims);
}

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
  if (command == "list" && files.size() >= kTwoFiles) {
    ASSIGN_OR_RETURN(std::string list,
                     List(files[0], files.subspan(kTwoFiles)));
    return WriteStringToFile(files[1], list);
  }
  if (command == "crux" && files.size() == kFourFiles) {
    ASSIGN_OR_RETURN(std::string list, ReadFileToString(files[0]));
    ASSIGN_OR_RETURN(std::string output, ReadFileToString(files[1]));
    ASSIGN_OR_RETURN(std::string replaced, ReadFileToString(files[2]));
    ASSIGN_OR_RETURN(std::string report, ProvenByCrux(list, output, replaced));
    return WriteStringToFile(files.back(), report);
  }
  if (command == "use" && files.size() >= kFourFiles) {
    ASSIGN_OR_RETURN(std::string program, ReadFileToString(files[0]));
    ASSIGN_OR_RETURN(std::string spec, ReadFileToString(files[1]));
    ASSIGN_OR_RETURN(auto proofs, ReadProofs(files.subspan(kFourFiles)));
    ASSIGN_OR_RETURN(Cut over, UseGuarantees(program, spec, proofs));
    std::span<const std::string> outputs = files.subspan(kTwoFiles);
    RETURN_IF_ERROR(WriteStringToFile(outputs[0], over.program));
    return WriteStringToFile(outputs[1], over.spec);
  }
  return InvalidArgumentErrorBuilder()
         << "usage: claims PROGRAM.ll OUT.ll, or proven PROGRAM.ll OUT.txt "
            "PROOF..., or use PROGRAM.ll SPEC OUT.ll OUT.txt PROOF..., or "
            "crux LIST CRUX_OUTPUT REPLACED OUT.txt, or list FUNCTIONS OUT.txt "
            "REPORT... TARGET=REPORT...";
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
