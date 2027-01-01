# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The stand-ins of a `proof` (proved_test.bzl), and what it rests on."""

def _name(label):
    # Without the @@ of the main repository.
    return str(label).removeprefix("@@") if not label.repo_name else str(label)

def claim(name, of):
    """A part of a guarantee that a proof over the kernel's source carries.

    `name` is the claim's, and `of` the repository that proves it. This build
    does not see whether it does, and the list says so: a test of that
    repository compares the names.
    """
    return struct(
        says = "claim %s of %s, which this build does not see" % (name, of),
        test = None,
    )

def fact(test, no_proof):
    """A part that `test` shows on real kernels, which is no proof.

    `no_proof` is the proof that was tried, and why it can't be.
    """
    if not no_proof:
        fail("%s: fix: say which proof was tried and why it can't be" % test)
    return struct(says = None, no_proof = no_proof, test = test)

def owed(why):
    """A part that nothing carries yet: `why` says what would."""
    return struct(says = "owed: %s" % why, test = None)

def stand_in(library, proved_by = None, trusted = None, parts = None):
    """What `proof` has in place of functions of ours, made of their guarantees.

    `library` has a StandInFor of each (guaranteed.h), and `proved_by` is the
    test that proves the same Guarantee of the real function. Nothing checks
    that it does: LIBRARY_guarantees_test (guarantees.bzl) does so of each. A
    guarantee is of the answer alone: that the real function changes nothing
    else is assumed.
    `trusted` is the reason where there is no such proof.
    `parts` is for code that is not ours: for each part of what its guarantee
    says, a `claim`, a `fact` or `owed`. A proof comes before a test.
    """
    if len([why for why in [proved_by, trusted, parts] if why]) != 1:
        fail("%s: a stand-in has its proof, a reason to trust it, or parts" %
             library)
    return struct(
        library = library,
        proved_by = proved_by,
        trusted = trusted,
        parts = parts,
    )

RestsOnInfo = provider(
    doc = "What a proof has in place of real code.",
    fields = {"lines": "list of string, those of the file"},
)

def _list_impl(ctx):
    lines = [
        "%s %s" % (_name(library.label), line)
        for library, why in ctx.attr.why.items()
        for line in why.split("\n")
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
                  "that it may, a line for each part.",
        ),
    },
)

def rests_on(name, stand_ins, stubs, visibility = None):
    """NAME.txt: what a proof has in place of real code, and what carries it.

    `stand_ins` are of `stand_in`, and `stubs` the labels of the other ones.
    """
    why = {stub: "is not proved" for stub in stubs}
    proofs = {}
    for one in stand_ins:
        if one.proved_by:
            proof = native.package_relative_label(one.proved_by)
            proofs[proof] = True
            why[one.library] = "is proved by %s" % _name(proof)
        elif one.trusted:
            why[one.library] = "is trusted: %s" % one.trusted
        else:
            lines = []
            for part, by in one.parts.items():
                says = by.says
                if by.test:
                    test = native.package_relative_label(by.test)
                    proofs[test] = True
                    says = "fact %s, no proof: %s" % (_name(test), by.no_proof)
                lines.append("%s: %s" % (part, says))
            why[one.library] = "\n".join(lines)
    _list(
        name = name,
        visibility = visibility,
        proofs = proofs.keys(),
        why = why,
    )
