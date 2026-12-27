# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The features of a program that a build step runs."""

# Linked with all it needs, so that it takes no loader and no C library of the
# machine. Not under a sanitizer, whose runtime cannot be linked so.
STATIC_PROGRAM = select({
    str(Label("//tools/build_settings:%s_build" % sanitizer)): []
    for sanitizer in ["asan", "ubsan", "msan", "tsan"]
} | {
    "//conditions:default": ["fully_static_link"],
})
