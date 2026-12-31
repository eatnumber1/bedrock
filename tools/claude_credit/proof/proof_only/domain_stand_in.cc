// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// IsConsoleDomain as any answer, for the proof of a line: the proof of domains
// has the answer itself.
#include <string_view>

#include "bedrock/proof/proved_test.h"
#include "tools/claude_credit/credit.h"
#include "tools/claude_credit/proof/stand_ins.h"

namespace bedrock {

DomainAsked g_domain_asked;

bool IsConsoleDomain(std::string_view domain) {
  ++g_domain_asked.count;
  g_domain_asked.domain = domain;
  g_domain_asked.answer = Either("ours");
  return g_domain_asked.answer;
}

}  // namespace bedrock
