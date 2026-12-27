#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# guest_run.sh: makes the files of //test/qemu:guest_run_example.
set -e
mkdir /tmp/disk
mount -t ext4 /dev/vda /tmp/disk
sort /in/words/input.txt >/tmp/disk/sorted.txt
mkdir /out/guest_run_example
cp /tmp/disk/sorted.txt /out/guest_run_example/
id -u >/out/guest_run_example/user.txt
