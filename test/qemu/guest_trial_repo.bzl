# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The single comparison requested by the guest_trial command."""

def _guest_trial_repo(ctx):
    ctx.file("BUILD.bazel", "")
    ctx.file("request.bzl", 'TRIAL_LABEL = ""\n')
    ctx.file("original.bzl", 'ORIGINAL_LABEL = ""\n')
    return ctx.repo_metadata(reproducible = True)

guest_trial_repo = repository_rule(implementation = _guest_trial_repo)
