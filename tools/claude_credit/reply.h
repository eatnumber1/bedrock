// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The Console's reply to GET /api/organizations/ORG/prepaid/credits, which is
// what its billing page asks for: simdjson takes it apart, and MakeReading
// (credit.h) has the arithmetic.
#ifndef TOOLS_CLAUDE_CREDIT_REPLY_H_
#define TOOLS_CLAUDE_CREDIT_REPLY_H_

#include <string>
#include <string_view>

#include "tools/claude_credit/credit.h"

namespace bedrock {

struct ReplyReading {
  Reading reading;
  // Of what is left, without a problem; empty if there is no tranche.
  std::string expires_at;
};

// The reading of the reply `body`: of its `promo_tranches`, the credit that
// expires, and its `amount_without_scoped_credits`, the purchased balance.
// The list may be empty and the balance negative (MakeReading).
ReplyReading ReadReply(std::string_view body);

}  // namespace bedrock

#endif  // TOOLS_CLAUDE_CREDIT_REPLY_H_
