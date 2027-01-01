# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test that fails on what the lint found, for any module."""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_CC_COMPATIBLE")

def style_checks_test(
        name,
        findings,
        allowed,
        approved_macros,
        unordered_walk_sites,
        thin_syscall_twin_sites = None,
        unstable_element_directories = None,
        own_findings = False,
        size = "small",
        **kwargs):
    """Fails on a finding that no list allows, and on a line no finding needs.

    The lists are files of the calling module, in any package but its
    root, with the names of those in tools/ here: style_checks_allow.txt,
    approved_macros.txt, thin_syscall_twin_sites.txt, unordered_walk_sites.txt
    and unstable_element_directories.txt. The test finds them by these names.

    Args:
        name: the test's name.
        findings: the `style_findings` of the packages, which
            style_findings_here() (style_checks.bzl) declares in each.
        allowed: the file of the findings that are allowed: file, function and
            check. It may hold comments alone.
        approved_macros: the macros the packages may define, as in
            tools/approved_macros.txt here.
        unordered_walk_sites: the same for the matcher unordered_walk.
        thin_syscall_twin_sites: the same for the matcher thin_syscall_twin,
            which wants a call on a descriptor of the backing filesystem made
            through bedrock/backing_syscalls.h. Without it that check is off:
            for a project that has no backing filesystem.
        unstable_element_directories: the directories where the check
            bedrock-unstable-element leaves all code out, a line `path/` for
            each with the reason in the comment above it.
        own_findings: whether `findings` has those of //bedrock, which the
            check of the matcher thin_syscall_twin's own list reads: true in
            this repository, false in every other module.
        size: the test's size.
        **kwargs: for the cc_test.
    """
    names = Label("//tools:raw_syscalls_names.txt")
    matchers = Label("//tools/style_matchers:matchers")
    config = Label("//tools/style_matchers:clang_tidy_config")
    optional = [
        file
        for file in [thin_syscall_twin_sites, unstable_element_directories]
        if file
    ]
    cc_test(
        name = name,
        size = size,
        args = [
            "$(rootpath %s)" % allowed,
            "$(rootpath %s)" % unordered_walk_sites,
            "$(rootpath %s)" % names,
            "$(rootpaths %s)" % matchers,
            "$(rootpath %s)" % approved_macros,
            "$(rootpath %s)" % config,
        ] + ["$(rootpath %s)" % file for file in optional] + [
            "$(rootpaths %s)" % target
            for target in findings
        ] + (
            [] if thin_syscall_twin_sites else ["--no_thin_syscall_twin_sites"]
        ) + (
            [] if own_findings else ["--gtest_filter=-*.TheTwinMatcher*"]
        ),
        data = [
            allowed,
            unordered_walk_sites,
            names,
            matchers,
            approved_macros,
            config,
        ] + findings + optional,
        target_compatible_with = HOST_ONLY_CC_COMPATIBLE,
        deps = [Label("//tools:style_checks_test_lib")],
        **kwargs
    )
