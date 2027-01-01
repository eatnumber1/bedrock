// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The test cases of a googletest file, read from its text, and which of them
// are alike.
#ifndef GROUNDRULES_CHECKS_TEST_CASES_H_
#define GROUNDRULES_CHECKS_TEST_CASES_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace groundrules {

struct TestCase {
  std::string suite;
  std::string name;
  int line = 0;  // from 1
  // What sets it up before its body runs: its macro, and its suite if that is a
  // fixture. Only cases that share it can be alike.
  std::string fixture;
  // The words, the signs and the literals of its body, without comments.
  std::vector<std::string> tokens;
};

// The cases of TEST, TEST_F, TEST_P and TYPED_TEST in `text`, in their order.
std::vector<TestCase> ReadTestCases(std::string_view text);

// An INSTANTIATE_TEST_SUITE_P, which makes a case of each TEST_P of its suite
// for each of its rows.
struct Instantiation {
  std::string prefix;
  std::string suite;
  // How many values it gives, or nullopt where the text does not say, as where
  // another file has the table or a function builds it. A comma between angle
  // brackets counts as one between rows.
  std::optional<int> rows;
};

// The instantiations in `text`, in their order.
std::vector<Instantiation> ReadInstantiations(std::string_view text);

// A case that is like an earlier one of its file.
struct AlikeCases {
  TestCase first;
  TestCase second;
};

// The cases that have the body of an earlier one.
std::vector<AlikeCases> DuplicateCases(const std::vector<TestCase> &cases);

// The cases that differ from an earlier one in values alone (literals, and
// names such as kFoo and O_RDWR), none of which is what a check expects.
std::vector<AlikeCases> VariantCases(const std::vector<TestCase> &cases);

// The cases that do what an earlier one does and then only expect other things
// of it. Each ends in checks of EXPECT_* that call at most accessors, such as
// `size()`, so that none changes what the next one sees.
std::vector<AlikeCases> NeighbourCases(const std::vector<TestCase> &cases);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_TEST_CASES_H_
