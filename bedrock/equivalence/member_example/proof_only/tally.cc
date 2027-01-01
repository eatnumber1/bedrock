// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/member_example/proof_only/tally.h"

#include <cstddef>
#include <utility>

namespace bedrock {

size_t Tally::Count() const noexcept { return count_; }

void Tally::Add(const Tally &other) { count_ += other.count_; }

size_t Tally::Take() && { return std::exchange(count_, 0); }

}  // namespace bedrock
