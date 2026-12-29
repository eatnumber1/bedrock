# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The stand-ins of a `proof` (proved_test.bzl), and what it rests on."""

def _name(label):
    # Without the @@ of the main repository.
    return str(label).removeprefix("@@") if not label.repo_name else str(label)

def stand_in(library, symbol, proved_by = None, trusted = None):
    """A stub of `proof` for a function of ours, made from what it promises.

    `library` defines the function again, as any answer that its promise allows:
    a C++ predicate, which the test `proved_by` proves of the real function.
    Nothing here compares the two: that both use one predicate is for a reviewer
    to see. A promise is of the answer alone: that the real function changes
    nothing else is assumed. `trusted` is the reason where there is no such
    proof. `symbol` is the function's.
    """
    if bool(proved_by) == bool(trusted):
        fail("%s: a stand-in has either its proof or a reason to trust it" %
             library)
    return struct(
        library = library,
        symbol = symbol,
        proved_by = proved_by,
        trusted = trusted,
    )

RestsOnInfo = provider(
    doc = "What a proof has in place of real code.",
    fields = {"lines": "list of string, those of the file"},
)

def _list_impl(ctx):
    lines = [
        "%s %s" % (_name(library.label), why)
        for library, why in ctx.attr.why.items()
    ]
    out = ctx.actions.declare_file(ctx.label.name + ".txt")
    ctx.actions.write(out, "".join([line + "\n" for line in lines]))
    return [DefaultInfo(files = depset([out])), RestsOnInfo(lines = lines)]

_list = rule(
    implementation = _list_impl,
    attrs = {
        "proofs": attr.label_list(doc = "So that each is there."),
        "why": attr.label_keyed_string_dict(
            doc = "Each library that stands in for real code, and what says " +
                  "that it may.",
        ),
    },
)

def rests_on(name, stand_ins, stubs):
    """NAME.txt: a line for each library that a proof has in place of real code.

    `stand_ins` are of `stand_in`, and `stubs` the labels of the other ones.
    """
    why = {stub: "is not proved" for stub in stubs}
    proofs = {}
    for one in stand_ins:
        if one.proved_by:
            proof = native.package_relative_label(one.proved_by)
            proofs[proof] = True
            why[one.library] = "is proved by %s" % _name(proof)
        else:
            why[one.library] = "is trusted: %s" % one.trusted
    _list(name = name, proofs = proofs.keys(), why = why)
