# The checks of the lint that a matcher cannot express

A plugin that the lint's clang-tidy loads (`//tools:style_checks.bzl`), so each
project that runs the lint runs these. `bedrock-macro-definition` and
`bedrock-constant-comment` are described in [checks.cc](checks.cc). The others
close gaps of clang's thread safety analysis, and are for programs whose
requests overlap.

## bedrock-ends-at-pause

A token says something that is true until other coroutines run, such as "this
was just committed". Its class has a mark:

```cpp
class [[clang::annotate("bedrock::ends_at_pause")]] Committed { ... };
```

No value of such a class, or of anything with one in it (a `StatusOr`, an
`optional`, a vector, a `unique_ptr`), lives over a `co_await` or a `co_yield`.
Refused are:

- a variable with a pause after it in its scope, whether or not it is used
  there. End the scope before the pause;
- a value in an expression that pauses, unless it is made of the pause's result.
  The results of a `co::WhenAll` are such values: the first waits for the last;
- a parameter of a coroutine, a reference or pointer too, and a lambda's capture
  if the lambda is a coroutine;
- what may live anywhere, so that no pause is seen: a member of a class without
  the mark, a lambda's capture by value, a static variable, `new`;
- a mark `bedrock::...` that no check reads, as when it is misspelt.

A coroutine may return one. Nothing runs between its `co_return` and the
coroutine that awaits it. That holds for `co::Co`, `co::ShieldedCo` and
`co::CancellableCo`.

Not seen: a pause in a plain function, such as SQLite's on a stack of its own; a
value whose type is erased (`std::any`, `shared_ptr<void>`) or that is kept as
bytes; and what the token says, copied out of it.

## bedrock-constructor-locks

Clang checks no body of a constructor or destructor. So one that calls something
with a mark, uses what is `ABSL_GUARDED_BY` a lock, or ends a member or a base
that has a marked destructor, needs the same mark, and then clang checks whoever
makes the object. What forbids a lock is passed on where clang does so for a
method: for a variable, and for a member of the same class. It takes no lock of
another object: that goes into a method.

The object's own locks, and those of its members and its variables by value,
need no mark, as nobody else has the object yet, or still. It may take one
itself, but then it calls nothing after that, in its scope or below it, that
forbids that lock.

Not seen: an object that its constructor has handed to another thread, or that
one still uses while it is destroyed.
