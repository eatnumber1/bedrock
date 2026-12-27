#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# The program of this module and its link, in the guest.
for program in whoami me; do
  if [ "$(/bin/$program)" != "uid 0" ]; then # helper-name-ok: both are in the image
    echo "TEST $program FAIL"
    exit 1
  fi
  echo "TEST $program PASS"
done
