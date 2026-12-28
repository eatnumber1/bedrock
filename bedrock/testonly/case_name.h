// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TESTONLY_CASE_NAME_H_
#define BEDROCK_TESTONLY_CASE_NAME_H_

#include <string>
#include <string_view>

#include "gtest/gtest.h"

namespace bedrock {

// A parameter of a TEST_P that needs one value. One that needs more is a
// struct of its own, whose first field is `name` too.
template <typename Input>
struct NamedInput {
  std::string_view name;
  Input input;
};

// Names each instance of a TEST_P by its parameter's `name`, so that a failure
// and --test_filter say which case it is:
//
//   INSTANTIATE_TEST_SUITE_P(Cases, FooTest, testing::Values(...), CaseName());
struct CaseName {
  template <typename Param>
  std::string operator()(const testing::TestParamInfo<Param> &info) const {
    return std::string(info.param.name);
  }
};

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_CASE_NAME_H_
