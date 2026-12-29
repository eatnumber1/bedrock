// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Compares the samples: what does the same is proven, and what does not is
// not, nor what does the same but for one small wrong change.
//
// No proof was tried: each asks Z3, another program, and crux-llvm runs none.
// It stops before that, too, where the text of a program is read (ir_test.cc).
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/equivalence/check.h"
#include "bedrock/equivalence/ir.h"
#include "bedrock/equivalence/mutant.h"
#include "bedrock/equivalence/solver.h"
#include "bedrock/equivalence/spec.h"
#include "bedrock/status.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

struct Samples {
  Module before;
  Module now;
  Spec spec;
};

absl::StatusOr<Samples> ReadSamples() {
  constexpr std::string_view kPlace = "bedrock/equivalence/";
  ASSIGN_OR_RETURN(std::string before,
                   ReadFileToString(absl::StrCat(kPlace, "before.ll")));
  ASSIGN_OR_RETURN(std::string now,
                   ReadFileToString(absl::StrCat(kPlace, "now.ll")));
  ASSIGN_OR_RETURN(std::string spec, ReadFileToString(absl::StrCat(
                                         kPlace, "samples/samples.txt")));
  Samples samples;
  ASSIGN_OR_RETURN(samples.before, ParseModule(before));
  ASSIGN_OR_RETURN(samples.now, ParseModule(now));
  ASSIGN_OR_RETURN(samples.spec, ParseSpec(spec));
  return samples;
}

class EquivalenceTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_OK_AND_ASSIGN(samples_, ReadSamples()); }

  // The names of the samples that begin so.
  std::vector<std::string> Named(std::string_view prefix) const {
    std::vector<std::string> names;
    for (const auto &[name, function] : samples_.now.functions) {
      if (name.starts_with(prefix)) names.push_back(name);
    }
    return names;
  }

  absl::StatusOr<Report> CompareOnly(const Module &now,
                                     const std::string &name) {
    return Compare(samples_.before, now, samples_.spec, solver_,
                   {.only = name});
  }

  Samples samples_;
  // chosen: enough for each sample that is the same, and few, as Z3 takes them
  // all for some that differ.
  Solver solver_{Z3_PATH, 5'000'000};
};

TEST_F(EquivalenceTest, WhatDoesTheSameIsProven) {
  std::vector<std::string> names = Named("same_");
  EXPECT_THAT(names, Not(IsEmpty()));
  for (const std::string &name : names) {
    SCOPED_TRACE(name);
    ASSERT_OK_AND_ASSIGN(Report report, CompareOnly(samples_.now, name));
    EXPECT_TRUE(report.same());
    for (const FunctionReport &function : report.functions) {
      EXPECT_THAT(function.failures, IsEmpty());
    }
  }
}

TEST_F(EquivalenceTest, WhatDiffersIsNotProven) {
  std::vector<std::string> names = Named("differs_");
  EXPECT_THAT(names, Not(IsEmpty()));
  for (const std::string &name : names) {
    SCOPED_TRACE(name);
    ASSERT_OK_AND_ASSIGN(Report report, CompareOnly(samples_.now, name));
    EXPECT_FALSE(report.same());
  }
}

// What takes long is done in parts, which run beside each other.
class PartTest : public EquivalenceTest,
                 public testing::WithParamInterface<size_t> {
 public:
  static constexpr size_t kParts = 16;

 protected:
  std::vector<std::string> OfThisPart(std::string_view prefix) const {
    std::vector<std::string> all = Named(prefix);
    std::vector<std::string> part;
    for (size_t i = GetParam(); i < all.size(); i += kParts) {
      part.push_back(all[i]);
    }
    return part;
  }
};

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(EquivalenceTest, PartTest,
                         testing::Range(size_t{0}, PartTest::kParts));

