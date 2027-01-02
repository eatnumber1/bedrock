# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The check that a shipped binary links no AGPL, GPL or LGPL code.

A shipped binary is a cc_binary or a cc_shared_library of ours that is not
testonly. The aspect of defs.bzl refuses one that links a target or a file
whose licence is not known, or is one of those three, or that links glibc
statically, which is LGPL. A target or a file of ours has our licence unless the
project declares another. Neither the toolchain nor the sysroot has a
label, so of them only the static glibc is seen.
"""

load(":names_flag.bzl", "is_named")

_RULE = "see docs/rules/licenses/gpl-no-linking.md"

# The start of a label, and the SPDX id of the code there: the repositories that
# russ's projects share. A project names its others (:licenses).
SHARED_LICENSES = {
    "@@abseil-cpp+": "Apache-2.0",
    "@@bedrock+": "PolyForm-Noncommercial-1.0.0",
    "@@fusewire+": "PolyForm-Noncommercial-1.0.0",
    "@@fusewire+//fusewire:linux_uapi_fuse": "BSD-2-Clause",
    "@@fusewire+//kernel/claims": "GPL-2.0-only",
    "@@fusewire+//third_party/linux_uapi": "BSD-2-Clause",
    "@@gloop+": "Apache-2.0",
    "@@googletest+": "BSD-3-Clause",
    "@@protobuf+": "BSD-3-Clause",
    "@@re2+": "BSD-3-Clause",
    "@@simdjson+": "Apache-2.0",
    "@@sqlite3+": "blessing",
    "@@zlib+": "zlib",
}

# The start of a label, and why nothing there is linked.
_EXEMPT = {
    "@@bazel_tools": "Bazel's own configuration of the toolchain",
    "@@platforms": "platforms and constraints",
    "@@rules_cc+": "the rules, and an empty library that is always linked",
}

# What may be linked, beside every BSD licence.
_ALLOWED = [
    "Apache-2.0",
    "Apache-2.0 WITH LLVM-exception",
    "CC0-1.0",
    # The kernel's UAPI headers: the note lets a program include them.
    "GPL-2.0 WITH Linux-syscall-note",
    "ISC",
    # SPDX has no id for the public domain itself.
    "LicenseRef-Public-Domain",
    "MIT",
    "PolyForm-Noncommercial-1.0.0",
    "blessing",  # SQLite's: public domain
    # bzip2's: that of BSD, and a changed version has to say so.
    "bzip2-1.0.6",
    "zlib",
]

_FORBIDDEN = ("AGPL", "GPL", "LGPL")

LinkedLabels = provider(
    "What a target links.",
    fields = {"labels": "a depset of canonical labels, as strings"},
)

# Each attribute of the C++ rules, and of an alias, whose code comes into what
# is linked: libraries, sources and headers. `data` does not.
_ATTRIBUTES = (
    "actual",
    "additional_compiler_inputs",
    "additional_linker_inputs",
    "deps",
    "dynamic_deps",
    "hdrs",
    "implementation_deps",
    "interface_library",
    "link_extra_lib",
    "linkstamp",
    "malloc",
    "objects",
    "pic_objects",
    "pic_static_library",
    "shared_library",
    "srcs",
    "static_library",
    "textual_hdrs",
)

def _linked_labels_impl(target, ctx):
    below = []
    for name in _ATTRIBUTES:
        value = getattr(ctx.rule.attr, name, None)
        for each in value if type(value) == "list" else [value]:
            if type(each) == "Target" and LinkedLabels in each:
                below.append(each[LinkedLabels].labels)

    # A file may have a licence of its own, one of ours too: the kernel's in a
    # project that is not.
    files = [
        str(file.owner)
        for name in _ATTRIBUTES
        for file in getattr(ctx.rule.files, name, [])
        if file.is_source
    ]
    return [LinkedLabels(
        labels = depset([str(target.label)] + files, transitive = below),
    )]

linked_labels = aspect(
    doc = "Finds what a target links, and does not fail.",
    implementation = _linked_labels_impl,
    attr_aspects = list(_ATTRIBUTES),
    provides = [LinkedLabels],
)

Licenses = provider(
    "The licences of what a project links, beside those that bedrock knows.",
    fields = {
        "declared": "a dict from the start of a label to an SPDX id",
        "exempt": "a dict from the start of a label to why it has no code",
    },
)

licenses = rule(
    doc = "The licences that a project declares, for --@bedrock//checks:licenses.",
    implementation = lambda ctx: Licenses(
        declared = ctx.attr.declared,
        exempt = ctx.attr.exempt,
    ),
    attrs = {
        "declared": attr.string_dict(
            doc = "From the start of a canonical label, such as `@@gawk+` " +
                  "or `@@gawk+//:a.h`, to the SPDX id of the code there. " +
                  "The longest that names a label holds.",
        ),
        "exempt": attr.string_dict(
            doc = "From the start of a label to the reason why nothing there " +
                  "is code that is linked.",
        ),
    },
)

def _names(prefix, label):
    """Whether `prefix` names `label`, and not only a longer name's start."""
    if not label.startswith(prefix):
        return False
    rest = label[len(prefix):]
    return not rest or prefix.endswith(("/", ":")) or rest[0] in "/:"

