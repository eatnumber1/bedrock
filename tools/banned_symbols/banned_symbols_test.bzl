# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test that a program references no symbol that its project bans."""

load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_test")
load(":linked_objects.bzl", "linked_objects", "unoptimized_binary")

# An instrumented program is not the one that is shipped, and the runtime may
# bring banned names of its own.
_PLAIN_BUILD = select({
    str(Label("//tools/build_settings:%s_build" % build)): [str(Label("@platforms//:incompatible"))]
    for build in ["asan", "coverage", "msan", "tsan", "ubsan"]
} | {"//conditions:default": []})

# The archives of the toolchain that a program may link. Their members are not
# among the linked_objects.
TOOLCHAIN_ARCHIVES = [
    str(Label("@llvm_release//:" + path))
    for path in [
        "lib/clang/23/lib/x86_64-unknown-linux-gnu/libclang_rt.builtins.a",
        "lib/x86_64-unknown-linux-gnu/libc++.a",
        "lib/x86_64-unknown-linux-gnu/libc++abi.a",
        "lib/x86_64-unknown-linux-gnu/libc++experimental.a",
        "lib/x86_64-unknown-linux-gnu/libunwind.a",
    ]
]

_TOOLS = {
    "nm": "llvm-nm",
    "objdump": "llvm-objdump",
    "readobj": "llvm-readobj",
}

# What a test that runs the engine needs.
SYMBOL_TOOLS_DATA = TOOLCHAIN_ARCHIVES + [
    str(Label("@llvm_release//:" + prefix + tool))
    for tool in _TOOLS.values()
    for prefix in ["", "bin/"]
]
SYMBOL_TOOLS_ARGS = [
    "--%s=$(rootpath %s)" % (argument, Label("@llvm_release//:bin/" + tool))
    for argument, tool in _TOOLS.items()
] + [
    "'--archives=" + " ".join([
        "$(rootpath %s)" % archive
        for archive in TOOLCHAIN_ARCHIVES
    ]) + "'",
]

# The list of what waits by the clock.
NO_TIMERS = str(Label("//tools/banned_symbols:no_timers.txt"))

# The list of what sets the handler that `new` calls when no memory is left. Our
# proofs take `new` to end no object, and such a handler may end any.
NO_NEW_HANDLER = str(Label("//tools/banned_symbols:no_new_handler.txt"))

# The list of the C and C++ runtimes that every program links.
USUAL_INPUTS = str(Label("//tools/banned_symbols:usual_inputs.txt"))

def banned_symbols_test(name, binary, deny_list = None, shared_lists = [], **kwargs):
    """Fails if a program or a library that it links references a banned symbol.

    It fails too for a line of the list that allows nothing, or that names no
    input. The list describes a build with -O0: an optimized one folds calls,
    such as printf to puts, and some of its lines would match nothing. The test
    is skipped in the builds with a sanitizer and in that for coverage.

    Args:
        name: the test's name.
        binary: a cc_binary.
        deny_list: the file with the project's list (banned_symbols.h), if it
            has one.
        shared_lists: lists for the programs of any project, such as NO_TIMERS.
            A line of theirs may allow nothing.
        **kwargs: for the cc_test.
    """
    objects = name + "_objects"
    unoptimized = name + "_binary"
    own = [deny_list] if deny_list else []
    linked_objects(
        name = objects,
        testonly = True,
        binaries = [binary],
    )
    unoptimized_binary(
        name = unoptimized,
        testonly = True,
        binary = binary,
    )
    cc_test(
        name = name,
        size = kwargs.pop("size", "small"),
        timeout = kwargs.pop("timeout", "moderate"),
        data = [objects, unoptimized] + own + shared_lists + SYMBOL_TOOLS_DATA,
        args = SYMBOL_TOOLS_ARGS + [
            "--binary=$(rootpath %s)" % unoptimized,
            "--binary_objects=$(rootpath %s)" % objects,
            "'--deny_list=" + " ".join([
                "$(rootpath %s)" % file
                for file in own
            ]) + "'",
            "'--shared_lists=" + " ".join([
                "$(rootpath %s)" % shared
                for shared in shared_lists
            ]) + "'",
        ],
        target_compatible_with = _PLAIN_BUILD,
        deps = [Label("//tools/banned_symbols:banned_symbols_test_lib")],
        **kwargs
    )

def banned_symbols_in_libraries_test(name, libraries, shared_lists, **kwargs):
    """The banned_symbols_test of a program that only links `libraries`.

    It is for a project that ships libraries.

    Args:
        name: the test's name.
        libraries: the cc_library targets.
        shared_lists: as for banned_symbols_test. USUAL_INPUTS is added.
        **kwargs: for the banned_symbols_test.
    """
    cc_binary(
        name = name + "_program",
        testonly = True,
        deps = libraries + [Label("//tools/banned_symbols:empty_main")],
    )
    banned_symbols_test(
        name = name,
        binary = name + "_program",
        shared_lists = shared_lists + [USUAL_INPUTS],
        **kwargs
    )
