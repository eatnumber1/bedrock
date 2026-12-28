#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# ram_disks.sh: the checks of qemu_test's ram_disks (guest/ram_disks_test.cc).
# As a member of the cgroup whose use is the cost of the test.
exec cost_exec ram_disks_checks
