# Proofs of machine code

crux-llvm proves programs in LLVM's intermediate language, which has no
registers and one stack. What a function in assembly does to them, such as
glibc's `setjmp` and `longjmp`, it cannot see. Here a C++ program reads the
bytes of such a function and does what the CPU would do, one instruction after
another (`x86_64.h`), and crux-llvm proves that program for every value of the
registers and the memory.

SAW 1.5, which reads machine code itself, was tried first. It does not know the
base of `%fs`, where glibc keeps the guard of its pointers, and it takes a
return only on the stack on which the function was entered.

## What is proved

`setjmp_test.cc`, for x86-64, of the C library that is linked:

1. `_setjmp(buffer)`, which `<setjmp.h>` makes of `setjmp`, returns 0. It
   writes into the buffer and below the stack pointer, and nowhere else.
2. Anything runs then, on this stack and on others, as long as the frame that
   called `_setjmp` lives and the buffer is left alone.
3. `longjmp(buffer, value)`, called on another stack, goes on after that
   `_setjmp`. It returns `value`, or 1 for 0. The stack pointer, `rbx`, `rbp`
   and `r12` to `r15` are what they were. It writes below the stack pointer of
   the stack that it leaves, and nowhere else.
4. Neither makes a system call, so the signal mask stays as it is.

Neither keeps the control words of the x87 and of MXCSR, with the rounding,
which a call is to keep. After a `longjmp` they are those of the stack that it
left.

A switch between two stacks there and back is this twice, with the stacks
exchanged.

## What a proof takes for granted

- **The model is right.** `same_as_cpu_test.cc` has a real CPU take the same
  steps from the same state, and compares all registers, the flags that are
  known and the memory after each. `x86_64_test.cc` does the same with each kind
  of instruction alone. They do so for some values. An instruction that the
  model does not have makes the proof red.
- **The thread has no shadow stack**, which a program only has if it asks for
  one. glibc's code for it is not proved.
- **The thread has no handler of `_pthread_cleanup_push`** in the list that
  `longjmp` runs. glibc compares addresses of the stack to find those that it
  passes, which means nothing between two stacks.
- **glibc's pointer guard does not change** after the program has begun.
- **The caller is outside of the C library**: more than 16 MB from where it is
  loaded, or before that.
- **No signal handler runs in between** and changes what the proof knows.
- **The call reaches the function**: the dynamic linker is not proved.
- crux-llvm, Z3 and clang.

`makecontext` and `setcontext`, which begin a stack, are not proved.

## Every glibc

A program that is linked dynamically runs with the glibc of its machine. This
proves the same for each version that Debian has packaged, of
[third_party/glibc](/third_party/glibc/README.md), and compares each with the
CPU:

```sh
cd test/every_glibc && bazel test //...
```

Only people run it. It is a module of its own, so that no query of bedrock's
`//...` fetches a build. Run it when a
build is added there, and when `x86_64.cc` or `setjmp_test.cc` changes. The
glibc of [the toolchain](/third_party/llvm/README.md) is proved with all other
tests.
