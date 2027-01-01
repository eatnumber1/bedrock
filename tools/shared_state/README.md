# Requests share nothing that is not guarded

A server handles many requests at once, and two of them can write the same
object. Clang checks that a guarded field is used with its lock held, but not
that a field which needs a guard has one. `shared_state_test` does: what the
requests share is constant, or a lock or an atomic, or guarded, or never written
while the program serves. Anything else must be in a list, which only shrinks.

```starlark
load("@bedrock//tools/shared_state:shared_state.bzl", "shared_state_test")

shared_state_test(
    name = "shared_state_test",
    locks = {"app::Mutex": "it is an absl::Mutex that counts its waiters"},
    program = ":server",
    roots = ["app::Service"],
    serving = "app::Serve",
    unguarded = "unguarded.txt",
)
```

`roots` are the types whose objects the requests share, and `serving` is the
function in which `main` handles requests. `locks` are the project's own types
of locks, each with the reason why it is one; those of `std::` and `absl::` are
known. That a type is a capability to Clang does not make it a lock: a role or a
permission keeps nobody out. One that no `GUARDED_BY` needs fails the test. The
list has a row `NAME|KIND|REASON` for each finding, and the line
`# shrink-only: bars:2`, by which a commit that adds a row needs a `Grows` line.
It may also have rows of the kinds `passes` and `owed`, which say how a value
may pass from one request to another by that field. This test does not judge
those.

## How it works

1. The program is taken as the plain build has it, also under a sanitizer.
   The pinned clang-tidy loads `tools/tidy_plugin`, whose check
   `bedrock-shared-state` writes down for each C++ file of the program, also
   those of other modules, its types, variables, writes and calls.
2. The test follows the fields of each root, and each global, `static` and
   `thread_local` variable, into all the types they are made of.
3. It follows the calls. A function runs only outside of serving if each of its
   uses is a direct call from `main` or from another such function. All else may
   run while the program serves: what serving calls, a virtual method, a lambda,
   a coroutine, a destructor, and what has its address taken.

The kinds of a finding:

| Kind | What it is |
|---|---|
| `written` | Something writes it while the program serves |
| `thread_local` | One request after the other uses it |
| `pointer` | A pointer to what is not a type of ours, such as an `int` |
| `callable` | A `std::function`, whose captures are not known |
| `void` | A `void *` |
| `opaque` | A type that no file defines, or a library's that is not known |
| `union` | Fields that share their bytes |
| `cast` | A function that takes away the const of what it is given |
| `guard` | A `GUARDED_BY` that names neither a known lock nor one of `locks` |
| `unchecked` | A guarded field is used where Clang checks no lock |
| `guarded`, `atomic` | It is shared and written, and that is right: no row is needed |

Every object that the program links needs its facts, and the link itself says
which those are. One that came by a way that the test does not follow, such as
`malloc` or the attribute of another rule, fails the build with its label.
Abseil is passed over, as its types are known.

## What it assumes

- **A type in `locks` keeps others out**, as its annotations say. It is not
  looked into.
- **Clang's analysis is on.** `-Wthread-safety` must be an error in each file
  that uses a guarded field. Where it is off, each use is `unchecked`.
- **Types of `std::` and `absl::` do what their names say.** They are not looked
  into: a container holds its elements, and a call that is not const writes it.
  A type that the plugin does not know is `opaque`, and so is one of them that
  has fields and is the base of a type of ours.
- **A struct of C's is one value**, like an integer: one in no namespace, with
  neither a base nor a method.
- **Another thread gets an object only from a root, a variable or an argument.**
  An object that a function makes and gives to nobody is its own.
- **A constructor and a destructor have their object to themselves.**
- **Only C++ is read.** `not_read` names each library of C or assembly that the
  program links, and each without source. A function there counts as one that
  writes all it gets; a variable that only it writes is not seen. Of assembly in
  C++ the operands are seen, and not a name in its text.
