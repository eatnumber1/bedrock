// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/test_similarity/variants.h"

#include <string_view>

#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::StatusIs;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

// As Bazel prints them. a_ext4 and a_xfs come from one list, and a_tcg is
// declared elsewhere with a source more. write and chown come from another
// list, of which Bazel shows no source. one and two are different tests that
// one macro declares, and share a file of helpers.
constexpr std::string_view kQueries =
    "/w/t/BUILD.bazel:10:5: _host_sh_test rule //t:a_ext4\n"
    "/w/t/BUILD.bazel:10:5: _host_sh_test rule //t:a_xfs\n"
    "/w/t/BUILD.bazel:20:5: _host_sh_test rule //t:a_tcg\n"
    "/w/t/BUILD.bazel:30:5: cc_test rule //t:write\n"
    "/w/t/BUILD.bazel:30:5: cc_test rule //t:chown\n"
    "/w/t/BUILD.bazel:40:5: cc_test rule //t:one\n"
    "/w/t/BUILD.bazel:40:5: cc_test rule //t:two\n"
    "WARNING: a line that is no location\n"
    "digraph mygraph {\n"
    "  node [shape=box];\n"
    "  \"//t:a_ext4\"\n"
    "  \"//t:a_ext4\" -> \"//t:a_ext4_bin\"\n"
    "  \"//t:a_ext4_bin\" -> \"//t:guest/a_test.cc\"\n"
    "  \"//t:a_ext4_bin\" -> \"//t:helper.cc\"\n"
    "  \"//t:a_ext4\" -> \"//t:helper.cc\"\n"
    "  \"//t:a_xfs\" -> \"//t:guest/a_test.cc\"\n"
    "  \"//t:a_tcg\" -> \"//t:guest/a_test.cc\"\n"
    "  \"//t:a_tcg\" -> \"//t:guest/boot_test.cc\"\n"
    "  \"//t:write\" -> \"//t:write.cc\"\n"
    "  \"//t:one\" -> \"//t:one_test.cc\"\n"
    "  \"//t:one\" -> \"//t:disks_test.cc\"\n"
    "  \"//t:two\" -> \"//t:two_test.cc\"\n"
    "  \"//t:two\" -> \"//t:disks_test.cc\"\n"
    "}\n";

TEST(ParseOriginsTest, HasWhereATestIsDeclaredAndItsSources) {
  ASSERT_OK_AND_ASSIGN(TestOrigins origins, ParseOrigins(kQueries));
  ASSERT_TRUE(origins.contains("//t:a_ext4"));
  EXPECT_EQ(origins["//t:a_ext4"].declared, "/w/t/BUILD.bazel:10:5");
  EXPECT_THAT(origins["//t:a_ext4"].sources,
              ElementsAre("//t:guest/a_test.cc"));
  EXPECT_THAT(origins["//t:write"].sources, IsEmpty());
}

TEST(ParseOriginsTest, RefusesAQueryWithoutLocations) {
  EXPECT_THAT(
      ParseOrigins("digraph mygraph {\n}\n"),
      StatusIs(absl::StatusCode::kInvalidArgument, HasSubstr("no location")));
}

// `intersect //...` leaves the rules of a graph and none of its files.
TEST(ParseOriginsTest, RefusesAQueryWithoutTestSources) {
  EXPECT_THAT(ParseOrigins("/w/t/BUILD.bazel:10:5: cc_test rule //t:a\n"
                           "  \"//t:a\" -> \"//t:a_lib\"\n"),
              StatusIs(absl::StatusCode::kInvalidArgument,
                       HasSubstr("no *_test.cc file")));
}

TEST(AreVariantsTest, GoesByTheTestSourcesAndThenByThePlace) {
  ASSERT_OK_AND_ASSIGN(TestOrigins origins, ParseOrigins(kQueries));
  EXPECT_TRUE(AreVariants(origins, "//t:a_ext4", "//t:a_xfs"));
  EXPECT_TRUE(AreVariants(origins, "//t:a_ext4", "//t:a_tcg"));
  EXPECT_TRUE(AreVariants(origins, "//t:a_tcg", "//t:a_ext4"));
  EXPECT_TRUE(AreVariants(origins, "//t:write", "//t:chown"));
  EXPECT_FALSE(AreVariants(origins, "//t:one", "//t:two"));
  EXPECT_FALSE(AreVariants(origins, "//t:write", "//t:one"));
  EXPECT_FALSE(AreVariants(origins, "//t:one", "//t:write"));
  EXPECT_FALSE(AreVariants(origins, "//t:gone", "//t:gone_too"));
  EXPECT_FALSE(AreVariants(origins, "//t:one", "//t:gone"));
}

}  // namespace
}  // namespace bedrock
