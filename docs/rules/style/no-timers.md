---
id: rule-no-timers
kind: local
mechanized: [groundrules:shell_sleeps, groundrules:wait_timeouts, //tools/banned_symbols:banned_symbols_test.bzl]
audience: [author, style-review, protocol, correctness]
strength: rule
purpose: russ, 2026-10-09: "Timers are inherently brittle. If things are slow, the system breaks."
who: [everyone]
applies_when: You write a wait, a timeout, a sleep or a retry, or a design that assumes a delay.
section: 1.11
order: 10
layout: block
title: No timers
index: code
index_order: 220
index_text: No timers in the codebase (russ, 2026-10-09: "Timers are inherently brittle."): wait on the event.
---

- Code must wait for an event instead of a time.
- When an event does not send a signal, code may use a timeout.
- A timeout must carry a comment.
- Only russ may approve a timer of dcfs.
- The correctness of a design must not depend on a time bound.
- The efficiency of a design may depend on a time bound.
- A hang guard may use a timer.
- The correctness of a program must not depend on a hang guard.

<!-- background -->

russ, 2026-10-09, on the restart race: "I don't like timers in our code.
They're necessary sometimes ... Timers are inherently brittle. If things are
slow, the system breaks. This system should work on everything ranging from an
idle 256 core supercomputer to a 1 core raspberry pi under 40 loadavg."

- **Wait on the event, and let the caller cancel.** To wait for another
  process, the kernel or a filesystem, block on what signals the change: a
  `pidfd` for a process's exit, a lock (`flock`, which the kernel releases
  when its holder dies), a `read` or `poll` with no timeout, an inotify watch.
  The wait ends when the thing happens or when the caller cancels it (a signal:
  Ctrl-C, systemd killing the helper); it never ends because a number of
  seconds went by. A slow machine then makes everything slower and nothing
  wrong.
- **A timeout is permitted only where the thing waited for cannot signal**, and
  then it is named and justified in a comment: say what cannot signal and what
  the duration is a bound on. The daemon has one timer, the sync timer (russ,
  2026-12-23: "Yes, I approve that one timer."): it begins a sync point soon
  after the kernel's own writeback, which signals nothing, while the disk is
  still awake; it is for efficiency only, and what a point may clear never
  depends on when it comes. In the daemon each use is an `allow` line of
  `tools/banned_symbols.txt` that names it.
- **A design's correctness never rests on a bound of time** (russ,
  2026-11-20: "I think I'd previously pushed you away from bounded delay
  assumptions because it's not actually bounded in reality. The kernel or dcfs
  or both can be slow such that the assumed bound is broken."). The kernel's
  writeback of an inode, a wakeup, a signal and a step of dcfs itself have no
  bound a model may assume. A clock may decide efficiency, never correctness:
  step 25.28f's `"aged"` sync point leaves the clock's test free in the model
  (`FsyncChoices` in `formal/dcfs_sync.tla`), and every invariant of
  `MC_sync_*_aged_free.cfg` holds whatever it decides.
- **A hang guard may use a timer** (russ, 2027-01-01: "no timers *except* as a
  hang guard"). It ends what is stuck, such as a failed program whose stack
  trace hangs (`bedrock::Init`, 3 seconds), and no correct run depends on it.
- **No watchdog on a wait that can signal.** A worked case, 2026-12-11: a
  proposed limit on how long the history gate waits for a BuildBuddy
  executor was withdrawn under this rule. The remote service can signal, so
  the wait ends when it does or when the caller cancels; the gate instead
  shows what it is waiting on. russ had asked that every timer be justified
  against the rule: "Remember our rule against timers. Pretty much
  everything you're discussing is timers. Is that appropriate? Go read the
  actual rule, it's not a blanket ban on timers but you need to justify to
  me why this all makes sense or not."
- **Mechanically:** two checks. `wait_timeouts` of groundrules reports, in C and
  C++, each wait that a timeout can end: `poll`, `ppoll`, `epoll_wait` and its
  relatives, `select`, `sigtimedwait`, `recvmmsg` and the like, by any wrapper of
  the same name, the timeouts of io_uring, `SO_RCVTIMEO`, and Abseil's waits
  `WithTimeout` and `WithDeadline`. A timeout of 0, which does not wait, and one
  of -1, which waits for the event alone, are none. The wait is excused by a
  comment in its statement or directly above it that says one of:
  `cannot signal: WHAT` and what the time bounds; `unknowable: SOURCE`; or, in a
  wrapper, that it is "the caller's timeout", for its caller gives the reason. A
  poll with 0 in a loop polls by the clock too, and is not seen.
  The test `//tools/banned_symbols:banned_symbols_test.bzl` with the list
  `NO_TIMERS` (`tools/banned_symbols/no_timers.txt`) refuses `sleep`, `usleep`,
  `nanosleep`, `clock_nanosleep`, `alarm`, `timer_create`, `timerfd_create`,
  `setitimer`, `sqlite3_busy_timeout`, `sqlite3_busy_handler` and the timed
  waits of pthreads and Abseil in a program, or in the libraries of a project
  that ships no program (`banned_symbols_in_libraries_test`). A use that must
  stay is an `allow` line of the project's own list, which names it. A SQLite
  lock that is not free is an immediate, clear error: one daemon owns a cache
  database, so a conflict is that check or a bug, never something to retry.
  dircachefs refuses a bare `sleep` in a guest script too, except those of its
  `tools/repo_shape_sleeps.txt`, which only shrinks. A guest script waits for a
  process with `wait`, a fifo read, a lock (`flock FILE true`) or a pidfd, not a
  loop of `sleep 0.1`.
