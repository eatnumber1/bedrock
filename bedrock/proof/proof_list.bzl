# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""What is proven of each function of the libraries of a package.

bedrock/equivalence/README.md says what the lines of a list mean ("What is
proven of a library").
"""

load("//bedrock/equivalence:equivalence.bzl", "library_proofs", "library_proofs_test")
load("//tools:style_checks.bzl", "StyleInfo", "style_aspect", "style_builds_of")
load("//tools/build_settings:host_only.bzl", "HOST_ONLY_COMPATIBLE")

def _functions_impl(ctx):
    return [DefaultInfo(files = ctx.attr.library[StyleInfo].functions)]

# The LIBRARY_functions.txt of the lint, which makes the same one.
_functions = rule(
    implementation = _functions_impl,
    attrs = {
        "library": attr.label(aspects = [style_aspect], mandatory = True),
        "tidy": attr.string(default = "yes", values = ["yes", "custom"]),
    },
)

def libraries_of(rules):
    """{LIBRARY: TARGET}: whose functions the list of each library has.

    `rules` is what native.existing_rules() gives. A library that no plain build
    has is read through the shadow that style_findings_here() made of it.
    Without one TARGET is None.
    """
    libraries = {}
    for name, rule in rules.items():
        if rule["kind"] != "cc_library" or rule.get("testonly"):
            continue
        constraint = rule.get("target_compatible_with")
        if not constraint or "" in style_builds_of(str(constraint)):
            libraries[name] = name
        else:
            shadow = name + "_style_shadow"
            libraries[name] = shadow if shadow in rules else None
    return libraries

def _inputs(name, library, rules):
    """The functions and the guarantees of `library`, for library_proofs."""
    _functions(
        name = name + "_functions",
        testonly = True,
        library = ":" + library,
        target_compatible_with = HOST_ONLY_COMPATIBLE,
    )
    guarantees = name + "_guarantees"
    return {
        "crux": ":" + guarantees if guarantees + "_crux" in rules else None,
        "functions": ":" + name + "_functions",
        "reports": [
            ":%s_test_report.txt" % guarantees,
        ] if guarantees + "_test_report" in rules else [],
    }

def proof_list(library):
    """LIBRARY_proofs_report.txt: what is proven of each function of `library`.

    It is a cc_library above, and if it guarantees something, so is its
    guarantees_here().
    """
    library_proofs(
        library + "_proofs",
        **_inputs(library, library, native.existing_rules())
    )

def proof_list_here():
    """LIBRARY_proofs_test for each cc_library above that is not testonly.

    It passes if proofs/LIBRARY.txt has the functions of the library that are
    not proven, and no others. Without that file all have to be.

    Put it last in a BUILD file, below guarantees_here() and
    style_findings_here(): it reads the targets so far.
    Each of bedrock with a library has it (the check proof_lists_last).
    """
    rules = native.existing_rules()
    libraries = libraries_of(rules)
    files = native.glob(["proofs/*.txt"], allow_empty = True)
    for file in files:
        if file.removeprefix("proofs/").removesuffix(".txt") not in libraries:
            fail("%s: no such library is above; fix: delete it" % file)
    for name, library in libraries.items():
        if not library:
            fail(("%s: no plain build has it; fix: call " +
                  "style_findings_here() above") % name)
        library_proofs_test(
            name + "_proofs_test",
            left = "proofs/%s.txt" % name,
            **_inputs(name, library, rules)
        )