// The changes of the samples that do the same.
const absl::btree_set<std::string> &Harmless() {
  static const absl::NoDestructor<absl::btree_set<std::string>> kHarmless({
      // The number is one that the function never returns or compares with.
      "same_case cond.end 0: 0 is one more",
      "same_held for.end 1: ugt is uge",
      "same_held for.end 1: 3 is one more",
      "same_held cond.end 0: 3 is one more",
      "same_in_range entry 5: ugt is uge",
      "same_in_range entry 5: 8 is one more",
      "same_in_range cond.end 0: 8 is one more",
      "same_new_member entry 12: the store is left out",
      "same_required cond.end 0: 0 is one more",
      "same_table entry 3: 3 is one more",
      // Zero is added.
      "same_overflow entry 10: add is sub",
      // The old version may not read there.
      "same_use_of_window entry 5: 100 is one more",
      "same_use_of_window cond.end 0: 0 is one more",
      // The text ends with a zero.
      "same_text entry 3: ugt is uge",
      // Its size is at most 100, as the specification says.
      "same_fill_of_window entry 11: 200 is one more",
      "same_fill_of_window if.then 3: 0 is one more",
      "same_fill_of_window if.then 4: 3 is one more",
      "same_fill_of_window if.then 4: the store is left out",
      // Nobody reads it.
      "same_late_store entry 7: the store is left out",
      "same_lost_member entry 7: the store is left out",
      "same_lost_member entry 15: 2 is one more",
      "same_lost_member entry 15: the store is left out",
      // The value may be anything while the kind is 7.
      "same_store_of_guarded entry 3: the store is left out",
      "same_store_of_guarded entry 8: add is sub",
      "same_store_of_guarded entry 8: 1 is one more",
      "same_store_of_guarded entry 11: the store is left out",
      // Only clang's note of where to go on, which it never reads.
      "same_allocation if.then 1: 1 is one more",
      "same_allocation if.then 1: the store is left out",
      "same_allocation if.end 10: 1 is one more",
      "same_allocation if.end 10: the store is left out",
  });
  return *kHarmless;
}

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PartTest, ASmallWrongChangeIsFound) {
  std::vector<std::string> not_found;
  for (const std::string &name : OfThisPart("same_")) {
    for (const Mutant &mutant : MutantsOf(samples_.now.functions.at(name))) {
      Module changed = samples_.now;
      mutant.change(changed.functions.at(name));
      ASSERT_OK_AND_ASSIGN(
          Report report,
          Compare(samples_.before, changed, samples_.spec, solver_,
                  {.only = name, .all_failures = false}));
      std::string change = absl::StrCat(name, " ", mutant.name);
      if (report.same() != Harmless().contains(change)) {
        not_found.push_back(change);
      }
    }
  }
  EXPECT_THAT(not_found, IsEmpty());
}

// Answers `left` questions and no more.
class FailingSolver : public Solver {
 public:
  FailingSolver(Solver &solver ABSL_ATTRIBUTE_LIFETIME_BOUND, int left)
      : Solver(Z3_PATH), solver_(solver), left_(left) {}
  absl::StatusOr<Answer> Ask(const std::string &question,
                             Effort effort) override {
    if (left_-- <= 0) return InternalErrorBuilder() << "no solver";
    return solver_.Ask(question, effort);
  }

 private:
  Solver &solver_;
  int left_;
};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PartTest, AProofEndsWhereverTheSolverFails) {
  std::vector<std::string> names = OfThisPart("same_");
  absl::c_move(OfThisPart("differs_"), std::back_inserter(names));
  for (const std::string &name : names) {
    SCOPED_TRACE(name);
    absl::Status status = absl::InternalError("not run");
    for (int left = 0; !status.ok(); ++left) {
      FailingSolver failing(solver_, left);
      status = Compare(samples_.before, samples_.now, samples_.spec, failing,
                       {.only = name})
                   .status();
      if (!status.ok()) {
        EXPECT_THAT(absl::StrCat(status), HasSubstr("no solver"));
      }
    }
  }
}

// Where the solver has hard questions, too.
// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(PartTest, AProofOfCountsEndsWhereverTheSolverFails) {
  absl::Status status = absl::InternalError("not run");
  for (int left = static_cast<int>(GetParam()); !status.ok();
       left += static_cast<int>(kParts)) {
    FailingSolver failing(solver_, left);
    status = Compare(samples_.before, samples_.now, samples_.spec, failing,
                     {.only = "counts"})
                 .status();
    if (!status.ok()) {
      EXPECT_THAT(absl::StrCat(status), HasSubstr("no solver"));
    }
  }
}

// Never finds an answer.
class UnsureSolver : public Solver {
 public:
  UnsureSolver() : Solver(Z3_PATH) {}
  absl::StatusOr<Answer> Ask(const std::string & /*question*/,
                             Effort /*effort*/) override {
    return Answer::kUnknown;
  }
};

