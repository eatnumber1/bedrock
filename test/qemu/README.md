# The guest tests

Each test boots a Linux guest of its own, in QEMU or as User-Mode Linux, and runs
a GoogleTest binary, a script or a program in it. The
[README](../../README.md) of the repository shows how to write one.

The reference is still in dircachefs:
[test/qemu/README.md](https://github.com/eatnumber1/dircachefs/blob/main/test/qemu/README.md).
A comment here that names a section of README.md means that file, unless the
section is below. The rest moves here when dircachefs changes over to this
repository.

What tests a file system, such as the third-party suites and the injection of
faults, is in [fsgauntlet](https://github.com/eatnumber1/fsgauntlet).

## The runner

`//test/qemu:run_qemu` boots a guest and prints its verdict. The rules
`qemu_test`, `qemu_cc_test` and `guest_run` call it; its options come before the
kernel:

```text
run_qemu [OPTION...] --unit KERNEL INITRAMFS [DISK...]
run_qemu [OPTION...] KERNEL INITRAMFS SCRIPT [DISK...]
```

With `--unit` the guest runs `/test/run` and the run passes if the last
`DCFS-TEST-EXIT=` line says `rc=0`. Without it the guest runs the guest script
SCRIPT and has to print `ALL-TESTS-PASSED`.

It uses no program of the host. The rules pass QEMU, its firmware and the mkfs
tools as options. `$DCFS_HOST_TOOLS` names a file in the directory of the other
commands (`//test/qemu:host_tools`), and `$DCFS_PRESSURE_PROBE` the program that
holds the time limits and reads the host's load (`//test/qemu:pressure_probe`).

### Its options

- `--qemu`, `--qboot`: QEMU and its firmware; always needed.
- `--mke2fs`, `--mke2fs-conf`, `--mkfs-xfs`, `--mkfs-btrfs`: what formats the
  disks.
- `--mem MIB`, `--cpus N`: the guest's memory and vCPUs. `$DCFS_MEM` overrides the
  first, to measure what a test needs.
- `--modules`, `--scripts`: archives that are appended to INITRAMFS, in the order
  given.
- `--cmdline WORDS`: more words for the kernel's command line.
- `--expected-skips=A,B`: the checks that the guest may skip. A run that would pass
  fails if the guest skipped others, or fewer.
- `--rootfs IMAGE`: a root file system, as one more disk.
- `--out-disk IMAGE`: a raw image that the caller made, as one more disk. A guest
  whose script succeeds writes a tar of `/out` to it.
- `--systemd-image IMAGE`, `--qemu-img PROGRAM`: boots a Debian cloud image with
  systemd as PID 1, on an overlay, so that IMAGE is not written.
  `guest/init` installs a unit there that runs the test, and starts systemd. A
  cut boot runs it again on what the first one wrote.
- `--ram-disks ARCHIVE`: the disks are in the guest's memory. The guest makes them,
  with the mkfs tools in ARCHIVE. `DCFS_RAM_DISKS=0` in the environment ignores the
  option.
- `--boots N`: N boots over the same disks, each with a verdict.
- `--power-cut SCENARIO,...`: two boots for each scenario over the same disks. QEMU
  is killed as soon as the first one prints `DCFS-POWER-CUT-NOW`; the second gives
  the verdict.
- `--kill-on MARKER`: kills QEMU when the guest prints MARKER.
- `--expect-kernel-failure SCRIPT`, or `unit` for a test program: the guest is to
  reproduce a kernel bug, so the kernel's own report of it is no failure.
- `--flight-check PROGRAM`: `PROGRAM --qemu-args DIR` prints more arguments for
  QEMU, and `PROGRAM --check DIR` judges what the guest left in DIR.
- `--keep-disks DIR`, `--log-name NAME`: where the disk images and the log go.
- `--cov-llvm-profdata`, `--cov-llvm-cov`, `--cov-collect`,
  `--cov-object`: what makes an lcov file of the guest's profiles
  ([coverage.bzl](coverage.bzl)).

`TIMEOUT` in the environment is the limit in seconds; without it, Bazel's limit less
a margin is. The boots of one run share it. `DCFS_BLOCK_SIZE` is the block size of
the virtio-blk disks, `DCFS_FORCE_TCG=1` does without KVM, and
`DCFS_PIN_NON_SMT=1` keeps QEMU to one logical CPU per core.

### Its disks

A DISK is `<device>:<fstype>:<size>[:<mkfs options>]`, such as `vdb:ext4:256M`. The
fourth field is for ext4 alone.

- `vd<letter>` is a virtio-blk disk. A letter that is left out gets a small blank
  disk, so that the kernel gives the others the names asked for.
- `sd<letter>` is a SCSI disk, which the guest finds as
  `/dev/dcfs-scsi/sd<letter>`. All of them share one controller, and so one of the
  machine's few virtio-mmio slots.

### What it reports

- `HANG-SUSPECTED` instead of `FAIL`: the time limit ended a guest that had printed
  no failure.
- `load-starved`: the run waited for a CPU of the host for 20% of its time or more.
- The `COST` and `COST-DAEMON` lines: what the guest used. These and the line above
  decide nothing.

### Expected numbers

A guest under virtual time counts the same in every boot. `uml_expect` of
`qemu_test` and `qemu_cc_test` names a file of such counts, and `uml_runner` holds the
first boot to it (`--expect FILE --build NAME`). A row is
`<set> | <step> | <metric> | <value>`, and there are three sets:

- `plain`: exact. What the guest's `TT-LOG` lines say, and the number and bytes of
  each disk's requests of each kind.
- `cost`: exact. The counts of the daemon's `COST-DAEMON` line, so a guest without a
  daemon cannot have such a file.
- `max`: upper bounds of a disk's requests and their bytes.

The plain build alone is held to them. The sanitizer and coverage builds pass with
any rows. A run that measures something else fails and prints the rows to put into the
file.

## The machine

The guest is QEMU's `microvm` with a direct kernel boot. It has no PCI, so its disks
are virtio-mmio devices.

- The firmware is qboot, which enters the kernel at its PVH entry point.
  `bios-microvm.bin` does not work: it needs an option ROM to hand the kernel over,
  and the option ROMs are off.
- `rtc=on`: without the clock device the kernel's reads of the wall clock spin for
  about 5 s of the boot.
- `acpi=off`: QEMU then names the virtio-mmio devices on the kernel's command line,
  which `CONFIG_VIRTIO_MMIO_CMDLINE_DEVICES` reads. It leaves the kernel nothing to
  enumerate.
