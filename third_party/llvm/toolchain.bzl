# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The C/C++ toolchain, as an extension of this module.

It makes @llvm_release, LLVM's release with its sysroot and the libraries it
needs (llvm.bzl), @llvm_toolchain, the Bazel toolchain over it, and
@sink_addresses, a pass of our own (sink_addresses.bzl).

toolchains_llvm's own `llvm` extension fails in every module but the root one,
so a module that depends on this one could not load a single C++ target. The
repository rule under that extension has no such limit, and _llvm_toolchain is
that rule but for the compiler, which is the launcher (launcher.h). A module
that depends on this one registers the toolchain itself, first (README.md, "The
toolchain").
"""

load("@toolchains_llvm//toolchain/internal:configure.bzl", "llvm_config_impl")
load("@toolchains_llvm//toolchain/internal:repo.bzl", "llvm_config_attrs")
load(":launched_archive.bzl", "copy_program")
load(":llvm.bzl", "llvm_distribution", "plugin_api_includes")
load(":sink_addresses.bzl", "sink_addresses_plugin")

# toolchains_llvm reads these strings in repositories of its own, where the
# name @llvm_release means nothing: str() of a Label is the canonical name.
_TOOLCHAIN_ROOT = str(Label("@llvm_release//:clang")).removesuffix(":clang")
_SYSROOT = str(Label("@llvm_release//sysroot"))

# What toolchains_llvm runs for each compile and link: a bash script, which this
# replaces under its name.
_WRAPPER = "bin/cc_wrapper.sh"

_LLVM_MAJOR_VERSION = "23"

def _llvm_toolchain_impl(rctx):
    llvm_config_impl(rctx)
    if not rctx.path(_WRAPPER).exists:
        fail("toolchains_llvm made no " + _WRAPPER)
    rctx.delete(_WRAPPER)
    copy_program(rctx, Label("@llvm_release//:bin/launcher"), _WRAPPER)
    return rctx.repo_metadata(reproducible = True)

_llvm_toolchain = repository_rule(
    implementation = _llvm_toolchain_impl,
    attrs = llvm_config_attrs,
    doc = "toolchains_llvm's `toolchain`, with the launcher for its compiler.",
)

def _toolchain_impl(module_ctx):
    llvm_distribution(
        name = "llvm_release",
        llvm_major_version = _LLVM_MAJOR_VERSION,
        # Of the version of libstdc++6 below.
        plugin_api_debs = {
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/g/gcc-14/libstdc++-14-dev_14.2.0-19_amd64.deb": "4b962fac5f1af0bd8b1b3f97e0f47b9d8e9a79e88802143f00ebfbd78ad87a7b",
        },
        # libstdc++ 14 and libgmp are for z3 and crux-llvm (launched_archive.bzl).
        runtime_debs = {
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/g/gcc-14/libgcc-s1_14.2.0-19_amd64.deb": [
                "3c71917b490d1a17aed43196a2787a256ecf060526cdb20216a74bedc061b150",
                "usr/lib/x86_64-linux-gnu",
            ],
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/g/gcc-14/libstdc++6_14.2.0-19_amd64.deb": [
                "ab1fa05837aa7a92aae748fd07a18a35f7d18bb4a71c4724fe2bbf0e32089de0",
                "usr/lib/x86_64-linux-gnu",
            ],
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/g/gmp/libgmp10_6.3.0+dfsg-3_amd64.deb": [
                "d0d0265eb01770f17afd0f7c8c0622f80479dcfbbe13653a0debeec61464e622",
                "usr/lib/x86_64-linux-gnu",
            ],
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/z/zlib/zlib1g_1.3.dfsg+really1.3.1-1+b1_amd64.deb": [
                "015be740d6236ad114582dea500c1d907f29e16d6db00566ca32fb68d71ac90d",
                "usr/lib/x86_64-linux-gnu",
            ],
        },
        sha256 = "086f7f95f2273575072ad9adaabb5336eaa81ea3a9636543c08ef956de4e3d9e",
        strip_prefix = "LLVM-23.1.8-Linux-X64",
        sysroot_debs = {
            "https://snapshot.debian.org/archive/debian-security/20261210T131311Z/pool/updates/main/g/glibc/libc6_2.41-12+deb13u6_amd64.deb": "e9bb3497fa0def62266ef6300d07ce830ef52d52922352723417d3719ef87f0e",
            "https://snapshot.debian.org/archive/debian-security/20261210T131311Z/pool/updates/main/g/glibc/libc6-dev_2.41-12+deb13u6_amd64.deb": "42cd121817d11f30cf61dde1c7697a7e011264f41f349aef184b221e73190dd1",
            # trixie's: bedrock needs UAPI headers of 6.8 or later (STATX_MNT_ID_UNIQUE);
            # bookworm's are 6.1. The UAPI headers do not depend on the libc.
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/l/linux/linux-libc-dev_6.12.107-1_all.deb": "dc68dd53c7356598d005866da0d19d7bd33af2a62971aced624cdf04492902b4",
        },
        url = "https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.8/LLVM-23.1.8-Linux-X64.tar.xz",
    )
    sink_addresses_plugin(
        name = "sink_addresses",
        includes = plugin_api_includes(_LLVM_MAJOR_VERSION),
    )
    _llvm_toolchain(
        name = "llvm_toolchain",
        cxx_standard = {"": "c++20"},
        extra_enabled_features = [Label("//third_party/llvm/features:quiet_lto_backend")],
        extra_known_features = [
            Label("//third_party/llvm/features:omit_frame_pointer"),
            Label("//third_party/llvm/features:sink_addresses"),
        ],
        llvm_versions = {"": "23.1.8"},
        stdlib = {"": "builtin-libc++"},
        sysroot = {"linux-x86_64": _SYSROOT},
        toolchain_roots = {"": _TOOLCHAIN_ROOT},
    )
    return module_ctx.extension_metadata(reproducible = True)

toolchain = module_extension(
    implementation = _toolchain_impl,
    doc = "Makes @llvm_release, @llvm_toolchain and @sink_addresses.",
)
