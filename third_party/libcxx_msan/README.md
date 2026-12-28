# libc++ and libc++abi built with MemorySanitizer

MemorySanitizer reports a read of memory nothing initialised, and it can only
know what instrumented code initialised: the C++ library has to be built with
`-fsanitize=memory` too, or every `std::string` it fills would read as
uninitialised. This directory builds libc++ and libc++abi that way, for
`--config=msan` only (`.bazelrc`, `build:msan`).

## What it is

- The source is `@libcxx_source`, of the llvm-project release that the
  toolchain's own release is built from (`MODULE.bazel`; move the two
  together), so the instrumented library is the same version as the headers
  every target compiles against. `libcxx_source.bzl` keeps the directories of
  the libraries and deletes the rest.
- `libcxx.BUILD` is its build file: `c++_msan` (libcxx/src, with the shared
  headers of libc/ that `charconv.cpp` includes) and `c++abi_msan`
  (libcxxabi/src). They compile against the toolchain's own libc++ headers, so
  `__config_site` and the ABI settings are the release's, not a second set.
- libunwind stays the release's static library, uninstrumented: it writes only
  the unwinder's own state.
- `msan_stdlib` is what `--custom_malloc` (set by `build:msan`) adds to every
  `cc_binary`. Its `-nostdlib++` keeps the toolchain's libc++ out of the link,
  so the binary has one libc++, the instrumented one; its `data` carries
  `llvm-symbolizer` to the tests' runfiles for the reports.

libc++ is built with the tree's `-fno-exceptions`; libc++abi is built with
`-fexceptions`, which it needs. Both are incompatible outside `--config=msan`.

## Using it from another module

Copy the lines `build:msan` and `test:msan` of `.bazelrc`, with
`@bedrock//third_party/libcxx_msan:msan_stdlib` and
`@bedrock//tools/build_settings:sanitizer` as the labels.
The module also needs `build --dynamic_mode=off`: a shared library is linked
without `msan_stdlib`, so it would bring the toolchain's own libc++ back.
