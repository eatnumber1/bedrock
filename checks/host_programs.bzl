# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The check that no build step or test uses a program of its machine.

The aspect of defs.bzl refuses a target that uses such a program, or that
depends on a target of another repository that does, unless the project allows
it (:host_programs_allowed). It does not see what a target tagged `manual` does or
a toolchain, nor what a step's own program runs or loads.
"""

HostPrograms = provider(
    "What of a target uses a program of the host.",
    fields = {
        "found": "a list of sentences, empty if nothing does",
        "elsewhere": "a depset of structs with a `label`, its `found` and " +
                     "whether it `repacks` a Debian package: what the target " +
                     "depends on in other repositories",
    },
)

# What files are called that a program of the host would have to run. A script
# with another name is not seen: a rule can't read a file.
_SCRIPTS = ("bash", "pl", "py", "sh")

# Packs the scripts that a guest of guest_run runs. It only reads them,
# and the shell that runs them is the guest's.
_GUEST_SCRIPTS = Label("//test/qemu:make_scripts_archive")

def _packed_for_a_guest(ctx):
    """The names of the attributes whose scripts no program of the host runs."""
    program = getattr(ctx.rule.attr, "program", None)
    if (ctx.rule.kind == "run_program" and type(program) == "Target" and
        program.label == _GUEST_SCRIPTS):
        return ["srcs"]
    return []

def _run_by_actions(target):
    found = []
    for action in target.actions:
        # A path of the host, or a name that is looked up on its PATH.
        argv = action.argv
        if argv and (argv[0].startswith("/") or "/" not in argv[0]):
            found.append("%s runs %s of the host" % (action.mnemonic, argv[0]))
    return found

def _found(target, ctx):
    kind = ctx.rule.kind
    if kind == "genrule":
        return ["a genrule runs its command in the host's shell"]

    # Another module may hold a script that nothing here runs, so there only
    # what its steps run counts.
    if target.label.repo_name:
        return _run_by_actions(target)
    if kind.startswith(("sh_", "py_")):
        return ["a %s runs in the host's shell or python" % kind]
    found = []
    for name in dir(ctx.rule.files):
        if name in _packed_for_a_guest(ctx):
            continue
        for file in getattr(ctx.rule.files, name):
            # Not Bazel's own, with which it starts a test.
            if (file.is_source and not file.owner.repo_name and
                file.extension in _SCRIPTS):
                found.append("%s is a script" % file.basename)
    found.extend(_run_by_actions(target))
    for action in target.actions:
        # A script that the rule writes, such as a test's.
        content = action.content
        if content and content.startswith("#!"):
            found.append("%s is a script for %s" % (
                action.outputs.to_list()[0].basename,
                content.split("\n")[0][2:].strip(),
            ))
    return found

def _repacks(target, ctx):
    """Whether it is the genrule of rules_distroless that repacks a package."""
    return (ctx.rule.kind == "genrule" and
            [file.basename for file in target.files.to_list()] ==
            ["content.tar.gz"])

def _dependencies(ctx):
    """The `elsewhere` of each target that this one depends on."""
    below = []
    for name in dir(ctx.rule.attr):
        # It is the test that this check finds what `target` uses.
        if ctx.rule.kind == "host_programs_found" and name == "target":
            continue
        value = getattr(ctx.rule.attr, name)
        if type(value) == "dict":
            value = value.keys() + value.values()
        for each in value if type(value) == "list" else [value]:
            if type(each) == "Target" and HostPrograms in each:
                elsewhere = each[HostPrograms].elsewhere

                # third_party/debian/debian_packages.bzl: it takes
                # what these genrules read, not what they make, so they never
                # run. It takes any other tar as it is made.
                if ctx.rule.kind == "debian_files" and name == "packages":
                    elsewhere = depset([
                        step
                        for step in elsewhere.to_list()
                        if not step.repacks
                    ])
                below.append(elsewhere)
    return below

def _host_programs_impl(target, ctx):
    found = _found(target, ctx)
    here = []
    if found and target.label.repo_name:
        here = [struct(
            found = tuple(found),
            label = target.label,
            repacks = _repacks(target, ctx),
        )]
    return [HostPrograms(
        found = found,
        elsewhere = depset(
            here,
            transitive = _dependencies(ctx),
        ),
    )]

host_programs = aspect(
    doc = "Finds what a target uses of the host, and does not fail.",
    implementation = _host_programs_impl,
    # Without it, an aspect stops at a file that a genrule makes.
    apply_to_generating_rules = True,
    attr_aspects = ["*"],
    provides = [HostPrograms],
)

HostProgramsAllowed = provider(
    "What may use a program of the host.",
    fields = {"names": "a list of packages and targets"},
)

host_programs_allowed = rule(
    doc = "A flag of the command line, which may be given many times.",
    implementation = lambda ctx: HostProgramsAllowed(
        names = ctx.build_setting_value,
    ),
    build_setting = config.string_list(flag = True, repeatable = True),
)

def _is_allowed(label, allowed):
    """Whether an entry names the target `label`, or the package it is in."""
    name = str(label).removeprefix("@@//")
    package = name.rsplit(":", 1)[0]
    if not name.startswith("@@"):
        name = "//" + name
        package = "//" + package
    return name in allowed or package in allowed

def refused_host_programs(label, tags, programs, allowed):
    """What is wrong with a target of this project.

    Args:
      label: the target's.
      tags: the target's. A step of a target tagged `manual` is not judged, and
        what it depends on is judged where another target needs it.
      programs: the target's HostPrograms.
      allowed: packages and targets that may use a program of the host, as
        `//tools`, `//tools:a` and `@@gawk+//:config_h`.

    Returns:
      A list of sentences, empty if nothing is wrong.
    """
    if label.repo_name or "manual" in tags or _is_allowed(label, allowed):
        return []
    refused = []
    if programs.found:
        refused.append(
            ("%s: %s; fix: run a pinned program or one of ours with " +
             "ctx.actions.run or run_binary of bazel_skylib") %
            (label, "; ".join(programs.found)),
        )
    for each in programs.elsewhere.to_list():
        if not _is_allowed(each.label, allowed):
            refused.append(
                ("%s depends on %s: %s; fix: change it in its repository or " +
                 "do without it") %
                (label, each.label, "; ".join(each.found)),
            )
    return [
        each + "; see docs/rules/process/no-host-programs.md"
        for each in refused
    ]
