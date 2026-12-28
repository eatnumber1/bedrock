# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The tests of //checks:host_programs.bzl."""

load("//checks:host_programs.bzl", "HostPrograms", "host_programs", "refused_host_programs")

def _host_programs_found_impl(ctx):
    target = ctx.attr.target
    programs = target[HostPrograms]
    found = programs.found + [
        "%s: %s" % (each.label, "; ".join(each.found))
        for each in programs.elsewhere.to_list()
    ]
    if found != ctx.attr.finds:
        fail("%s: found %s, expected %s" %
             (target.label, found, ctx.attr.finds))

    # The aspect would refuse a target that is not manual, unless it is allowed.
    refused = refused_host_programs(target.label, [], programs, ctx.attr.allowed)
    if len(refused) != ctx.attr.refused:
        fail("%s: refused for %s, expected %d" %
             (target.label, refused, ctx.attr.refused))
    if refused_host_programs(target.label, ["manual"], programs, []):
        fail("%s: refused though it is manual" % target.label)
    return []

host_programs_found = rule(
    doc = "Builds only if the check finds `finds` in `target`, and refuses " +
          "it for `refused` things.",
    implementation = _host_programs_found_impl,
    attrs = {
        "allowed": attr.string_list(),
        "finds": attr.string_list(),
        "refused": attr.int(mandatory = True),
        "target": attr.label(mandatory = True, aspects = [host_programs]),
    },
)

def _runs_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".txt")
    ctx.actions.run(outputs = [out], executable = ctx.attr.program)
    return [DefaultInfo(files = depset([out]))]

runs = rule(
    implementation = _runs_impl,
    attrs = {"program": attr.string(mandatory = True)},
)

def _writes_script_impl(ctx):
    script = ctx.actions.declare_file(ctx.label.name + ".sh")
    ctx.actions.write(script, "#" + "!/bin/sh\ntrue\n", is_executable = True)
    return [DefaultInfo(executable = script)]

writes_script = rule(implementation = _writes_script_impl, executable = True)
