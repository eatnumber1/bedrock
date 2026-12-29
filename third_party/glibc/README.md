# Debian's glibc, each version

`@glibc_builds//:NAME`, which the module `test/every_glibc` uses, is the
`libc.so.6` of Debian's package `libc6` for x86-64, from snapshot.debian.org and
pinned by the sha256 in `builds.bzl`. The proofs of
[machine code](/bedrock/machine_code/README.md) read them. Nothing runs them.

russ, on 2026-12-28: "we should prove all the glibc versions in Debian and
nothing else."

There is one for each version of glibc that Debian has packaged, from 2.38 on,
the oldest that dcfs runs with: Debian's last package of that version, as of
2026-12-29. 2.41, of Debian 13, is not here, as it is the toolchain's own
(`@llvm_release//:lib/libc.so.6`), which is proved with all other tests.

## Adding one

<https://snapshot.debian.org/package/glibc/> has the versions. The time of the
snapshot, the version and the sha256 of the `.deb` go into `_PACKAGES`. Then run
`bazel test //...` in `test/every_glibc`.
