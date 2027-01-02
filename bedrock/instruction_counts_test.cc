// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// How many instructions and system calls bedrock takes for what programs do in
// each request of theirs, and for its larger operations. No proof tried: it is
// callgrind that counts.
#include "bedrock/testonly/instruction_counts.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/log/check.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/dirents.h"
#include "bedrock/per_cpu.h"
#include "bedrock/proc_status.h"
#include "bedrock/sqlite.h"
#include "bedrock/status.h"
#include "bedrock/steady_map.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using ::absl_testing::IsOk;

// chosen: so many that what a call of Counted takes besides is nothing.
constexpr uint64_t kTimes = 1000;

// All that is counted runs in here.
template <typename Work>
ABSL_ATTRIBUTE_NOINLINE void Counted(const Work &work, uint64_t times) {
  for (uint64_t i = 0; i < times; ++i) work(i);
}

template <typename Work>
void Count(std::string_view operation, const Work &work,
           uint64_t times = kTimes) {
  CountInstructions(operation, [&] { Counted(work, times); });
}

void CountErrno(std::string_view operation) {
  Count(operation, [](uint64_t /*i*/) {
    CHECK_EQ(StatusToErrno(ErrnoToStatus(ENOENT, "openat")), ENOENT);
  });
}

void CountMap(std::string_view operation) {
  SteadyMap<uint64_t, uint64_t> map;
  auto add = [&](uint64_t i) { map[i] = i; };
  if (operation == "map_add") {
    Count(operation, add);
    return;
  }
  for (uint64_t i = 0; i < kTimes; ++i) add(i);
  if (operation == "map_find") {
    Count(operation, [&](uint64_t i) { CHECK_EQ(*map.Find(i), i); });
    return;
  }
  Count(operation, [&](uint64_t i) { CHECK_EQ(map.Take(i), i); });
}

void CountPerCpu(std::string_view operation) {
  struct Tally {
    uint64_t number = 0;
  };
  // With one copy, so that the numbers are the same on each machine.
  PerCpu<Tally> tallies(1);
  Count(operation, [&](uint64_t /*i*/) {
    if (operation == "per_cpu_own") {
      PerCpuLock tally(tallies);
      ++tally->number;
    } else {
      for (size_t i = 0; i < tallies.size(); ++i) {
        PerCpuLock tally(tallies, i);
        ++tally->number;
      }
    }
  });
  CHECK_EQ(PerCpuLock(tallies)->number, kTimes);
}

void CountDirents(std::string_view operation) {
  // chosen: as names often are.
  constexpr std::string_view kName = "a_file.cc";
  constexpr size_t kNameAt = offsetof(syscalls::linux_dirent64, d_name);
  constexpr size_t kAlignment = alignof(syscalls::linux_dirent64);
  constexpr size_t kBytes =
      (kNameAt + kName.size() + kAlignment) / kAlignment * kAlignment;
  std::string record(kBytes, '\0');
  auto bytes = std::bit_cast<std::array<char, sizeof(uint16_t)>>(
      static_cast<uint16_t>(kBytes));
  std::ranges::copy(
      bytes, record.begin() + offsetof(syscalls::linux_dirent64, d_reclen));
  record[offsetof(syscalls::linux_dirent64, d_type)] = DT_REG;
  std::ranges::copy(kName, record.begin() + kNameAt);
  Count(operation, [&](uint64_t /*i*/) {
    CHECK_OK(ForEachDirentName(
        record, [&](std::string_view name) { CHECK_EQ(name, kName); }));
  });
}

void CountProcStatus(std::string_view operation) {
  constexpr std::string_view kStatus =
      "Name:\tcat\nUmask:\t0022\nState:\tR (running)\nTgid:\t7\nNgid:\t0\n"
      "Pid:\t7\nPPid:\t1\nTracerPid:\t0\nUid:\t1000\t1000\t1000\t1000\n"
      "Gid:\t1000\t1000\t1000\t1000\nFDSize:\t256\nGroups:\t4 24 27 1000 \n"
      "NStgid:\t7\nNSpid:\t7\nVmPeak:\t    5812 kB\nThreads:\t1\n"
      "CapInh:\t0000000000000000\nCapPrm:\t0000000000000000\n"
      "CapEff:\t0000000000000000\nCapBnd:\t000001ffffffffff\n";
  Count(operation, [&](uint64_t /*i*/) { CHECK_OK(ParseProcStatus(kStatus)); });
}

// A row by its key, with a statement that is ready.
void CountSqlite(std::string_view operation) {
  ASSERT_OK_AND_ASSIGN(sqlite3::Connection db,
                       sqlite3::ConnectionFactory{.path = ":memory:"}.Open());
  ASSERT_THAT(db.Exec("CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT)"),
              IsOk());
  auto row = [&](int64_t id) -> std::string {
    absl::StatusOr<sqlite3::Statement *> select =
        db.Prepared("SELECT name FROM t WHERE id = ?");
    CHECK_OK(select);
    CHECK_OK((*select)->Bind(1, id));
    absl::StatusOr<bool> found = (*select)->Step();
    CHECK(found.ok() && *found);
    std::string name = (*select)->Column<std::string>(0);
    CHECK_OK((*select)->Reset());
    return name;
  };
  for (uint64_t i = 0; i < kTimes; ++i) {
    ASSERT_THAT(db.Exec(absl::StrCat("INSERT INTO t VALUES (", i, ", 'name')")),
                IsOk());
  }
  EXPECT_EQ(row(0), "name");
  Count(operation,
        [&](uint64_t i) { CHECK_EQ(row(static_cast<int64_t>(i)), "name"); });
}

