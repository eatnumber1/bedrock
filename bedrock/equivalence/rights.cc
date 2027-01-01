// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/rights.h"

#include <string>
#include <utility>
#include <vector>

#include "bedrock/equivalence/term.h"

namespace bedrock {
namespace {

// What a memory of rights has for each address: 0, or else it is had.
constexpr int kCell = 8;

}  // namespace

Rights Rights::Any(Terms &terms) {
  Rights rights;
  rights.at_first_ = terms.FreshMemory("rights", kCell);
  return rights;
}

TermRef Rights::Has(Terms &terms, TermRef address) const {
  TermRef has = terms.Bool(false);
  if (at_first_.has_value()) {
    TermRef cell = terms.Load(*at_first_, address, kCell);
    TermRef is_null = terms.Equal(address, terms.Constant(address->width, 0));
    TermRef has_none = terms.Equal(cell, terms.Constant(kCell, 0));
    has = terms.Not(terms.Either(is_null, has_none));
  }
  for (const auto &[changed, is_had] : changes_) {
    has = terms.Choose(terms.Equal(address, changed), is_had, has);
  }
  return has;
}

void Rights::Give(TermRef address, TermRef is_had, std::string by) {
  changes_.emplace_back(address, is_had);
  given_.emplace_back(address, std::move(by));
}

void Rights::Keep(TermRef address, std::string by) {
  given_.emplace_back(address, std::move(by));
}

void Rights::Take(Terms &terms, TermRef address) {
  changes_.emplace_back(address, terms.Bool(false));
  std::erase_if(given_,
                [&](const auto &given) { return given.first == address; });
}

}  // namespace bedrock
