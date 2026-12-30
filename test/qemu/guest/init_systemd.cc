// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest/init_systemd.h"

#include <cerrno>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_join.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/testonly/files.h"
#include "test/qemu/environment.h"
#include "test/qemu/guest/init_programs.h"
#include "test/qemu/guest/init_report.h"
#include "test/qemu/guest/init_tools.h"
#include "test/qemu/guest/mem_sampler.h"

namespace dcfs {
namespace {

constexpr std::string_view kUnits = "/etc/systemd/system";
constexpr std::string_view kInstalled = "/etc/dcfs-test-installed";

// The output is a tty, and no person reads it: no pager and no colors.
constexpr std::string_view kUnit = R"([Unit]
Description=guest test (%s)
After=multi-user.target

[Service]
Type=oneshot
ExecStart=%s/%s %s
Environment=SYSTEMD_PAGER=cat SYSTEMD_COLORS=0
StandardInput=null
StandardOutput=tty
StandardError=tty
TTYPath=/dev/console
TimeoutStartSec=infinity

[Install]
WantedBy=multi-user.target
)";

// A service that hangs while it stops must not hold a reboot for the default 90
// seconds: a daemon's stop is its unmount.
constexpr std::string_view kManager = R"([Manager]
DefaultTimeoutStopSec=15s
ShowStatus=no
)";

// The journal is kept across a reboot, and takes every line of a burst.
constexpr std::string_view kJournal = R"([Journal]
Storage=persistent
RateLimitIntervalSec=0
)";

constexpr std::string_view kMasked[] = {
    "serial-getty@.service",
    "getty@.service",
    "console-getty.service",
    "container-getty@.service",
    "systemd-networkd.service",
    "systemd-networkd-wait-online.service",
    "systemd-networkd.socket",
    "systemd-resolved.service",
    "systemd-timesyncd.service",
    "apt-daily.timer",
    "apt-daily-upgrade.timer",
    "apt-daily.service",
    "apt-daily-upgrade.service",
    "e2scrub_all.timer",
    "e2scrub_reap.service",
    "fstrim.timer",
    "man-db.timer",
    "dpkg-db-backup.timer",
    "systemd-firstboot.service",
    "unattended-upgrades.service",
    "apt-listchanges.timer",
    "apt-listchanges.service",
};

absl::Status WriteIn(const std::string &directory, std::string_view name,
                     std::string_view text) {
  RETURN_IF_ERROR(MakeDirectories(directory));
  return WriteStringToFile(absl::StrCat(directory, "/", name), text);
}

// Runs the test and gives the report of the guest: the exit status of the test.
absl::StatusOr<int> RunReported(InitTools &tools,
                                const std::vector<std::string> &arguments,
                                std::string_view memory_line) {
  if (arguments.empty()) {
    return InvalidArgumentErrorBuilder() << "no test to run";
  }
  const std::string &test = arguments.front();
  // Counted from where guest/init began, whose sampler ended with its root.
  absl::StatusOr<std::string> base = ReadFileToString(kSystemdReclaimBase);
  LogIfFailed(base, "the counters of reclaim at the boot");
  std::string reclaim_base(
      absl::StripAsciiWhitespace(base.ok() ? *base : "0 0"));
  tools.Export("RECLAIM_BASE", reclaim_base);
  std::vector<std::string> names = {"0"};
  names.insert(names.end(), arguments.begin() + 1, arguments.end());
  ASSIGN_OR_RETURN(
      MemorySampler sampler,
      MemorySampler::Start(tools, memory_line, /*slow=*/false, names));

  GuestTimes before = ReadGuestTimes("/proc");
  int status = absl::StartsWith(test, "/")
                   ? tools.Run({test})
                   : tools.Run({"/bin/sh", absl::StrCat("/tests/", test)});

  Say(GuestTimesLine(before, ReadGuestTimes("/proc"), /*time_travel=*/false));

  for (const std::string &line :
       MemoryLines(tools, sampler.LastLine(), reclaim_base)) {
    Say(line);
  }
  SayKernelFailures(tools);
  return status;
}

}  // namespace

absl::Status InstallSystemdTest(const std::string &root,
                                const std::vector<std::string> &arguments) {
  std::string units = absl::StrCat(root, kUnits);
  RETURN_IF_ERROR(
      WriteIn(units, "dcfs-test.service",
              absl::StrFormat(kUnit, arguments.front(), kInstalledPrograms,
                              kInitInImage, absl::StrJoin(arguments, " "))));
  std::string wants = absl::StrCat(units, "/multi-user.target.wants");
  RETURN_IF_ERROR(MakeDirectories(wants));
  RETURN_IF_ERROR(ReplaceLink("../dcfs-test.service",
                              absl::StrCat(wants, "/dcfs-test.service")));
  RETURN_IF_ERROR(WriteIn(absl::StrCat(root, "/etc/systemd/system.conf.d"),
                          "dcfs-test.conf", kManager));
  RETURN_IF_ERROR(WriteIn(absl::StrCat(root, "/etc/systemd/journald.conf.d"),
                          "dcfs-test.conf", kJournal));
  RETURN_IF_ERROR(MakeDirectories(absl::StrCat(root, "/var/log/journal")));
  for (std::string_view unit : kMasked) {
    RETURN_IF_ERROR(ReplaceLink("/dev/null", absl::StrCat(units, "/", unit)));
  }
  // The image wants a getty on tty1, which would only fail on the mask.
  RETURN_IF_ERROR(OkIfErrno(
      BackingUnlinkat(
          DirFd::kCwd,
          absl::StrCat(units, "/getty.target.wants/getty@tty1.service"), 0),
      ENOENT));

  std::string installed = absl::StrCat(root, kInstalled);
  if (BackingFstatat(DirFd::kCwd, installed).ok()) return absl::OkStatus();
  RETURN_IF_ERROR(WriteStringToFile(absl::StrCat(root, "/etc/machine-id"),
                                    "5e1f0a6f4a7c4b0d9f2b6f9d3c1a8e07\n"));
  RETURN_IF_ERROR(WriteStringToFile(absl::StrCat(root, "/etc/fstab"), ""));
  return WriteStringToFile(installed, "");
}

absl::Status RunUnderSystemd(const std::vector<std::string> &arguments,
                             Environment environment, std::string_view programs,
                             std::string_view memory_line) {
  InitTools tools(std::string(programs), std::move(environment));
  absl::StatusOr<int> status = RunReported(tools, arguments, memory_line);
  // The runner says of a verdict that is not there that the guest died.
  if (!status.ok()) Say(absl::StrFormat("init: %v", status.status()));
  Say(status.ok() && *status == 0 ? "ALL-TESTS-PASSED" : "TEST-FAILED");
  // Every unit stops before the machine restarts, which is long after the
  // console has sent the verdict. By its name: a test can put a systemctl of
  // its own first in PATH, which cuts the power instead.
  if (tools.Run({"/usr/bin/env", "systemctl", "--no-block", "reboot"}) != 0) {
    return InternalErrorBuilder() << "systemctl reboot failed";
  }
  return absl::OkStatus();
}

}  // namespace dcfs
