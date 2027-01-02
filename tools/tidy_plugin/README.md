# The checks of the lint that a matcher cannot express

A plugin that the lint's clang-tidy loads (`//tools:style_checks.bzl`), so each
project that runs the lint runs these. `bedrock-macro-definition` and
`bedrock-constant-comment` are described in [checks.cc](checks.cc).
`bedrock-definitions` finds nothing wrong: it writes the [functions of a
library](/tools/style/library_functions.md). The others close gaps of clang's
thread safety analysis, and are for programs whose requests overlap.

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

## bedrock-lent-to-body

Some functions lend their body something that ends with it: in the body of a
`Database::Read()`, a `Statement *` and the texts of its rows. This check
refuses a body that could keep it. Three marks say what it is about:

```cpp
class [[clang::annotate("bedrock::lent")]] Statement { ... };

template <typename Body>
auto Read(const Body &body [[clang::annotate("bedrock::lends_to_body")]]);

class [[clang::annotate("bedrock::keeps_nothing_lent")]] Database { ... };
```

The types decide, not where a value comes from. Refused are:

- a captured variable that the body, or a lambda in it, may write, if it has
  room for a pointer to a class with the mark, a `string_view` or another view,
  or a pointer to characters. The room may be in a field, in an element, or
  behind a pointer. So is a member of the object, if the body captures `this`;
- a result that has such room, or that is a lambda;
- what the check cannot look through: a class that is only declared, a `void *`,
  `std::any`, `std::function`, and a class of `std::` or `absl::` that
  `LibraryKind` ([shared_state_types.cc](shared_state_types.cc)) does not name;
- a body that is neither a lambda, nor the name of a function, nor a parameter
  with the mark, where the check has already seen what was given.

A variable that is only read may be a view, but no `void *`. A class with
`bedrock::keeps_nothing_lent` is not looked into: nobody checks that mark, so it
is for a class none of whose methods keeps what it is given.

Not seen: a pointer that is made a number; an element of a class of `std::` that
`LibraryKind` does not name and that is only declared; a global variable, and
what a function that the body calls does with what it gets, unless it gets the
variable too; and what the body gives another thread.

## bedrock-unseen-lock-call

Clang compares a mark (`ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_)`, also of
`!mutex_`, `ABSL_LOCKS_EXCLUDED` and the others) with the locks that are held
where the function is called by its name. This check refuses the other ways to
call it:

- a lambda with a mark, or an object whose call has one, given to a template, as
  `absl::FunctionRef`, `absl::Cleanup` and `absl::c_all_of` are, also inside a
  template that got it;
- the name of a marked function without a call, such as `&Class::Method`. Only
  outside the class may it need its object's own `!mutex_`: there clang asks
  nobody for that;
- a library's template of a class whose call, constructor or destructor has a
  mark: `std::optional<absl::MutexLock>`, a comparator;
- an override with a mark that the function of the base lacks. Of the object's
  own `!mutex_` the base needs to know nothing.

Allowed are:

- a function template that clang reads, for a function that needs a lock which
  is a variable of the program, not a member: clang then says by
  `-Wthread-safety-analysis` where the template calls it without the lock, and
  this check where the template passes it on. Clang reads none that is only
  declared, `extern`, of a library or another project, or compiled without the
  warning, and none that is or has in it a constructor, a destructor or a
  function with `ABSL_NO_THREAD_SAFETY_ANALYSIS`;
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

## bedrock-unstable-element

`absl::flat_hash_map`, `flat_hash_set`, `btree_map`, `btree_set` and
`std::vector` move their elements when another is put in, and so does
[`bedrock::SteadyMap`](/bedrock/steady_map.h). Who keeps a reference
to one while another request runs reads what is no longer there. So no public
method of a class lends one from a member. Refused are:

- a method whose result has in it a reference, a pointer, a view or an iterator
  to an element, or to something inside one. So is one that may set a pointer
  that it gets by a reference or a pointer (`T *&`, `T **`);
- a method that gives one to a function whose result is a `co::Co` or something
  else to await. Any other function runs to its end at once, and may have it;
- a whole map or set, by a reference or a pointer: who walks over it has such
  references. A whole vector may be lent;
- what a `std::shared_ptr` in an element points at, without the `shared_ptr`,
  also where a class of the program's own has the pointer, or a plain one and a
  destructor that may end what that points at. What a
  `std::unique_ptr` in an element points at may be lent, as it does not move;
- a class that has such a container as its base.

Give a copy, or a handle that the element has. The type of the result decides
whether a method is looked at, and then its code: it passes if it never touches
such a member, or if no `return` has in it the member, a method that is not
public or that takes a function, or a variable that could refer to an element.
In doubt it is refused. A `const` member never changes, and may lend. So may a
method that is declared `&&`, which is the last to use its object. Another
object of the class itself has elements of its own.

A container counts wherever it is in a member, also as a private part of another
class, such as a `bedrock::Sharded`. What the check cannot tell apart is an
element and something else of its type that stays, and a `void *` into one and a
`void *` to memory that lives on, such as a mapping. Then a row in the project's
allow-list remains, and the comment of the method says what keeps the memory.

A project leaves out a directory where nothing runs beside the code, a build
tool, by a line with the reason in its `unstable_element_directories.txt`
([README.md](/README.md#the-lint)).

Not seen: a method that is not public, and what a friend does; a member that is
public itself; an element that is put into an argument's member, or into a
pointer of a class, as an iterator is; a container that the class only points
to, or a global one; one that is not named above, such as `absl::InlinedVector`
or a `std::string` whose characters are lent; a reference that is two steps
away, in what the result points at, or that a cast gives another type; a
template that is not used; and a method that waits itself while it has one. When
an element is erased, what a `std::unique_ptr` in it pointed at ends, too.
