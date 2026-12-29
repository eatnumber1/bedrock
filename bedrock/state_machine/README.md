# State machines

What several threads, processes or a power cut can do to one another, as a state
machine in C++. `CheckMachine` ([state_machine.h](state_machine.h)) goes through
every state that it can reach, whatever the order of the steps, and says whether
these hold:

| Claim | In words | TLA+ |
| --- | --- | --- |
| `always` | it holds in every state | `[]P` |
| `leads_to` | after a state with the one comes a state with the other | `P ~> Q` |
| `settles` | if the one holds from some time on, so does the other | `<>[]P => <>[]Q` |

The last two are about what happens in the end, so they depend on which steps
are taken in the end. A step has a `duty` for that: while one step of a duty can
be taken all the time, one is taken (TLA+'s weak fairness, `WF_vars`). A step
that has none may never come: a crash, a refusal by the system.

If a claim does not hold, the answer has the steps from the start to a state
where it does not. For `leads_to` and `settles` it is a state that the machine
comes back to for ever. A claim about the end is also refused if no state is
reached that it is about.

[PoolMachine](pool_machine.h) is an example.

## What this trusts

- The machine is finite: a few threads, a few works. It says nothing of more.
- That the machine does what the code does. A step may call the code itself
  where that is a function of the state.
- That `operator==` of the state compares every member. Two states that differ
  in another one would be taken for one, and what comes after it is not looked
  at.
- TLC, or `CheckMachine`. `MachineTla` writes the states, the steps and where
  each claim's parts hold as TLA+ ([tla.h](tla.h)), and TLC judges the claims
  again. `CheckMachine` is there for speed, and for the tests that a claim can
  fail. What both use is the search for the states that can be reached.
