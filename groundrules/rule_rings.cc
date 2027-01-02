// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_rings.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/types/span.h"
#include "groundrules/rule_form.h"
#include "groundrules/rule_kinds.h"
#include "groundrules/rule_language.h"

namespace groundrules {
namespace {

// A duty that is to be kept before an act.
struct Waiting {
  size_t index;  // of its form
  const RuleForm &form;
  const RuleClause &act;
};

// They refer to `forms`.
std::vector<Waiting> WaitingOf(absl::Span<const RuleForm> forms) {
  std::vector<Waiting> waiting;
  for (size_t i = 0; i < forms.size(); ++i) {
    const RuleForm &form = forms[i];
    if (!form.when.has_value() || !form.before || !form.IsDuty()) continue;
    const ClauseForm &when = *form.when;
    // What only is, or is not done, is no act.
    if (when.denied || when.clause.verb.empty() || when.clause.verb == "be") {
      continue;
    }
    waiting.push_back({.index = i, .form = form, .act = when.clause});
  }
  return waiting;
}

bool AnyMeet(absl::Span<const RuleNoun> first,
             absl::Span<const RuleNoun> second, const Kinds &kinds) {
  return absl::c_any_of(first, [&](const RuleNoun &one) {
    return absl::c_any_of(second, [&](const RuleNoun &other) {
      return kinds.MayBeOne(one.term, other.term);
    });
  });
}

// Whether what keeps `duty` may be `act`.
bool MayBe(const RuleForm &duty, const RuleClause &act, const Kinds &kinds) {
  bool verb = absl::c_any_of(duty.verbs, [&](const std::string &done) {
    return kinds.words().IsVerbKindOf(done, act.verb);
  });
  return verb && AnyMeet(duty.subjects, act.subjects, kinds) &&
         (act.objects.empty() ||
          absl::c_any_of(duty.objects, [&](const auto &group) {
            return AnyMeet(group, act.objects, kinds);
          }));
}

// leads[i][j]: a way goes from duty i to duty j.
using Ways = std::vector<std::vector<bool>>;

// The ways of one step.
Ways Steps(absl::Span<const Waiting> waiting, const Kinds &kinds) {
  Ways leads(waiting.size(), std::vector<bool>(waiting.size()));
  for (size_t i = 0; i < waiting.size(); ++i) {
    for (size_t j = 0; j < waiting.size(); ++j) {
      leads[i][j] = MayBe(waiting[i].form, waiting[j].act, kinds);
    }
  }
  return leads;
}

// Adds the ways of more steps than one.
void Close(Ways &leads) {
  for (size_t by = 0; by < leads.size(); ++by) {
    for (std::vector<bool> &from : leads) {
      if (!from[by]) continue;
      for (size_t j = 0; j < leads.size(); ++j) {
        from[j] = from[j] || leads[by][j];
      }
    }
  }
}

}  // namespace

std::vector<std::vector<size_t>> RingsOf(absl::Span<const RuleForm> forms,
                                         const Kinds &kinds) {
  std::vector<Waiting> waiting = WaitingOf(forms);
  Ways leads = Steps(waiting, kinds);
  Close(leads);
  std::vector<std::vector<size_t>> rings;
  for (size_t i = 0; i < waiting.size(); ++i) {
    if (!leads[i][i]) continue;
    std::vector<size_t> ring = {waiting[i].index};
    for (size_t j = 0; j < waiting.size(); ++j) {
      if (j != i && leads[i][j] && leads[j][i]) {
        ring.push_back(waiting[j].index);
      }
    }
    rings.push_back(std::move(ring));
  }
  return rings;
}

}  // namespace groundrules
