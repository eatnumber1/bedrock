# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What rules_distroless makes of a set of packages, without the machine's shell.

    debian_files(name = "files", packages = "@SET//:flat")
    debian_status(name = "status", packages = "@SET//:dpkg_status")

Its own `:flat` and `:dpkg_status` run scripts of bash, and the data of each
package comes from a genrule. An aspect sees what those rules read, the members
of each .deb, so none of them runs.
"""

_TAR = "@tar.bzl//tar/toolchain:type"

_MembersInfo = provider(
    "The members of some packages' .deb files.",
    fields = {
        "controls": "A depset of the control.tar of each package that is named.",
        "data": "A depset of the data.tar of each package.",
        "status": "Whether there is a dpkg_status among the targets.",
    },
)

def _members_impl(target, ctx):
    kind = ctx.rule.kind
    if kind == "dpkg_status":
        return [_MembersInfo(
            controls = depset(ctx.rule.files.controls),
            data = depset(),
            status = True,
        )]
    if kind == "genrule":
        # Of `mergedusr`, whose genrule renames files.
        if "--confirmation" in ctx.rule.attr.cmd:
            fail("%s merges /usr, which debian_files does not; " % target.label +
                 "fix: leave mergedusr out of apt.install")
        return [_MembersInfo(
            controls = depset(),
            data = depset(ctx.rule.files.srcs),
            status = False,
        )]
    if kind == "deb_data":
        return [_MembersInfo(
            controls = depset(),
            data = depset([ctx.rule.file.src]),
            status = False,
        )]
    below = []
    for name in ["actual", "srcs", "tars"]:
        value = getattr(ctx.rule.attr, name, None)
        for each in value if type(value) == "list" else [value]:
            if type(each) == "Target" and _MembersInfo in each:
                below.append(each[_MembersInfo])
    return [_MembersInfo(
        # The order in which the rules themselves take the files.
        controls = depset(
            transitive = [each.controls for each in below],
            order = "preorder",
        ),
        data = depset(
            transitive = [each.data for each in below],
            order = "preorder",
        ),
        status = any([each.status for each in below]),
    )]

_members = aspect(
    implementation = _members_impl,
    attr_aspects = ["actual", "srcs", "tars"],
)

def _join(ctx, tars, out):
    """Writes the entries of `tars`, compressed or not, to the tar `out`."""
    arguments = ctx.actions.args()
    arguments.add_all(["--format", "gnutar", "--create", "--file", out])

    # bsdtar takes the entries of the archive whose name follows an @.
    arguments.add_all(tars, format_each = "@%s")
    ctx.actions.run(
        executable = ctx.toolchains[_TAR].tarinfo.binary,
        arguments = [arguments],
        inputs = tars,
        outputs = [out],
        toolchain = _TAR,
        mnemonic = "DebianJoin",
        progress_message = "Joining the packages of %{label}",
    )

def _status(ctx, members, out):
    controls = ctx.actions.declare_file(ctx.label.name + ".controls.tar")
    _join(ctx, members.controls, controls)
    ctx.actions.run(
        executable = ctx.executable._dpkg_status,
        arguments = [controls.path, out.path],
        inputs = [controls],
        outputs = [out],
        mnemonic = "DpkgStatus",
        progress_message = "Listing the packages of %{label}",
    )

def _debian_status_impl(ctx):
    members = ctx.attr.packages[_MembersInfo]
    if not members.status:
        fail("%s has no dpkg_status" % ctx.attr.packages.label)
    out = ctx.actions.declare_file(ctx.label.name + ".tar")
    _status(ctx, members, out)
    return [DefaultInfo(files = depset([out]))]

def _debian_files_impl(ctx):
    members = ctx.attr.packages[_MembersInfo]
    if not members.data:
        fail("%s has no packages" % ctx.attr.packages.label)
    tars = [members.data]
    if members.status:
        status = ctx.actions.declare_file(ctx.label.name + ".status.tar")
        _status(ctx, members, status)
        tars = [depset([status])] + tars
    out = ctx.actions.declare_file(ctx.label.name + ".tar")
    _join(ctx, depset(transitive = tars, order = "preorder"), out)
    return [DefaultInfo(files = depset([out]))]

_ATTRS = {
    "packages": attr.label(
        mandatory = True,
        aspects = [_members],
        doc = "A target of a package set of rules_distroless's `apt`.",
    ),
    "_dpkg_status": attr.label(
        default = "//third_party/debian:dpkg_status",
        executable = True,
        cfg = "exec",
    ),
}

debian_files = rule(
    implementation = _debian_files_impl,
    attrs = _ATTRS,
    toolchains = [_TAR],
    doc = "One tar of the files of all packages, with /var/lib/dpkg/status. " +
          "Where two have a path, both are in it, the later one last.",
)

debian_status = rule(
    implementation = _debian_status_impl,
    attrs = _ATTRS,
    toolchains = [_TAR],
    doc = "A tar with /var/lib/dpkg/status of the packages alone.",
)
