# Stack traces without frame pointers

Abseil writes a stack trace for a failed CHECK, and for a fatal signal if its
failure signal handler is installed. On x86-64 it follows the frame pointers. A
program that is built with `-fomit-frame-pointer` has none, and its traces are
empty or garbage. After [UnwindStacksByTables](stack_unwinder.h) they follow the
unwind tables (`.eh_frame`) instead, as gdb's do, and are whole again.

`perf record --call-graph fp` loses callers in such a program, and
`--call-graph dwarf` keeps them. That was not measured.

## In a crash

A trace allocates nothing. In a dynamic program it takes no lock: LLVM's
libunwind finds the tables with `_dl_find_object(3)`. It looks that function up
in its first trace, which takes the loader's lock, and in a static program
allocates. So UnwindStacksByTables takes a trace itself.

A static program has no `_dl_find_object`. There each trace takes the lock of
`dl_iterate_phdr(3)`. The thread that crashed may hold it already. A trace hangs
only if another thread never gives it back.

libunwind unwinds an interrupted frame by the wrong row of the tables where a
row begins, and a fault there, as in the first instruction after a function has
made room on its stack, ends its trace. The unwinder mends that frame.

A call of an address that has no code, as of a null pointer, still ends the
trace: the tables have no row for it.

Nothing checks that the stack can be read, so a trace of a stack that was
overwritten may itself fault.

## The names of a stripped program

The trace of a program without symbols has addresses only. The program as it was
before `llvm-strip` has the names:

    llvm-symbolizer --obj=PROGRAM 0xADDRESS

A position-independent program lies somewhere else in each run, and that must be
taken off each address first. The last address of a trace is in `_start`.
`llvm-nm PROGRAM` says where `_start` is in the file. The difference, rounded
down to a multiple of 4096, is where the program lay.
