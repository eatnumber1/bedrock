# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""A flag that names packages and targets, one to a line of a .bazelrc."""

Names = provider(
    "What a flag of the command line names.",
    fields = {"names": "a list of packages and targets"},
)

names_flag = rule(
    doc = "A flag of the command line, which may be given many times.",
    implementation = lambda ctx: Names(
        names = ctx.build_setting_value,
    ),
    build_setting = config.string_list(flag = True, repeatable = True),
)

def is_named(label, names):
    """Whether one of `names` is the target `label` or a package it is in.

    Args:
      label: the target's.
      names: such as `//tools`, `//tools/...`, `//tools:a` and `@@gawk+//:a`,
        and `@@apt+trixie_*` for every repository whose name starts so: an
        extension may make hundreds.

    Returns:
      Whether it is.
    """
    name = str(label).removeprefix("@@//")
    package = name.rsplit(":", 1)[0]
    if not name.startswith("@@"):
        name = "//" + name
        package = "//" + package
    if name in names or package in names:
        return True
    for each in names:
        if each.endswith("/...") and (package + "/").startswith(
            each.removesuffix("..."),
        ):
            return True
        if each.startswith("@@") and each.endswith("*") and name.startswith(
            each.removesuffix("*"),
        ):
            return True
    return False
