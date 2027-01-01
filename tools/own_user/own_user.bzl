# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Why no action on BuildBuddy can change an input, and how a test stays root.

A machine of BuildBuddy keeps the files of past actions, and gives an action
hard links to them. An action runs as root unless it asks for another user, so
one that writes over its input changes what every later action on that machine
reads, and the keys of those say that they read the right bytes.

One ordinary user for all actions is not enough. What an action writes goes into
the same store with its owner, if it is executable: of 8,000 writes to an input
that an action of the same user had made, 11 were let through (2027-01-01). So
OWN_USER gives each action a user of its own. Its number is a checksum of the
command line, so an action has the same one each time, and two given actions
have the same by a chance of 1 in 1.9 million. Of 16,000 writes none was let
through. It is below 2^21, which is what the header of a tar file holds.

Two actions with the same number that run at once do not meet: each has a
container with files and processes of its own. The number counts only for an
input that another action made. One that writes over such an input is let
through if it has the number of the action that made it.

The other properties that BuildBuddy has for this do not do it: its machines
refuse `overlayfs-workspace`, and with `enable-vfs` an action still read what
another had changed.

What of the machine OWN_USER runs is in the image that :platform names.
"""

# BuildBuddy puts this before the command of an action. It starts as root and
# ends as the command, so a signal reaches that. The directories are root's in a
# virtual machine, and no other action has them. Root's home stays root's.
OWN_USER = {
    "run-under": "/bin/sh -c '" +
                 "u=$(printf %s \"$*\" | cksum); " +
                 "u=$((${u%% *} % 1900000 + 100000)); " +
                 "find . -type d -exec chown $u:$u {} +; " +
                 "HOME=/tmp exec setpriv " +
                 "--reuid=$u --regid=$u --clear-groups -- \"$@\"" +
                 "' own_user",
}

# The exec_properties of a test that has to be root. In a virtual machine the
# inputs are copies. //checks:own_user.bzl refuses root without one. A virtual
# machine has the network unless told otherwise, and a container has not.
TEST_ROOT = {
    "test.network": "off",
    "test.run-under": "",
    "test.workload-isolation-type": "firecracker",
}
