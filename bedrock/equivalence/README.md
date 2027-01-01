# Whether two versions of a library do the same

A library gets a new version, and what depends on each byte of its output must
not change. `equivalence_test` proves that the new version does the same as the
old one, for every input, or says where it cannot. It is for C and C++, on
x86-64.

```starlark
load("@bedrock//bedrock/equivalence:equivalence.bzl", "equivalence_test", "mutants_test", "program_text")

program_text(name = "old", dep = "@zlib_1_3_1//:z")
program_text(name = "new", dep = "@zlib//:z")

equivalence_test(
    name = "zlib_test",
    before = ":old.ll",
    now = ":new.ll",
    spec = "zlib.txt",
    todo = "zlib_todo.txt",
)
```

`todo` is [what is left to prove](#what-is-left-to-prove).

`samples/` has a small example of most of what is below.

A library may have parts in assembly, for which there is no such language.
`program_text(..., assembly = ["fast_loop"])` leaves out `fast_loop.S`, and what
it defines is then a function outside of the library: the proof has it that both
versions call it alike. Compare the two files themselves for the rest.

Only what the entries may come to is read. What the comparison does not know in
other functions does no harm.

## A property of one program

`property_test` proves that a function which returns a `bool` returns true
whenever it returns, for every input, and that nothing on the way is undefined.
That is the same comparison: of the program with one where it returns true. The
program may be in C or C++. `//bedrock/log_proof:any_lines_test` is one of a
class that uses the standard library: a buffer keeps any number of lines, each
of any length.

```starlark
load("@bedrock//bedrock/equivalence:equivalence.bzl", "program_text", "property_test")

program_text(name = "text", dep = ":largest")

property_test(
    name = "largest_test",
    program = ":text.ll",
    spec = "largest.txt",
    todo = "largest_todo.txt",
)
```

`samples/property.c` has the program, and `samples/property.txt` says of it:

```text
true largest_is_kept
of largest_is_kept largest
requires largest_is_kept fits
holds largest so_far for.cond
```

- `of` says which function a claim is about. The proof has to go into its body,
  on a way that the solver shows to be possible, or it is a failure. A way that
  only a predicate or a stand-in takes does not count, and neither does one that
  the solver has no answer to. After a loop, what is possible is what the lines
  on the loop leave so, and what rules out a way by its objects alone is not
  seen. The report has `of: F by CLAIM: LEVEL`, with both symbols, where the
  [level](#how-much-a-claim-says) is how much is proven. Whether the claim says
  enough of the function is for people to say.
- A loop of any length needs an invariant, which `holds` names. It is a C
  function that may ask for the variables of the function with the loop, and of
  those that it was called from.
- That a loop ends is not asked, unless `ends` names a number for it. This is a
  function that returns one, such as how much is left to do, and it has to be
  less after each turn. A turn with another loop in it is not proven so.
- What the arguments are, what is known of them and of the memory that a caller
  gives, and what the first 256 bytes of a variable hold need no invariant as
  long as the loop leaves them alone.
- To prove a claim of each element, give the property a number `any`, and claim
  it of the element `any`.
- What a caller has to promise is a `requires` line. That there is an object at
  an address is `bedrock_has_object(place, size)` in its predicate
  ([object.h](object.h)). A use within those bytes is proven then, and no
  `memory` pair. A call outside may end each object, so after it none is known
  to be there, unless it is of a function with a `frees_none` line. Ask for
  objects after an `&&` of their own, or in a predicate of their own: the other
  questions are asked without them.
- `bedrock_is_object(place, size)` says more: those bytes are all of the object.
  Two whole objects, and one and a global, are the same or have no byte in
  common. Of two with other sizes, that is known without a word. So each object
  takes one line, and no pair of them does. A caller has to give all of a
  variable or of a global for it: a member of a struct is no whole object.
- A function that this program can't read is a failure if the proof comes to a
  call of it. With `field` lines it is one, too, if the program gives its
  address away, or that of a function that comes to it, and then calls something
  that may use it.
- `trusted F PREDICATE ...` stops the proof at `F`, which may be one that can't
  be read, such as what writes a log line. After a call of `F`, all that is
  known of its result and of the memory is what the predicates say. A predicate
  takes what `F` takes, and then what it returns. If it has more parameters,
  they are what those names have where the call is, just after it. So it can
  speak of an element `any`.
  Nothing proves that they hold, so the report has them as `assumed`. A line
  that no proof comes to is a failure. So a predicate that is always false says
  that `F` is never called, which is proven then. `never F` says that, too, for
  a function that no proof may come near. A call of it may be there, if it is
  proven that nothing comes to it.
- What `requires` and `trusted` say has to be possible where it is assumed. That
  it can't be, or that the solver has no answer, is a failure. But where it is
  possible for some arguments alone, nothing is proven of the others: `r < n` of
  what a function returns says that `n` is not 0 after its call.
- After a `trusted` call, the memory may hold the addresses that `F` was given,
  so a pointer that is read there may be one of them. `keeps_none F` says that
  it leaves none, and `keeps_only F P ...` that it leaves only what its
  parameters `P` are. That is `assumed` too. So is `frees_none F`: that it ends
  no object. What was there still is then, and so is what LLVM's `allocsize`
  says that `F` gives, unless it is null (a pair of the kind `allocsize`). So is
  `changes_only F P ...`: that `F` changes no more than the variables whose
  addresses it is given as its parameters `P`. `P:N` says that it changes no
  more than the `N` bytes from that address on, as of one member of a struct.
  And so is `changes_nothing F`: that no byte of the memory is another one after
  it, whoever can see it. Where such an address, with its `N` bytes, is not
  proven to be in one variable, all of the memory may have changed.
- What can be proven is not trusted. Of a function whose source is there, write
  `owed F PREDICATE ...` instead of `trusted`. It does the same, but what it and
  the other lines about `F` say is `owed` in the report and not `assumed`, and
  each pair begins with `owed`: a proof of it has to come. A comment names that
  proof. Of `operator new` it is one over the source of the allocator, and its
  `frees_none` has a second pair, `new_handler`, for what the whole program must
  not do.
- What a `trusted` function has to be given is a `requires` line, and is proven.
- `stand_in G` is of a function `G` of the program that is there in place of
  another, `F`. `G` may call what crux has for a program of its own
  (`bedrock/proof/crucible.h`), and so say what `F` needs, changes and returns:
  - `crucible_assert(B)`: each caller is proven to have it so.
  - `crucible_havoc_memory(P, N)`: these bytes may be any then. Of a variable,
    it is proven that they are in it. If some of it was unset, they may still
    be.
  - `crucible_int64_t()` and `crucible_int8_t()`: any number. Like the bytes, it
    may be the address of a variable only if `G` was given that, or it was in
    the memory.
  - `crucible_assume(B)`: no way goes on where it is not so. So one that says
    too much proves all that is after it. It is a failure if it can't be so on
    any way that comes there, and nothing finds one that leaves out a part of
    what `F` does.

  That `F` does no more than `G` is `assumed`. The proof of `F` has to show it,
  for the caller to know anything: with any arguments and memory for which `G`
  asserts nothing false, `F` has nothing undefined, changes no other byte, frees
  nothing, leaves unset nothing that `G` sets, and returns what `G` may. With
  `guarantees`, [below](#a-caller-over-a-guarantee), that is proven.
- A right that exists once, such as to free a block, is a line `right R`. No
  program stores it: a `trusted` function `makes` it, and another `uses` it, and
  then it is gone. So a second free of a block is a failure, by whatever name
  the block is called. One that `needs` it leaves it, so a use after the free is
  a failure. One that `passes` it takes it unless it fails.
  A right is of an address or of any other number of at most 64 bits, and a null
  has none, or what the line names: `right close must none i32 -1`, where 0 may
  have one. `bedrock_has_right("R", place)` in a predicate says that `place` has
  it ([object.h](object.h)), which `holds` has to say for what is used after a
  loop. A claim begins with none but what its `requires` lines say, which
  whoever calls it owes.
- Where a right may be had, a call that is not followed into and has no line for
  `R` is a failure. Its line may be `takes_none`, which is `assumed`, as the
  others are. With `right R must` each one has to be used before the claim
  returns, so that a lost block is a failure too. What `holds` says at a loop
  has to ask for each that is had there. [rights.cc](proof_only/rights.cc) has
  an example.
- What is undefined is a failure: an overflow, a division by zero, a use past
  the end of a variable or after it has ended, a way, an address or a result
  that depends on what nothing set, and so on.
- What can't be known here is no failure, but the report has it as `assumed`,
  with where it is: a use of memory that a caller or an allocator gives, whose
  size no predicate and no type of a claim's parameter says, or at an address
  that is one of several, such as null or that of a variable. That it is inside
  of anything is not proven then. So are a call through a pointer, unless it is
  known which function that is, and what may be unset on some way, in a part or
  after a loop. The same is true of a signed product of 64 bits, unless one of
  the two is a constant.
- Two globals have no byte in common if the program defines both, and a global
  has none in common with a variable. So a use at an address of a global has to
  stay in that global, or is a `memory` pair, whatever else is known of the
  address. A global of another file may have any address: a linker script can
  give two names to one place, as Linux does with `jiffies`.
- That a function is declared `willreturn` or `memory(none)` is checked on the
  way through it. What is not seen is a `call` pair of that function: a loop
  that may not end, a call outside, or a use of memory.

Everything that the function calls in the program is followed into, so no
function may call itself. What `requires` or `case` says of one of them would be
asked by nobody, so it is refused. A loop with a fixed number of turns may be
followed turn by turn: name its block with `apart`.

Not covered:

- what is undefined in a predicate, and that a loop ends for which there is no
  `ends` line
- that something which nothing set is given to a function, or calculated with,
  before a way or a result depends on it
- that a `trusted` function may not return
- that a function which is not followed may make unset what was set, as one does
  that copies to it from what nothing set. What was unset before such a call is
  unset after it, as if the function had failed, but where a `sets` line says
  that it sets it
- that a member with a `field` line may be unset after a loop
- that two variables which are never there at the same time may have the same
  address, and that one which is there again may have another. So a property
  must not compare addresses of what has ended
- a use of a variable by an address of it from an earlier call or turn, once the
  same variable is there again
- each point of [what a proof does not cover](#what-a-proof-does-not-cover) but
  the second.

A proof reads only a cut of the program and its specification: what the claim,
or all of them, comes to, with numbers that depend on that alone (`cut.h`). So
a change elsewhere in the library runs no proof again.

## What a call through a pointer may run

`targets.h` follows the addresses of functions through a whole program. It
lists what it takes for granted, which nothing has proven yet:

| Line | What is taken for granted |
| --- | --- |
| `address F`, `copy F` | where `F` stores what may be the address of a function, or copies to, nothing names a member or a variable, and it is none |
| `outside F`, `assembly F`, `pointer F` | `F` itself, which is not in the program, assembly in `F`, or what `F` calls through a pointer, stores none in memory that it is given, but where the call names that |
| `arguments F` | `F` calls through a pointer only what takes such arguments |
| `callers F`, `variable V` | nobody outside of the program calls `F` by its name or has its address, as a library's table of virtual functions may, and nobody there stores the address of a function in `V` by its name |
| `types`, `pointer types` | the program keeps the rule of C about the types of objects, as follows |
| `tables` | an object whose virtual functions the program calls has one of its tables, as follows |
| `weak F` | no other object defines `F`, which the program defines as `weak`. A linker would take that in its place |

Each of these is one line for the whole program, and all that is said of any
call rests on it, as on every other line of the list.

- `types`: **a load of the address of a function, or of a `void *`, sees only
  what a store of such a type put there, or of another pointer, or one whose
  type is not known.** So it does not see what was stored as a `long`. clang
  takes that for granted, too, when it optimizes with `-fstrict-aliasing`.
- `pointer types`: **nor does it see what was stored as the address of an object
  that has a type, such as an `int *`.** C has this rule, but clang does not use
  it, and its TypeSanitizer does not check it. So nothing would show that a
  program breaks it.

A load of an `int *` or a `long` sees only what was stored as just that, or as a
type that is not known. Without the two lines the functions with such stores
have a line `address F`.

- Both rest on what clang says of the type of each load and store (`!tbaa`), so
  only a text made with `flags = ["-fstrict-aliasing"]` can have them. What the
  text says nothing of may be of any type, so a program or a part of one that is
  built without the rule, such as a kernel, gets nothing from them.
- Of any type are also a `char`, a member of a union, a type that
  `may_alias`, what is atomic, and what `memcpy` copies. A function that stores
  such a thing where nothing names the place has its own line, `address F` or
  `copy F`.
- clang has one name for a `void *` and the address of a function, so a store of
  the one counts for the other.
- What placement `new` puts over an old object, and what is used through
  `std::launder`, has the type of the new one, as in C++.

- `tables`: **what the program loads as the address of an object's table of
  virtual functions is an address of a table (`_ZTV...`, `_ZTC...`) as it stands
  somewhere in the program, and not one whose length the program does not
  know.** Then a call of the third virtual function may run what is third in any
  table of the program, and no other function (`virtual_functions.h`). C++ has
  no word for such a table: it says what a call runs ([class.virtual]/9), and
  that an object is used by its own type ([basic.lval]/11). The Itanium ABI has
  the tables (5.1.4), and a constructor stores their addresses.

  It would be wrong for an object that got its table from a library, which made
  it, has its constructor, or gave the table in a list of them (`_ZTT...`), if
  the program does not name that table. So it would for an object whose first
  bytes were overwritten, or came from elsewhere than another object. clang
  knows the length of every table but those of `std::type_info`, which it
  declares as an array of none: so it would be wrong, too, for a program that
  itself calls a virtual function of a `std::type_info`. What a library has in a
  table that the program does name may be any function, also one of the program
  (`callers F`).

### A function that is lent

Of an `absl::FunctionRef` the above says only that a call of it may run each
function of the program that some `FunctionRef` has, if its parameters fit. So a
request that lends a lambda would seem to run those of all others. But a lambda
is a variable, and may run only until the function returns that has it. `lent.h`
finds the functions that are given the address of a variable in this way, and
who has the variable. What they do is then done by that function, in any call
that it makes, and not by who calls the `FunctionRef`. A plain function is never
lent, nor is what a coroutine has.

It rests on `callers F`, as above, and on this:

| Line | What is taken for granted |
| --- | --- |
| `lent STRUCT` | who calls the function whose address is in such a struct gives it the address that was stored beside it, and the variable there has not ended |

## Who changes a member

`stores.h` lists, for a member of a struct, each function that names it or has
its whole struct, and where the instructions are that may change it: there or in
a function that it calls. Each function is read for what it does with an address
that it is given, so a store in a helper counts for the caller that named the
member, not for all callers. Assembly may change what it has the address of.
What is not followed may give back any address that it is given, so a list may
have a function that changes only something else.
`member_changes.h` has what each instruction stores: which bits it writes as 0
or 1, which it writes as the function has read them before, and which may become
anything. A constant that the caller gives to a helper such as `set_bit` is
followed into it. What fills memory with a known byte writes those bits, if it
reaches them. A plain store of bits that were read loses what another thread
stored there in between, so `kept` bits are for whoever proves a lock. Of
assembly there is the text with the constants that it is given, and any bit may
change, in a member of more than 8 bytes also behind the place that it is given.
Where it is not known which bytes of the member are meant, or a helper is called
with other parameters than it has, any bit may change by every store.
What a variable begins with is no change, and that a list is whole rests on
these, which nothing has proven yet:

| Line | What is taken for granted |
| --- | --- |
| `names` | the program uses what lies somewhere by its own name: never a member of this struct as one of another, or as a number that it has the address of from elsewhere |
| `names F` | the same where `F` says so: it takes the address of the member, or one that it made from bytes, for that of a struct that the member does not hold |
| `objects` | what is not in the program changes no such struct and gives nobody the address of such a member, unless another line names it |
| `weak F` | the same as [there](#what-a-call-through-a-pointer-may-run) |
| `assembly` | assembly changes only what it is given the address of, or the same place in the copy of a CPU |
| `assembly_of_files` | what stands outside of all functions (`module asm`), which is not read, changes no such member |
| `assembly NAME` | the text in assembly does what the C does that is called in its place ([stand-ins](#stand-ins-for-assembly)) |
| `cpu x86_64` | the same of each text of which it is proven: that a CPU does what the [model](/bedrock/machine_code) does, and with `lock` in one step |
| `address F` | `F` leaves the address of the member in memory, or gives it to what it calls through a pointer, to who calls it through one, or to assembly as a number, and nobody stores there |
| `outside F` | `F`, which is not in the program or only in its `module asm`, is given the address of the member or its struct. It stores nothing there, and leaves the address nowhere for others: it may give back the one that it was given, which is followed, but none that it made of it |
| `variable V` | `V` begins with the address of the member, and nobody stores there |
| `bytes F` | `F` makes an address by going on some bytes, or from a number that is not just an address, and what is stored there is not the member |
| `starts` | where the program goes back by a constant number of bytes, in C++ or in C, as `container_of` of Linux does, it comes to the start of a struct that the address was in, or to what is not the member. Only if no struct begins with the member, and for a member that is no scalar only if it is smaller than the step: else this is a `bytes F`. Wrong if a struct that the text doesn't have begins with the member, if the members are an array and the step goes back in it, or if it goes back from the member of one struct to that of the struct before |
| `copy F`, `clear F` | `F` copies or clears bytes where nothing names what is there, or more than what is named, and the member is not among them |

A program of which some part was not read is refused.

A `who_stores_test` proves that a specification has all of them:

```starlark
who_stores_test(
    name = "flags_test",
    program = ":flags_text.ll",
    spec = "samples/flags.txt",
    todo = "samples/flags_todo.txt",
)
```

It reads the whole program, never a cut. Its specification has only these lines:

| Line | What it says |
| --- | --- |
| `stores S M [F ...]` | Only the functions `F` change member `M` of the struct `S`, and each of them does. Without one, nobody does |
| `stores S M:BIT [F ...]` | The same of one bit of the member, counted from its lowest |
| `keeps S M:BIT F ...` | `F` changes other bits of the member by a plain store, which has this one as `F` has read it |

`F` is the function that names the member, not a helper that is given its
address. Who is in no line fails the test, and so does one who should not be.
If it is not known where in the member a change is, or what it stores in a bit,
it is one of each bit. What `keeps` a bit loses what another thread stored
there, unless both have a lock. So each has a line `keeps S M:BIT F` in the
`todo` file until somebody proves the lock.

## A caller over a guarantee

A function with a loop is often too much for the proof of each of its callers.
What it needs, changes and returns can be a `Guarantee` beside its declaration
(`bedrock/guarantee.h`), which is proven once, and the callers are proven of the
guarantee alone. `//bedrock/curl_proof` has an example.

```starlark
guarantee_proof(
    name = "quote",
    dep = ":quote_claims",
    specs = {...},
    todos = {...},
)

property_test(
    name = "any_quoted_test",
    program = ":any_quoted_text.ll",
    guarantees = [":quote"],
    ...
)
```

- `quote_claims` has `template struct bedrock::ClaimsOf<&F>;` and the invariants
  of `F`. It is proven that `F` keeps its guarantee, changes no byte that the
  guarantee does not name, and leaves none of these unset that was set. It need
  not write each of them, so one that was unset in the caller may still be.
  `NeverAnswers` is disproved: the solver has to have a call that the guarantee
  allows, and that comes back. Else the rest would be proven of nothing. Its
  specification needs the line `from_entry NeverAnswers`. An invariant says what
  is so at a loop for the rest, but it may be so where no call comes, and from
  there a loop may end that no call ever leaves. So that call is followed from
  its begin, and a few turns are enough for most: of a loop over a text, the
  empty text needs none. What `F` calls is followed in the same way. But where
  the proof has a stand-in for a callee, the case is one over that stand-in,
  which may give an answer that the callee never gives. Of the callee it is only
  known that some call of it comes back, by the `NeverAnswers` of its own proof.
- The caller's program has `template struct bedrock::StandInFor<&F>;`. Its proof
  is made only if all of that is so, of the same code of `F` and of its
  guarantee as the caller has, and with no line that takes something for
  granted that the guarantee does not say: no `requires`, nothing `trusted`, and
  of the pairs [below](#what-is-left-to-prove) only `memory`, `unset_or_null`,
  `alignment`, `call`, `product` and `rests_on`.
- Two functions can't rest on each other: Bazel refuses such a cycle of targets.
- In `guarantees_here()` of the library of `F`, `proved_apart` names the proof.
  `LIBRARY_guarantees_test` then asks the same of it, for the code that the
  library has. Its report has a line `left:` for each pair of what the proof
  leaves to prove: a proof by crux over the stand-in rests on that too, and its
  `NAME_rests_on.txt` names this test. Each of these is in a `todo` file of the
  proof, whoever uses the stand-in.

What the proof of `F` takes for granted, no caller is asked for: that the memory
which the arguments point to is there, and with a loop that what it sets is set
(`unset_or_null bedrock::IsSetNumber`). It is in the `todo` files of `F`, and
the caller's has one `rests_on` line.

Nothing checks that `AnyOf<T>::Make` (`bedrock/proof/guaranteed.h`) gives each
value that `AnyOf<T>::CanMake` lets through. That is trusted of each
specialization: a value that it leaves out, no proof of a caller knows of.

## Stand-ins for assembly

What a text in assembly does is not read, so it may change any bit of what it is
given, also if it only tests one. `stand_ins/x86_64.c` (of bits) and
`stand_ins/x86_64_counters.c` have for some texts of Linux a function with
nothing but the text, `bedrock_assembly_NAME`, and one that does the same in C,
`bedrock_stand_in_NAME`. Link it to the program: `UseStandIns` (`stand_ins.h`)
then makes a call of the second of each such text in the program, if it is given
operands of the same types. A `property_test` does so for each text that has a
line `assembly NAME`.

`x86_64_stand_ins_test.cc` and `x86_64_counters_test.cc` prove that the two do
the same: crux-llvm runs the machine code of the text with the [model of a
CPU](/bedrock/machine_code), for every value of the registers and the memory.
That is done of all. Give the library to the program's text as
`program_text(stand_ins = ...)`: it links it, and asks the build for what is
proven. A report has `assembly NAME` for what it uses without a proof, and
`cpu x86_64` for what has one. If a proof fails, the text is not built. Taken
for granted in any case is that an operation with `lock` is atomic, as the model
has one thread.

Two versions of a program are always compared with their assembly, and a
comparison refuses a program in which stand-ins are used: where `inline` follows
into one, a version that leaves it out, or does it twice, could be the same.

## What is proven of a library

`guarantees_main` says what is proven of each function of a library:

```sh
guarantees_main list LIBRARY_functions.txt OUT.txt REPORT... TARGET=REPORT...
```

`LIBRARY_functions.txt` is the lint's
([library_functions.md](/tools/style/library_functions.md)). A `REPORT` is that
of a `guarantees_proven_test`, or what `guarantees_main crux` writes of a guarantee
that crux proved. One behind a `TARGET=` is that of a `property_test`. Each
function has one of these:

| Line | Meaning |
| --- | --- |
| `proven F` | Its guarantee is proven, and nothing is assumed. Or it is private, and the proofs of its callers prove it, for all that they give it |
| `assumes F` | The same, but one of those proofs still assumes something |
| `in part F` | It is private. The proofs of its callers go into it, but the level of at least one is not `values all` ([below](#how-much-a-claim-says)) |
| `owed F` | It needs a guarantee. The lines below it say why |
| `guarantee F` | It is a part of a `Guarantee`, so it says what is to be proven of another. The lint refuses the list of a library whose own code uses one |

`claimed by TARGET, CLAIM: LEVEL` is what a claim proves of `F`. That is not all
of `F`, as a claim may give it one number alone.

A private function, one that no other file can call, needs no guarantee of its own
if the proofs of all that call it go into its body. A guarantee says with
`of KeepsItsGuarantee G` in its specification that its proof goes into `G`. The
callers are followed through other private functions, up to the guarantees. So `F`
is `owed` if anything takes its address or may call it unseen, if nothing calls
it, or if a caller has no proof, or one that does not say that it goes into `F`.
No proof of crux says so. Functions that only call each other are `owed`, too,
and so is one with no symbol, as a template, or with several, as a constructor.
Of two private functions in two files that have one symbol, both are `owed`. One
of another library may have it too, so give the command only the reports of this
library's guarantees.

`proof_list_here()` (`//bedrock/proof:proof_list.bzl`) at the end of a BUILD file
makes that list for each `cc_library` above it, and a test `LIBRARY_proofs_test`.
It passes if `proofs/LIBRARY.txt` has the functions that are not `proven`, by
their names alone. So one that goes from `owed` to `assumes` changes no file.
The test says which line to add or to delete. A library whose functions are all
proven has no file. The first line of each file is
`# shrink-only: lines approval=russ`, so only russ can admit a new function that
is not proven.

What crux proves assumes each stub that is there in place of real code, and that
each variable which the function may read has its first value.

## What is left to prove

A report has many `assumed` lines, mostly the same thing at many places. Each
stands behind a `pair` line, which says it once for each kind and function: a
report with one that does not is refused. A `pair` line has the function by its
C++ name:

| Kind | What is taken for granted in the function |
| --- | --- |
| `memory` | a use of memory of unknown size |
| `unset_or_null` | that an argument or a result is set, not null, or what else its type says |
| `alignment` | what an address is a multiple of |
| `call` | what a call is declared to do |
| `pointer` | that a call through a pointer is defined |
| `product` | a signed product of 64 bits that is not proven to be one |
| `atomic` | an atomic operation is a plain one |
| `range` | that a number which was in memory before is one of its type, such as 0 or 1 of a `bool`. After a loop or a call, this is also assumed of what the program itself stored before it |
| `outside` | a call of the function, which is not part of the program and has no line of the specification, is defined, sets what it returns, and throws nothing. If it is declared `noreturn`, also that it does not return |
| `stops` | a way of the proof ends in a call of the function, which is outside and declared `noreturn`, as `abort()` is. Nothing is proven of what comes after. The claim says "if the program does not stop there". Where it must not, write `never F` |
| `other` | anything else, such as of a number of floating point |
| `trusted`, `keeps_none`, `keeps_only`, `frees_none`, `changes_only`, `changes_nothing`, `sets`, `stand_in`, `makes`, `uses`, `takes_none` | the line of the specification about it |
| `assembly` | that the C which is in place of a text in assembly does the same, by the `NAME` of both |
| `cpu` | that the model of this CPU is right, where it is proven over it that the C does the same |
| `case` | of a claim or an entry: that it is only called as its `case` lines say |
| `field`, `new_member` | the line about the member, not a function: that only the functions of the program read or change it, by its name or with the whole struct, and that it is within the limits of the line where the proof begins |
| `allocator`, `releaser` | the line about the member: that what it points to does what the line says |
| `assembly_of_files` | that the assembly which stands outside of all functions (`module asm`) changes nothing of them or of what they use. It has no name |
| `allocsize` | that the function, which has a `frees_none` line, gives null or an object of the size that it is declared to give |
| `new_handler` | of an `operator new` with a `frees_none` line: that no program that links this sets a handler of `new`, which may end any object |
| `owed`, alone or with one of these kinds | of a function with an `owed` line: what that line says, or the same as the kind. It is to be proven, and is not trusted |
| `given` | of a claim: that who calls it gives what the types of its parameters say, such as a reference to a whole object |
| `requires` | of a claim and a predicate: that who calls the function of the claim keeps what it `requires`. No caller is proven to do so yet |
| `keeps` | of a bit of a member, in a [`who_stores_test`](#who-changes-a-member): that the function has a lock while it puts the bit back as it was |
| `rests_on` | what the proof of the guarantee of the function takes for granted, which its own `todo` files have, and that it returns |

Of two versions, `outside` also says that a function which is not part of them
does the same in both when it is given the same.

The `todo` file of a `property_test` or an `equivalence_test` has these lines,
and the test fails unless the two are the same: it names a pair that the file
lacks, and a line that no longer matches, which has to be deleted. No tool
writes the file. Without the line `# shrink-only: lines` in it the test fails,
so a commit that adds a line needs a `Grows` line, which a reviewer judges
([lists that only shrink](/docs/rules/process/test-weakening.md)).

A pair says nothing of how often: a second such use in a function that has one
is no new pair.

Nothing else is taken for granted of a call outside: the memory may be any after
it, and the result is any number. An output of an assembly that is a flag, such
as `=@cce`, is 0 or 1, as LLVM makes it so. The result can only not be the
address of a variable that the function was not given and that is not in the
memory. Such a variable is as before, and so is a `const` variable of the whole
program: a call that changes one of them is not defined. So declare what only
the specification reads as `extern const`. Where the program itself may have
written to it since, a constant is not known to be as before.

### How much a claim says

The `of:` line of a report has, for a function `F` and a claim:

| Part | What it says |
| --- | --- |
| `values all` | Each way to the end of the claim has been in `F`, and no line says what the claim is given. A way that ends before, in a call of a `never` function or where the code says that nothing comes to, fails the proof. What the types of its parameters say is a `given` pair, and what is said of a number in memory a `range` or a `field` pair |
| `values where P` | The same, where `P` holds: what the claim `requires`, or its `case` |
| `values some` | A way to the end of the claim may not have been in `F`. Of a way that comes from a loop outside of `F`, nobody knows. Nor of one with a call before `F` that is `trusted` with a predicate, or of a stand-in that assumes: that may hold for some values alone, and nothing is proven of the others |
| `ends yes` | Each place where the proof stops has an `ends` line, or it stops at none. Else it is `not shown` |
| `threads one` | Nothing is proven of what another thread does. `atomic taken as plain` is the same, of a claim that comes to an atomic operation |
| `asserts off` | The program has no `assert`, as `program_text` leaves them out. Else they are `on` |

That nothing on the way is undefined is proven of each claim, but for its pairs.

## What it does

Clang turns both versions into LLVM's intermediate language, and does not
optimize. From an entry on, both are then followed side by side, function by
function:

1. The two are lined up at **places**: the blocks of a function where ways meet,
   such as the begin of a loop.
2. From each place, each way that the old version can take is followed to the
   next event: another place, a call or the return. The new version has to come
   to the same event, whatever the numbers and the memory are.
3. There, the memory has to be the same, the arguments of a call and the result
   too. What else is the same in both, such as two variables, is guessed at the
   first arrival, taken for granted from then on, and checked at each arrival. A
   guess that fails is dropped, and what was built on it is done again.
4. A call of the same function with the same arguments and memory is taken to do
   the same in both, since that function has a proof of its own.

So a loop of any length is proven by one turn.
[Z3](https://github.com/Z3Prover/z3) answers whether two numbers are always
equal. It is stopped after a number of steps, not after a time, so the answer is
always the same one. If it has none, it is asked again with only those facts
that are of nothing but what the question is of: what follows from fewer facts
follows from all. No answer is "not proven".

A question about sums, such as whether a record ends within its buffer, is first
asked of whole numbers instead of bits, with how often each sum wraps as one
more number. What else is in it may be any number then. Of what is read from
memory it is only said that it is the same where the place is the same. If it
follows all the same, it follows. The first try has only those facts that are of
nothing but the question's own numbers: they are the same on many ways, and an
answer is kept for each question, whatever its terms were numbered.

Functions that C++ runs before all others are compared as entries are, and have
to run in the same order, if they touch a variable that is needed.

Some of what the language has is only known to give always the same for the
same: arithmetic of floating-point numbers, with what each may assume of them,
and functions of the processor that use no memory. A new version that does a sum
in another order, or with other such functions, is not proven.

A volatile variable may have another number each time that it is read. Each use
of one, and their order, have to be the same.

In a proof of a property, the address that a function returns to is some number,
the same for the same call, and not the address of a variable.

The new version may do nothing that C does not define, such as an overflow of a
signed number, unless the old one does the same.

## The specification

Most functions need no more than `entry`. The rest is for what changed on
purpose, and for what the old version relies on without a word. Members and
parameters count from 0. Functions, blocks and variables have the names that
they have in the `.ll` files. There, two structs with the same types of members
may have become one, with one of the names.

Any function name, including a predicate, can also use its demangled C++
spelling. Omit the inline namespaces `lts_YYYYMMDD` and `__1`, and ABI tags such
as `[abi:nqn230108]`.
Write `absl::Status::Unref(unsigned long)` to select a signature, or
`absl::StrCat(...)` when only one function matches. An ambiguous name lists
the matching signatures and symbols. When signatures are identical, use an
LLVM symbol. Quote a name with spaces outside the parameter list, such as
`"bedrock::Widget::ready() const"`. Inside quotes, `#` is part of the name.
A name without its parameters fits only that function, not a lambda in it
and not a member of a class of that name. A thunk is another function: write
the whole of it, as in `"non-virtual thunk to ns::C::f()"`.
In `renamed OLD NEW`, each C++ name is
looked up in its own program. Predicates are looked up in the old program.
Other names in a comparison are looked up in the old program first.

| Line | What it says |
| --- | --- |
| `entry F` | Other programs call `F`. It is compared, and all that it may call |
| `true F` | Only for a `property_test`, which has no `entry`: `F` always returns true |
| `of CLAIM F` | Only of a `true CLAIM`: it is a claim about `F`. Its proof goes into the body of `F`, which is checked. `F` is not `trusted`, not a stand-in and not the claim, and no other private function of the program had its name |
| `renamed OLD NEW` | A function or a constant has a new name |
| `inline F [in G ...]` | `F` is followed into, not compared on its own. With `in`, only in the proofs of these |
| `field S M [OLD:NEW ...]` | Member `M` of `S` is kept apart from the rest of the memory. Where the old version has the number `OLD`, the new one may have `NEW`. A struct that may have a second name in a program, such as `S.base` or `S.3`, is refused. So is one that has the same members as another struct of the program, but for a line that only keeps the member apart ([why](#structs-with-the-same-members)) |
| `field S M unless G NUMBER ...` | It may differ while member `G` is one of the numbers |
| `field S M range LEAST MOST` | It is never outside of these. Each write is checked |
| `field S M extent BYTES` | It is null or points to no more than so many bytes. Each write is checked |
| `new_member S M` | Only the new version has it |
| `differs F S M [same_in P unless RESULT ...]` | After `F` the member may differ. With `same_in` it is the same in what parameter `P` points to, but for these results |
| `allocator S M P ...` | The member points to a function that gives memory of zeros: as many bytes as the product of its parameters `P` |
| `releaser S M` | The member points to a function that takes memory back. It uses no member that is kept apart, and calls nothing of the programs |
| `case F P VALUE ... [each VARIABLE ...]` | `F` is only called with such parameters, which is checked, and is compared for each case. A loop that counts with a variable after `each` is followed turn by turn |
| `requires F PREDICATE` | The predicate holds at each call of `F`, which is checked. It takes the parameters of `F` of those names. If `F` is only declared, they have no names, and it takes what `F` takes, in order |
| `from_entry F` | Only beside `true F`, where a case against `F` is wanted: no way begins at a loop, where what is so may be so of no call. Each is followed from the entry of `F`. One that comes to a third turn of a loop is left there, which is no proof and no case. No `holds`, `follows` or `ends` line may be beside it |
| `holds F PREDICATE BLOCK ...` | It holds whenever the old `F` comes to a block, which is checked. The block is one where a proof stops, such as the start of a loop. If none does, the report says so, and nothing is proven |
| `ends F NUMBER BLOCK ...` | Only for a `property_test`: a loop of `F` begins at the block, and what the function `NUMBER` returns there is less after each turn, as a number without a sign. So the loop ends. It is checked |
| `follows F PREDICATE BLOCK ...` | The same, but it is proven from the `holds` lines of the block. The solver is quicker when it is told once what it would find again and again |
| `trusted F [PREDICATE ...]` | Only for a `property_test`: `F` is not followed into, and the predicates hold after each call of it. No `field` may be beside it, since it may write one |
| `owed F [PREDICATE ...]` | As `trusted`, of a function whose source is there: nothing that is said of it is trusted, and it stands only until it is proven. `F` has no `trusted` line then |
| `never F` | Only for a `property_test`: no way comes to a call of `F`, which is checked. `F` has to be in the program, but the proof need not come near it. A call that is proven to be on no way is none |
| `keeps_none F` | Only of a `trusted F` or an `owed F`: it leaves no address that it is given in the memory |
| `keeps_only F P ...` | As `keeps_none`, but what its parameters `P` are may be left there. A number may hold an address, too |
| `frees_none F` | Only of a `trusted F` or an `owed F`: it ends no object, so what is known to be there still is after it. It is an error in a program that names std::set_new_handler: `new` calls such a handler when there is no memory left, and that may free any. That the whole program sets none is for a `banned_symbols_test` with the list `NO_NEW_HANDLER` |
| `changes_only F P[:N] ...` | Only of a `trusted F` or an `owed F`: it changes only the variables that its parameters `P` are the addresses of, or the `N` bytes there. A struct that is returned through an address is parameter 0. What a variable only holds the address of is not in it |
| `changes_nothing F` | Only of a `trusted F` or an `owed F`: no byte of the memory is another one after it. Not so of what lowers a count that others can see, or writes to what it holds by an address. What it frees is not there any more, so it may change that |
| `sets F` | Only of a `trusted F` or an `owed F`: it leaves no byte unset of the variables that it may change, also where it fails. Without the line, each byte that was unset before the call is so after it, and to read it is refused. Write it only where a proof fails without it |
| `right R [must] [none iBITS VALUE]` | Only for a `property_test`: there is a kind of right `R` that exists once. With `must`, none may be left when a claim returns. `VALUE` has none, as -1 is no descriptor, and what has one is as wide as that. Without it, null has none |
| `makes R F [P]` | Only of a `trusted F` or an `owed F`: what it returns has a new `R`, or its parameter `P` has one, unless that is what has none |
| `uses R F P ... [or_none]` | Only of a `trusted F` or an `owed F`: its parameters `P` have an `R` at each call, which is checked, and not after it. It takes no other. With `or_none` they may be what has none |
| `needs R F P ... [or_none]` | Only of a `trusted F` or an `owed F`: the same, but they have it after the call too |
| `passes R F P [or_none] unless PREDICATE` | Only of a `trusted F` or an `owed F`: as `uses`, but its parameter `P` has the `R` again where the predicate holds. That takes what `F` is given, and then what it returns |
| `takes_none F R` | Only of a `trusted F` or an `owed F`: it leaves each `R` as it is |
| `stand_in G [of F]` | Only for a `property_test`, and with no `field`: `G` stands in for another function, and may assume and assert. With `of`, the guarantee of `F` is proven: only `guarantees_main` may write that, and it is an error in a file of an author |
| `assembly NAME` | Only for a `property_test`: where the program has the text of `bedrock_assembly_NAME`, a proof goes on in `bedrock_stand_in_NAME` ([stand-ins](#stand-ins-for-assembly)) |
| `apart F BLOCK ...` | The block is no place: each way through it is followed on its own |

A predicate is a C function, linked with the old version, that returns whether
something holds. Each parameter has the name of a parameter or a variable of the
function that it speaks of. If this has none of the name, it is that of the one
function that has it among those that this was followed into from: two are an
error, and so is none. `F__x` is the `x` of the function `F` among all of these,
for where more than one has an `x`. For `requires` it is of a parameter, of that
name alone. Other registers of the name are no variables, such as the address of
a member. Of two variables `x` of one function Clang calls the second `x1`. So
for `trusted`, which nothing proves, `x` is an error where there is an `x1`.

A wrong line makes no wrong proof: all of them are checked, but for what the
report lists as `assumed`. What it lists as `may differ` is what the two do not
do the same: whether that matters is for people to say.

### Structs with the same members

llvm-link gives all structs with the same members one of their names, whatever
they are called in the sources. So a line that permits something of a member of
`struct.kept`, or says what it is, would say it of `struct.lost`, too.
`program_text` compares the names in each file with those that are left, and
writes the lost ones at the end of the text (`twins.h`). Such a line is then an
error. If you need it, give one of the two structs a member more. A line for the
lost name is an error, too, as there is no such struct.

The text also says that the files were read. A linked text that does not, which
was made without `program_text`, may have lost names that nobody saw, so there
each such line is an error. The text of one file has all names.

Not seen are two different structs of two files that had one name and the same
members.

## What a proof does not cover

- **What the report assumes**: how the entries are called, that the allocators
  give memory of zeros, and that functions outside of the library do the same
  when they are given the same.
- **What the old version does that C does not define**, or that it reads what
  nobody set. The proof takes for granted that it does not. If it does, the two
  may differ.
- **That memory is where the program thinks it is.** A block from an allocator
  is not where anything else is, and what a program gives must not depend on the
  numbers of addresses.
- **Members that are kept apart**: they are taken to be read and written only by
  their names, or with the whole struct. A function that gets the address of one
  is not proven. One that clears or copies several such structs at once is not
  either, if its size shows it. Where it does not, or where another struct has
  the same size, it is taken not to be so.
- **Functions of the library that others call by name** while it waits for them,
  such as an allocator that calls an entry. One whose address the library gives
  away may be called by all that is outside.
- **What an address given to `memcpy` or `memset` is a multiple of.**
- **Whether a program ends**, but for a loop with an `ends` line. It is shown
  that the new version makes the same turns as the old one, not that there is a
  last one.
- **More than one thread.** An atomic operation is taken for a plain one, and
  its order for nothing.
- **What assembly does**, in the text of a function or in a file of its own. In
  a function it is taken for a call: the same text has to be given the same. It
  may give anything, change all memory, and go on at any of its labels. Of what
  a file has of it outside of all functions (`module asm`), as the kernel's
  have, the report has `assembly_of_files`. A function or a variable that it may
  define is not known, so a proof that needs one fails.
- **How numbers of floating point are rounded**, if a program changes that.
- **How clang optimizes**, and the machine. Both versions go through the same
  compiler, and neither goes through a proven one.
- **Clang's front end, Z3 and this program**, which may have mistakes.

The last point is what `mutants_test` is for. It makes small wrong changes of
the new version, such as `<` for `<=` or a store less, and each has to be found.
`property_mutants_test` does so for a property, in any function that its proof
comes to.
It rests on the report of that proof: neither the program as it is nor a claim
that does not come to the changed function is proven again.
`property_plants` takes mistakes that someone wrote, each for one claim, and
asks for more than that it is not proven: the solver must have a case in which
that claim fails, by what the mistake is said to break.
`//bedrock/dirents_proof` has an example. One of the mistakes should be in the
claim itself, such that only a way that comes to its end shows it.
`property_canary_test` asks the same of one wrong claim about a program that is
as it should be, or of each claim of a specification that has only wrong ones.
For both, the proof goes on until it has a case of the failure that the test
names. What is undefined, or can't be read, is left out: the other ways are
looked at, and the same one for what is defined there.
A change that does nothing is named in the test, and whoever adds it says why.
`term_test` compares what this program simplifies with plain arithmetic and with
Z3.

## When it says "not proven"

The report has the function, the place and what may differ. Most often it is one
of these:

- The two really differ. Try the input that the report describes.
- The old version relies on something, such as that a counter is less than 19.
  Say so with `range`, `requires` or `holds`.
- Two ways meet too early, and what is true of each is not of both: `apart`.
- Part of a function was moved into another one: `inline`.
- It clears or copies a struct that has a new member, and nothing before shows
  that a struct of this type is there: neither a use of a member nor an
  allocator.
- An allocator is asked for as many bytes as a struct had that has grown. It may
  have to be asked for more.
- A C++ reference is to a struct that has grown. clang then promises more bytes
  there, and may read them where nothing asks for them.
- A function that a program gives, to take memory back, say, may call what reads
  a member that differs: `releaser`.
- It ends with `(the solver has no answer)`. Then no case is known in which it
  fails, so a planted mistake that is told so has not been found.
- It uses what the comparison does not know, such as a bit-field of three bytes,
  or the address of a member that is kept apart. The report names it.
