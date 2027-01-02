# A copy of a value for each CPU

[PerCpu](per_cpu.h) has a copy of a value for each CPU, each on cache lines of
its own, with a mutex that no caller sees. A `PerCpuLock` has one of the copies
as long as it lives: that of the CPU that the thread is on, or the one at an
index. There are two ways to use it.

## A tally

Many add to it, and few read it.

```cpp
PerCpu<Tally> tallies_;

PerCpuLock tally(tallies_);
++tally->requests;

uint64_t requests = 0;
for (size_t i = 0; i < tallies_.size(); ++i) {
  PerCpuLock tally(tallies_, i);
  requests += tally->requests;
}
```

## A value that is read often and seldom written

Who writes sets each copy, and one thread writes at a time. Until that has come
to a CPU's copy, a reader there may still see the old value, even after a reader
on another CPU has seen the new one.

```cpp
PerCpu<Times> times_;

PerCpuLock times(times_);
return times->last;

absl::MutexLock lock(writes_);
for (size_t i = 0; i < times_.size(); ++i) {
  PerCpuLock times(times_, i);
  *times = now;
}
```

## What it promises

- **A copy is whole.** Which copy a thread gets matters to speed alone. The
  kernel may move the thread to another CPU at any moment, and then two threads
  use one copy, in turn. So do they always on two CPUs whose numbers are as far
  apart as there are copies. There are such CPUs when one came online after the
  PerCpu was made, and when the numbers have gaps: of the CPUs 0, 2, 4 and 6, 0
  and 4 have one copy, and 2 and 6.
- **How many copies there are is no promise.**
- **clang checks the callers.** For its thread safety analysis the PerCpu is a
  lock that a `PerCpuLock` holds shared.
  [per_cpu_refused.cc](../tools/warnings/testonly/per_cpu_refused.cc) has what
  clang refuses.

## Why it is no restartable sequence

glibc would share its registration for rseq(2). But such a sequence is assembly
for each architecture that ends in one store, and a caller here may do anything
to its copy. Who walks over the copies would also have to stop the other CPUs
(`MEMBARRIER_CMD_PRIVATE_EXPEDITED_RSEQ`). A PerCpu of a number, which can only
add and sum up, could have one. It is not defined, so that it stays free for
that.
