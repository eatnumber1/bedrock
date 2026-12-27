// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/run_qemu_report.h"

#include <cstdint>
#include <functional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/types/optional_ref.h"
#include "re2/re2.h"

namespace dcfs {
namespace {

// The key=value words of a line of the guest's.
using Counts = absl::btree_map<std::string, std::string, std::less<>>;

// Adds the words of `line` to `counts`; a key keeps its first value.
void AddCounts(std::string_view line, Counts &counts) {
  for (std::string_view word :
       absl::StrSplit(line, absl::ByAnyChar(" \t\r"), absl::SkipEmpty())) {
    std::pair<std::string, std::string> count =
        absl::StrSplit(word, absl::MaxSplits('=', 1));
    if (absl::StrContains(word, "=")) counts.insert(std::move(count));
  }
}

bool Has(const Counts &counts, std::string_view key) {
  auto found = counts.find(key);
  return found != counts.end() && found->second != "?";
}

std::string Count(const Counts &counts, std::string_view key) {
  auto found = counts.find(key);
  return found == counts.end() ? "?" : found->second;
}

int64_t Number(const Counts &counts, std::string_view key) {
  int64_t number = 0;
  return absl::SimpleAtoi(Count(counts, key), &number) ? number : 0;
}

// The last COST-DAEMON line with the daemon's counters, and the last of any
// other kind.
Counts DaemonCounts(const ConsoleLog &log) {
  constexpr std::string_view kDaemon = "COST-DAEMON";
  std::string_view counters;
  std::string_view other;
  for (std::string_view line : log.lines()) {
    if (line != kDaemon && !absl::StartsWith(line, "COST-DAEMON ")) continue;
    (absl::StrContains(line, " daemon_steps=") ? counters : other) = line;
  }
  Counts counts;
  AddCounts(counters, counts);
  AddCounts(other, counts);
  return counts;
}

}  // namespace

ConsoleLog::ConsoleLog(std::string text)
    : lines_(absl::StrSplit(std::move(text), '\n')) {
  // What follows the last newline is a line only if it is not empty.
  if (lines_.back().empty()) lines_.pop_back();
}

absl::optional_ref<const std::string> ConsoleLog::First(
    const RE2 &pattern) const {
  for (const std::string &line : lines_) {
    if (RE2::PartialMatch(line, pattern)) return line;
  }
  return {};
}

absl::optional_ref<const std::string> ConsoleLog::LastWith(
    std::string_view prefix) const {
  for (const std::string &line : std::views::reverse(lines_)) {
    if (absl::StartsWith(line, prefix)) return line;
  }
  return {};
}

absl::optional_ref<const std::string> ConsoleLog::FirstWithout(
    const RE2 &pattern, const RE2 &other) const {
  for (const std::string &line : lines_) {
    if (RE2::PartialMatch(line, pattern) && !RE2::PartialMatch(line, other)) {
      return line;
    }
  }
  return {};
}

RE2::Options LogPattern() {
  RE2::Options options;
  options.set_encoding(RE2::Options::EncodingLatin1);
  return options;
}

bool HasTestFailure(const ConsoleLog &log) {
  // gtest's line begins with a colour sequence on a console.
  RE2 failure(R"re(^(DCFS-TEST-EXIT=|TEST-FAILED|TEST .* FAIL|)re"
              R"re((\x1b\[[0-9;]*m)?\[  FAILED  \]))re",
              LogPattern());
  return log.First(failure).has_value();
}

CostReport ReadCost(const ConsoleLog &log) {
  constexpr double kMicrosPerSecond = 1e6;
  CostReport report;
  Counts counts;
  if (absl::optional_ref<const std::string> cost = log.LastWith("COST ");
      cost.has_value()) {
    AddCounts(*cost, counts);
    report.disks_not_measured = absl::StrContains(*cost, " reads=?");
  }
  if (Has(counts, "cpu_us")) {
    double seconds =
        static_cast<double>(Number(counts, "cpu_us")) / kMicrosPerSecond;
    report.lines.push_back(
        absl::StrFormat("dcfs CPU %.3f s (reported, not held)", seconds));
  }
  auto count = [&counts](std::string_view key) { return Count(counts, key); };
  if (Has(counts, "reads")) {
    report.lines.push_back(absl::StrCat(
        "disk I/O (reported, not held) ", count("reads"), " reads, ",
        count("writes"), " writes, ", count("sectors_read"), " sectors read, ",
        count("sectors_written"), " sectors written, ", count("flushes"),
        " flushes; dcfs caused ", count("dcfs_reads"), " reads (",
        count("dcfs_read_bytes"), " bytes), ", count("dcfs_writes"),
        " writes (", count("dcfs_write_bytes"), " bytes)"));
  }
  counts = DaemonCounts(log);
  if (Has(counts, "daemon_steps")) {
    report.lines.push_back(absl::StrCat(
        "daemon (reported, not held) ", count("daemon_steps"),
        " SQLite steps, ", count("daemon_transactions"), " transactions (",
        count("daemon_durable_transactions"), " durable), ",
        count("daemon_backing_calls"), " backing calls"));
  }
  return report;
}

MemoryReport ReadMemory(const ConsoleLog &log, std::string_view mem) {
  constexpr int64_t kKibPerMib = 1024;
  Counts counts;
  if (absl::optional_ref<const std::string> line = log.LastWith("MEM total=");
      line.has_value()) {
    AddCounts(*line, counts);
  }
  int64_t total = Number(counts, "total");
  int64_t available = Number(counts, "min_avail");
  MemoryReport report;
  report.line = absl::StrCat(
      "guest memory: -m ", mem, ", MemTotal ", total / kKibPerMib,
      " MiB, peak in use ", Number(counts, "peak_used") / kKibPerMib,
      " MiB, lowest MemAvailable ", available / kKibPerMib, " MiB");
  // A test within 10% of MemTotal has no room for a slow host's bigger page
  // cache or a few more processes, and when it fails the lack of memory is the
  // first suspect (ENOMEM, and ENOSPC on tmpfs, leave no line to find). A
  // tmpfs is capped at half of MemTotal, so 40% of it in Shmem is as close to
  // that cap. A RAM disk's tmpfs has a cap of its own and is no part of it.
  constexpr int64_t kTenth = 10;
  constexpr int64_t kFifths = 5;
  int64_t shmem =
      Number(counts, counts.contains("peak_shmem_other") ? "peak_shmem_other"
                                                         : "peak_shmem");
  if (available * kTenth < total || shmem * kFifths > total * 2) {
    report.warnings.emplace_back(
        "WARNING: the guest came within 10% of running out of memory (or 40% "
        "of MemTotal in tmpfs, which is capped at 50%); if this run failed, "
        "that is the first suspect: raise this test's mem= "
        "(test/qemu/README.md, \"Guest memory\")");
  }
  // MemAvailable counts the reclaimable caches as available, so a guest can be
  // evicting them while the headroom looks fine; guest/init counts the pages
  // that kswapd and direct reclaim scanned.
  if (int64_t scanned = Number(counts, "reclaim_scans"); scanned > 0) {
    report.warnings.push_back(absl::StrCat(
        "WARNING: the guest reclaimed memory (", scanned,
        " pages scanned): tests that depend on cached inodes or pages may be "
        "invalid; raise this test's mem= (test/qemu/README.md, \"Guest "
        "memory\")"));
  }
  return report;
}

}  // namespace dcfs
