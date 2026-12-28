// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/test_similarity/reached_code.h"

#include <sys/stat.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/btree_map.h"
#include "absl/container/fixed_array.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/whole_file.h"

namespace bedrock {
namespace {

bool IsCounted(std::string_view file, std::span<const std::string> prefixes) {
  return !absl::EndsWith(file, "_test.cc") &&
         !absl::StrContains(file, "testonly/") &&
         absl::c_any_of(prefixes, [&](std::string_view prefix) {
           return absl::StartsWith(file, prefix);
         });
}

// `-` is a branch whose line did not run.
absl::StatusOr<bool> Ran(std::string_view count, std::string_view record) {
  if (count == "-") return false;
  uint64_t times = 0;
  if (!absl::SimpleAtoi(count, &times)) {
    return InvalidArgumentErrorBuilder()
           << "the lcov record '" << record << "' has no count";
  }
  return times > 0;
}

// Which tests ran a point, by their places in the order of names.
using Runners = std::vector<size_t>;

// What a set of tests weighs together: the weights of the points that they and
// no other test ran, in millionths. Rounded: two tests that ran the same code
// weigh the same, whatever order it is summed in.
absl::flat_hash_map<Runners, int64_t> WeightsByRunners(
    const ReachedByTest &reached) {
  absl::flat_hash_map<std::string_view, Runners> runners;
  size_t at = 0;
  for (const auto &[test, code] : reached) {
    for (std::string_view point : code) runners[point].push_back(at);
    ++at;
  }
  // Most lines run with the line before them, so there are far fewer sets than
  // points.
  absl::flat_hash_map<Runners, int64_t> weights;
  // chosen: a millionth is far below what a line weighs.
  constexpr double kMillion = 1e6;
  auto tests = static_cast<double>(reached.size());
  for (auto &[point, who] : runners) {
    int64_t weight = std::llround(
        std::log(tests / static_cast<double>(who.size())) * kMillion);
    if (weight != 0) weights[std::move(who)] += weight;
  }
  return weights;
}

// The label of the test whose log directory is `path` under the testlogs:
// `a/b_test` or, of a shard or one of several runs, `a/b_test/shard_1_of_2`.
std::string LabelOf(std::string_view path) {
  size_t slash = path.rfind('/');
  std::string_view last = path.substr(slash + 1);
  if (slash != std::string_view::npos && absl::StrContains(last, "_of_") &&
      (absl::StartsWith(last, "shard_") || absl::StartsWith(last, "run_"))) {
    path = path.substr(0, slash);
    slash = path.rfind('/');
  }
  if (slash == std::string_view::npos) return absl::StrCat("//:", path);
  return absl::StrCat("//", path.substr(0, slash), ":", path.substr(slash + 1));
}

// The point of a DA (LINE,COUNT[,CHECKSUM]) or BRDA (LINE,BLOCK,BRANCH,COUNT)
// record, whose `values` follow its name: empty if it did not run.
absl::StatusOr<std::string> PointOf(std::string_view values, bool is_branch,
                                    std::string_view record, Points points) {
  std::vector<std::string_view> fields = absl::StrSplit(values, ',');
  // lcov, geninfo(1): the count is the fourth field.
  constexpr size_t kBranchCount = 3;
  size_t count = is_branch ? kBranchCount : 1;
  if (fields.size() <= count) {
    return InvalidArgumentErrorBuilder()
           << "the lcov record '" << record << "' has too few fields";
  }
  ASSIGN_OR_RETURN(bool ran, Ran(fields[count], record));
  if (!ran) return "";
  std::string point(fields[0]);
  if (is_branch) absl::StrAppend(&point, ":", fields[1], ":", fields[2]);
  if (points == Points::kTimes) absl::StrAppend(&point, " ", fields[count]);
  return point;
}

// What each two tests share, in rows, and in the diagonal what each weighs.
absl::FixedArray<int64_t> SharedWeights(const ReachedByTest &reached) {
  size_t tests = reached.size();
  absl::FixedArray<int64_t> shared(tests * tests, 0);
  for (const auto &[runners, weight] : WeightsByRunners(reached)) {
    for (size_t one : runners) {
      std::span<int64_t> row =
          std::span<int64_t>(shared).subspan(one * tests, tests);
      for (size_t other : runners) row[other] += weight;
    }
  }
  return shared;
}

}  // namespace

absl::StatusOr<ReachedCode> ParseReachedCode(
    std::string_view lcov, std::span<const std::string> prefixes,
    Points points) {
  ReachedCode reached;
  std::string_view file;
  bool counted = false;
  for (std::string_view line : absl::StrSplit(lcov, '\n')) {
    std::string_view record = line;
    if (absl::ConsumePrefix(&line, "SF:")) {
      file = line;
      // How the compiler names the directory of a build in Bazel's sandbox.
      absl::ConsumePrefix(&file, "/proc/self/cwd/");
      counted = IsCounted(file, prefixes);
      continue;
    }
    bool is_branch = absl::ConsumePrefix(&line, "BRDA:");
    if (!counted || (!is_branch && !absl::ConsumePrefix(&line, "DA:"))) {
      continue;
    }
    ASSIGN_OR_RETURN(std::string point,
                     PointOf(line, is_branch, record, points));
    if (!point.empty()) reached.insert(absl::StrCat(file, ":", point));
  }
  return reached;
}

absl::StatusOr<ReachedByTest> ReadTestLogs(
    std::string_view testlogs, std::span<const std::string> prefixes,
    size_t least) {
  ReachedByTest reached;
  // Directories still to read, by their paths under `testlogs`.
  std::vector<std::string> left = {""};
  while (!left.empty()) {
    std::string path = std::move(left.back());
    left.pop_back();
    std::string directory = absl::StrCat(testlogs, "/", path);
    ASSIGN_OR_RETURN(std::vector<std::string> names, ListDirectory(directory));
    for (const std::string &name : names) {
      std::string file = absl::StrCat(directory, "/", name);
      if (name == "coverage.dat" && !path.empty()) {
        ASSIGN_OR_RETURN(std::string lcov, ReadFileToString(file));
        ASSIGN_OR_RETURN(ReachedCode code, ParseReachedCode(lcov, prefixes));
        reached[LabelOf(path)].merge(code);
        continue;
      }
      ASSIGN_OR_RETURN(struct stat status, BackingFstatat(DirFd::kCwd, file));
      if (!S_ISDIR(status.st_mode)) continue;
      left.push_back(path.empty() ? name : absl::StrCat(path, "/", name));
    }
  }
  absl::erase_if(reached, [least](const auto &test) {
    return test.second.size() < least;
  });
  return reached;
}

std::vector<Containment> RankContainments(const ReachedByTest &reached,
                                          double least) {
  std::vector<std::string_view> names;
  names.reserve(reached.size());
  for (const auto &[name, code] : reached) names.push_back(name);
  absl::FixedArray<int64_t> shared = SharedWeights(reached);
  std::vector<int64_t> weights;
  weights.reserve(names.size());
  for (size_t at = 0; at < names.size(); ++at) {
    weights.push_back(shared[(at * names.size()) + at]);
  }
  std::vector<Containment> ranked;
  for (size_t test = 0; test < names.size(); ++test) {
    if (weights[test] == 0) continue;
    for (size_t in = 0; in < names.size(); ++in) {
      // Of two that weigh the same, the first name is the one asked of.
      if (std::tie(weights[in], in) <= std::tie(weights[test], test)) continue;
      double share = static_cast<double>(shared[(test * names.size()) + in]) /
                     static_cast<double>(weights[test]);
      if (share < least) continue;
      ranked.push_back({.test = std::string(names[test]),
                        .in = std::string(names[in]),
                        .share = share});
    }
  }
  absl::c_sort(ranked, [](const Containment &a, const Containment &b) {
    return std::tie(b.share, a.test, a.in) < std::tie(a.share, b.test, b.in);
  });
  return ranked;
}

}  // namespace bedrock
