# Proving that coroutines do a bounded amount of work

One thread runs many coroutines, and one that computes for long keeps the others
waiting. `bounded_work_test` proves for each coroutine of a program that it runs
no more than a fixed number of instructions from one wait to the next, whatever
its input is.

```starlark
load("@bedrock//tools/bounded:bounded_work.bzl", "bounded_work_test")

bounded_work_test(
    name = "bounded_work_test",
    calls = ["work.txt"],
    dep = ":the_whole_program",
)
```

## How it works

1. `bitcode` compiles the program and all its libraries to LLVM's bitcode, with
   the optimizations of a release, and links them.
2. The pinned clang loads `work_plugin.so`, which writes down for each function
   what LLVM can prove: the most rounds of each loop, the most bytes of each
   copy, and what is called how often. A virtual call, or one through a pointer,
   counts as a call of each function that its type allows.
3. `bounded` follows the calls of each coroutine and adds up.

It refuses what it cannot bound:

- a loop without a maximum, or with more than 65,536 rounds
- a copy, or another of libc's functions on memory, of more than 65,536 bytes
- a recursion, also of coroutines: the end of the first one ends all that it
  awaits, one in another
- a coroutine that is run in the middle of a function (`handle.resume()`), since
  the function then does the work of that one too
- a function without source, or a call that may lead anywhere, unless a list
  names it
- more than `most_steps` instructions in all

What only runs before the process ends, as after a failed `CHECK`, does not
count.

## What it assumes

- **The lists are right.** `work.txt` and your own lists name the functions that
  are taken on trust, each with the reason. Locks, the allocator, the log and
  the text of errors are among them.
- **`dep` is the whole program.** A virtual method that another program adds is
  not seen. The C++ library has no source here, so a virtual call of one of its
  classes is refused.
- **A coroutine destroys only what it made.** One that gets another as an
  argument and destroys it does work that is counted where that was made.
  ringwork's `Co` can't be moved.
- **What runs once does not matter**: the first use of a `static`, or of
  `absl::call_once`.
- **The coroutine library gives the thread back.** A loop of `co_await`s that
  never wait goes from coroutine to coroutine without a loop in any of them.
  ringwork's `Turns` limits how often that happens before the ring has its
  thread again, so the most work between two looks at the ring is that limit
  times the number of a coroutine here.
- **No machine code of its own.** Inline assembly is refused.
- **The number is of instructions, not of time.** One that misses the cache
  takes longer than one that does not.
- **A coroutine suspends before its body**, as those of ringwork do. LLVM makes
  no parts of one that never suspends, and then it is not seen.
