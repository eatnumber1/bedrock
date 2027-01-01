// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// The proofs run this from @proof_runner, bedrock at a fixed commit: for a
// change here to reach them, move that pin (MODULE.bazel).
#include "bedrock/proof/crux_run.h"

// include-cleaner attributes sigset_t to this header, not <signal.h>.
#include <bits/types/sigset_t.h>
#include <fcntl.h>
#include <signal.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds SIGUSR1 here
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WIFSIGNALED here
#include <sys/resource.h>

#include <ctime>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/base/thread_annotations.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/synchronization/mutex.h"
#include "absl/time/time.h"
#include "bedrock/environment.h"
#include "bedrock/fd.h"
#include "bedrock/proof/named_arguments.h"
#include "bedrock/proof/verdict.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "bedrock/syscalls_process.h"
#include "bedrock/testonly/files.h"
#include "bedrock/thread.h"

namespace bedrock {
namespace {

constexpr int kSignalled = 128;

int ShellStatus(int wait_status) {
  if (WIFSIGNALED(wait_status)) return kSignalled + WTERMSIG(wait_status);
  return WEXITSTATUS(wait_status);
}

// The time since some start, to measure with.
absl::StatusOr<absl::Duration> Uptime() {
  ASSIGN_OR_RETURN(struct timespec now,
                   // NOLINTNEXTLINE(misc-include-cleaner): <ctime> has it
                   syscalls::clock_gettime(CLOCK_MONOTONIC));
  return absl::DurationFromTimespec(now);
}

// Of the children that this process has had, all of one run.
std::string Measure(absl::Duration wall, int number) {
  // NOLINTNEXTLINE(misc-include-cleaner): <sys/resource.h> declares it
  struct rusage usage = {};
  getrusage(RUSAGE_CHILDREN, &usage);
  return absl::StrFormat(
      "maxrss_kb %d user_s %.1f wall_s %.1f try %d\n", usage.ru_maxrss,
      absl::ToDoubleSeconds(absl::DurationFromTimeval(usage.ru_utime)),
      absl::ToDoubleSeconds(wall), number);
}

using Environment = std::vector<std::pair<std::string, std::string>>;

// One try of a run.
struct Try {
  Environment environment;
  // Where it builds.
  std::string scratch;
};

// `path` from any directory: crux-llvm starts its programs elsewhere.
absl::StatusOr<std::string> Absolute(std::string_view path) {
  if (path.starts_with('/')) return std::string(path);
  ASSIGN_OR_RETURN(std::string here, syscalls::getcwd());
  return absl::StrCat(here, "/", path);
}

absl::StatusOr<Environment> EnvironmentOf(std::span<const std::string> programs,
                                          std::string_view scratch) {
  using Variables = absl::flat_hash_map<std::string, std::string>;
  Variables variables = ReadEnvironment();
  std::vector<std::string> path;
  path.reserve(programs.size() + 1);
  for (std::string_view program : programs) {
    ASSIGN_OR_RETURN(std::string directory,
                     Absolute(program.substr(0, program.rfind('/'))));
    path.push_back(std::move(directory));
  }
  if (auto callers = variables.find("PATH"); callers != variables.end()) {
    path.push_back(callers->second);
  }
  ASSIGN_OR_RETURN(std::string build, Absolute(scratch));
  return Environment{{"PATH", absl::StrJoin(path, ":")},
                     {"BLDDIR", build},
                     // crux-llvm writes characters that the C locale does not
                     // have.
                     {"LC_ALL", "C.UTF-8"}};
}

// A try whose Z3 has `option`.
absl::StatusOr<Try> TryWith(const CruxRun &run, const SecondTry &second,
                            std::string scratch, std::string_view option) {
  absl::Status made = MakeDirectory(scratch);
  if (!made.ok() && !absl::IsAlreadyExists(made)) return made;
  // By the name that crux-llvm looks for.
  std::string z3_link = absl::StrCat(scratch, "/z3");
  ASSIGN_OR_RETURN(std::string seeded_z3, Absolute(second.seeded_z3));
  absl::Status linked = syscalls::symlink(seeded_z3, z3_link);
  if (!linked.ok() && !absl::IsAlreadyExists(linked)) return linked;
  std::vector<std::string> programs = {z3_link};
  programs.insert(programs.end(), run.programs.begin(), run.programs.end());
  ASSIGN_OR_RETURN(Environment environment, EnvironmentOf(programs, scratch));
  ASSIGN_OR_RETURN(std::string z3, Absolute(second.z3));
  // seeded_z3 is started as z3, with Z3's arguments: it reads these files
  // beside that name, not an environment of ours.
  RETURN_IF_ERROR(
      WriteStringToFile(absl::StrCat(scratch, "/crux_run_z3"), z3 + "\n"));
  RETURN_IF_ERROR(
      WriteStringToFile(absl::StrCat(scratch, "/crux_run_z3_option"),
                        absl::StrCat(option, "\n")));
  return Try{.environment = std::move(environment),
             .scratch = std::move(scratch)};
}

// The only try of a run without a second.
absl::StatusOr<Try> OnlyTry(const CruxRun &run) {
  ASSIGN_OR_RETURN(Environment environment,
                   EnvironmentOf(run.programs, run.scratch));
  return Try{.environment = std::move(environment), .scratch = run.scratch};
}

// The text and the status of a try. `stop`: ProgramSetting::forwarded_signals.
absl::StatusOr<CruxOutput> RunTry(const CruxRun &run, const Try &one,
                                  const FileDescriptor *absl_nullable stop) {
  absl::Status scratch = MakeDirectory(one.scratch);
  if (!scratch.ok() && !absl::IsAlreadyExists(scratch)) return scratch;
  // The status that crux-llvm writes to its standard error stands after the
  // summary, not within a line of it.
  std::string errors_path = absl::StrCat(one.scratch, "/stderr");
  RETURN_IF_ERROR(WriteStringToFile(errors_path, ""));
  ASSIGN_OR_RETURN(FileDescriptor errors,
                   syscalls::open(errors_path, O_WRONLY | O_APPEND));
  // The kernel charges CPU in whole seconds, separately to Crux and Z3.
  rlim_t limit = static_cast<rlim_t>(absl::ToInt64Seconds(
      absl::Ceil(run.limit, absl::Seconds(1))));
  ASSIGN_OR_RETURN(ProgramRun ended,
                   RunProgram(run.argv.front(), run.argv, Capture::kStdout,
                              {.environment = one.environment,
                               .cpu_limit = limit,
                               .error_output = &errors,
                               .forwarded_signals = stop}));
  CruxOutput output = {.text = std::move(ended.output),
                       .measure = "",
                       .status = ShellStatus(ended.wait_status)};
  if (!output.text.empty() && !output.text.ends_with('\n')) output.text += '\n';
  ASSIGN_OR_RETURN(std::string said, ReadFileToString(errors_path));
  absl::StrAppend(&output.text, said, "exit ", output.status, "\n");
  if (run.keep.has_value()) {
    output.text = KeepScanned(output.text, *run.keep);
  }
  return output;
}

// clang's -Wthread-safety-negative reads `!mutex_` in an annotation through an
// operator! that answers the mutex itself, which absl::Mutex lacks. Nothing
// calls it.
[[maybe_unused]] const absl::Mutex &operator!(const absl::Mutex &mutex);

// Whether crux-llvm came to an end of its proof. If its Z3 dies, of a lack of
// memory say, it exits with 1 as for a goal that is disproved, but gives no
// overall status, or "Unknown.".
bool HasVerdict(std::string_view text) {
  return absl::c_any_of(absl::StrSplit(text, '\n'), [](std::string_view line) {
    return line == "[Crux] Overall status: Valid." ||
           line == "[Crux] Overall status: Invalid.";
  });
}

// What the tries of a run have come to.
class Tries {
 public:
  void SetFirst(absl::StatusOr<CruxOutput> output)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    first_ = {.done = true, .output = std::move(output)};
  }
  void SetSecond(absl::StatusOr<CruxOutput> output)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    second_ = {.done = true, .output = std::move(output)};
  }

