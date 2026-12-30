# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Select the alternate runner for one concrete label during a trial."""

load("@bedrock_guest_trial//:original.bzl", "ORIGINAL_LABEL")
load("@bedrock_guest_trial//:request.bzl", "TRIAL_LABEL")
load("//test/qemu:refusals.bzl", "kernel_refusal")

# Bazel must resolve the request repository even when bedrock is a dependency.
GUEST_TRIAL_REPOSITORY = Label("@bedrock_guest_trial//:request.bzl").repo_name

def guest_trial(name, uml, time_travel, qemu, kernel, variants):
    """Returns the alternate target's name and mode if this call owns the label.

    The override applies only in the root module. Its package retains the
    original macro arguments and declares the alternate in the second Bazel
    invocation. The suffix is private to that invocation.
    """
    if not TRIAL_LABEL or native.package_relative_label(":" + name).repo_name:
        return None
    package = "//%s:" % native.package_name()
    label = package + name
    if uml and TRIAL_LABEL == label + "_uml":
        return struct(
            name = name + "_uml_guest_trial",
            uml = False,
            needs_label = None,
        )
    if not qemu or time_travel:
        return None
    if TRIAL_LABEL == label:
        problem = kernel_refusal(name, kernel, True)
        if problem:
            fail(problem)
        return struct(
            name = name + "_guest_trial",
            uml = True,
            needs_label = label,
        )
    for variant in variants:
        if TRIAL_LABEL == package + variant["name"]:
            problem = kernel_refusal(variant["name"], variant["kernel"], True)
            if problem:
                fail(problem)
    return None

def guest_trial_original(name):
    """Whether this target is the original side of an explicit trial."""
    label = native.package_relative_label(":" + name)
    target = "//%s:%s" % (native.package_name(), name)
    return ORIGINAL_LABEL == target and not label.repo_name
