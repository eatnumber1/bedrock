// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Two findings of the matchers and one of clang-tidy, in a directory whose name
// bedrock does not know. examples/style_checks_allow.txt has them, so
// //examples:style_checks_test fails if the lint does not report them.
#ifndef ANY_DIRECTORY_FINDINGS_H_
#define ANY_DIRECTORY_FINDINGS_H_

namespace other {

namespace inner {
int Declared();
}  // namespace inner

inline int lower_case(int value) { return value; }

inline int Twice(int value) {
  int Doubled = 2 * value;
  return Doubled;
}

}  // namespace other

#endif  // ANY_DIRECTORY_FINDINGS_H_