def _longest(prefixes, label):
    """The longest of `prefixes` that names `label`, or an empty string."""
    longest = ""
    for prefix in prefixes:
        if len(prefix) > len(longest) and _names(prefix, label):
            longest = prefix
    return longest

def license_problem(label, declared, exempt):
    """Why `label` may not be linked, or None.

    Args:
      label: a canonical label, as a string.
      declared: as Licenses has it. It wins over `exempt` for one prefix.
      exempt: as Licenses has it.

    Returns:
      The end of a sentence that starts with the label, or None.
    """
    declaration = _longest(declared, label)
    if len(_longest(exempt, label)) > len(declaration):
        return None
    if not declaration:
        if label.startswith("@@//"):
            return None
        return ("whose licence nobody declared; fix: name it in the target " +
                "of --@bedrock//checks:licenses, as `declared` with its " +
                "SPDX id or, if nothing there is linked, as `exempt`")
    spdx = declared[declaration]
    if spdx in _ALLOWED or spdx.startswith("BSD-"):
        return None
    if spdx.startswith(_FORBIDDEN):
        return "which is %s; fix: do without it: nothing admits one" % spdx
    return ("which is %s, and nobody judged that; fix: allow it or refuse " +
            "it in checks/linked_licenses.bzl of bedrock") % spdx

def refused_links(target, ctx, project, not_shipped):
    """What is wrong with what a target of this project links.

    Args:
      target: the target.
      ctx: that of an aspect at the target.
      project: the Licenses of the project.
      not_shipped: the packages and targets that nobody ships.

    Returns:
      A list of sentences, empty if nothing is wrong.
    """
    if (target.label.repo_name or
        ctx.rule.kind not in ("cc_binary", "cc_shared_library") or
        ctx.rule.attr.testonly or "manual" in ctx.rule.attr.tags or
        # A program that the build runs is a target for itself too.
        "-exec" in ctx.bin_dir.path or
        is_named(target.label, not_shipped)):
        return []
    declared = SHARED_LICENSES | project.declared
    exempt = _EXEMPT | project.exempt
    refused = []

    # Once for all that a repository has of one licence.
    said = {}
    for label in sorted(target[LinkedLabels].labels.to_list()):
        problem = license_problem(label, declared, exempt)
        if problem and (label.split("//")[0], problem) not in said:
            said[(label.split("//")[0], problem)] = None
            refused.append("%s links %s, %s" % (target.label, label, problem))
    for action in target.actions:
        if action.mnemonic == "CppLink" and "-static" in action.argv:
            refused.append(
                ("%s links glibc statically, which is LGPL; fix: link it " +
                 "dynamically") % target.label,
            )
            break
    return [
        ("%s. If nobody ships it, make it testonly or name it in .bazelrc " +
         "with --@bedrock//checks:not_shipped; %s") % (each, _RULE)
        for each in refused
    ]
