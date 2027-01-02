// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Asking, in the run that proves, whether the proof comes to its ends: that
// some value does is what shows that the proof is not of nothing. (A run of
// its own for it proves every other goal again.)
#ifndef DCFS_BEDROCK_PROOF_REACHED_END_H_
#define DCFS_BEDROCK_PROOF_REACHED_END_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "absl/base/nullability.h"
#include "bedrock/proof/crucible.h"
#include "bedrock/span_of.h"

namespace bedrock {

// An end of a proof, by the name of its check in a harness, and whether the
// run came to it. `name` is a literal, which crux takes as a C string.
struct End {
  std::string_view name;
  bool reached = false;
};

// Whether the C string `text` is `name`. (A plain loop, which ends at the end
// of a shorter text: crux has no strcmp.)
inline bool IsName(const void *absl_nonnull text, std::string_view name) {
  std::span<const char> letters =
      SpanOf(static_cast<const char *>(text), name.size() + 1);
  for (size_t i = 0; i < name.size(); ++i) {
    if (letters[i] != name[i]) return false;
  }
  return letters[name.size()] == '\0';
}

// The ends of a proof whose answers are of two kinds. A check with one of their
// names is to fail for some value: that value is at the end.
class Ends {
 public:
  // A goal, `condition`, named `what`; or, for the name of an end, no goal: it
  // is kept whether the end was reached, for Ask. (A goal that failed here
  // would be taken for true by crux, and what comes after it proved for the
  // values alone that do not come to the end.)
  void Check(bool condition, const void *absl_nonnull what) {
    for (End &end : ends_) {
      if (!IsName(what, end.name)) continue;
      end.reached = end.reached || !condition;
      return;
    }
    CrucibleAssert(static_cast<uint8_t>(condition), what, 0);
  }

  // After all else, and once: a goal for each end that fails if the run came
  // to it, for the verdict to find (verdict.h, JudgeEnds). Each is over a value
  // that nothing else has: crux takes the first for true in the second, and
  // without that value the second would be of the runs alone that did not come
  // to the first end.
  void Ask() const {
    for (const End &end : ends_) {
      bool asked = (CrucibleInt8("asked") & 1) != 0;
      CrucibleAssert(static_cast<uint8_t>(!(end.reached && asked)),
                     end.name.data(), 0);
    }
  }

 private:
  std::array<End, 2> ends_ = {End{.name = "vacuity-accept"},
                              End{.name = "vacuity-refuse"}};
};

}  // namespace bedrock

// Code in namespace dcfs writes these names unqualified.
namespace dcfs {
// NOLINTNEXTLINE(google-build-using-namespace): as the headers beside it do.
using namespace bedrock;
}  // namespace dcfs

#endif  // DCFS_BEDROCK_PROOF_REACHED_END_H_
