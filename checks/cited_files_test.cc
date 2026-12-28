// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// No proof, and none tried: the check matches regular expressions, for which
// crux has no stand-in.
#include "checks/cited_files.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "gmock/gmock.h"
#include "groundrules/refusal.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using ::testing::StartsWith;

// What is refused of the file `path` with `text` in a project of a few files.
std::vector<std::string> RefusedIn(std::string_view path,
                                   std::string_view text) {
  std::vector<Refusal> refusals;
  for (const TreeRefusal &refusal :
       CitedFiles(SourceTree({{"dcfs/backing.cc", ""},
                              {"dcfs/backing.h", ""},
                              {"docs/rules/style/there.md", ""},
                              {"formal/known_bugs/lost_name.tla", ""},
                              {"kernel/rows.cc", ""},
                              {"tools/x.cc", ""},
                              {std::string(path), std::string(text)}},
                             {}, {"tools/example/MODULE.bazel"}))) {
    refusals.push_back(refusal.refusal);
  }
  return TextsOfRealRules(refusals);
}

TEST(CitedFiles, RefusesTheMentionOfAFileThatIsGone) {
  EXPECT_THAT(RefusedIn("a.md",
                        "See `dcfs/gone.cc`, [x](/docs/gone.md#top) and\n"
                        "tools/zone/README.md."),
              ElementsAre(StartsWith("a.md:1: names dcfs/gone.cc, which is no "
                                     "file of this project"),
                          StartsWith("a.md:1: names docs/gone.md, "),
                          StartsWith("a.md:2: names tools/zone/README.md, ")));
}

TEST(CitedFiles, ReadsTheCommentsOfASource) {
  EXPECT_THAT(RefusedIn("dcfs/a.cc",
                        "#include \"dcfs/in_code.h\"\n"
                        "// dcfs/above.h says so.\n"
                        "int x = 1;  // from dcfs/behind.h\n"
                        "Open(\"dcfs/in_string.h\");\n"),
              ElementsAre(StartsWith("dcfs/a.cc:2: names dcfs/above.h, "),
                          StartsWith("dcfs/a.cc:3: names dcfs/behind.h, ")));
}

TEST(CitedFiles, TakesTheEndOfASentenceForNoPartOfThePath) {
  for (std::string_view text :
       {"In dcfs/gone.cc.", "dcfs/gone.cc:Run", "(dcfs/gone.cc)",
        "dcfs/gone.cc/", "dcfs/gone.cc-"}) {
    EXPECT_THAT(RefusedIn("a.md", text),
                ElementsAre(StartsWith("a.md:1: names dcfs/gone.cc, ")))
        << text;
  }
}

TEST(CitedFiles, TakesAnExtensionOrTwoDirectoriesForAPath) {
  EXPECT_THAT(RefusedIn("a.md", "dcfs/SQLite"), IsEmpty());
  EXPECT_THAT(RefusedIn("a.md", "formal/findings/lost_name"), SizeIs(1));
}

TEST(CitedFiles, PassesOverAFileThatIsThere) {
  for (std::string_view text :
       {"dcfs/backing.cc", "dcfs/backing.{h,cc}", "formal/known_bugs/",
        "formal/known_bugs/lost_name", "formal/known_bugs/lost_*",
        "tools/example/MODULE.bazel", "tools/example/"}) {
    EXPECT_THAT(RefusedIn("a.md", text), IsEmpty()) << text;
  }
}

TEST(CitedFiles, OfLinksToBedrockReadsThoseOfRules) {
  constexpr std::string_view kBedrock =
      "[a](https://github.com/eatnumber1/bedrock/blob/1a/";
  EXPECT_THAT(RefusedIn("a.md", absl::StrCat(kBedrock, "tools/README.md)")),
              IsEmpty());
  std::string link = absl::StrCat(kBedrock, "docs/rules/style/");
  EXPECT_THAT(RefusedIn("a.md", absl::StrCat(link, "there.md#x)")), IsEmpty());
  EXPECT_THAT(
      RefusedIn("a.md", absl::StrCat(link, "gone.md#x)")),
      ElementsAre(StartsWith("a.md:1: names docs/rules/style/gone.md")));
}

TEST(CitedFiles, PassesOverThePathsOfOthers) {
  for (std::string_view text :
       {"/tools/a.txt", "//tools/x:a.cc", "~/tools/a.cc", "linux/tools/a.c",
        "$D/docs/a.md", "@x//docs/a.md", "https://host/docs/a.md",
        "src/main.cc", "x-docs/a.md",
        "kernel/signal.c:complete_signal (Linux v7.3)"}) {
    EXPECT_THAT(RefusedIn("a.md", text), IsEmpty()) << text;
  }
}

TEST(CitedFiles, ReadsOnlyWhatTellsOfNow) {
  for (std::string_view path :
       {"docs/plan/log.md", "third_party/a/README.md", "checks/a_test.cc",
        "tools/b/a_test.cc", "tools/b/testdata/a.md", "a/captures/b.md",
        "tools/list.txt"}) {
    EXPECT_THAT(RefusedIn(path, "// See tools/gone.cc\n"), IsEmpty()) << path;
  }
  EXPECT_THAT(RefusedIn("dcfs/a_test.cc", "// See tools/gone.cc\n"), SizeIs(1));
}

}  // namespace
}  // namespace groundrules
