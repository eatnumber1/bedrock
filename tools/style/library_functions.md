<!-- SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 -->
# The functions of a library

The lint writes `LIBRARY_functions.txt` for each `cc_library` that it reads:
every function that the library's own files define, as clang sees it.

```sh
bazel build //bedrock:style_findings --output_groups=functions
```

```text
function bedrock::syscalls::PollMilliseconds(absl::Duration)
  at bedrock/poll_timeout.cc:17
  body 0123456789abcdef
  symbol _ZN7bedrock8syscalls16PollMillisecondsEN4absl12lts_202608178DurationE
```

| Line | Meaning |
| --- | --- |
| `function NAME` | The C++ name, with the types of the parameters, and without the namespaces that change with a release (`__1`, `lts_...`) |
| `at FILE:LINE` | Where the definition is |
| `body HASH` | A hash of what it says, which is as before if only its name is another ([below](#what-a-function-says)) |
| `symbol SYMBOL` | What the linker calls it. A constructor has several |
| `template` | It is a template or in one, so each use has a symbol of its own |
| `guarantee lines FIRST-LAST` | It is in a `Guarantee` (`bedrock/guarantee.h`), which says what is to be proven of another function, and nothing but a `Guarantee` uses it. These are its lines |

One that other files can't see has these, too:

| Line | Meaning |
| --- | --- |
| `private` | No other file can see it |
| `called by NAME` | A function of the library that calls it |
| `address taken` | Something uses it without a call, so anything may call it |
| `callers unknown: WHY` | More than those may call it: it is virtual, a destructor or in a header, or what calls it is in no function of the library, such as the first value of a variable |
| `friend`, `macro` | A class declares it as a friend; a macro makes it |

- The calls are those of all that clang makes of the source: of each use of a
  template, and in what it writes itself. A call in a lambda is one by the
  function that the lambda is in. What assembly names is not seen.
- A template is one function, whatever is made of it. A specialization with a
  body of its own is another.
- What a template asks of its parameters is in its name, since two may differ in
  that alone: `requires ...`, and `of template <...>` if a parameter has no name
  or is no type.
- A name that other files can't see ends with `in FILE`.
- A lambda is a part of the function that it is in. One that a variable or a
  member begins with is `a lambda of` that.
- What is defaulted, deleted or `consteval` is not in the list.

Nothing is left out without a word. The build of the list fails for a function
that has no name of its own, such as one of an unnamed class, for a file of the
library that clang does not read, and for one that does not compile. So it does
for code that uses a function of a `Guarantee` (`bedrock/guarantee.h`) and is in
none itself, since nothing asks for a proof of such a function. Not seen is a
use in a template that the library never makes anything of, and one in a
`cc_binary`, which has no list.

What an `#if` leaves out of this build is not in the list. Neither is what a
variable begins with, unless a lambda has it.

## What a function says

`body` is a hash of the words of the definition: the parameters of its template,
the type of its result, and all behind its name. Neither its name nor its class
counts, nor do comments and spaces. Where it uses itself, it does not matter by
what name. So a function that only got another name, or went to another file, has
the same hash, and one of which a word is another has not. For `a lambda of` a
variable they are all the words behind the name of the variable.

They are the words of the source, before any macro. If a macro that the function
uses stands for something else now, the hash is as before, so whether that is a
new name alone is judged by the text alone. For a function that a macro makes,
they are the name and the arguments of that macro.
