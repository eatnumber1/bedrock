// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The code under test of sample_cases_test.cc: what case_runs_test measures.
#ifndef BEDROCK_TOOLS_TEST_SIMILARITY_SAMPLE_H_
#define BEDROCK_TOOLS_TEST_SIMILARITY_SAMPLE_H_

namespace bedrock {

// The sum of the numbers from 1 to `last`.
inline int SumTo(int last) {
  int sum = 0;
  for (int number = 1; number <= last; ++number) {
    sum += number;
  }
  return sum;
}

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_TEST_SIMILARITY_SAMPLE_H_
