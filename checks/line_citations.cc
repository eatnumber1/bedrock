// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/line_citations.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/str_cat.h"
#include "checks/comment_text.h"
#include "checks/markdown_text.h"
#include "checks/source_tree.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

// The paths that `line` cites a line or a range of, without a `./`, a `../` or
// the directory of a checkout before them.
std::vector<std::string> PathsCitedByLine(std::string_view line) {
  static const absl::NoDestructor<RE2> kCitation(
      R"((?:^|[^\w+-])([\w./+-]+))"
      R"((?::\d+(?:-\d+)?|#L\d+(?:-L?\d+)?)(?:[^\w-]|$))");
  static const absl::NoDestructor<RE2> kCheckout(
      R"(^/*(?:home/[^/]+/|HOME/)?(?:[\w.-]+/)*?)"
      R"((?:dircachefs|bedrock|fsgauntlet|fusewire|refold|ringwork)/)"
      R"((?:lanes/lane-\d+/)?)");
  static const absl::NoDestructor<RE2> kDots(R"(^(?:\.{0,2}/)+)");
  std::vector<std::string> paths;
  std::string path;
  while (RE2::FindAndConsume(&line, *kCitation, &path)) {
    RE2::Replace(&path, *kCheckout, "");
    RE2::Replace(&path, *kDots, "");
    paths.push_back(path);
  }
  return paths;
}

// Every tail of each path from a `/` on, and the path: how a text names a file.
absl::flat_hash_set<std::string_view> TailsOfPaths(const SourceTree &tree) {
  absl::flat_hash_set<std::string_view> tails;
  for (const auto &[path, unused] : tree.files()) {
    std::string_view tail = path;
    tails.insert(tail);
    for (size_t slash = tail.find('/'); slash != std::string_view::npos;
         slash = tail.find('/')) {
      tail.remove_prefix(slash + 1);
      tails.insert(tail);
    }
  }
  return tails;
}

// Whether `path` is one that keeps its lines: a review or a report, which
// describes one commit, what a program printed, and what is not ours.
bool KeepsItsLines(std::string_view path) {
  static const absl::NoDestructor<RE2> kReport(
      R"(docs/plan/(?:review-fixes\.md|audits/.*)"
      R"(|notes/(?:.*/runs/.*|.*(?:report|audit|review-).*)))");
  static const absl::NoDestructor<RE2> kNotRead(
      R"(third_party/.*|(?:.*/)?captures/.*)");
  return RE2::FullMatch(path, *kReport) || RE2::FullMatch(path, *kNotRead);
}

bool HasProse(std::string_view path) {
  return HasKnownComments(path) || path.ends_with(".md") ||
         path.ends_with(".tla");
}

}  // namespace

std::vector<TreeRefusal> RepoLineCitations(const SourceTree &tree) {
  absl::flat_hash_set<std::string_view> tails = TailsOfPaths(tree);
  std::vector<TreeRefusal> refusals;
  for (const SourceFile &file : FilesOf(tree, [](std::string_view path) {
         return HasProse(path) && !KeepsItsLines(path);
       })) {
    if (IsGeneratedPage(file.text)) continue;
    for (const auto &[number, line] : ReadProse(file.path, file.text)) {
      std::vector<std::string> cited = PathsCitedByLine(line);
      auto ours = absl::c_find_if(cited, [&tails](const std::string &path) {
        return tails.contains(path);
      });
      if (ours == cited.end()) continue;
      refusals.push_back(
          {.path = file.path,
           .refusal =
               Refusal(Phrase::About(absl::StrCat(file.path, ":", number),
                                     "cites a line of ", *ours,
                                     ", a file of this repository"),
                       Phrase("cite the file and a symbol (path:Symbol, or "
                              "path:heading-anchor for Markdown), not a line"),
                       Rule("docs/rules/style/cite-by-symbol.md"))});
    }
  }
  return refusals;
}

}  // namespace groundrules
