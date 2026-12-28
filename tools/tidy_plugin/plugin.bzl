# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""How a plugin of a program of the pinned LLVM is compiled."""

# As the release's programs are built: with GCC's C++ library, C++17 and
# without RTTI (llvm.org/docs/CodingStandards.html).
PLUGIN_COPTS = [
    # :plugin_api has every directory, in the order it needs, and clang would
    # drop from that order those it adds itself.
    "-nostdinc",
    "-std=c++17",
    "-fno-rtti",
    "-fPIC",
    # A plugin is found by the constructor of a global.
    "-Wno-global-constructors",
]
