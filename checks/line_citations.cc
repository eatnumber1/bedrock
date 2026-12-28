// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/line_citations.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "checks/comment_text.h"
#include "checks/kernel_paths.h"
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

// Whether `path` is a review or a report, which describes one commit.
bool IsReport(std::string_view path) {
  static const absl::NoDestructor<RE2> kReport(
      R"(docs/plan/(?:review-fixes\.md|audits/.*)"
      R"(|notes/(?:.*/runs/.*|.*(?:report|audit|review-).*)))");
  return RE2::FullMatch(path, *kReport);
}

// Whether `path` is what a program printed.
bool IsCapture(std::string_view path) {
  return path.starts_with("captures/") || absl::StrContains(path, "/captures/");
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
         return HasProse(path) && !IsReport(path) && !IsCapture(path) &&
                !path.starts_with("third_party/");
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

std::vector<TreeRefusal> KernelCitationForm(const SourceTree &tree) {
  std::vector<TreeRefusal> refusals;
  for (const SourceFile &file : FilesOf(tree, [](std::string_view path) {
         return HasProse(path) && !IsCapture(path);
       })) {
    if (IsGeneratedPage(file.text)) continue;
    KernelLines lines =
        IsReport(file.path) ? KernelLines::kAllowed : KernelLines::kRefused;
    absl::btree_map<int, std::string> prose = ReadProse(file.path, file.text);
    for (const auto &[number, line] : prose) {
      auto next = prose.find(number + 1);
      if (!HasBadKernelCitation(line, next == prose.end() ? "" : next->second,
                                lines)) {
        continue;
      }
      refusals.push_back(
          {.path = file.path,
           .refusal =
               Refusal(Phrase::About(absl::StrCat(file.path, ":", number),
                                     "cites a line of the kernel, or a copy of "
                                     "it on a developer's machine"),
                       Phrase("cite path:symbol and the version (Linux "
                              "vX.Y.Z), no line; a line of QEMU is followed by "
                              "its version, written QEMU vX.Y.Z"),
                       Rule("docs/rules/style/kernel-citation-form.md"))});
    }
  }
  return refusals;
}

}  // namespace groundrules
