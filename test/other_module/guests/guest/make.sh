#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# make.sh: makes //guests:made.txt, with a program of this module by its link.
set -e
cat /in/question >/out/made.txt
/bin/me >>/out/made.txt
