// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/test_case_checks.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "checks/test_cases.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

constexpr Rule kOneWay("docs/rules/style/test-each-behaviour-one-way.md");
constexpr Rule kShareSetup("docs/rules/style/share-expensive-setup.md");

std::string NameOf(const TestCase &test) {
  return absl::StrCat(test.suite, ".", test.name);
}

// A refusal for each of `alike`, whose second case `is` like its first.
std::vector<Refusal> Refusals(std::string_view path,
                              const std::vector<AlikeCases> &alike,
                              std::string_view is, const Phrase &fix,
                              const Rule &rule) {
  std::vector<Refusal> refusals;
  refusals.reserve(alike.size());
  for (const auto &[first, second] : alike) {
    refusals.emplace_back(
        Phrase::About(absl::StrCat(path, ":", second.line), "the test ",
                      NameOf(second), " ", is, " ", NameOf(first), " (line ",
                      first.line, ")"),
        fix, rule);
  }
  return refusals;
}

}  // namespace

std::vector<Refusal> DuplicateTests(std::string_view path,
                                    std::string_view text) {
  return Refusals(path, DuplicateCases(ReadTestCases(text)),
                  "has the same body as", Phrase("delete one of them"),
                  kOneWay);
}

std::vector<Refusal> VariantTests(std::string_view path,
                                  std::string_view text) {
  return Refusals(path, VariantCases(ReadTestCases(text)),
                  "differs only in its values from",
                  Phrase("make them one TEST_P with the values as its "
                         "parameter, and name each instance"),
                  kOneWay);
}

std::vector<Refusal> NeighbourTests(std::string_view path,
                                    std::string_view text) {
  return Refusals(path, NeighbourCases(ReadTestCases(text)),
                  "only expects other things of what is done in",
                  Phrase("move its checks to that test; if the setup is cheap "
                         "and two tests read better, say so in the list of "
                         "exceptions"),
                  kShareSetup);
}

}  // namespace groundrules
