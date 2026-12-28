# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The check that a target which asks BuildBuddy for CPUs gets them.

BuildBuddy sizes a task by its own guess and passes over `EstimatedCPU`, unless
the target also asks for `EstimatedComputeUnits`. A test that asked for 16 CPUs
alone got 3.
"""

_CPUS = "EstimatedCPU"
_UNITS = "EstimatedComputeUnits"
_RULE = "docs/rules/process/build-on-buildbuddy.md"

def refused_cpus(label, tags, exec_properties):
    """What is wrong with the CPUs that a target asks for.

    Args:
      label: the target's.
      tags: the target's. One tagged `manual` is not judged.
      exec_properties: the target's.

    Returns:
      A list of sentences, empty if nothing is wrong.
    """
    if label.repo_name or "manual" in tags:
        return []

    # "test.EstimatedCPU" is what the test alone asks for.
    groups = [
        name[:-len(_CPUS)]
        for name in exec_properties
        if name.split(".")[-1] == _CPUS
    ]
    return [
        ("%s: asks for %s and not for %s, so BuildBuddy sizes it by a guess; " +
         "fix: take its exec_properties from remote_cpus " +
         "(@bedrock//tools:remote_cpus.bzl); see %s") %
        (label, group + _CPUS, group + _UNITS, _RULE)
        for group in groups
        if group + _UNITS not in exec_properties
    ]
