# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The test that a program references no symbol that its project bans."""

load("@rules_cc//cc:defs.bzl", "cc_test")
load(":linked_objects.bzl", "linked_objects", "unoptimized_binary")

# An instrumented program is not the one that is shipped, and the runtime may
# bring banned names of its own.
_PLAIN_BUILD = select({
    str(Label("//tools/build_settings:%s_build" % build)): ["@platforms//:incompatible"]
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
    "NM": "llvm-nm",
    "OBJDUMP": "llvm-objdump",
    "READOBJ": "llvm-readobj",
}

# What a test that runs the engine needs.
SYMBOL_TOOLS_DATA = TOOLCHAIN_ARCHIVES + [
    str(Label("@llvm_release//:" + prefix + tool))
    for tool in _TOOLS.values()
    for prefix in ["", "bin/"]
]
SYMBOL_TOOLS_ENV = {
    variable: "$(rootpath %s)" % Label("@llvm_release//:bin/" + tool)
    for variable, tool in _TOOLS.items()
} | {
    "ARCHIVES": " ".join([
        "$(rootpath %s)" % archive
        for archive in TOOLCHAIN_ARCHIVES
    ]),
}

def banned_symbols_test(name, binary, deny_list, **kwargs):
    """Fails if a program or a library that it links references a banned symbol.

    It fails too for a line of the list that allows nothing, or that names no
    input. The list describes a build with -O0: an optimized one folds calls,
    such as printf to puts, and some of its lines would match nothing. The test
    is skipped in the builds with a sanitizer and in that for coverage.

    Args:
        name: the test's name.
        binary: a cc_binary.
        deny_list: the file with the list (banned_symbols.h).
        **kwargs: for the cc_test.
    """
    objects = name + "_objects"
    unoptimized = name + "_binary"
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
        data = [deny_list, objects, unoptimized] + SYMBOL_TOOLS_DATA,
        env = SYMBOL_TOOLS_ENV | {
            "BINARY": "$(rootpath %s)" % unoptimized,
            "BINARY_OBJECTS": "$(rootpath %s)" % objects,
            "DENY_LIST": "$(rootpath %s)" % deny_list,
        },
        target_compatible_with = _PLAIN_BUILD,
        deps = [Label("//tools/banned_symbols:banned_symbols_test_lib")],
        **kwargs
    )
