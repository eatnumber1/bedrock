// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "third_party/llvm/launcher.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "bedrock/testonly/case_name.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Not;
using ::testing::Optional;

using Pairs = std::vector<std::pair<std::string, std::string>>;

class FakeFiles : public Files {
 public:
  explicit FakeFiles(std::vector<std::string> present, Pairs links = {})
      : present_(std::move(present)), links_(std::move(links)) {}

  bool Exists(const std::string &path) const override {
    return absl::c_linear_search(present_, path);
  }

  std::optional<std::string> Link(const std::string &path) const override {
    for (const auto &[link, target] : links_) {
      if (link == path) return target;
    }
    return std::nullopt;
  }

  std::vector<std::string> Lines(const std::string &path) const override {
    if (path != "a.params") return {};
    return {"-o", "a.h.processed"};
  }

 private:
  std::vector<std::string> present_;
  Pairs links_;
};

class RootOfProgramTest
    : public testing::TestWithParam<NamedInput<std::string_view>> {};

// NOLINTNEXTLINE(misc-override-with-different-visibility): gtest macro code
TEST_P(RootOfProgramTest, IsTheRepositoryOfLlvm) {
  EXPECT_THAT(RootOf(GetParam().input, "llvm",
                     FakeFiles({"external/llvm/bin/real/clang"})),
              Optional(Eq("external/llvm")));
}

// NOLINTNEXTLINE(modernize-type-traits): gtest macro expansion.
INSTANTIATE_TEST_SUITE_P(
    Cases, RootOfProgramTest,
    testing::Values(
        NamedInput<std::string_view>{"IsAboveTheDirectoryOfTheProgram",
                                     "external/llvm/bin/clang"},
        // On an executor a link of toolchains_llvm's bin/
        // is a copy of the launcher.
        NamedInput<std::string_view>{"IsTheRepositoryBesideOnesOwn",
                                     "external/toolchain/bin/cc_wrapper.sh"}),
    CaseName());

// Not resolved to an absolute path: Bazel refuses one in a .d file.
TEST(RootOfTest, StaysRelativeInsideTheDirectory) {
  EXPECT_THAT(RootOf("./clang", "llvm", FakeFiles({"../bin/real/clang"})),
              Optional(Eq("..")));
}

TEST(RootOfTest, FollowsALink) {
  EXPECT_THAT(
      RootOf(
          "tools/clang-format", "llvm",
          FakeFiles({"/cache/llvm/bin/real/clang-format"},
                    {{"tools/clang-format", "/cache/llvm/bin/clang-format"}})),
      Optional(Eq("/cache/llvm")));
}

TEST(RootOfTest, IsNothingWhereTheProgramIsNot) {
  EXPECT_THAT(RootOf("bin/clang", "llvm", FakeFiles({})), Eq(std::nullopt));
  EXPECT_THAT(
      RootOf("bin/clang", "llvm", FakeFiles({}, {{"bin/clang", "clang"}})),
      Eq(std::nullopt));
}

TEST(LoaderArgumentsTest, TheLoaderTakesTheLibrariesOfTheRootAlone) {
  EXPECT_THAT(
      LoaderArguments("llvm", {"llvm/bin/llvm-ar", "rcs", "x.a"}),
      ElementsAre("llvm/lib/ld-linux-x86-64.so.2", "--inhibit-cache",
                  "--library-path", "llvm/lib", "--argv0", "llvm/bin/llvm-ar",
                  "llvm/bin/real/llvm-ar", "rcs", "x.a"));
}

TEST(LoaderArgumentsTest, TheCompilersScriptIsClang) {
  EXPECT_THAT(
      LoaderArguments("llvm", {"toolchain/bin/cc_wrapper.sh", "-c"}),
      ElementsAre("llvm/lib/ld-linux-x86-64.so.2", "--inhibit-cache",
                  "--library-path", "llvm/lib", "--argv0", "llvm/bin/clang",
                  "llvm/bin/real/clang", "-no-canonical-prefixes", "-c"));
}

TEST(LoaderArgumentsTest, ADriverHasTheNumberOfTheReleaseToo) {
  EXPECT_THAT(LoaderArguments("llvm", {"llvm/bin/clang-23", "-c"}),
              Contains("-no-canonical-prefixes"));
  EXPECT_THAT(LoaderArguments("llvm", {"llvm/bin/clang-tidy", "-p"}),
              Not(Contains("-no-canonical-prefixes")));
}

// The driver starts itself so, and -cc1 has no such flag.
TEST(LoaderArgumentsTest, OnlyADriverLooksBesideItsName) {
  EXPECT_THAT(LoaderArguments("llvm", {"llvm/bin/clang", "-cc1"}),
              Not(Contains("-no-canonical-prefixes")));
}

TEST(ProcessedHeaderTest, IsTheOutputOfAHeaderThatIsOnlyParsed) {
  FakeFiles none({});
  EXPECT_THAT(ProcessedHeader({"clang", "-o", "a.h.processed"}, none),
              Optional(Eq("a.h.processed")));
  EXPECT_THAT(ProcessedHeader({"clang", "-o", "a.o"}, none), Eq(std::nullopt));
}

TEST(ProcessedHeaderTest, IsReadFromAResponseFile) {
  EXPECT_THAT(ProcessedHeader({"clang", "@a.params"}, FakeFiles({})),
              Optional(Eq("a.h.processed")));
}

}  // namespace
}  // namespace bedrock
