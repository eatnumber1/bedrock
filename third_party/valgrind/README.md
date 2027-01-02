# Valgrind

callgrind, a tool of Valgrind's, counts the instructions of a program. An
`instruction_counts_test` (`bedrock/testonly/instruction_counts_test.bzl`) runs
its program under it. lackey, another, writes down each load and store, for a
`shared_memory_test` (`bedrock/testonly/shared_memory_test.bzl`). No program that ships has any of it: a target that names
it is `testonly`.

## The pin

`MODULE.bazel` has Debian's package 3.27.1-0.2 for amd64 by its sha256, from the
snapshot of the day on which it came. `valgrind.bzl` unpacks it. The 3.24.0 of
Debian 13 does not know every system call that dircachefs makes, such as
`open_tree`, and ends the program there.

A newer one, or a newer compiler, may move every number. That commit writes the
files again.

## lackey is built here

lackey traces a whole program, with a system call for each access, and it can't
be told to begin later. In a User-Mode Linux guest one test took minutes to come
to the two requests that it is about. So
`0001-lackey-switch-the-trace.patch` lets the program switch the trace on and
off (`bedrock/testonly/trace_accesses.h`).

It is one file of valgrind's source, linked with the libraries that the package
has for tools. `valgrind.bzl` refuses a source of another version than the
package's, so move both pins together.

## Why the numbers are the same on every machine

glibc chooses its `memcpy` and the like by what `cpuid` says. Under Valgrind
that is one made-up CPU on every host that has AVX2. The test looks at it first,
and fails on a host without. Valgrind also places the memory of the program, the
same each time.

dircachefs, where this comes from, had equal numbers on six models of AMD and
Intel CPUs (2026-12-22).

## Licence

Valgrind is GPL-3.0-or-later, and so is our patch of lackey. Its programs are
processes of their own, and nothing of ours is linked with them. `callgrind.h` and `valgrind.h`, which the tests
include, each have a BSD-style licence of their own.
