# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The check that an action which stays root on BuildBuddy gets copies.

There an action as root can change its inputs for every later action
(//tools/own_user:own_user.bzl), unless it runs in a virtual machine.
"""

load("//tools/own_user:own_user.bzl", "OWN_USER")

_UNDER = "run-under"
_ISOLATION = "workload-isolation-type"
_RULE = "docs/rules/process/build-on-buildbuddy.md"

def refused_users(label, tags, exec_properties):
    """What is wrong with the users that the actions of a target run as.

    Args:
      label: the target's.
      tags: the target's. One tagged `manual` is not judged.
      exec_properties: the target's.

    Returns:
      A list of sentences, empty if nothing is wrong.
    """
    if label.repo_name or "manual" in tags:
        return []

    # "test.run-under" is what the test alone asks for.
    groups = [
        name[:-len(_UNDER)]
        for name, value in exec_properties.items()
        if name.split(".")[-1] == _UNDER and value != OWN_USER[_UNDER]
    ]
    return [
        ("%s: sets %s without a virtual machine, so it can change the " +
         "inputs of other actions; fix: take its exec_properties from " +
         "TEST_ROOT (@bedrock//tools/own_user:own_user.bzl); see %s") %
        (label, group + _UNDER, _RULE)
        for group in groups
        if exec_properties.get(group + _ISOLATION) != "firecracker"
    ]
