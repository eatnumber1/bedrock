# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The build without a sanitizer, whatever the invocation.

shared_state_test asks about the source of the program that is shipped. A
sanitizer's build has code of its own that shares things, and MemorySanitizer's
links a C++ library of which there are no facts.
"""

_COPT = "//command_line_option:copt"
_LINKOPT = "//command_line_option:linkopt"
_MALLOC = "//command_line_option:custom_malloc"
_SANITIZER = "//tools/build_settings:sanitizer"
_SETTINGS = [_COPT, _LINKOPT, _MALLOC, _SANITIZER]

def is_of_sanitizer(flag):
    """Whether a flag of the compiler or linker is there for a sanitizer.

    By what it says and not by a list of this repository's: another project's
    .bazelrc adds its own.

    Args:
      flag: the flag.
    """
    return (flag.startswith(("-fsanitize", "-fno-sanitize")) or
            (flag.startswith("-D") and flag.endswith("_SANITIZER")))

def _plain_impl(settings, _attr):
    if not settings[_SANITIZER]:
        return {name: settings[name] for name in _SETTINGS}
    return {
        _COPT: [f for f in settings[_COPT] if not is_of_sanitizer(f)],
        _LINKOPT: [f for f in settings[_LINKOPT] if not is_of_sanitizer(f)],
        # MemorySanitizer's C++ library comes by this flag.
        _MALLOC: None,
        _SANITIZER: "",
    }

plain_build = transition(
    implementation = _plain_impl,
    inputs = _SETTINGS,
    outputs = _SETTINGS,
)
