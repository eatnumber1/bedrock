# The C and C++ toolchain

LLVM's own release (clang, lld, libc++, clang-tidy, the sanitizers) with a
Debian sysroot and the libraries that its programs load, as Bazel repositories.
No build takes a compiler or a library of the machine.

## What it is

- `toolchain.bzl` has the pins, and makes `@llvm_release` and `@llvm_toolchain`.
- `llvm.bzl` lays the release out as `toolchains_llvm` wants it. `extract.py`
  unpacks the archives and leaves out what no build here runs.
- `launcher.cc` starts each program of the release with the pinned loader and
  libraries.
- `sink_addresses.bzl` compiles [a pass of ours](/tools/sink_addresses/README.md)
  that clang and lld load if the feature `sink_addresses` is on.
- `features` has what a build can turn on, such as that.
- `launched_archive.bzl` does the same for another archive of programs, such as
  z3 and crux-llvm, whose pins are in [MODULE.bazel](/MODULE.bazel).

## Pin

- LLVM 23.1.8, `LLVM-23.1.8-Linux-X64.tar.xz` of the release `llvmorg-23.1.8` of
  `github.com/llvm/llvm-project`.
- Debian packages of `snapshot.debian.org`: the libc, its headers and the kernel
  headers for the sysroot, and libgcc, libstdc++, libgmp and zlib for the
  programs.

`toolchain.bzl` has the URL and the sha256 of each, and Bazel refuses a file
with another one.

## Updating the pin

1. In `toolchain.bzl`, change the URL, `strip_prefix`, `llvm_versions` and, for
   a new major version, `_LLVM_MAJOR_VERSION`. Change the source of
   `@libcxx_source` in [MODULE.bazel](/MODULE.bazel) to the same release.
2. Take the sha256 that the release page gives for the file. Compare it with the
   `sha256sum` of a download.
3. For a package, take the newest snapshot that has it, and the SHA256 of its
   entry in the `Packages` file there. The headers of libstdc++ and
   `libstdc++6` are one version.
4. Run `bazel test //...`: `extract_test` holds what `extract.py` leaves out
   against what `toolchains_llvm` refers to.
