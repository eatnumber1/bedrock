// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/blocking/call_graph.h"

#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace dcfs {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

// The function f with `body`, in LLVM's words, and debug information.
std::string Module(std::string_view body) {
  return absl::StrCat("define void @f(ptr %0) #1 !dbg !3 {\n", body,
                      "}\n"
                      "attributes #1 = { nounwind }\n"
                      "!1 = !DIFile(filename: \"a.cc\", directory: \"/\")\n"
                      "!3 = distinct !DISubprogram(name: \"f\", scope: !1, "
                      "file: !1, line: 7, type: !9)\n"
                      "!4 = distinct !DILexicalBlock(scope: !3, file: !1, "
                      "line: 8, column: 3)\n"
                      "!5 = !DILocation(line: 9, column: 3, scope: !4)\n");
}

TEST(CallGraphTest, ACallHasTheNameAndThePlace) {
  CallGraph graph = ReadCallGraph(
      Module("  %2 = call noundef { i64, i64 } @g(ptr %0) #2, !dbg !5\n"
             "  tail call i32 (ptr, ...) @\"odd name\"(ptr %0), !dbg !5\n"
             "  %3 = invoke %struct.s @h(ptr dereferenceable(8) %0)\n"
             "          to label %4 unwind label %5, !dbg !5\n"));
  const Definition &f = graph.definitions["f"];
  EXPECT_EQ(f.place, "a.cc:7");
  EXPECT_FALSE(f.coroutine);
  EXPECT_THAT(f.uses, ElementsAre(Use{.name = "g", .place = "a.cc:9"},
                                  Use{.name = "odd name", .place = "a.cc:9"},
                                  Use{.name = "h", .place = "a.cc:9"}));
}

TEST(CallGraphTest, AnAddressThatIsTakenIsAUse) {
  CallGraph graph =
      ReadCallGraph(Module("  store ptr @g, ptr %0, align 8\n"
                           "  call void @h(ptr @i, ptr %0)\n"));
  EXPECT_THAT(
      graph.definitions["f"].uses,
      ElementsAre(Use{.name = "g", .place = ""}, Use{.name = "h", .place = ""},
                  Use{.name = "i", .place = ""}));
}

TEST(CallGraphTest, ACallThroughAPointerIsKeptApart) {
  CallGraph graph =
      ReadCallGraph(Module("  %2 = call i32 %1(ptr %0), !dbg !5\n"));
  EXPECT_THAT(graph.definitions["f"].uses, IsEmpty());
  EXPECT_THAT(graph.definitions["f"].pointer_calls, ElementsAre("a.cc:9"));
}

TEST(CallGraphTest, AVariableUsesWhatItsValueNames) {
  CallGraph graph = ReadCallGraph(
      "@table = constant { [2 x ptr] } { [2 x ptr] [ptr @g, ptr @h] }\n"
      "@text = constant [3 x i8] c\"@g\\00\"\n"
      "@other = alias void (ptr), ptr @g\n"
      "declare void @g(ptr) #1\n");
  EXPECT_THAT(graph.definitions["table"].uses,
              ElementsAre(Use{.name = "g", .place = ""},
                          Use{.name = "h", .place = ""}));
  EXPECT_THAT(graph.definitions["text"].uses, IsEmpty());
  EXPECT_THAT(graph.definitions["other"].uses,
              ElementsAre(Use{.name = "g", .place = ""}));
  EXPECT_THAT(graph.declared, ElementsAre("g"));
}

TEST(CallGraphTest, AnAttributeMakesACoroutine) {
  CallGraph graph = ReadCallGraph(
      "define void @a() #1 {\n}\n"
      "define void @b() #2 {\n}\n"
      "attributes #1 = { presplitcoroutine uwtable }\n"
      "attributes #2 = { uwtable \"presplitcoroutines\"=\"no\" }\n");
  EXPECT_TRUE(graph.definitions["a"].coroutine);
  EXPECT_FALSE(graph.definitions["b"].coroutine);
}

TEST(CallGraphTest, OnTheWayToTheEndOfTheProcessNothingCounts) {
  CallGraph graph =
      ReadCallGraph(Module("  call void @first()\n"
                           "  br i1 %1, label %2, label %5\n"
                           "\n"
                           "2:                           ; preds = %0\n"
                           "  call void @dying()\n"
                           "  switch i32 %1, label %3 [\n"
                           "    i32 0, label %4\n"
                           "  ]\n"
                           "\n"
                           "3:                           ; preds = %2\n"
                           "  call void @abort()\n"
                           "  unreachable\n"
                           "\n"
                           "4:                           ; preds = %2\n"
                           "  unreachable\n"
                           "\n"
                           "5:                           ; preds = %0\n"
                           "  call void @last()\n"
                           "  ret void\n"));
  EXPECT_THAT(graph.definitions["f"].uses,
              UnorderedElementsAre(Use{.name = "first", .place = ""},
                                   Use{.name = "last", .place = ""}));
}

TEST(CallGraphTest, AnExceptionIsNoWayOnFromTheEndOfTheProcess) {
  CallGraph graph =
      ReadCallGraph(Module("  invoke void @dying()\n"
                           "          to label %1 unwind label %2, !dbg !5\n"
                           "\n"
                           "1:                           ; preds = %0\n"
                           "  unreachable\n"
                           "\n"
                           "2:                           ; preds = %0\n"
                           "  resume { ptr, i32 } %3\n"));
  EXPECT_THAT(graph.definitions["f"].uses, IsEmpty());
}

TEST(CallGraphTest, ASystemCallInAssemblyIsAUse) {
  CallGraph graph = ReadCallGraph(
      Module("  %1 = call i64 asm sideeffect \"syscall\", \"={ax},0\"(i64 0)\n"
             "  %2 = call i64 asm sideeffect \"rdtsc\", \"={ax}\"()\n"));
  EXPECT_THAT(
      graph.definitions["f"].uses,
      ElementsAre(Use{.name = std::string(kInlineSyscall), .place = ""}));
}

}  // namespace
}  // namespace dcfs
