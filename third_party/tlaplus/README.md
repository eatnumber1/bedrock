# TLA+ tools

[TLC](https://github.com/tlaplus/tlaplus) checks a TLA+ model: it goes through
every order of the model's steps. It is a Java program in one jar, and runs on a
pinned JDK, never on the machine's. [formal](/formal/README.md) has bedrock's
models.

## What it is

- `tlc.bzl` has the rule `tlc_test`. A build action (mnemonic `Tlc`) runs TLC on
  copies of the model's files and keeps its output and exit status. The test
  reads them. It passes if TLC found no error and left no state unchecked, or if
  it found exactly what `expect_violation` or `expect_deadlock` says. The other
  attributes are described there.
- `model.bzl` has `changed_model` and `broken_model`: the same with some text of
  the configuration replaced, to try another case, or to show that the model
  finds a mistake.
- Each `tlc_test` names a resource class (`TLC_CLASSES` in `tlc.bzl`), which
  sets the workers, the heap, and what Bazel reserves for the action.
- `run/TlcRun.java` is the action's program. It stops a TLC that takes longer
  than the test's `timeout`, and fails, so that Bazel keeps nothing, when TLC
  did not end by itself. A model runs again only when it, its configuration,
  TLC, the JDK, this program or the class below changes.
- `tools/tlc_test_main.cc` is the program of every `tlc_test`, and
  `tools/tlc_test_runner.h` its verdict.
- `patches/tlc2/util/StatePoolWriter.java` is a class of TLC 1.7.4 with one
  defect mended. A queue of more than 8192 states goes to disk by a thread that,
  in 1.7.4, ends for good if it is woken with nothing to write, which
  `Object.wait` allows at any time. The next worker that needs the disk then
  waits for it for ever ([TLC's issue
  1403](https://github.com/tlaplus/tlaplus/issues/1403), mended on its main
  branch only). Delete it with the first stable release that has the mend.

`--nocache_test_results` repeats only the verdict.
`--modify_execution_info=Tlc=+no-cache` runs TLC again.

## Pins

All are declared in [MODULE.bazel](/MODULE.bazel).

- **tla2tools.jar** v1.7.4, the latest stable release. v1.8.0 is a rolling
  pre-release whose file is replaced in place, so it cannot be pinned.
- **JDK**: the remote JDK 21 of rules_java, `@remotejdk21_linux//:jdk`.
  `tlc_test` names it directly, since Java's toolchain resolution would take the
  machine's.

## Updating

1. Take a newer stable release from
   [TLC's releases](https://github.com/tlaplus/tlaplus/releases), and hash its
   `tla2tools.jar` twice, to be sure that the file is stable.
2. Change `urls` and `sha256` of `tla2tools` in `MODULE.bazel`, and the version
   above. Copy `StatePoolWriter.java` anew, or delete it.
3. Run `bazel test //formal/... //tools:tlc_test_runner_test`. The verdict reads
   TLC's last line, its count of the states left and its exit statuses. The
   tests of the models' mistakes fail if TLC no longer reports what they expect.
