# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The C/C++ toolchain, as an extension of this module.

It makes two repositories: @llvm_release, LLVM's release with its sysroot and
the libraries it needs (llvm.bzl), and @llvm_toolchain, the Bazel toolchain
over it.

toolchains_llvm's own `llvm` extension fails in every module but the root one,
so a module that depends on this one could not load a single C++ target. The
repository rule under that extension has no such limit, and this extension
calls it. A module that depends on this one registers the toolchain itself,
first (README.md, "The toolchain").
"""

load("@toolchains_llvm//toolchain:rules.bzl", "llvm_toolchain")
load(":llvm.bzl", "llvm_distribution")

# toolchains_llvm reads these strings in repositories of its own, where the
# name @llvm_release means nothing: str() of a Label is the canonical name.
_TOOLCHAIN_ROOT = str(Label("@llvm_release//:clang")).removesuffix(":clang")
_SYSROOT = str(Label("@llvm_release//sysroot"))

def _toolchain_impl(module_ctx):
    llvm_distribution(
        name = "llvm_release",
        llvm_major_version = "22",
        # patchelf 0.18.0-1.4 of trixie and the libraries it loads,
        # run by its own loader.
        patchelf_debs = {
            "https://snapshot.debian.org/archive/debian-security/20261210T131311Z/pool/updates/main/g/glibc/libc6_2.41-12+deb13u6_amd64.deb": "e9bb3497fa0def62266ef6300d07ce830ef52d52922352723417d3719ef87f0e",
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/g/gcc-14/libgcc-s1_14.2.0-19_amd64.deb": "3c71917b490d1a17aed43196a2787a256ecf060526cdb20216a74bedc061b150",
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/g/gcc-14/libstdc++6_14.2.0-19_amd64.deb": "ab1fa05837aa7a92aae748fd07a18a35f7d18bb4a71c4724fe2bbf0e32089de0",
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/p/patchelf/patchelf_0.18.0-1.4_amd64.deb": "1d39a7973504a4a5eb4101293cca142b83055a5a0f94e1d4286ded2563289b92",
        },
        runtime_debs = {
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/g/gcc-12/libgcc-s1_12.2.0-14+deb12u1_amd64.deb": [
                "3016e62cb4b7cd8038822870601f5ed131befe942774d0f745622cc77d8a88f7",
                "lib/x86_64-linux-gnu",
            ],
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/g/gcc-12/libstdc++6_12.2.0-14+deb12u1_amd64.deb": [
                "5cd3171216d4ab0fc911cfe9c35509bf2dd8f47761c43b7f6a4296701551a24d",
                "usr/lib/x86_64-linux-gnu",
            ],
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/i/icu/libicu72_72.1-3+deb12u1_amd64.deb": [
                "f7f6f99c6d7b025914df2447fc93e11d22c44c0c8bdd8b6f36691c9e7ddcef88",
                "usr/lib/x86_64-linux-gnu",
            ],
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/libx/libxml2/libxml2_2.9.14+dfsg-1.3~deb12u6_amd64.deb": [
                "4460e39dda10a815881374217cde08474747cfa018358cd8612c14b390eff53b",
                "usr/lib/x86_64-linux-gnu",
            ],
            "https://snapshot.debian.org/archive/debian-security/20261006T081244Z/pool/updates/main/x/xz-utils/liblzma5_5.4.1-1+deb12u2_amd64.deb": [
                "3d8c29c8c21ec6007635e1b2591edf98b771c9572a085968f47452b33040f384",
                "lib/x86_64-linux-gnu",
            ],
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/z/zlib/zlib1g_1.2.13.dfsg-1_amd64.deb": [
                "d7dd1d1411fedf27f5e27650a6eff20ef294077b568f4c8c5e51466dc7c08ce4",
                "lib/x86_64-linux-gnu",
            ],
        },
        sha256 = "df0e1ecf16caf3489a272a5eea4eec9b0d82878f6477fa309504f918a0006384",
        strip_prefix = "LLVM-22.1.8-Linux-X64",
        sysroot_debs = {
            "https://snapshot.debian.org/archive/debian-security/20261210T131311Z/pool/updates/main/g/glibc/libc6_2.41-12+deb13u6_amd64.deb": "e9bb3497fa0def62266ef6300d07ce830ef52d52922352723417d3719ef87f0e",
            "https://snapshot.debian.org/archive/debian-security/20261210T131311Z/pool/updates/main/g/glibc/libc6-dev_2.41-12+deb13u6_amd64.deb": "42cd121817d11f30cf61dde1c7697a7e011264f41f349aef184b221e73190dd1",
            # trixie's: bedrock needs UAPI headers of 6.8 or later (STATX_MNT_ID_UNIQUE);
            # bookworm's are 6.1. The UAPI headers do not depend on the libc.
            "https://snapshot.debian.org/archive/debian/20261006T082722Z/pool/main/l/linux/linux-libc-dev_6.12.107-1_all.deb": "dc68dd53c7356598d005866da0d19d7bd33af2a62971aced624cdf04492902b4",
        },
        url = "https://github.com/llvm/llvm-project/releases/download/llvmorg-22.1.8/LLVM-22.1.8-Linux-X64.tar.xz",
    )
    llvm_toolchain(
        name = "llvm_toolchain",
        cxx_standard = {"": "c++20"},
        llvm_version = "22.1.8",
        stdlib = {"": "builtin-libc++"},
        sysroot = {"linux-x86_64": _SYSROOT},
        toolchain_roots = {"": _TOOLCHAIN_ROOT},
    )
    return module_ctx.extension_metadata(reproducible = True)

toolchain = module_extension(
    implementation = _toolchain_impl,
    doc = "Makes @llvm_release and @llvm_toolchain.",
)