TEST_F(EquivalenceTest, WhatTheSolverDoesNotKnowIsNotProven) {
  UnsureSolver unsure;
  for (const auto &[name, function] : samples_.before.functions) {
    if (function.blocks.empty()) continue;
    SCOPED_TRACE(name);
    ASSERT_OK_AND_ASSIGN(Report report,
                         Compare(samples_.before, samples_.now, samples_.spec,
                                 unsure, {.only = name}));
    if (name.starts_with("differs_")) EXPECT_FALSE(report.same());
  }
}

TEST_F(EquivalenceTest, WhatFollowsIsProven) {
  std::vector<std::string> &following =
      samples_.spec.following[{"same_held", "for.cond"}];
  following = {"at_most_four"};
  ASSERT_OK_AND_ASSIGN(Report follows, CompareOnly(samples_.now, "same_held"));
  EXPECT_TRUE(follows.same());
  following = {"at_most_two"};
  ASSERT_OK_AND_ASSIGN(Report does_not, CompareOnly(samples_.now, "same_held"));
  EXPECT_FALSE(does_not.same());
  EXPECT_THAT(does_not.functions,
              Contains(testing::Field(
                  &FunctionReport::failures,
                  Contains(HasSubstr("at_most_two does not follow")))));
}

TEST_F(EquivalenceTest, WhatNeedsACountOfNumbersIsProven) {
  ASSERT_OK_AND_ASSIGN(Report report, CompareOnly(samples_.now, "sorts"));
  EXPECT_TRUE(report.same());
  // Without what counts them it is not.
  samples_.spec.held.erase({"sorts", "for.cond12"});
  samples_.spec.following.clear();
  ASSERT_OK_AND_ASSIGN(Report without, CompareOnly(samples_.now, "sorts"));
  EXPECT_FALSE(without.same());
}

TEST_F(EquivalenceTest, WhatNumbersMayBeIsNotNeeded) {
  ASSERT_OK_AND_ASSIGN(Report report, CompareOnly(samples_.now, "sorts_ends"));
  EXPECT_TRUE(report.same());
}

TEST_F(EquivalenceTest, WhichCountChangesMayBeAny) {
  ASSERT_OK_AND_ASSIGN(Report report, CompareOnly(samples_.now, "counts"));
  EXPECT_TRUE(report.same());
  samples_.spec.held.erase({"counts", "for.cond"});
  ASSERT_OK_AND_ASSIGN(Report without, CompareOnly(samples_.now, "counts"));
  EXPECT_FALSE(without.same());
}

TEST_F(EquivalenceTest, WhatAnEntryRequiresIsAssumed) {
  ASSERT_OK_AND_ASSIGN(Report report,
                       CompareOnly(samples_.now, "same_required"));
  EXPECT_THAT(report.assumptions,
              Contains(HasSubstr("same_required is only called where "
                                 "not_empty holds")));
}

TEST_F(EquivalenceTest, TheReportSaysWhatMayDiffer) {
  ASSERT_OK_AND_ASSIGN(Report report, CompareOnly(samples_.now, "same_sum"));
  EXPECT_THAT(
      report.differences,
      ElementsAre(
          "member 0 of struct.state may be 199 where it was 203",
          "member 1 of struct.guarded may be anything while member 0 is 7",
          "member 0 of struct.code may be 199 where it was 203",
          "member 2 of struct.state is new",
          "an allocator may be asked for 24 bytes where it was asked for 16, "
          "as struct.state has grown",
          "member 1 of struct.noted may be anything after differs_note, but "
          "not in what parameter 0 points to unless the result is -1",
          "member 1 of struct.noted may be anything after same_but_note, but "
          "not in what parameter 0 points to unless the result is -1",
          "member 1 of struct.noted may be anything after "
          "same_call_of_note",
          "member 1 of struct.state may be anything after same_late_store, "
          "but not in what parameter 0 points to",
          "member 1 of struct.state may be anything after same_lost_member, "
          "but not in what parameter 0 points to"));
}

TEST_F(EquivalenceTest, OnlyWhatIsCalledIsCompared) {
  samples_.spec.entries = {"same_helper"};
  // They are of functions that are not compared then.
  samples_.spec.held.clear();
  samples_.spec.following.clear();
  ASSERT_OK_AND_ASSIGN(Report report,
                       Compare(samples_.before, samples_.now, samples_.spec,
                               solver_, {.threads = 2}));
  std::vector<std::string> names;
  names.reserve(report.functions.size());
  for (const FunctionReport &function : report.functions) {
    names.push_back(function.name);
  }
  EXPECT_THAT(names, ElementsAre("helper", "same_helper"));
  EXPECT_TRUE(report.same());
}

}  // namespace
}  // namespace bedrock