  // Whether the first try has ended within `time`.
  bool FirstEndsWithin(absl::Duration time)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    // The caller's timeout: SecondTry says why this is a clock.
    return mutex_.AwaitWithTimeout(absl::Condition(this, &Tries::FirstEnded),
                                   time);
  }
  // Waits until a try has a verdict or both have ended: whether one still runs.
  bool AwaitAnswer() ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    mutex_.Await(absl::Condition(this, &Tries::Answered));
    return !first_.done || !second_.done;
  }

  // The number of the try whose output is the run's, and that output. After
  // the tries have ended.
  std::pair<int, absl::StatusOr<CruxOutput>> Answer()
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(!mutex_) {
    absl::MutexLock lock(mutex_);
    if (!HasAnswered(first_) && HasAnswered(second_)) {
      return {2, second_.output};
    }
    return {1, first_.output};
  }

 private:
  struct Ended {
    bool done = false;
    absl::StatusOr<CruxOutput> output = absl::UnavailableError("it still runs");
  };

  static bool HasAnswered(const Ended &ended) {
    return ended.output.ok() && ended.output->status < kSignalled &&
           HasVerdict(ended.output->text);
  }
  bool FirstEnded() const ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_) {
    return first_.done;
  }
  bool Answered() const ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_) {
    return HasAnswered(first_) || HasAnswered(second_) ||
           (first_.done && second_.done);
  }

  absl::Mutex mutex_;
  Ended first_ ABSL_GUARDED_BY(mutex_);
  Ended second_ ABSL_GUARDED_BY(mutex_);
};

