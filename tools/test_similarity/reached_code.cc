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

using Weights = absl::flat_hash_map<std::string_view, double>;

Weights WeightsOf(const ReachedByTest &reached) {
  Weights weights;
  for (const auto &[test, code] : reached) {
    for (std::string_view point : code) ++weights[point];
  }
  auto tests = static_cast<double>(reached.size());
  for (auto &[point, weight] : weights) weight = std::log(tests / weight);
  return weights;
}

// What the points of `code` that `other` has weigh, in millionths. The sum is
// over a set in its random order, so it is rounded: two tests that ran the same
// code weigh the same.
int64_t SharedWeight(const ReachedCode &code, const ReachedCode &other,
                     const Weights &weights) {
  // chosen: a millionth is far below what a line weighs.
  constexpr double kMillion = 1e6;
  double sum = 0;
  for (std::string_view point : code) {
    if (other.contains(point)) sum += weights.at(point);
  }
  return static_cast<int64_t>(std::llround(sum * kMillion));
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

struct WeighedTest {
  // In millionths.
  int64_t weight = 0;
  std::string_view name;
  const ReachedCode &code;
};

}  // namespace

absl::StatusOr<ReachedCode> ParseReachedCode(
    std::string_view lcov, std::span<const std::string> prefixes) {
  ReachedCode reached;
  std::string_view file;
  bool counted = false;
  for (std::string_view line : absl::StrSplit(lcov, '\n')) {
    std::string_view record = line;
    if (absl::ConsumePrefix(&line, "SF:")) {
      file = line;
      counted = IsCounted(file, prefixes);
      continue;
    }
    // DA:LINE,COUNT[,CHECKSUM] and BRDA:LINE,BLOCK,BRANCH,COUNT.
    bool is_branch = absl::ConsumePrefix(&line, "BRDA:");
    if (!counted || (!is_branch && !absl::ConsumePrefix(&line, "DA:"))) {
      continue;
    }
    std::vector<std::string_view> fields = absl::StrSplit(line, ',');
    // lcov, geninfo(1): the count is the fourth field.
    constexpr size_t kBranchCount = 3;
    size_t count = is_branch ? kBranchCount : 1;
    if (fields.size() <= count) {
      return InvalidArgumentErrorBuilder()
             << "the lcov record '" << record << "' has too few fields";
    }
    ASSIGN_OR_RETURN(bool ran, Ran(fields[count], record));
    if (!ran) continue;
    std::string point = absl::StrCat(file, ":", fields[0]);
    if (is_branch) absl::StrAppend(&point, ":", fields[1], ":", fields[2]);
    reached.insert(std::move(point));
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
  Weights weights = WeightsOf(reached);
  std::vector<WeighedTest> tests;
  tests.reserve(reached.size());
  for (const auto &[name, code] : reached) {
    tests.push_back({.weight = SharedWeight(code, code, weights),
                     .name = name,
                     .code = code});
  }
  std::vector<Containment> ranked;
  for (const WeighedTest &test : tests) {
    if (test.weight == 0) continue;
    for (const WeighedTest &in : tests) {
      if (std::tie(in.weight, in.name) <= std::tie(test.weight, test.name)) {
        continue;
      }
      double share =
          static_cast<double>(SharedWeight(test.code, in.code, weights)) /
          static_cast<double>(test.weight);
      if (share < least) continue;
      ranked.push_back({.test = std::string(test.name),
                        .in = std::string(in.name),
                        .share = share});
    }
  }
  absl::c_sort(ranked, [](const Containment &a, const Containment &b) {
    return std::tie(b.share, a.test, a.in) < std::tie(a.share, b.test, b.in);
  });
  return ranked;
}

}  // namespace bedrock
