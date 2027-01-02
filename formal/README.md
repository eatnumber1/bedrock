# Models

What several threads do at the same time, in TLA+. The checker TLC goes through
every order of the steps, for a few threads, and tests what has to hold in each
state. A test that runs the code sees some of those orders.

| Model | What it covers |
| --- | --- |
| [pool_machine.h](/bedrock/state_machine/pool_machine.h) | When a thread of a [BlockingPool](/bedrock/blocking_pool.md) starts, sleeps, is woken and ends |
| [compute_queue.tla](compute_queue.tla) | When a task of a [ComputeQueue](/bedrock/compute_queue.h) starts, runs, is withdrawn and gives its room back. [MCcompute_queue.tla](MCcompute_queue.tla) has the values for its constants |
| [handoff_queue.tla](handoff_queue.tla) | The steps of the two threads of a [HandoffQueue](/bedrock/handoff_queue.h), which has no lock |
| [database_log.tla](database_log.tla) | How a [Database](/bedrock/sqlite_database.h) keeps SQLite's log short beside readers that keep their transactions. [MCdatabase_log.tla](MCdatabase_log.tla) has the steps of a copy |

The pool's model is [a state machine in C++](/bedrock/state_machine/README.md).
`CheckMachine` goes through it, and TLC judges the same states and claims, which
the C++ writes as TLA+. The compute queue's is TLA+ written by hand.

Each step names the function that it stands for. Who changes such a function
changes the model in the same commit: nothing compares the two.
[dircachefs](https://github.com/eatnumber1/dircachefs/blob/main/formal/README.md#tla-in-five-minutes)
explains TLA+ in five minutes.

## What has to hold of the pool

| Property | In words |
| --- | --- |
| `ThreadOnItsWay` | Work that waits has a thread that is started or woken, or that has just come back from a call. So no call waits for another to return. Not where the system refuses a thread |
| `EveryWorkRuns` | What is submitted runs in the end, also if the system refuses threads, as long as the calls before it return |
| `FewThreads` | Apart from threads that are ending, there is at most one more than were busy at one time. A thread is busy from when it takes a call until it comes back for the next |
| `OneStays` | A thread stays until the pool ends |
| `Shrinks` | Once no more work comes, one thread is left. Only this depends on the time |
| `EndEnds` | The destructor returns, once the calls do |
| `AllJoined`, `JoinsKnown` | Then each thread has been joined, by one that knew it |
| `ComingRight`, `CountRight`, `IdleRight`, `NamesEnough` | The pool's counts of its threads and of those on their way are right, and so is the model itself |

| Run | What it is for |
| --- | --- |
| `pool_dependent` | Calls that wait for one another, as those for a lock wait for the unlock |
| `pool_refused` | A system that may refuse each thread after the first, or its umask |
| `pool_shrinks` | Time that passes |
| `pool_no_time` | Shows that TLC finds a claim about the end that does not hold |

## What has to hold of the compute queue

| Property | In words |
| --- | --- |
| `WithinLimits` | The tasks of one urgency and of those below it take no more than its limit together, so the rest is free for the more urgent. One alone may take more |
| `RoomIsUsed` | The next task waits only for as long as there is no room for it |
| `InOrder` | Of one urgency, none starts before one that came earlier |
| `EveryTaskRuns` | What is submitted runs in the end, if no more comes. Here that is so because there are few tasks: while more urgent ones keep coming, one may wait for ever |
| `EndEnds`, `NoneLeft` | The destructor returns once all have run |
| `CountsRight`, `TypeOK` | What the queue counts is what runs, and the model itself is right |

`compute_mixed` has tasks of different sizes, one larger than its limit.
`compute_each` has all three urgencies, with room for one task at a time.

## What has to hold of the hand-off queue

| Property | In words |
| --- | --- |
| `InOrder` | The items come out in the order in which they went in |
| `Untouched` | An item does not change while the other thread uses it |
| `NoneForgotten` | While that thread waits, each item has its signal |
| `AllThere` | At the end each item was taken, or counted as lost |
| `Ends` | Both threads come to an end |

Each step happens at once in the model. That acquire and release are enough for
that in the code is not shown.

## What has to hold of the database's log

| Property | In words |
| --- | --- |
| `CopiesAreWhole` | A copy brings all of the log into the database, whatever readers do meanwhile |
| `BodiesHaveAState` | A body reads the state that its number is of, also after a begin that failed |
| `LogIsBounded` | The log is never longer than what a copy follows |
| `WriteEnds`, `ReadEnds` | Each `Write()` ends, and each `Read()`, however many others there are |

`database_log` has SQLite's four marks and five readers.
`database_log_old_marks` has three marks, which are also held at the states of
older commits. `database_log_shared` shows that a reader shares an old mark, or
the model would show less than it says.

What of this model is SQLite's, at 3.53.4:

| SQLite, in `wal.c` | In the model |
| --- | --- |
| `walTryBeginRead` | `Highest`, `IsGood`, `First`, `Share`, `Want`, `Move`, `Moved`, `WriterReads` |
| `walRestartLog`, `walRestartHdr` | `FreshMarks`, and when the log starts over in `Commit` |
| `walCheckpoint` | `Copy`, `Copied` |
| `WAL_NREADER` | `Marks`, which are those but for 0 |

The rest is the Database's. `database_log_source_test` has a checksum of each of
these texts. So it fails when another version of SQLite, or a patch of it, has
changed one. Who then reads it corrects the model before the checksum.

## Mistakes that they find

A model that finds nothing may be one that cannot. So it has mistakes that it is
given one at a time, by the constant `Mistake`, and a test that TLC finds each.
[BUILD.bazel](BUILD.bazel) lists the compute queue's and the log's, where
each step of a copy is also left out once, and
[pool_machine_test.cc](/bedrock/state_machine/pool_machine_test.cc) the pool's,
where `CheckMachine` finds each.

## What is not modelled

- More than 5 tasks. Which one starts is also proved of the code
  (`bedrock/line_proof`), for limits and sizes that may be anything.
- When the pool lacks threads for a compute queue: a thread may hand its next
  task on at any time. That it does so when others wait for it is tested
  (`bedrock/compute_queue_test.cc`).
- More than 3 works and 6 threads.
- On which CPU a thread sleeps, and so which one is woken: the model wakes any.
- That few threads start for short calls: how many is a matter of speed
  ([blocking_pool.md](/bedrock/blocking_pool.md) has measurements).
- The order of memory accesses. Each step is one that holds the pool's lock, or
  one call without it.
- More than 5 readers of a Database, and with 5 more than 2 commits. The tests
  show the need of each step before a copy with two marks, in seconds. With four
  marks and five readers it takes minutes, so that was run by hand, with
  `LastState = 3` and `Limit = 2`: TLC finds no error in 11 million states, and
  one without each of the steps.
- How SQLite writes the log and copies it: each is one step, as its locks make
  it. What a reader learns from the number of a state is proved of the code
  (`bedrock/sqlite_proof/state_number_proof_test.cc`).

## Running them

`bazel test //formal/... //bedrock/state_machine/...` runs all. The log of a test has TLC's output, with the
steps that lead to a violation. To try something by hand, with a Java and
[tla2tools.jar](https://github.com/tlaplus/tlaplus/releases/tag/v1.7.4), in a
copy of this directory:

```sh
java -jar tla2tools.jar -config compute_mixed.cfg MCcompute_queue
```
