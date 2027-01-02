# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The features of the toolchain that a release has on, for any program.

One list for a project's release and for the tests that count the instructions
of one: bedrock's released_test, `qemu_cc_test(optimized = True)`, and the
project's own rule that builds its release.
"""

# Not here: LLVM's -enable-partial-inlining. It has an open wrong-code bug (LLVM
# issue 256374), and gave released dcfs no gain in time worth it (2027-01-02).
RELEASE_FEATURES = ["omit_frame_pointer", "sink_addresses"]
