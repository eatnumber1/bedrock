// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What fast_int_to_buffer.txt proves of FastIntToBuffer: its guarantee, for
// each number and any buffer.
#include "bedrock/abseil_proof/proof_only/fast_int_to_buffer.h"

#include <cstdint>

#include "absl/strings/numbers.h"
#include "bedrock/proof/guaranteed.h"

template struct bedrock::ClaimsOf<
    static_cast<bedrock::WritesNumber<uint64_t> *>(
        &absl::numbers_internal::FastIntToBuffer)>;
