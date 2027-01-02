# A pass that holds fewer addresses over a call

`SinkAddresses` is a pass of ours for LLVM. It runs after all of LLVM's own, on
each function of a program that is built with the feature `sink_addresses`:

```starlark
cc_binary(
    name = "server",
    features = ["sink_addresses"],
)
```

That is for the sources of one target. For a whole program, its libraries
included, set the feature in the configuration (`--features=sink_addresses`, or
a transition as `//bedrock/testonly:released_test.bzl` does).

## Why

LLVM calculates an address `base + constant` once, and holds it in a register.
Over a call that has to be one of the six that a callee saves, or a place on the
stack. But the base is mostly held, too, since others use it. That is so in each
coroutine: all that lives over a `co_await` is in its frame, at constant offsets
from one address. The addition next to the use costs no more than the copy of a
register that it replaces. LLVM 23 has no option for this: it calculates a value
again only if that needs no register.

So the pass gives a use an address of its own if a call lies between. It also
does so for a use on a way of its own, which the other ways then do without.

It leaves alone:

- a use that only reads or writes there: the machine adds the constant itself
- the steps of a loop without a call, which LLVM has put in the best form
- an address with a use in a deeper loop, unless a call there uses it
- an address that stays in use before the call, if nothing else needs its base
  after it: the base would be held in its place
- an address in a variable or in a constant: LLVM calculates these again itself.

## Each run is proved

`AddressCheck` looks at the function before and after each run. It knows nothing
of the pass. If there is a difference, the compiler ends with an error. It
compares:

- every instruction but the calculations of `base + constant`, in order: its
  kind, types, flags, attributes and metadata
- each operand of those, by what it is calculated from: a value that is no such
  calculation, and then each step with its type, constant and flags
- where a way goes, and which value comes from which
- with LLVM's verifier, that each value is calculated before it is used
- if the pass says that it changed nothing, all of the function: LLVM then keeps
  what it knows of it.

What it relies on and does not see:

- That such a calculation gives the same wherever it stands. LLVM's language
  says so. It has no effect, and "in bounds" may be said of an object that has
  ended.
- That LLVM's own comparison of two instructions knows all that an instruction
  has. We went through its classes in LLVM 23.1.8, and compare what it leaves
  out ourselves: the type of a called function, which kind of tail call it is,
  the flags of fast math, `cleanup`, `inalloca` and `swifterror`.
- What LLVM does after the pass: it makes the machine's code from other input
  than without it. `random_functions_test` runs such code.
- What is not in the body: the attributes of the function, its arguments and its
  linkage.
- What a debugger shows, and whether the program is faster.

## When LLVM changes

The plugin is compiled from these sources with the headers of the release that
loads it (`//third_party/llvm:sink_addresses.bzl`). So a changed interface is a
failed build of the toolchain, and never a plugin of another version. If LLVM
changes what it does before, `sink_addresses_test` or a count of instructions
fails. If LLVM learns to do this itself, the counts stay the same without the
feature: remove the pass then.
