# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The features of the toolchain that a release has on, for any program.

One list for a project's release and for the tests that count the instructions
of one: bedrock's released_test, `qemu_cc_test(optimized = True)`, and the
project's own rule that builds its release.
"""

RELEASE_FEATURES = ["omit_frame_pointer", "sink_addresses"]
