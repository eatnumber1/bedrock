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

## bedrock-unseen-lock-call

Clang compares a mark (`ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_)`, also of
`!mutex_`, `ABSL_LOCKS_EXCLUDED` and the others) with the locks that are held
where the function is called by its name. This check refuses the other ways to
call it:

- a lambda with a mark, or an object whose call has one, given to a template, as
  `absl::FunctionRef`, `absl::Cleanup` and `absl::c_all_of` are;
- the name of a marked function without a call, such as `&Class::Method`. Only
  outside the class may it need its object's own `!mutex_`: there clang asks
  nobody for that;
- a library's template of a class whose call, constructor or destructor has a
  mark: `std::optional<absl::MutexLock>`, a comparator;
- an override with a mark that the function of the base lacks. Of the object's
  own `!mutex_` the base needs to know nothing.

Allowed are:

- a class of the program whose call has the same marks;
- `absl::Condition` in a call of the mutex that the function needs, or in an
  `absl::MutexLock` of it;
- [`bedrock::CallerLocksRef`](/bedrock/caller_locks_ref.h) in a call on an
  object that is `ABSL_GUARDED_BY` the one lock that the function needs:

```cpp
co::SqliteConnection db_ ABSL_GUARDED_BY(mutex_);
...
db_.Transaction(
    [&](Connection &sql) ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_) { ... });
```

Two names of one lock are the same only if they are written by the same members
and variables. In doubt the call is refused.

Not seen: what such a class or a method with a `CallerLocksRef` does with the
function; a class that is only declared where a template gets it; whether
`absl::Mutex::Await` is called with the mutex held shared, where the condition
may need it exclusively; that clang takes a shared lock for enough to call a
method of a guarded object; that it asks for the absence of a member's lock only
in methods of its class, and so neither in a lambda nor in another class; and a
mark that only the definition of a function has, in a file that sees the
declaration.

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

A constructor that `using Base::Base` inherits has no marks, so one that needs
any is refused where it is used: write the constructor out, with the mark.

Not seen: an object that its constructor has handed to another thread, or that
one still uses while it is destroyed.
