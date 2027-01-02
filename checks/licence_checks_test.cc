// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/licence_checks.h"

#include <optional>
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
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::StartsWith;

constexpr std::string_view kAllowed = R"(# id | reason
PolyForm-Noncommercial-1.0.0 | ours
MIT | copied permissive code
GPL-2.0-only | test-only patches
MIT OR GPL-2.0 | a BPF program
(GPL-2.0-only WITH Linux-syscall-note) OR MIT | with parentheses
)";

std::vector<std::string> Refused(const SourceTree &tree) {
  std::vector<Refusal> refusals;
  for (const TreeRefusal &refusal : SpdxLicenses(tree)) {
    refusals.push_back(refusal.refusal);
  }
  return TextsOfRealRules(refusals);
}

std::string Header(std::string_view licence) {
  return absl::StrCat("// SPDX-License-", "Identifier: ", licence, "\n");
}

// What the check says of a file with the header of `licence`, of which `row`
// is the row in the list of files that are not under our licence.
std::vector<std::string> Licence(std::string_view licence,
                                 std::string_view row = "") {
  return Refused(
      (SourceTree({{"tools/licenses_allowed.txt", std::string(kAllowed)},
                   {"tools/third_party_files.txt", std::string(row)},
                   {"dcfs/x.c", Header(licence)}})));
}

TEST(SpdxLicenses, WantsAHeader) {
  EXPECT_THAT(
      Refused((SourceTree(
          {{"a.bazelrc", ""}, {"dcfs/x.cc", "int x;\n"}, {"dcfs/y.cc", ""}}))),
      ElementsAre(StartsWith("a.bazelrc: has no SPDX-License-Identifier"),
                  StartsWith("dcfs/x.cc: has no SPDX-License-Identifier"),
                  StartsWith("dcfs/y.cc: has no SPDX-License-Identifier")));
}

TEST(SpdxLicenses, TakesOursWithoutARow) {
  EXPECT_THAT(Licence("PolyForm-Noncommercial-1.0.0"), IsEmpty());
  EXPECT_THAT(Refused(SourceTree(
                  {{"dcfs/x.cc", Header("PolyForm-Noncommercial-1.0.0")}})),
              IsEmpty());
}

TEST(SpdxLicenses, WantsARowWithTheLicenceForAnother) {
  EXPECT_THAT(Licence("MIT"),
              ElementsAre(HasSubstr("dcfs/x.c: is MIT but is not listed")));
  EXPECT_THAT(Licence("MIT", "dcfs/x.c | MIT | shipped | copied\n"), IsEmpty());
  EXPECT_THAT(Licence("MIT", "dcfs/x.c | ISC | shipped | copied\n"),
              ElementsAre(HasSubstr("dcfs/x.c: is MIT, listed as ISC")));
  EXPECT_THAT(Licence("MIT", "dcfs/x.c\n"),
              ElementsAre(HasSubstr("dcfs/x.c: is MIT, listed as ")));
}

TEST(SpdxLicenses, WantsCopyleftForTestsAlone) {
  for (std::string_view licence :
       {"GPL-2.0-only", "MIT OR GPL-2.0",
        "(GPL-2.0-only WITH Linux-syscall-note) OR MIT"}) {
    EXPECT_THAT(Licence(licence, absl::StrCat("dcfs/x.c | ", licence,
                                              " | test-only | a patch\n")),
                IsEmpty())
        << licence;
    EXPECT_THAT(Licence(licence, absl::StrCat("dcfs/x.c | ", licence,
                                              " | build | a patch\n")),
                ElementsAre(HasSubstr(absl::StrCat(
                    "is ", licence, " and must have role test-only"))));
  }
}

TEST(SpdxLicenses, ReadsTheWholeExpression) {
  EXPECT_THAT(Licence("MIT OR GPL-2.0", "dcfs/x.c | MIT | test-only | ours\n"),
              ElementsAre(HasSubstr("is MIT OR GPL-2.0, listed as MIT")));
}

TEST(SpdxLicenses, WantsALicenceThatIsAllowed) {
  EXPECT_THAT(
      Licence("AGPL-3.0-only", "dcfs/x.c | AGPL-3.0-only | test-only | x\n"),
      ElementsAre(HasSubstr("is under AGPL-3.0-only, which "
                            "tools/licenses_allowed.txt does not allow")));
}

TEST(SpdxLicenses, ReadsTheLineAfterAShebang) {
  constexpr std::string_view kOurs = "PolyForm-Noncommercial-1.0.0";
  std::string shebang = absl::StrCat("#", "!/bin/sh\n");
  EXPECT_THAT(
      Refused((SourceTree(
          {{"tools/licenses_allowed.txt", std::string(kAllowed)},
           {"tools/x.sh", absl::StrCat(shebang, Header(kOurs))},
           {"tools/y.sh", absl::StrCat(shebang, "# none\n", Header(kOurs))},
           {"tools/z.sh", absl::StrCat("# none\n", Header(kOurs))}}))),
      ElementsAre(StartsWith("tools/y.sh: has no"),
                  StartsWith("tools/z.sh: has no")));
}

TEST(SpdxLicenses, ReadsSourcesThatAreNoFixture) {
  EXPECT_THAT(Refused((SourceTree({{"docs/x.md", "none\n"},
                                   {"tools/style_matchers/bad.cc", "none\n"},
                                   {"tools/mutation/fixture.cc", "none\n"},
                                   {"dcfs/testdata/y.cc", "none\n"},
                                   {"tools/a_fixtures/y.cc", "none\n"},
                                   {"dcfs/not_read.cc", std::nullopt},
                                   {"tools/mod.c", "none\n"},
                                   {"BUILD", "none\n"},
                                   {"test/qemu/guest/init", "none\n"},
                                   {"tools/.clang-tidy", "none\n"},
                                   {"tools/z.py", "none\n"}}))),
              ElementsAre(StartsWith("BUILD: has no"),
                          StartsWith("test/qemu/guest/init: has no"),
                          StartsWith("tools/.clang-tidy: has no"),
                          StartsWith("tools/mod.c: has no"),
                          StartsWith("tools/z.py: has no")));
}

}  // namespace
}  // namespace groundrules
