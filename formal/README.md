# Models

What several threads do at the same time, in TLA+. The checker TLC goes through
every order of the steps, for a few threads, and tests what has to hold in each
state. A test that runs the code sees some of those orders.

| Model | What it covers |
| --- | --- |
| [blocking_pool.tla](blocking_pool.tla) | When a thread of a [BlockingPool](/bedrock/blocking_pool.md) starts, sleeps, is woken and ends. [MCblocking_pool.tla](MCblocking_pool.tla) has the values for its constants |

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
| `ComingRight`, `TypeOK`, `NamesEnough` | The pool's count of the threads on their way is right, and so is the model itself |

| Configuration | What it is for |
| --- | --- |
| `pool_dependent` | Calls that wait for one another, as those for a lock wait for the unlock |
| `pool_refused` | A system that may refuse each thread after the first, or its umask |
| `pool_shrinks` | Time that passes |

A model that finds nothing may be one that cannot. So it has mistakes that it is
given one at a time, by the constant `Mistake`, and a test that TLC finds each.
[BUILD.bazel](BUILD.bazel) lists them.

## What is not modelled

- More than 3 works and 6 threads.
- On which CPU a thread sleeps, and so which one is woken: the model wakes any.
- That few threads start for short calls: how many is a matter of speed
  ([blocking_pool.md](/bedrock/blocking_pool.md) has measurements).
- The order of memory accesses. Each step is one that holds the pool's lock, or
  one call without it.

## Running them

`bazel test //formal/...` runs all. The log of a test has TLC's output, with the
steps that lead to a violation. To try something by hand, with a Java and
[tla2tools.jar](https://github.com/tlaplus/tlaplus/releases/tag/v1.7.4), in a
copy of this directory:

```sh
java -jar tla2tools.jar -config pool_refused.cfg MCblocking_pool
```
