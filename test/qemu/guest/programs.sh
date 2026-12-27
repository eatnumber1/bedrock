#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# programs.sh: a program of guest_initramfs and its links, in the guest's Debian
# root file system, where guest/init installs them (guest/init_programs.h).

expect() {
  want=$1
  shift
  got=$("$@" 2>&1)
  if [ "$got" = "$want" ]; then
    echo "TEST $* PASS"
  else
    echo "TEST $* FAIL (want '$want', got '$got')"
    failed=1
  fi
}

failed=0
expect "hello from greeting" /usr/local/bin/greeting
expect "hello from greet" /usr/local/bin/greet
expect "hello from mount.greeting" /sbin/mount.greeting
exit $failed
