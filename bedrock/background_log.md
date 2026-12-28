# How a program logs without waiting

A `LOG` writes its line where it stands. If stderr is a full pipe or a slow disk
it waits there, and on a thread that runs coroutines every request waits with
it. While a [BackgroundLog](background_log.h) lives, `LOG` only copies the line,
and a thread of its own writes it.

## What a program can rely on

- A `LOG` waits for a lock that is held for a copy, and for nothing else. The
  buffer has 256 KiB, and a second one is being written meanwhile.
- A line that finds no room is lost, and so is one whose write fails. The next
  line that can be written says how many.
- `LOG(FATAL)` and a `CHECK` that fails wait until the lines before them are
  written, and then write their own.
- In a child after `fork(2)`, which has no thread of this, each `LOG` writes its
  own line and may wait.
- While it is made and while it ends, a line may come twice.

## What it costs

- **A crash loses what is not yet written.** That is a signal such as SIGSEGV,
  `abort`, `_exit`, and an `exit` that does not return from `main`.
- **`absl::FlushLogSinks` waits for the reader of the log**, so no coroutine
  calls it. If another thread adds or removes a log sink meanwhile, every `LOG`
  waits too, because Abseil has one lock for all sinks.
- `absl::InitializeLog` has to come before it. Until then Abseil writes every
  line to stderr itself, whatever the threshold.
