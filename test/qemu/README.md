# The guest tests

Each test boots a Linux guest of its own, in QEMU or as User-Mode Linux, and runs
a GoogleTest binary, a script or a program in it. The
[README](../../README.md) of the repository shows how to write one.

The reference is still in dircachefs:
[test/qemu/README.md](https://github.com/eatnumber1/dircachefs/blob/main/test/qemu/README.md).
A comment here that names a section of README.md means that file. It moves here when
dircachefs changes over to this repository.

What tests a file system, such as the third-party suites and the injection of
faults, is in [fsgauntlet](https://github.com/eatnumber1/fsgauntlet).
