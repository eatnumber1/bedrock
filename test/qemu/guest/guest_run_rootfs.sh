#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# guest_run_rootfs.sh: makes the file of //test/qemu:guest_run_rootfs_example,
# with a program that only the Debian root file system has.
set -e
perl -ne 'print scalar reverse' /in/input.txt >/out/guest_run_rootfs_example.txt
