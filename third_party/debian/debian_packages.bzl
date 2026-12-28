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
        "data": "A depset of the data.tar of each package, and of other tars.",
        "refused": "What cannot be read so, or an empty string.",
        "status": "Whether there is a dpkg_status among the targets.",
    },
)

def _members_info(data = depset(), controls = depset(), status = False, refused = ""):
    return _MembersInfo(
        controls = controls,
        data = data,
        refused = refused,
        status = status,
    )

def _of_genrule(target, ctx):
    # rules_distroless's deb_postfix, which compresses the data anew. Any other
    # genrule makes a tar of its own.
    if [file.basename for file in target.files.to_list()] != ["content.tar.gz"]:
        return _members_info(data = target.files)
    if "--confirmation" in ctx.rule.attr.cmd:
        return _members_info(refused = "%s merges /usr; " % target.label +
                                       "fix: leave mergedusr out of apt.install")
    return _members_info(data = depset(ctx.rule.files.srcs))

def _members_impl(target, ctx):
    kind = ctx.rule.kind
    if kind == "dpkg_status":
        return [_members_info(controls = depset(ctx.rule.files.controls), status = True)]
    if kind == "genrule":
        return [_of_genrule(target, ctx)]
    if kind == "deb_data":
        return [_members_info(data = depset([ctx.rule.file.src]))]
    if kind not in ["alias", "filegroup", "flatten"]:
        return [_members_info(data = target.files)]
    below = []
    for name in ["actual", "srcs", "tars"]:
        value = getattr(ctx.rule.attr, name, None)
        for each in value if type(value) == "list" else [value]:
            if type(each) == "Target":
                # A source file has no aspect.
                below.append(each[_MembersInfo] if _MembersInfo in each else _members_info(data = each.files))
    return [_members_info(
        # The order in which the rules themselves take the files.
        controls = depset(
            transitive = [each.controls for each in below],
            order = "preorder",
        ),
        data = depset(
            transitive = [each.data for each in below],
            order = "preorder",
        ),
        refused = "; ".join([each.refused for each in below if each.refused]),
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
        arguments = [str(len(members.controls.to_list())), controls.path, out.path],
        inputs = [controls],
        outputs = [out],
        mnemonic = "DpkgStatus",
        progress_message = "Listing the packages of %{label}",
    )

def _members_of(ctx):
    packages = ctx.attr.packages
    if _MembersInfo not in packages:
        return _members_info(data = packages.files)
    members = packages[_MembersInfo]
    if members.refused:
        fail(members.refused)
    return members

def _debian_status_impl(ctx):
    members = _members_of(ctx)
    if not members.status:
        fail("%s has no dpkg_status" % ctx.attr.packages.label)
    out = ctx.actions.declare_file(ctx.label.name + ".tar")
    _status(ctx, members, out)
    return [DefaultInfo(files = depset([out]))]

def _debian_files_impl(ctx):
    members = _members_of(ctx)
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
        allow_files = True,
        doc = "A target of a package set of rules_distroless's `apt`, or a " +
              "filegroup or `flatten` of such and other tars, which it takes " +
              "as they are.",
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
