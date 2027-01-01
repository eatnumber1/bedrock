# SQLite

SQLite comes from Bazel's registry. The patches here change how its threads
share the index of the write-ahead log (the `-shm` file).

SQLite copies the header of that index with `memcpy` while another thread may
write it. It finds a torn copy by its checksum, so to C++ it is a data race, and
a copy that is torn and still has the right checksum is possible.

Each patch applies after those before it. The first three keep SQLite as it is
and leave it without a data race:

1. `0001-atomic-accesses.patch`: each access outside the header is an
   `AtomicLoad` or `AtomicStore`, as most of them already were.
2. `0002-list-the-pages-under-the-lock.patch`: a checkpoint lists the log's
   pages after it has the lock that keeps a writer from starting the log again,
   no longer before.
3. `0003-copy-the-header-by-words.patch`: the header is copied by `AtomicLoad`
   and `AtomicStore`, word by word, in place of `memcpy`.

The last is for us alone:

4. `0004-number-each-header-write.patch`: each write of the header has a number
   of 64 bits, its upper half in a field that SQLite does not use.
   `sqlite3_wal_header.h` has the order in which the words are written and read.
   It makes what is read one write, also without the checksum
   (`bedrock/sqlite_proof/wal_header_proof_test.cc` proves it).

The proof takes its rule of what a load may see from
`bedrock/sqlite_proof/proof_only/release_acquire.h`, which quotes the C++
standard for each part. `bedrock/sqlite_proof/release_acquire_test.cc` compares
the rule with the published verdicts on the classic litmus tests. The proof does
not see which memory order the patch names: it reads each access as an acquire
or a release, as the patch has them.

`bedrock/sqlite_threads_test.cc` runs real threads under ThreadSanitizer.

## What it takes for granted

- Each program that has the database open has the patches. One without it can
  share the index, since its layout is the same and the checksum is still
  checked. What is known then is what SQLite says without them.
- Of any two calls of the VFS's `xShmBarrier`, the later sees what the earlier's
  thread had seen: it takes one mutex, or is a read-modify-write of one word,
  for all threads. A fence alone is not enough for the proof. SQLite's "unix"
  VFS takes its global mutex, so this holds between the threads of a program.
  Between programs it has only a full fence of the CPU, which C++ says nothing
  of. Any other VFS has to do it itself, also one that keeps the index in the
  memory of one program.
- Recovery starts the numbers again. It runs when no header can be read: when
  the first connection opens the database, or after a program died in a write.

## Using it in another project

Bazel takes patches from the root project alone. A project that has bedrock, and
wants this, needs a copy of the patches and of the `single_version_override` in
`MODULE.bazel`. Without them it has SQLite as it was, and nothing says so. What
opens more than one connection to a database should therefore depend on
`@bedrock//third_party/sqlite:patched`, which then does not compile. In the
package of the copies, this fails when they are not those of the bedrock that
the project pins:

```starlark
load("@bedrock//third_party/sqlite:patch_copies.bzl", "patch_copies_test")

patch_copies_test(name = "patch_copies_test")
```

With another version of SQLite they may not apply. Then the build fails.
