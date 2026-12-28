# How the blocking pool grows and shrinks

[BlockingPool](blocking_pool.h) runs calls that block, such as the system calls
that io_uring lacks. It has no size. It keeps one idle thread ready, starts at
most one thread at a time, wakes the thread that went idle last, and ends a
thread that has been idle for 10 seconds.

This is the design that russ approved on 2026-12-28. The measurements come from
a prototype of plain pthreads, made before the pool was.

## The design

1. **One thread is always ready.** A thread that takes work while no other
   thread is idle or on its way first starts another, then makes its call. A
   thread that submits work, such as one that serves a ring, only adds to a list
   and perhaps wakes a thread. It never starts one.
2. **One start at a time.** While a thread is starting, no other start begins.
   Calls that return in the meantime take waiting work, so short calls need few
   threads. The speed of the machine limits the growth, without a timer.
3. **The thread that went idle last gets the next call.** Threads that are not
   needed then stay idle long enough to be noticed.
4. **A thread that is idle for 10 seconds ends**, unless no other is idle. The
   first to go idle waits without a timer, and so does one that is left alone. A
   quiet program has one idle pool thread and no wakeups.
5. **A thread can sleep on the CPU of its caller.** `SubmitNear` is for a caller
   that is about to sleep, such as a ring's thread. It wakes the thread that
   sleeps there before any other ([below](#on-which-cpu-a-thread-wakes)).

### What it guarantees

- While the system allows new threads, no call waits for another to return. A
  lock and its unlock can't deadlock in the pool.
- Apart from threads that are ending, there is at most one more than were busy
  at one time. A thread is busy from when it takes a call until it comes back
  for the next, a little longer than the call itself. In a FUSE server each call
  belongs to a request that a program waits for, so programs have to block for
  the pool to grow.
- Correctness doesn't depend on the 10 seconds. Any other value changes only the
  cost.

A TLA+ model has each of these, with refused threads and the pool's end:
[formal](/formal/README.md).

### When the system refuses a thread

A limit such as systemd's `TasksMax` can refuse a start. The call then runs
without a replacement, and the pool tries again each time a thread takes work.
Until a start succeeds, the pool acts like one of a fixed size and can deadlock.
Nothing in user space can prevent that. The pool logs the refusal, and work that
has not begun can still be withdrawn.

## Too many threads

The literature gives two reasons to limit threads. Neither calls for a fixed
limit here.

- **Too many threads that run at once.**
  [SEDA](https://www.cs.princeton.edu/courses/archive/fall04/cos518/papers/seda.pdf)
  shows throughput falling as threads grow, and
  [.NET's pool](https://learn.microsoft.com/en-us/archive/msdn-magazine/2010/september/concurrency-throttling-concurrency-in-the-clr-4-0-threadpool)
  searches for the best number. Its authors say that the search works badly for
  calls that block, the only kind that this pool gets.
- **Knowing when a thread is blocked.** Linux's
  [workqueues](https://docs.kernel.org/5.4/core-api/workqueue.html) start a
  worker only when the running one sleeps. That is the best policy known, but
  only the kernel can see the sleep. libdispatch approximates it by reading
  `/proc` on a timer.

One start at a time approximates the kernel's rule without a timer: if calls
return faster than threads start, the pool barely grows. For 1,000 calls that
are submitted at once, on 4 CPUs:

| Calls | Policy | All done (ms) | Longest submit (us) | CPU per call (us) | Threads |
| --- | --- | --- | --- | --- | --- |
| Cached `stat` | Fixed at 16 | 11.2 | 139 | 20.1 | 16 |
| Cached `stat` | Submitter starts threads | 11.9 | 94 | 18.9 | 20 |
| Cached `stat` | One start at a time | 0.8 | 31 | 2.2 | 8 |
| Block for 10 ms | Fixed at 16 | 640 | 33 | 12.7 | 16 |
| Block for 10 ms | Submitter starts threads | 29 | 211 | 41.0 | 666 |
| Block for 10 ms | One start at a time | 39 | 24 | 45.8 | 531 |

The price is slower growth when every call really blocks: 1,000 calls that all
wait for the last one took 71 ms, against 36 ms when the submitter starts
threads. A fixed pool never finishes that case. 5,000 such calls took 272 ms.

## When to end a thread

An idle thread costs memory, about 34 KB measured, half of it kernel stack. To
start and end one costs about 46 us of CPU. The choice between them is the [ski
rental problem](https://arxiv.org/pdf/1112.0442): without knowing the future,
waiting until the idle time has cost as much as a restart is never worse than
twice the best possible choice. No rule without randomness does better.

That paper also shows that giving work to the server that went idle last splits
the problem into one simple timeout per server. The order matters as much as the
timeout. After a burst of 500 calls, then 1,000 short calls a second and a
timeout of 1 second, the prototype had this many threads:

| Which idle thread wakes | After 0.5 s | After 1.5 s | After 5.5 s |
| --- | --- | --- | --- |
| The one that went idle last | 501 | 2 | 2 |
| The one that is idle longest | 501 | 501 | 501 |

One `absl::CondVar` that all threads share wakes the one that is idle longest.
With that order a timeout never shrinks the pool under light load, so each
thread has its own.

**Ending a thread at once when more are idle than there are CPUs works badly.**
With 64 calls of 1 ms that arrive together every few milliseconds:

| When a thread ends | Time for 64 calls (ms) | CPU per call (us) | Threads started per second |
| --- | --- | --- | --- |
| Never | 1.8 | 29.8 | 32 |
| At once, above 4 idle | 3.4 | 95.8 | 6,659 |
| After 10 s idle | 1.8 | 29.6 | 32 |

One of the six cases went the other way: with 256 calls of 100 us, ending
threads at once took 2.6 ms, against 3.4 ms, because fewer threads competed for
the CPUs. libfuse's
[source](https://github.com/libfuse/libfuse/blob/master/lib/fuse_loop_mt.c)
reached the same conclusion: it advises against ending idle threads, and says
that it should be delayed if done at all.

### Why 10 seconds

Memory and CPU have no common price, so the exact break-even can't be computed.
The value bounds the waste on both sides instead:

- **CPU:** a thread can end and start again at most once in 10 seconds. For
  1,000 threads that is at most 0.5 % of one CPU.
- **Memory:** 1,000 threads left from a burst hold about 34 MB, for about 10
  seconds.

Other pools use from 0.5 to 300 seconds: Rust's `blocking` 0.5, io_uring's
workers 5, tokio 10, GLib 15, .NET 20, Java, Folly and gloop 60, Linux's
workqueues 300. The timed wait added no measurable cost to a round trip (25 us
either way).

### Why there is a timer

The rule [No timers](/docs/rules/style/no-timers.md) allows a time bound for
efficiency, if russ approves it. "Not needed any more" has no event to wait for.
Without a timer, a thread could check how long the oldest one has been idle
whenever a call returns. That works while calls arrive, but after a burst and
then silence every thread stays.

## On which CPU a thread wakes

When a thread wakes another, it is still running itself, so the kernel puts the
woken one on another CPU if one is idle. To wake that CPU costs more than most
calls do. `SubmitNear` avoids it: after its call, a thread binds itself to the
CPU that the call came from, and sleeps there. When it takes its next call it
frees itself first, so that a long call can move to a CPU that is idle, and that
a program or a thread that the call starts isn't bound.

Time until the caller has its answer, in microseconds, on the real pool, with 4
CPUs:

| Calls | `Submit` | `SubmitNear` |
| --- | --- | --- |
| One empty call | 24 | 7 |
| One call that computes for 10 us | 34 | 19 |
| One call that computes for 5 us and sleeps for 100 us | 187 | 174 |
| 16 at once that compute for 50 us each | 389 | 344 |
| One call that computes for 100 us, while the caller does too | 125 | 198 |

The last row is why the caller has to choose. The kernel doesn't move a call
soon enough from a caller that goes on computing, so computing work belongs in
`Submit`.

fusewire's example loopback has its calls made for threads that serve rings, on
the same machine, with `tmpfs` below it. In microseconds per operation, with 1
and 4 clients:

| Operation | `Submit` | `SubmitNear` |
| --- | --- | --- |
| Create a file and unlink it | 173, 654 | 108, 390 |
| Open a file and close it | 65, 78 | 44, 56 |
| Look up a name that is missing | 40, 50 | 14, 42 |

- **To wake the thread that last ran on the caller's CPU isn't enough.** The
  kernel moves it all the same: no call of 1,000 ran there.
- **Only one thread is bound to a CPU**, and it keeps that place during its
  call. When any idle thread could take the place of one that was in a call, a
  burst bound one thread after another to the same CPU. 16 calls of 50 us then
  took 700 us.
- **A call that never ends must not hold the place.** Another thread takes it
  once it has begun and ended a call while that one lasted.
- **A thread gets back the CPUs that it had before.** CPUs that the system adds
  for the program later, while it runs, are then not used by the threads that
  were bound before, nor by those that they start.

## Why not gloop's pool

gloop is [abseil/gloop](https://github.com/abseil/gloop), read at commit 5adb427
and built with bedrock's compiler for the same tests.

| | This design | gloop's `ThreadPool`, no limit | gloop's `ThreadManager` |
| --- | --- | --- | --- |
| Growth | One at a time, by a pool thread | One at a time, by the submitter | By a timed policy |
| Shrinking | 10 s, the last to go idle wakes first | 1 min, the same order | Idle for 20 s |
| 17 calls, the last frees the others | 1.7 ms | 0.8 ms | 2,016 ms |
| 1,000 calls, the last frees the others | 71 ms | 68 ms | Not done after 60 s |
| 1,000 cached `stat`: longest submit | 31 us | 1,143 us | 24 us |
| Round trip | 25 us | 29 us | 28 us |
| The system refuses a thread | Goes on, and tries again | Sleeps and tries again for about 3 minutes, then ends the process | The same |
| Withdraws a call that has not begun | Yes | No | No |
| Architectures | Any | x86-64, ARM64 | x86-64, ARM64 |

`ThreadPool` is good, and its threads live nearly as these do. Two things rule
it out for a server that serves a ring:

- **It starts threads on the thread that submits**, with the pool's lock held.
  That is a ring's thread, which must never block.
- **A refused thread stops that thread for up to 3 minutes, then ends the
  server**, and the mount with it.

Work could be handed to gloop by a pool thread alone, but that would still need
a queue of our own to withdraw calls. What gloop then saves is about 100 lines,
for 107 of its libraries. How its threads end is copied here: each joins the one
that ended before it.

Folly's `CPUThreadPoolExecutor` also wakes the last thread to go idle and ends
idle ones after 60 seconds, but it needs a maximum and can't withdraw a call.
libdispatch relies on a timer.

## How this was measured

On a cloud machine with 4 CPUs and Linux 6.18.44. The numbers of the bursts are
medians of 15 runs for the prototype and 9 for gloop. The prototype is not this
code, so they compare policies and don't predict the pool. Machines with many
CPUs, and calls of a real file system, haven't been measured.

This does not cover how to end a call that already hangs in the kernel, nor when
to use io_uring rather than the pool.
