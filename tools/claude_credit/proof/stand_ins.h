// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What a proof of credit_test.cc has in place of a function of ../credit.cc
// that has a proof of its own: any answer, and a record of each question.
#ifndef TOOLS_CLAUDE_CREDIT_PROOF_STAND_INS_H_
#define TOOLS_CLAUDE_CREDIT_PROOF_STAND_INS_H_

#include <cstddef>
#include <string_view>

namespace bedrock {

struct DomainAsked {
  size_t count = 0;
  std::string_view domain;
  bool answer = false;
};

extern DomainAsked g_domain_asked;

}  // namespace bedrock

#endif  // TOOLS_CLAUDE_CREDIT_PROOF_STAND_INS_H_
