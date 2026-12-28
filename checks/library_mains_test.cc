// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/library_mains.h"

#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "groundrules/refusal_testonly.h"
#include "gtest/gtest.h"

namespace groundrules {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::StartsWith;

constexpr std::string_view kMain = "int main(int argc, char **argv) {}\n";
constexpr std::string_view kFlag = "ABSL_FLAG(int, x, 0, \"x\");\n";

std::vector<std::string> Mains(std::string_view path, std::string_view text) {
  return TextsOfRealRules(LibraryDefinesMain(path, text, "//lib:a"));
}

// No proof: the check is two regular expressions, which crux can't run. None
// was tried.
TEST(LibraryDefinesMain, RefusesAMainWithAFlag) {
  for (std::string_view flag :
       {kFlag, std::string_view("ABSL_RETIRED_FLAG(bool, x, 0, \"x\");"),
        std::string_view("ABSL_DECLARE_FLAG(int, x);"),
        std::string_view("int v = absl::GetFlag(FLAGS_x);"),
        std::string_view("void f() { absl::SetFlag(&FLAGS_x, 1); }")}) {
    EXPECT_THAT(
        Mains("lib/a.cc", absl::StrCat(kMain, flag)),
        ElementsAre(StartsWith("lib/a.cc: defines main and names a flag, and "
                               "is a source of the cc_library //lib:a; fix: ")))
        << flag;
  }
}

// No proof, and none tried: as above.
TEST(LibraryDefinesMain, TakesAMainOrAFlagAloneAndAHeader) {
  EXPECT_THAT(Mains("lib/a.cc", kMain), IsEmpty());
  EXPECT_THAT(Mains("lib/a.cc", kFlag), IsEmpty());
  EXPECT_THAT(Mains("lib/a.cc", absl::StrCat("int main(int argc);\n", kFlag)),
              IsEmpty());
  EXPECT_THAT(Mains("lib/a.h", absl::StrCat(kMain, kFlag)), IsEmpty());
}

}  // namespace
}  // namespace groundrules
