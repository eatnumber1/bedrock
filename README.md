# bedrock

Small C++ libraries for programs that talk to Linux: system calls with typed
descriptors, `absl::Status` helpers, child processes and `/proc`. They depend on
Abseil. With them come the tools they are built with, for other projects to use
too: a pinned LLVM toolchain, a clang-tidy lint, proofs of functions by
crux-llvm, proofs that two versions of a program do the same, and tests that run
as root in a virtual machine of their own. So do the [rules that russ's projects
share](groundrules/README.md), which every project that uses bedrock follows.

bedrock was part of [dircachefs](https://github.com/eatnumber1/dircachefs).

## Libraries

Each is a target of `//bedrock`, with a header of the same name unless the
table says otherwise. The header has the details.

| Target | What it is for |
| --- | --- |
| `syscalls` | One wrapper for each system call, in the namespace `syscalls`: a status that carries the errno, and `FileDescriptor` (`fd.h`), which owns a descriptor and gives no `int`. Also typed `ioctl` requests (`ioctl_requests.h`) and the clock of file times (`file_clock.h`) |
| `syscalls_process` | The same for processes and sockets: `fork`, `execve`, `posix_spawn`, `waitpid`, `kill`, `socket`, `ustat`, `inotify_add_watch_in_own_process` |
| `syscalls_cpu` | The same for `sched_getcpu` alone, for a library that is to reach no call that waits |
| `syscalls_environment` | The same for `getenv`, `setenv` and `unsetenv`, which hold one mutex |
| `environment_entries` | That mutex, and a copy of `environ` made under it |
| `thread` | A thread with a name and CPUs of its own, whose failure to start is a status |
| `blocking_pool` | Threads for calls that block, as many as there are such calls ([design](/bedrock/blocking_pool.md)) |
| `compute_queue` | Tasks that use a core, on the threads of a `blocking_pool`: the most urgent first, and no more together than there are cores and memory for |
| `background_log` | A log that never makes the thread that logs wait: a thread of its own writes, and what comes too fast is lost and counted. For a program whose threads run coroutines ([design](/bedrock/background_log.md)) |
| `handoff_queue` | Hands items from one thread to a slower one without a lock: the fast one never waits, and what finds no room is lost and counted |
| `allowance` | Lets a burst of events pass, and then one for each so long, and counts what it held back |
| `journal` | Entries of systemd's journal with fields of their own, and whether standard output goes there |
| `status` | An errno in an `absl::Status` and back, builders for new errors, `LogIfFailed` for a failure that is nobody's to return |
| `blocking` | `BlockOnPurpose`: a call that blocks a coroutine on purpose, with its reason |
| `caller_locks_ref` | `CallerLocksRef`: a function that a method calls under its caller's locks, which the lint checks ([how](/tools/tidy_plugin/README.md#bedrock-unseen-lock-call)) |
| `ret_check` | `RET_CHECK` and its kind: an internal error where an invariant does not hold |
| `subprocess` | `RunProgram`: runs a program and reads its output |
| `curl` | One request by curl, with its configuration on standard input so that a secret is in no argument or environment. `curl_quote` quotes a value of it |
| `fork_split` | `ForkSplit`: a fork whose two processes run separate functions |
| `termination_signals` | A flag that SIGHUP, SIGINT and SIGTERM set, for a daemon's loop, and a SIGPIPE that does not kill it |
| `stop_signals` | SIGINT and SIGTERM as a descriptor to wait for beside others |
| `environment` | The process's environment as a map (one variable: `syscalls::getenv`) |
| `proc_file` | A file of `/proc` or `/sys` as a string, and the mount table |
| `mountinfo` | A line of the mount table, taken apart |
| `proc_status` | A task's ids, groups and capabilities, from its `/proc` status file |
| `context_switches` | How to wait until a thread goes to sleep, or ends |
| `capability_set` | A set of `CAP_*` |
| `clock_reading` | The time, or the errno of the failure to read it, in two registers |
| `poll_timeout` | An `absl::Duration` as `poll(2)` takes it |
| `dirents` | The walk over what `getdents64(2)` returns |
| `unforked_memory` | Memory that a fork leaves out, for what the kernel writes to while other threads run |
| `escape` | Bytes, such as a file's name, as printable text and back |
| `intrusive_list` | A queue whose links are in its elements, so that it allocates nothing |
| `sharded` | A table in parts that each have a lock, so that threads seldom wait for each other |
| `per_cpu` | `PerCpu`: a copy of a value for each CPU, for a tally, or for what is read often and seldom written. `PerCpuLock` has one of them |
| `sqlite` | SQLite with a status for each error: connections, cached statements, transactions, and whether a commit is on the disk |
| `sqlite_database` | A database that threads read, each in one state of it, while one of them writes, with a log that stays short |
| `sqlite_files_at` | Has SQLite reach a database from its directory's descriptor, never by path |
| `sqlite_rewrite_wal` | Puts a database's log on the disk for sure, for a program that may start after a sync of it failed |
| `init` | What every `main` does first: the log, and a stack trace from a failed CHECK or a fatal signal |
| `stack_unwinder` | Whole stack traces from Abseil in a program without frame pointers ([design](/bedrock/stack_unwinder.md)) |
| `steady_map` | A hash table that grows a few entries at a time, so that no insertion takes long |
| `span_of` | A `std::span` of a pointer and a count that a C interface gives |
| `msan` | What the kernel wrote, for MemorySanitizer |
| `concat` | `CONCAT`: two tokens pasted into one name |

`//tools/deb:deb.bzl` has the rule `deb_package`, which makes a Debian package of what
Bazel builds.

`//bedrock/testonly` has the helpers for tests:

| Target | What it is for |
| --- | --- |
| `assert_ok_and_assign` | `ASSERT_OK_AND_ASSIGN` |
| `case_name` | `CaseName`, which names the instances of a `TEST_P` by their parameter's `name`, and `NamedInput`, a parameter of one value |
| `files` | Reads, writes, lists and removes files. Also a device-mapper device (`dm_device.h`) |
| `work_count` | How many blocks of code a thread has run, for a `work_count_test` |
| `instruction_counts` | How many instructions operations take, held to numbers in a file, for an `instruction_counts_test` |
| `shared_memory` | What two requests that run at once share, held to a list, for a `shared_memory_test` |
| `process` | Runs commands, and makes user namespaces |
| `fake_curl` | A curl that records what it was given and answers from files |
| `syscalls_extra` | Wrappers of the system calls that only tests make |
| `process_in_call` | A child held at the start of a system call, as its `/proc` file shows it |
| `thread_at_fsuid` | A thread with a given filesystem uid |
| `wrapper_calls` | Fails a test whose `-Wl,--wrap` fake never ran, when the test runs with `--dcfs_wrappers=suite` or `=scenario` |
| `own_filter` | Holds the intersection of `--test_filter` and a target's own `--gtest_filter`; `own_filter_main` is the main qemu_cc_test uses in `gtest_main`'s place |
| `fd_census` | Fails a test that leaks a file descriptor, or a child with one beyond 0, 1 and 2; records open stacks under the address sanitizer |

`backing_fd`, `backing_syscalls`, `credentials`, `fd_raw` and `fusectl` are
for programs that serve a file system from another one. Their headers say what
a caller has to keep to.

## Using it from another module

[Setting up a new project](/docs/new-project.md) has every step, with CI and the
settings of GitHub. `test/other_module` is a module that does all of this.

bedrock is in no registry, so `MODULE.bazel` names a commit:

```starlark
bazel_dep(name = "bedrock")
git_override(
    module_name = "bedrock",
    commit = "...",
    remote = "https://github.com/eatnumber1/bedrock.git",
)
```

Bazel reads an override only in the root module: a project that depends on
yours has to write this too.

A target then names `@bedrock//bedrock:status`, and a source includes
`"bedrock/status.h"`. Everything is in the C++ namespace `bedrock`
(`bedrock::ErrnoToStatus`, `bedrock::syscalls::openat`). Each header also has a
using-directive for `namespace dcfs`, that of dircachefs, whose code writes the
names unqualified. It goes once that code is converted.

`//bedrock:status` also defines `ABSL_DEFINE_UNQUALIFIED_STATUS_MACROS` for
whatever depends on it, which gives Abseil's `RETURN_IF_ERROR` and
`ASSIGN_OR_RETURN` without their prefix.

### The Claude credit meter

```bash
bazel run @bedrock//tools/claude_credit -- FILE...
```

prints one line for each cookie file of a session of the Claude Console: the
promotional credit that is left of what was granted, when it expires (UTC) and
the purchased balance. Without promotional credit the line says that none is
left, and a balance below zero is printed as what it is overdrawn by. A file
is a cookies.txt or the value of a Cookie header, with mode 600. Exit status 2
says that a session has expired, 1 any other failure. It needs curl in `PATH`
([claude_credit_main.cc](/tools/claude_credit/claude_credit_main.cc)).

### The toolchain

The libraries are C++20 and are built with the toolchain of this repository:
LLVM 23, libc++ and Debian's glibc headers, all pinned. Linux on x86-64 only.

```starlark
llvm = use_extension("@bedrock//third_party/llvm:toolchain.bzl", "toolchain")
use_repo(llvm, "llvm_toolchain")
register_toolchains("@llvm_toolchain//:all")
```

Without these lines Bazel takes the machine's compiler, without a word. Add
`llvm_release` to `use_repo` for the tools themselves, such as
`@llvm_release//:bin/clang-format`.

The toolchain, the lint, the proofs and the rules for guests run no program of
the machine. What needs a shell, as the build of a kernel does, is a
`debian_shell` (`third_party/debian/debian_shell.bzl`): it has a pinned Debian's
programs at `/usr` and `/bin`. That takes a user namespace, as Bazel's own
sandbox does. On BuildBuddy it runs in a virtual machine, because some of the
containers there refuse one (`tools/user_namespace.bzl`). Each tool of LLVM,
crux-llvm and z3 is started by a small static program,
`third_party/llvm/launcher.h`, with the C library of `@llvm_release`. So an
action that runs `@llvm_release//:bin/llvm-nm` also needs the target
`@llvm_release//:llvm-nm`: the program, the launcher and the libraries.
`//tools:run_program.bzl` is a genrule without a shell.

A dependency's `.bazelrc` is not read. `shared_files()` keeps copies of the
flags, every warning as an error among them, in your project
([how](/groundrules/README.md#the-settings-of-every-project)).

### The lint

clang-tidy with `.clang-tidy` ([which checks are on, and
why](/docs/clang-tidy.md)), matchers of our own (`tools/style_matchers`) and a
plugin (`tools/tidy_plugin`) for what a matcher cannot see: a macro that
`approved_macros.txt` does not list, and a constant with a number in it that no
comment explains. The plugin also finds [locks that clang does not check,
tokens that are kept over a `co_await`, and references to elements that
move](tools/tidy_plugin/README.md). They run as Bazel actions. At the end of each BUILD file:

```starlark
load("@bedrock//tools:style_checks.bzl", "style_findings_here")

style_findings_here()
```

One test fails on what they found:

```starlark
load("@bedrock//tools:style_checks_test.bzl", "style_checks_test")

style_checks_test(
    name = "style_checks_test",
    allowed = "style_checks_allow.txt",
    approved_macros = "approved_macros.txt",
    findings = ["//your/package:style_findings"],
    unordered_walk_sites = "unordered_walk_sites.txt",
)
```

The three lists are your own, and may be empty but for a comment. The lint
judges the C++ of each package in `findings`, and every header of your project
that it includes. The names of your directories do not matter. **A package that
is not in `findings` passes unread**, so name each one.

Your code lies in one namespace, or a few, which hold no other but `syscalls`,
for wrappers named as the manual names them. Say which in your `.bazelrc`:

```text
build --@bedrock//tools/style_matchers:namespaces=your_project
```

A project whose calls on a backing filesystem go through `Backing*` functions
(`bedrock/backing_syscalls.h`) gives `style_checks_test` a fourth list too,
`thin_syscall_twin_sites`: the calls that need not. Without it no call is asked.

The check `bedrock-unstable-element` asks what another request may do meanwhile.
Where nothing runs beside the code, as in a build tool, name the directory in
`unstable_element_directories`, a fifth list, with the reason in the comment
above it. A directory where the check finds nothing fails.

To approve macros of your own, have a `.clang-tidy` too: the lint asks
`.clang-tidy` which macro names it may pass. Copy the one here, export it from
your root package, and name it in your `.bazelrc`:

```text
build --@bedrock//tools/style_matchers:clang_tidy_config=//:.clang-tidy
```

Its header filters must stay the ones here; the build refuses others.

### Coroutines that must not block

One thread runs many coroutines, so a call that waits in one stops them all. The
lint finds such a call in a coroutine's own body. For one further down there is
a test, which follows the calls of every coroutine in a library and in what the
library depends on:

```starlark
load("@bedrock//tools/blocking:blocking_calls.bzl", "blocking_calls_test")

blocking_calls_test(
    name = "blocking_calls_test",
    dep = ":your_library",
)
```

It fails with the path from the coroutine to the call. Three things to know:

- **Calls through pointers are a gap.** It follows a lambda or an object that is
  made in what a coroutine calls, but not a callback or a virtual method of an
  object from elsewhere. `NAME_report.txt` lists the places of such calls.
- **Every function without source counts as blocking until a list names it.**
  `tools/blocking/calls.txt` has those of libc, libc++ and Abseil; `calls` adds
  a list of your own.
- **Some calls that may wait are accepted, each with its reason in that list**:
  a line of the log and the `close` of a descriptor's destructor are two.

A call that has to block gives its reason in the code:
`bedrock::BlockOnPurpose("why", [&] { ... })`.

### Coroutines that must not compute for long

[`bounded_work_test`](tools/bounded/README.md) proves for a whole program that
each of its coroutines runs no more than a fixed number of instructions between
two waits. It fails with the way to each loop, copy or recursion that has no
maximum. `work_count_test` (`bedrock/testonly/work_count_test.bzl`) is a test
that can ask how much one step really ran, in a number that hardly varies.

### State that requests share

[`shared_state_test`](tools/shared_state/README.md) finds every field and
variable that two requests of a server can reach: each is constant, a lock, an
atomic, guarded by a lock, or never written while the program serves, or it is
on a list that only shrinks.

### Instructions of each operation

`instruction_counts_test` (`bedrock/testonly/instruction_counts_test.bzl`) holds
how many instructions each operation of a library takes to numbers in a file.
One that takes 1% more fails, and so does one that takes 1% less, so that the
gain is kept. The failure names the functions that moved, and has the command
that corrects the file. A number that rises needs a `Grows` line in its commit.
callgrind counts, on any x86-64 machine with AVX2, and one program always gets
the same numbers. [`instruction_counts_test.cc`](bedrock/instruction_counts_test.cc)
is that of bedrock.

They are the instructions of the program alone, and say nothing of the kernel's,
or of time. So the file also has how often each operation makes each system
call, `op/read_file:read 2000` for one. Those numbers have no margin: one call
more fails, and so does one fewer. Reading the clock does not count, since it is
a system call only under valgrind, and neither does `brk`, which varies.

`op/read_file:allocations` is how often it gets memory from the heap, just as
exactly. `CountHeld` instead of `CountInstructions` also holds the bytes that an
operation leaves in use, `held_bytes`: of 100 requests that wait, say. They have
the margin of instructions, since malloc rounds some blocks up.

### Memory that two requests share

`shared_memory_test` (`bedrock/testonly/shared_memory_test.bzl`) holds the memory
that two requests share to a list that only shrinks. Each byte that one of them
writes and the other reads or writes moves between their CPUs, so a server whose
requests share none can answer more of them with each CPU. Two threads answer
one request each, once warm, and valgrind sees every load and store, those of
libc and SQLite too. So a busy machine changes nothing, and one program always
gets the same list, on any x86-64 machine with AVX2. The test fails on another
one: glibc would pick other string functions there, which read more or fewer
bytes beside a text.

A row has the pair of requests, and the owner and place of what they share:

```text
getattr+getattr fusewire::FileSystemServer.holds_.nodes_.shards_[].mutex
```

One that is new fails, with the lines of the source that use it, and so does one
that is shared no longer. Each pair runs in both orders. A row that only one
order has says so, and is in the list just as well.
[`shared_memory_test.cc`](bedrock/shared_memory_test.cc) is that of bedrock.

No row means that the two share nothing in any order from that start, also when
they run at once. Neither then reads anything that the other writes. So each
reads what it reads alone, goes the same way, and uses the same memory. This
takes for granted that they start from the state that the test makes, and that
what the kernel answers to one does not depend on the other.

What it can't say:

- With rows, it can miss others. The requests run one after the other, so nobody
  waits for a lock, tries again, or is told that something is busy. There is no
  search over orders. A row is a type and field, or an object and offset, so
  that a proof can say the same for every order one day.
- Other requests, and other states, may share other things. Two files can have
  one shard.
- What the kernel shares between two system calls is not there.
- Two things in one line of a CPU's cache are not shared here, though they cost
  as much. Where they are is up to the layout of the heap.
- A file that is mapped twice is shared at two addresses, and there is no row.
- It gives no time. How long a lock is held matters as much as that there is
  one.

Memory for which no type is known, such as C's or what is mapped, has the
function that got it and the word in it. Where the words say nothing, as in
SQLite's, a row without one (`getattr+getattr memory of sqlite3PagerOpen`)
stands for them all. A new word of it is then no failure. The test fails if
nobody knows whose memory is shared, as on a stack. Memory that each of the two
got for a use of its own is the one row `malloc`.

A program that has to run in a guest has a `shared_memory_guest_test`
(`bedrock/testonly/shared_memory_guest.bzl`). Each pair boots a User-Mode Linux
guest in a build action, which prints the bytes that are shared, by address,
with how each request uses them, and how many accesses and blocks it saw. It
has no names, as the debug information of a large program doesn't fit there. The
test on the host names them and compares the list. What is printed ends with
the number of its lines, so that a part of it fails. Another test can read the
same records with `ReadNamedRecords` (`bedrock/testonly/shared_names.h`), such
as one that holds a static check to what really happened.

### Two C++ types of one name

If two types that are linked together have one name, the linker keeps the code
of one template or inline function for both and says nothing, and the program
corrupts its memory. The address sanitizer compares only variables. At the end
of a BUILD file, this fails for two such types in what the file's targets link:

```starlark
load("@bedrock//tools/type_names:type_names.bzl", "shared_names_test")

shared_names_test(name = "shared_names_test")
```

It compiles everything once more with debug information, borrowed libraries too,
and compares the file, line and size of each type. It does not see functions,
nor targets that nothing in the file links or that the plain build cannot have,
such as one for `--config=asan` alone.

### Symbols that a program must not reference

Some rules hold for a whole program, with every library that it links: no
timers, no crashes, no path names after the start. A test reads the compiled
objects of a program and fails for a banned function that one of them refers to:

```starlark
load("@bedrock//tools/banned_symbols:banned_symbols_test.bzl", "banned_symbols_test")

banned_symbols_test(
    name = "banned_symbols_test",
    binary = ":your_program",
    deny_list = "banned_symbols.txt",
)
```

The list is yours, with a line for each banned name, each use that is allowed
and each library of the toolchain that the program links:

```text
ban sleep | no timers: wait on the event
allow some_library+/* sleep via main | why this use does not break the rule
input system needed:libc.so.6 | the C library
```

Names are the mangled ones, and `*` stands for any text. A line that nothing
needs fails the test too.
[banned_symbols.h](tools/banned_symbols/banned_symbols.h) has the format.
`shared_lists = [NO_TIMERS]`, from the same file, adds what
[waits by the clock](docs/rules/style/no-timers.md), and `NO_NEW_HANDLER` what
sets a handler of `new`, which our proofs take no program to do. A project that
ships no program gives its libraries to `banned_symbols_in_libraries_test`.

### Proofs

`bedrock/proof` compiles a library to LLVM bitcode, runs crux-llvm on it for
every input, and has a test that judges the answer.

A test and its proof are one body in a `*_test.cc`
(`bedrock/proof/proved_test.h`). gtest runs a `PROVED_TEST` on a fixed grid of
values, and crux-llvm proves it for every value; a `PROOF` is only proved.

```cpp
PROVED_TEST(MidpointTest, LiesHalfwayBetweenAnyTwo) {
  uint32_t a = bedrock::Any32("a");
  ...
  EXPECT_TRUE(range.low <= middle && middle <= range.high);
  SOMETIMES(above == below);
}
```

`proof` (`bedrock/proof/proved_test.bzl`) builds the second half. It asks for
the texts of each `SOMETIMES`, which some value must make true, and for planted
mistakes, which the proof must find. `midpoint_test` in
`test/other_module/examples` has all of it, with a mistake in a `.cc` and one in
a header.

- The checks are `EXPECT_EQ`, `EXPECT_TRUE` and `EXPECT_FALSE`. Another check of
  gtest that fails ends the proof too, but no planted mistake can name it.
- A test asks for at most 13 values, or the native run fails.
- crux runs one thread. It proves no interleaving, only steps in a row.
- A system call, and what crux cannot run, needs a stand-in that you write
  (`stubs`). The bodies of libc++'s own library, such as those of a long
  `std::string`, are not there: a proof that reaches one is red.
- What a function says of its answer is written once, beside it: a
  `Guarantee<&F>` (`bedrock/guarantee.h`), as `bedrock/poll_timeout.h` has. No
  proof is written for it: `guarantees_here()` (`bedrock/proof/guarantees.bzl`)
  in the BUILD file, after the libraries, makes `LIBRARY_guarantees_test` of
  each that has `//bedrock:guarantee` in its `deps`. A function of another
  library that it calls is there any answer which its guarantee allows. The
  check `guarantees_proved` refuses a `:guarantee` that no `guarantees_here()`
  is below. `LIBRARY_guarantees_list_test` refuses a function of the library
  with no guarantee that the `no_guarantee` of `guarantees_here()` does not
  name, with a reason.
- In a `proof`, a `StandInFor<&F>` puts any answer that the guarantee of `F`
  allows in its place (`stand_ins`). `NAME_rests_on.txt` lists which of them
  are proved.
- `errnos = True` gives a status of `//bedrock:status` its codes and its errno.
  A proof that asks an error for its text or payloads is then red. The symbols
  it replaces carry Abseil's version, so in a module that resolves to another
  Abseil than bedrock's such a proof is red as well.
- `absl::StrCat` gives an empty string in a proof. Do not check what it wrote.
- With `LOG_STUBS` (`bedrock/proof/log_stubs.bzl`) no proof sees what a line of
  the log is made of. Two gaps are open, each a false claim that a proof takes:
  - `VLOG` is always off, so what stands behind a `VLOG` is not proved: code
    that runs with `-v`. With it on, eight tests of dircachefs's request
    handlers fell. By reading, not by a run, it is the `absl::StrAppend` of a
    line, which has no stand-in.
  - `EscapeBytes` always gives an empty string, so a proof does not see that its
    answer has bytes, or how many. With a text of any bytes and any length, crux
    did not end on the larger of dircachefs's request handlers.
- `guarantees_proved` reads one BUILD file at a time. It does not see whether
  the guarantee in a textual header of another package is proved there.
- The `cc_test` of the file depends on `NAME_named` of each of its `proof`s.
  Without it the test does not link, so no `PROOF` goes unproved in silence.
- A coroutine needs `strategy = "split-dfs"` (`count_test`, in the same place).
- To fix a value that makes a run too big, call one function from several
  `PROOF`s, each with its own constant.

[One prover for all projects](docs/prover/design.md) is the plan for what comes
after: a property written once, for each of the provers.

### Models

`tlc_test` (`@bedrock//third_party/tlaplus:tlc.bzl`) checks a TLA+ model with
the pinned TLC, on a pinned JDK. A proof takes steps in a row; a model has what
several threads do at the same time. `model.bzl`, beside it, has `broken_model`,
which shows that a model finds a mistake. [formal](/formal/README.md) has
bedrock's models, as an example.

### The same as before

`bedrock/equivalence` proves that a new version of C or C++ code does what the
old one does, for every input. It was made for an update of zlib. [Its
page](bedrock/equivalence/README.md) says how to use it and what it takes for
granted.

### Machine code

`bedrock/machine_code` proves what the machine code of a glibc does, from its
own bytes: that a `longjmp` comes back from another stack to its `_setjmp`, and
that a new stack of `makecontext` begins in its function. The module
`test/every_glibc` proves the same of each version that Debian has packaged,
from 2.38 on. It is run by hand.
[Its page](bedrock/machine_code/README.md) says how, and what it takes for
granted.

### Tests in a virtual machine

A test that needs root, a disk or a kernel of its own runs in a guest, which
QEMU boots for that test alone. The kernels (Linux 6.12, 6.18 and the latest),
QEMU and the guest's programs are pinned and built by Bazel, so the machine
needs nothing, not even KVM.

```starlark
load("@bedrock//test/qemu:qemu_cc_test.bzl", "qemu_cc_test")

qemu_cc_test(
    name = "root_test",
    size = "small",
    srcs = ["root_test.cc"],
    disks = [("vdb", "ext4", "64M")],
    deps = ["@googletest//:gtest_main"],
)
```

The first disk is `TEST_TMPDIR`. `root_test` runs on Linux 6.18.
`root_test_6_12` and `root_test_latest` run it on the others, when asked for by
name.

- `programs` puts programs of yours in the guest, each at `/test/data/NAME`.
- `qemu_test` runs a shell script instead, `guest/NAME.sh` of your package, in
  an image that `guest_initramfs` makes with your programs and links to them.
  `rootfs` gives it a Debian root file system.
- `uml = True` adds a test on User-Mode Linux, whose clock can jump ahead while
  the guest waits.
- `tables` takes your `guest_tables`: how long each test took, for its time
  limit. Without them it is Bazel's longest. Their `needs` names the file that
  says what a test on User-Mode Linux needs of it.
- `kernel_facts_test` runs a test on each kernel. If your tests have a macro of
  their own over `qemu_cc_test`, give it as `macro`.

A guest can also make files for a build. `guest_run` runs a script with its
`inputs` in `/in`, and the build gets what it leaves in `/out`:

```starlark
load("@bedrock//test/qemu:guest_run.bzl", "guest_run")

guest_run(
    name = "sorted",
    guest_script = "guest/sort.sh",
    inputs = {"words": "words.txt"},
    outs = ["sorted.txt"],
)
```

`guest_rootfs` (`@bedrock//third_party/debian:guest_rootfs.bzl`) makes the image
for `rootfs` from the Debian packages that you choose with `rules_distroless` in
your `MODULE.bazel`. `bash` and `coreutils` have to be among them.

The macros' comments say the rest. `examples/no_daemon` has a test of three file
systems, and `test/other_module` the use from another module, with packages of
its own.

A module that has no such test fetches no kernel, QEMU or Debian package.

## Working on it

```bash
bazel test //...
cd test/other_module && bazel test //...
cd examples/rules && bazel test //...
cd examples/new_project && bazel test --lockfile_mode=off //...
```

All run on BuildBuddy where `~/.bazelrc` has a key and `common --config=remote`
([buildbuddy.bazelrc](buildbuddy.bazelrc)), and on the machine otherwise.

Who can push here needs no key: the workflow `.github/workflows/run.yml` runs
one Bazel command on a pushed branch. Bazel is then on a runner of GitHub's, and
the builds and tests are on BuildBuddy.

```bash
gh workflow run run.yml --ref BRANCH -f command='test //tools/...'
gh run list --workflow=run.yml --branch=BRANCH
```

With `-f commands='["test //a", "test //b"]'` instead, each command has a job of
its own, and four of them run at once.

CI is two checks of each pull request. `//:redundant_tests`
(`.github/workflows/redundant_tests.yml`) judges the new unit tests (below).
`//:presubmit` (`buildbuddy.yaml`), which
[BuildBuddy](https://www.buildbuddy.io/docs/workflows-config) runs, is all of
the above, the tests in virtual machines included. It starts from a saved
machine whose Bazel has read the tree already, and `main`'s run once a day keeps
that machine fresh. A step that fails lets the next ones run, and the last step
lists those that failed. A pull request from a fork gets no key and fails at
once. The tests with the tag `requires-root` need root, which they have on
BuildBuddy. On a machine, run them with
`--strategy=TestRunner=local --run_under="sudo -E"`.

`--config=asan`, `--config=ubsan`, `--config=msan` and `--config=tsan` build
with a sanitizer. CI runs the libraries' tests with each, and those in virtual
machines (`test/bedrock`) with the first three. MemorySanitizer needs a C++
library built with it (`third_party/libcxx_msan`), which another module can use
too.

`bazel coverage` with the targets that `buildbuddy.yaml` gives it measures which
lines and branches the tests run. CI fails if that falls below
`tools/coverage/floor.txt`, if no test measures a file that the floor doesn't
name, or if a change lowers the floor or adds such a name. When tests raise it,
raise the floor to what the check prints. Another project can use the same
program, `@bedrock//tools/coverage:coverage_floor`, on its own report.

A line that a proof runs can count too. `reached_lines`
(`bedrock/proof/crux.bzl`) runs crux-llvm once more on a proof's program and
writes which lines of the source it runs, and
`//tools/coverage:reached_by_proofs` adds the lines of such reports to that of
`bazel coverage`.

CI also reads the commits of a pull request, with the
[Weakens check](/groundrules/README.md#the-weakens-check) (`weakens.conf` says
what are tests here) and the
[checks of messages and lists](/groundrules/README.md#the-other-checks-of-a-range).

The floor holds only the totals, so the check also runs
`//tools/coverage:diff_coverage`: each line and branch that a pull request adds
or changes needs a hit in the report ([the
rule](docs/rules/style/never-lower-coverage.md)). It passes over a line that
only moved in its place, a comment, an `#include`, a test, and a file that the
floor names as unmeasured. It also passes over a line of a function that moved
here, unchanged, from a place where it is gone, and prints both places; whether
a test ran the line there, it does not see, as it does not for a line that no
change touches. In a file that the floor names as racy, a count that
went below zero is no hit. A line that no test can run gets a row in
`tools/coverage/exempt_lines.md`. To see it before a push, commit, measure the
tests of the change with `bazel coverage`, and run

```bash
bazel run //tools/coverage:diff_coverage -- --base=origin/main \
    --lcov="$(bazel info output_path)/_coverage/_coverage_report.dat" \
    --prefix=bedrock/ --prefix=checks/ --prefix=commits/ --prefix=format/ \
    --prefix=groundrules/ --prefix=grows/ --prefix=tools/ --prefix=weakens/ \
    --namespace=bedrock \
    --floor=tools/coverage/floor.txt --exemptions=tools/coverage/exempt_lines.md
```

Another project runs `@bedrock//tools/coverage:diff_coverage` with its own
names. `--head=REV`, `--unmeasured=NAME` (a file, or a directory with a `/`, as
the floor has them) and `--workspace=DIR` are the other options, and `--floor`,
`--exemptions` and `--namespace` may be left out. `--namespace` is the namespace
of the project's code: where a change takes away a namespace within it, a line
that lost only its qualifier changes nothing.

`tools/test_similarity` finds tests that may be duplicates of others. It is run
by hand, here or in another project (`@bedrock//tools/test_similarity`), after
`bazel coverage`:

```bash
bazel run //tools/test_similarity -- --code=bedrock/ \
    --testlogs="$(bazel info bazel-testlogs)" > /tmp/pairs
```

prints each pair of tests where the second runs at least 95% of the code that
the first runs, and code that few tests run counts for more. A test is a Bazel
target here, so all its cases are one. A test that is declared again for
another file system or kernel is a target of its own, and a pair of those is
alike on purpose. To leave such pairs out, say where the tests come from:

```bash
bazel query 'tests(//...)' --output=location > /tmp/targets
bazel query 'deps(tests(//...)) intersect //...:*' --output=graph \
    --nograph:factored >> /tmp/targets
```

and add `--targets=/tmp/targets`. Two tests are variants if one has every
`*_test.cc` file of the other, or, where Bazel shows no such file, if they are
declared in the same place, as the targets of one list are. The pairs left out
come last, after `# variant`: look through them too, since the targets of one
list can also check different things.

The cases of one target are compared by themselves. Build the target with
coverage, make an empty directory for its files, and run:

```bash
bazel build --collect_code_coverage //bedrock:mountinfo_test
bazel run //tools/test_similarity -- --code=bedrock/ --scratch=/tmp/cases \
    --program="$PWD/bazel-bin/bedrock/mountinfo_test"
```

It runs each case in a process of its own, and here two cases are alike if they
ran the same lines *as often*: most cases of a suite run the same lines. For
dircachefs's `dir_cache_fs_test`, 1,461 cases, that takes three and a half
minutes with 4 processors and leaves 87 cases to read. **The program runs as
you, in no sandbox**: a test that mounts, kills or needs root is only for a
machine that can be thrown away, such as a cloud thread's. A case that fails
there is named and left out.

What the tests run is not what they check, so a second step plants mistakes in a
scratch checkout and says whether the first test caught one that the second
missed:

```bash
bazel run //tools/test_similarity -- --code=bedrock/ \
    --testlogs="$(bazel info bazel-testlogs)" --pairs=/tmp/pairs \
    --mistakes=/tmp/mistakes.json --tree=/tmp/scratch --limit=20 \
    -- bazel test --config=remote
```

The mistakes are those of dircachefs's `tools/mutation` (`mutate generate`), and
each takes a build and a run of the tests of all pairs: about 40 seconds for
dircachefs. A test that caught nothing alone may be a duplicate. Read both
before you merge them: a flaky failure of the second test counts as a catch, so
a pair can look more alike than it is
([the rule](docs/rules/style/test-each-behaviour-one-way.md)).

`tools/redundant_tests` judges the unit tests that a range of commits adds. The
check `//:redundant_tests` runs it for each pull request, on a runner of
GitHub's:

```bash
bazel run //tools/redundant_tests -- --base=origin/main
```

It refuses a new test case if another one misses no planted mistake that the
new one catches, since it may then repeat the other ([the
rule](docs/rules/style/test-each-behaviour-one-way.md) says what to do). The
mistakes are planted in the files that the test uses directly: those that the
range changes, or else those with the test's name. What only commits change
that leave the test's file as it is does not count, so that the other pull
requests of a batch of the queue change no verdict. Code for tests, whose path
has `testonly` or `test_helper`, is the test's to test if it has the test's
name, or if the range changes it and no other code that the test uses: a
mistake in a helper that one case alone calls would show any case to be alone.
Without a file of the first two kinds, the mistakes are in what the range
changes of the rest that the test has, such as a program that it runs. They are
all in one build, each behind a switch, and Bazel runs the tests once for each,
so a changed test file takes 10 to 40 seconds on BuildBuddy. **It writes the
mistakes into the checkout and takes them out again**, so the checkout must have
no change that is not committed, and nobody else may use it meanwhile. If it is
killed, `git checkout .` takes them out.

The cases of a file that only a `cc_library` holds are judged by a unit test
that links it. A file may be in many tests, of which some leave cases out,
such as those that inject a fault into a single one: if the first of them does
not run all the new cases, each is run once without a mistake, and a case is
judged by one that runs it. A new case is compared with those of up to ten
tests of the same code, and of up to four that run in a virtual machine
(`qemu_cc_test`), the nearest first. One that has shards, and is not
`size = "small"` or runs in a virtual machine, is not compared, as it would run
in one piece for each mistake. No test is left out for the time that it took. A
test in a virtual machine is judged too: if the range changes nothing that it
uses directly, the mistakes are in what it changes of the programs in the
machine, such as a daemon. That takes a minute or more: a copy of a case of
`//test/bedrock:fd_test` was refused after 81 seconds. The tests run once
without a mistake first, each in one piece, without its shards, and with an hour
to end a hang. It plants up to 400 mistakes, and 64 if a test that it compares
runs in a virtual machine, has shards or is not `size = "small"`: what is
declared says so, not a time that a machine took. Mistakes on the lines that
the range adds are planted first; if they are more than fit, the commits that
add a new case take turns, one mistake each, and the log says of each commit
how many of its mistakes are to be planted. Nor does it compare with a
test that needs something, such as a kernel, which a program with the changed
code builds: that would be built again. Before the program refuses a case, it
tries what did not fit in one build too, in up to three more.

A case is not new if a module that the project pins with `git_override` at the
base of the range has a case of the same suite, name, set-up and body, whatever
the line breaks: the project had it, and it only moved here. The program fetches
the pinned commit itself, and says how many cases it took for moved and from
where. A changed body is a new case.

A new case goes without a verdict only for what the tree says of it: its file
has lost as many cases, which are likely the old ones renamed or merged; no unit
test has the file, or the test uses no code directly; the test does not run on
this machine, or is manual and fails; or the case is disabled. The program names
these last, with their number. What a run does instead refuses. A case that with
no mistake planted fails, is skipped or does not run is tried in the other tests
that have its file, and then refused, unless a `Catches` line names a mistake
that it alone catches: that run has no switches in it.

The program ends with 0 if it refuses no case, with 3 if it refuses one, and
with 2 if it could not say: when a test that it compares, or the new one itself,
fails as it is, or gave no result, as a guard or a limit stopped it or it did
not build; and when the run without a mistake did not come to its end. It never
takes what a busy machine stands in the way of for a pass.

A new case is also compared with the proofs of the same code (`proof` in
`bedrock/proof/proved_test.bzl`): one that finds every mistake that the case
catches makes the case needless ([proofs instead of
tests](docs/rules/style/proofs-instead-of-tests.md)). For that each proof
`NAME_proof_test` has a target `NAME_proof_test_planted`, which only this
program runs: a proof as a test, with one of the planted mistakes on. A copy of
the list's test, whose proof was then crux's, was refused after 75
seconds. The new test runs first, and the others get only the mistakes that it
catches. It takes the twelve proofs that are nearest to the code, and says how
many it left out. A proof that needs more than 600 seconds is not compared, and
one that needs them only with a mistake is taken as not finding it. One test
file of dircachefs took about three minutes.

A run with a mistake that works for too long is stopped, and that counts as a
catch: ten times what the slowest of its tests took without a mistake and 60
seconds of work. The clock only ends a hang, after four times that and 120
seconds, and what it stops is neither a catch nor a miss: a case that is not
shown to be alone without that run is then "could not say". The refusal names
for each stopped run its case, its test and what was on, with the file and the
line of a planted mistake.

A mistake that crashes a test can look to BuildBuddy like a failure of its
machine, and Bazel then stops all other runs. The program runs them again, and
leaves that mistake out for that test. A test that crashes with no mistake on
cannot be judged, and the program says so, with what Bazel says of the crash. A
thread of a planted program on a host has 1 MiB of stack.

A mistake may also end the test's program in one case, and the cases after it do
not run then. That is no sign that they would catch it. So where a verdict
depends on them, the program runs those cases again with that mistake, without
the ones that ended it, and says so.

A mistake is a small change of the text: a condition that is always true, a
statement or a turn of a loop that is left out, a number that is one more, an
empty string (`switched_mistakes.h` has the kinds). It does not think of every
mistake, so it also refuses tests that are no duplicates: on 13 changes of
2026-12, it refused 35 of 184 new cases. The line `Catches:` of a commit's
message names such a mistake, in any C++, C, assembly, `.bzl` or `.patch` file
that the test uses and that is no test, and in code for tests only where the
program plants, or in a `.bzl` that changes the `args` of the test.
The line also says which kind was added to the program for it, or why it is of
no kind, so that the program refuses fewer good tests with time. **A good test
that it refuses is a defect of the program: fix it here, and do not work around
it** ([the rule](docs/rules/style/test-each-behaviour-one-way.md)).

The program tries the line of each case that it compares, also of one that the
planted mistakes show to be alone, and of a new case in a file whose other
cases are gone, which it does not compare. A line that it finds untrue refuses
the case (exit 3): the case does not fail with the mistake, or does not hang
with it. It also refuses (exit 3) a line that no run can try, as nothing would
check what the line claims: one of a case that is not new, and one of a test
that uses no code directly. It says of any other line that it did not try it,
as of a test that does not run on the machine. A test that leaves the case out
by a filter says nothing of its line. If the case runs without the mistake and
does not with it, also without the cases that end the program before it, the
program could not say (exit 2).

A test of what the kernel does catches no mistake of the project's own code. Its
line names the function of the kernel that the case pins instead:

```text
Catches: SUITE.CASE pins the kernel's `FILE:FUNCTION` (Linux vVERSION)
```

The case passes for it only if it caught none of the planted mistakes. A test
that the macro `kernel_facts_test` made reaches the kernel through helpers, so a
mistake that it catches in a file which only testonly targets hold does not
count. In any other test it does, as a test of the product must not pass for
such a line while the product's code is not planted. The program prints each
such line, which the reviewer must judge, and says which other cases of the
range pin the same function. A run that a hang guard stopped does not stand in
its way if the case came to its end and passed in every run of the mistakes that
count, in its test: another case, or another test, hung then.

A test that waits for what the mistake takes away hangs, and a hang is a catch
only if the line says so, with `; hangs` before the kind, and if the mistake is
what hangs it. So the program first runs the named case alone without the
mistake, twice, where it must pass, and then alone with the mistake, twice,
where the guard of the clock must stop it both times. If another test has the
case too, such as the same program on another kernel, that one may show all of
this instead, and the report names it. The report says "caught by a hang". All
other cases then run with the mistake and without the named one, and are judged
as ever: one of them that hangs may catch the mistake too. Each test that has
the named case runs without it, and the report names those. Each such line costs
the whole guard, two minutes and more. A test that fails at once is better, if
it can be written.

Another project runs `@bedrock//tools/redundant_tests` the same way, with its
own Bazel at the end if it has one: `-- tools/bazel`.

The tests of the libraries that need root, a disk or a kernel of their own are
in `test/bedrock` and run in virtual machines. `proc_status_test` is still in
dircachefs, because it reads through a class of fusewire's.

## The rules

`docs/rules/` has the rules for agents and code that russ's projects share, and
`checks/`, `commits/`, `format/`, `grows/`, `groundrules/` and `weakens/` the
programs that check them. **A project that uses bedrock uses these too**:
[groundrules/README.md](groundrules/README.md) says how. They were a repository
of their own, `groundrules`, up to its commit `7c297659f2cd`.

bedrock follows them itself. `AGENTS.md` and the index are generated. After a
change of a rule or of `docs/rules/_agents.md`:

```bash
bazel build //:agents //:rules_index
install -m 644 bazel-bin/agents.md AGENTS.md
install -m 644 bazel-bin/rules_index.md docs/rules/index.md
```

The rules that `OWN_RULES` in `BUILD.bazel` names, and `docs/style.md`, are not
shared. The lint cites them. They are copies from dircachefs, and some of their
links lead to files that are only there.

## Submitting a change

Changes reach `main` through [Mergify](https://docs.mergify.com/merge-queue/)'s
merge queue (`.mergify.yml`). When a pull request is reviewed and its checks
`//:presubmit` and `//:redundant_tests` pass, ask Mergify's API to queue it
(below).
The queue tests it on top of `main` and of the pull requests ahead of it, and
submits its commits by a rebase: each keeps its message, but its id changes. So
it holds only its own commits, each fit for `main`.

```bash
curl -sS -w '%{http_code}\n' -X POST \
    https://api.mergify.com/v1/repos/eatnumber1/bedrock/merge-queue/pull/NUMBER/queue
```

202 says that the request is recorded. A pull request that is reviewed before
its checks have passed waits for that. In a cloud thread the environment adds
the key, and no thread sees it; russ's machine has none yet, and russ can
comment `@mergifyio queue` instead. The same call brings a pull request back
that left the queue for a failure that is not its own.

- A push [cancels the request, or takes the pull request out of the
  queue](https://docs.mergify.com/commands/queue/). Ask again once the new
  commits are reviewed. Dequeue a pull request before you close it (`POST` to
  `.../pull/NUMBER/dequeue`): GitHub reports no push to it while it is closed.
- A change of the base alone does not start `//:redundant_tests`. If a pull
  request is based on another one, change its base to `main` first and push
  then. If it is pushed already, close it and reopen it.
- CI fails if that rebase would give other files than the branch has, as when a
  merge commit resolved a conflict. Rebase the branch on `main` then.
- The queue takes no pull request from a fork, because its tests could read the
  repository's BuildBuddy key. Push its commits to a branch here, once you have
  read them.

## License

[PolyForm Noncommercial 1.0.0](LICENSE).
