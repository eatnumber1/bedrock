# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""How an action asks BuildBuddy for a machine that lets it have a namespace.

BuildBuddy runs an action in a container unless it asks for a virtual machine.
About 1 container in 200 refuses every user namespace for as long as it lives
(6 of 1,400, 2026-12-28: unshare(CLONE_NEWUSER) fails with EPERM). Which ones is
chance: the machine that had made one gave others that allow it, and nothing
that a program can read there tells them apart. BuildBuddy does not run a
refused action again. A virtual machine has a kernel of its own, and allowed it
in 60 of 60.

It costs time: the actions that unpack a kernel took twice as long (a .config
35 s and not 16, a kernel 125 s and not 67). So only the actions that make a
user namespace ask for it.

BuildBuddy gives a container no network, and a virtual machine one that reaches
the internet, unless it is told not to. What a build fetches, Bazel fetches, and
checks the hash of it.
"""

# A virtual machine has little disk unless it is asked for more: 20 GB hold the
# source of a kernel and its build.
USER_NAMESPACE = {
    "EstimatedFreeDiskBytes": "20GB",
    "network": "off",
    "workload-isolation-type": "firecracker",
}

# The same for the run of a test, and not for the build of it.
TEST_USER_NAMESPACE = {
    "test." + name: value
    for name, value in USER_NAMESPACE.items()
}
