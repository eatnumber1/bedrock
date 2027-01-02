# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""deb_package: a Debian package (deb(5)) of files that Bazel builds.

    load("@bedrock//tools/deb:deb.bzl", "deb_package")

    deb_package(
        name = "tool",
        package = "tool",
        version = "1.0",
        architecture = "amd64",
        maintainer = "Some Body <somebody@example.com>",
        description = "one line\\n\\nAnd then as many as it takes.",
        depends = ["libc6 (>= 2.38)"],
        programs = {"//tool": "/usr/bin/tool"},
        files = {"tool.conf": "/etc/tool.conf"},
        conffiles = ["/etc/tool.conf"],
        postinst = "postinst.sh",
    )

makes tool.deb. No Debian tool runs: deb_main.cc writes it. Everything in it is
root's and has one fixed time, so the same inputs give the same bytes.
"""

_SCRIPTS = ["preinst", "postinst", "prerm", "postrm"]

# source: deb-control(5), "Required", and a description, without which apt
# warns.
_NEEDED = ["Package", "Version", "Architecture", "Maintainer", "Description"]

# What is shipped is optimized, whatever else the same command builds.
_optimized = transition(
    implementation = lambda _settings, _attr: {
        "//command_line_option:compilation_mode": "opt",
    },
    inputs = [],
    outputs = ["//command_line_option:compilation_mode"],
)

def _deb_package_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".deb")
    inputs = []
    arguments = ctx.actions.args()
    arguments.add(out)

    fields = [
        ("Package", ctx.attr.package),
        ("Version", ctx.attr.version),
        ("Architecture", ctx.attr.architecture),
        ("Maintainer", ctx.attr.maintainer),
        ("Section", ctx.attr.section),
        ("Priority", "optional"),
        ("Homepage", ctx.attr.homepage),
        ("Depends", ", ".join(ctx.attr.depends)),
        ("Description", ctx.attr.description),
    ]
    for name, value in fields:
        if name in _NEEDED and not value:
            fail("%s has an empty %s; fix: give it a text" % (ctx.label, name))
        if value:
            arguments.add_all(["--field", name, value])

    for mode, files in [("0755", ctx.attr.programs), ("0644", ctx.attr.files)]:
        for target, path in files.items():
            file = target[DefaultInfo].files.to_list()
            if len(file) != 1:
                fail("%s is %d files; fix: name a target of one" %
                     (target.label, len(file)))
            arguments.add_all(["--file", path, mode, file[0]])
            inputs.extend(file)

    for name in _SCRIPTS:
        script = getattr(ctx.file, name)
        if script:
            arguments.add_all(["--script", name, script])
            inputs.append(script)
    arguments.add_all(ctx.attr.conffiles, before_each = "--conffile")

    ctx.actions.run(
        executable = ctx.executable._deb,
        arguments = [arguments],
        inputs = inputs,
        outputs = [out],
        mnemonic = "DebPackage",
        progress_message = "Packing %{label}",
    )
    return [DefaultInfo(files = depset([out]))]

deb_package = rule(
    implementation = _deb_package_impl,
    cfg = _optimized,
    attrs = {
        "architecture": attr.string(
            mandatory = True,
            doc = "Debian's name of the processor, or all.",
        ),
        "conffiles": attr.string_list(
            doc = "The paths of those files that the administrator may change.",
        ),
        "depends": attr.string_list(
            doc = "What has to be installed, each as in deb-control(5).",
        ),
        "description": attr.string(
            mandatory = True,
            doc = "A line, and then any text, with empty lines as they are.",
        ),
        "files": attr.label_keyed_string_dict(
            allow_files = True,
            doc = "Each file and where it goes, with the mode 0644. A path " +
                  "has 99 characters at most, which is what fits in the tar.",
        ),
        "homepage": attr.string(),
        "maintainer": attr.string(
            mandatory = True,
            doc = "A name, and an address of mail in angle brackets.",
        ),
        "package": attr.string(
            mandatory = True,
            doc = "The name that dpkg knows it by.",
        ),
        "programs": attr.label_keyed_string_dict(
            allow_files = True,
            doc = "As `files`, with the mode 0755.",
        ),
        "section": attr.string(
            default = "misc",
            doc = "One of the sections of Debian's policy, 2.4.",
        ),
        "version": attr.string(mandatory = True),
        "_deb": attr.label(
            default = "//tools/deb",
            executable = True,
            cfg = "exec",
        ),
    } | {
        name: attr.label(
            allow_single_file = True,
            doc = "The maintainer script: deb-%s(5)." % name,
        )
        for name in _SCRIPTS
    },
    doc = "Makes NAME.deb, always with -c opt.",
)