// What makes system calls, in a directory of its own. The names are relative,
// since a longer name takes more instructions.
void CountFiles(std::string_view operation) {
  std::string directory =
      absl::StrCat(::testing::TempDir(), "/", operation, "_files");
  ASSERT_THAT(MakeDirectory(directory), IsOk());
  ASSERT_THAT(syscalls::chdir(directory), IsOk());
  constexpr std::string_view kFile = "file";
  ASSERT_THAT(WriteStringToFile(kFile, "text"), IsOk());
  if (operation == "read_file") {
    Count(operation, [&](uint64_t /*i*/) {
      CHECK_EQ(ReadFileToString(kFile).value(), "text");
    });
  } else if (operation == "write_file") {
    Count(operation,
          [&](uint64_t /*i*/) { CHECK_OK(WriteStringToFile(kFile, "text")); });
  } else if (operation == "list_directory") {
    Count(operation, [&](uint64_t /*i*/) {
      CHECK_EQ(ListDirectory(".").value().size(), 1);
    });
  } else {
    ASSERT_OK_AND_ASSIGN(sqlite3::Connection db,
                         sqlite3::ConnectionFactory{.path = "db"}.Open());
    ASSERT_THAT(db.Exec("CREATE TABLE t (id INTEGER PRIMARY KEY)"), IsOk());
    auto commit = [&](uint64_t /*i*/) {
      CHECK_OK(db.Exec("INSERT INTO t DEFAULT VALUES"));
    };
    commit(0);
    Count(operation, commit);
  }
}

// This program again, which says what its test is and ends.
void CountRunProgram(std::string_view operation) {
  ASSERT_OK_AND_ASSIGN(std::string program,
                       syscalls::readlink("/proc/self/exe"));
  std::vector<std::string> command = {program, "--gtest_list_tests"};
  // The first call also asks once for the thread's number, which is then kept.
  CHECK_OK(RunProgram(program, command, Capture::kStdout));
  // chosen: few, since one takes milliseconds under valgrind.
  constexpr uint64_t kPrograms = 20;
  Count(
      operation,
      [&](uint64_t /*i*/) {
        absl::StatusOr<ProgramRun> run =
            RunProgram(program, command, Capture::kStdout);
        CHECK_OK(run);
        CHECK_EQ(run->wait_status, 0);
      },
      kPrograms);
}

std::vector<std::string> Blocks(size_t bytes) {
  // chosen: as many as malloc's list of free blocks for a thread has.
  constexpr size_t kBlocks = 7;
  return {kBlocks, std::string(bytes, 'x')};
}

// Large blocks, which malloc maps, or small ones where others were freed.
void CountBlocks(std::string_view operation) {
  constexpr size_t kLarge = 200000;
  constexpr size_t kSmall = 1000;
  constexpr size_t kFreed = 500;
  size_t bytes = operation == "hold_large" ? kLarge : kSmall;
  Blocks(kSmall);
  std::optional<std::vector<std::string>> held;
  auto hold = [&](uint64_t /*i*/) {
    held.emplace(Blocks(bytes));
    // These are freed, so they are not held.
    Blocks(kFreed);
  };
  CountHeld(operation, [&] { Counted(hold, 1); });
}

TEST(InstructionCountsTest, EachOperationHasItsNumber) {
  constexpr std::array<std::string_view, 16> kOperations = {
      "errno",      "map_add",        "map_find",      "map_take",
      "dirent",     "proc_status",    "sqlite_row",    "read_file",
      "write_file", "list_directory", "sqlite_commit", "run_program",
      "hold_large", "hold_small",     "per_cpu_own",   "per_cpu_walk"};
  constexpr std::array<std::string_view, 2> kHeld = {"hold_large",
                                                     "hold_small"};
  ExpectPinnedInstructions(
      {.names = kOperations,
       .code = {.loop_entry = "void bedrock::(anonymous namespace)::Counted<",
                .test_only = {},
                .trampolines = {},
                .hooks = {}},
       .held = kHeld},
      [](std::string_view operation) {
        if (operation == "errno") {
          CountErrno(operation);
        } else if (operation == "dirent") {
          CountDirents(operation);
        } else if (operation == "proc_status") {
          CountProcStatus(operation);
        } else if (operation == "sqlite_row") {
          CountSqlite(operation);
        } else if (operation.starts_with("hold_")) {
          CountBlocks(operation);
        } else if (operation == "run_program") {
          CountRunProgram(operation);
        } else if (operation.starts_with("per_cpu_")) {
          CountPerCpu(operation);
        } else if (operation.starts_with("map_")) {
          CountMap(operation);
        } else {
          CountFiles(operation);
        }
      });
}

}  // namespace
}  // namespace bedrock