// Runs the first try, and the second beside it if the first has not ended in
// time. The threads have ended when it returns.
absl::Status RunTries(const CruxRun &run, const SecondTry &second,
                      const FileDescriptor &stop, Tries &tries) {
  ASSIGN_OR_RETURN(Try first_try,
                   TryWith(run, second, run.scratch, kFirstOption));
  ASSIGN_OR_RETURN(Try second_try,
                   TryWith(run, second, absl::StrCat(run.scratch, ".second"),
                           kSecondOption));
  ASSIGN_OR_RETURN(Thread first, Thread::Start({.name = "first try"}, [&] {
                     tries.SetFirst(RunTry(run, first_try, &stop));
                   }));
  if (tries.FirstEndsWithin(second.after)) return absl::OkStatus();
  absl::StatusOr<Thread> beside = Thread::Start({.name = "second try"}, [&] {
    tries.SetSecond(RunTry(run, second_try, &stop));
  });
  // Without it the first try may still answer.
  if (!beside.ok()) tries.SetSecond(beside.status());
  if (!tries.AwaitAnswer()) return absl::OkStatus();
  // One has ended, so the other alone reads the signal, and its group is killed
  // when it ends by it (ProgramSetting::cpu_limit).
  return syscalls::kill(syscalls::getpid(), SIGUSR1);
}

// As RunTries, with SIGUSR1 blocked in the meantime, which stops a try.
absl::Status RunTriesWithSignal(const CruxRun &run, const SecondTry &second,
                                Tries &tries) {
  sigset_t stopping;
  sigemptyset(&stopping);
  sigaddset(&stopping, SIGUSR1);
  ASSIGN_OR_RETURN(sigset_t before,
                   syscalls::pthread_sigmask_old(SIG_BLOCK, stopping));
  ASSIGN_OR_RETURN(FileDescriptor stop, syscalls::signalfd(stopping));
  absl::Status ran = RunTries(run, second, stop, tries);
  // A try that ended just before the signal has left it pending: to ignore it
  // drops it (signal(7)).
  RETURN_IF_ERROR(syscalls::sigaction(SIGUSR1, SIG_IGN));
  RETURN_IF_ERROR(syscalls::sigaction(SIGUSR1, SIG_DFL));
  RETURN_IF_ERROR(syscalls::pthread_sigmask(SIG_SETMASK, before));
  return ran;
}

}  // namespace

absl::StatusOr<NamedArguments> ParseCruxArguments(
    std::span<const std::string> args) {
  return ParseNamedArguments(
      args, {"keep", "limit", "measure", "output", "programs", "second_after",
             "seeded_z3", "z3"});
}

absl::StatusOr<CruxRun> CruxRunOf(std::span<const std::string> args) {
  ASSIGN_OR_RETURN(NamedArguments arguments, ParseCruxArguments(args));
  std::string output = arguments.Get("output");
  CruxRun run = {.argv = arguments.rest,
                 .programs = absl::StrSplit(arguments.Get("programs"), ','),
                 .scratch = absl::StrCat(output, ".build")};
  if (run.argv.empty() ||
      !absl::ParseDuration(arguments.Get("limit"), &run.limit)) {
    return InvalidArgumentErrorBuilder()
           << "crux_run needs a program and a --limit";
  }
  if (arguments.named.contains("second_after")) {
    run.second = SecondTry{.seeded_z3 = arguments.Get("seeded_z3"),
                           .z3 = arguments.Get("z3")};
    if (!absl::ParseDuration(arguments.Get("second_after"),
                             &run.second->after)) {
      return InvalidArgumentErrorBuilder()
             << "--second_after is not a duration";
    }
  }
  if (arguments.named.contains("keep")) run.keep = arguments.Get("keep");
  return run;
}

absl::StatusOr<CruxOutput> RunCrux(const CruxRun &run) {
  if (run.limit < absl::ZeroDuration() || run.limit == absl::InfiniteDuration()) {
    return InvalidArgumentErrorBuilder()
           << "--limit must be finite and nonnegative";
  }
  ASSIGN_OR_RETURN(absl::Duration start, Uptime());
  Tries tries;
  if (run.second.has_value()) {
    RETURN_IF_ERROR(RunTriesWithSignal(run, *run.second, tries));
  } else {
    ASSIGN_OR_RETURN(Try only, OnlyTry(run));
    tries.SetFirst(RunTry(run, only, nullptr));
  }
  ASSIGN_OR_RETURN(absl::Duration end, Uptime());
  auto [number, answer] = tries.Answer();
  ASSIGN_OR_RETURN(CruxOutput output, std::move(answer));
  output.measure = Measure(end - start, number);
  return output;
}

}  // namespace bedrock
