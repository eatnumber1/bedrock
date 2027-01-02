// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The program of https://github.com/galoisinc/crucible/issues/940, for which
// crux-llvm said "Valid" in 2021: a list that grows by what is not known, and a
// false check that it is empty. A "Valid" here would mean that crux lost the
// paths on which the list grows, and that no proof over a heap can be believed.
#include <cstdlib>

#include "absl/base/nullability.h"
#include "bedrock/proof/proved_test.h"

namespace bedrock {
namespace {

struct Node {
  Node *absl_nullable next;
};

// Not inlined, so that the search for the last node is a loop of its own, as in
// the issue.
[[gnu::noinline]] void Append(Node *absl_nonnull head) {
  // NOLINTNEXTLINE(cppcoreguidelines-no-malloc): the issue's, which crux knows.
  Node *added = static_cast<Node *>(std::malloc(sizeof(Node)));
  added->next = nullptr;
  Node *last = head;
  while (last->next != nullptr) last = last->next;
  last->next = added;
}

// The largest measured that ends within a minute with each strategy. The issue
// has 6 rounds of up to 10, with which crux-llvm 0.12 comes to no end in 850
// seconds. So a red canary shows the fault, and a green one not its absence.
constexpr int kRounds = 4;
constexpr int kMostInARound = 2;

PROOF(AppendedList, IsEmpty) {
  Node head{.next = nullptr};
  for (int round = 0; round < kRounds; ++round) {
    for (int i = 0; i < kMostInARound && Either("append"); ++i) Append(&head);
  }
  EXPECT_EQ(head.next, nullptr);
}

}  // namespace
}  // namespace bedrock
