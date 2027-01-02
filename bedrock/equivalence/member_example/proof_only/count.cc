// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The prover needs the code of the member in the program that it reads.
// NOLINTNEXTLINE(bugprone-suspicious-include): the library has no source here.
#include "bedrock/equivalence/member_example/proof_only/tally.cc"
#include "bedrock/equivalence/member_example/proof_only/tally.h"
#include "bedrock/proof/guaranteed.h"

template struct bedrock::ClaimsOf<&bedrock::Tally::Count>;
