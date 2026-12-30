# The proof of a listing's walk: what is and isn't proven

This branch is unfinished work that was saved on 2026-12-30. It has not been
reviewed and must not land as it is. It is on top of
[PR 300](https://github.com/eatnumber1/bedrock/pull/300) at b2af3cd.

The aim: `../proof_only/any_listing.cc` states what the walk in
`bedrock/dirents.h` does for any listing, and our own engine proves it instead of
crux.

## Claims

| Claim | State |
| --- | --- |
| EachIsVisited: each record is visited, in order, with what is in it | Proven with an EARLIER text of `any_listing.cc` (2,423 questions, about 12 minutes). Not with this text: that run was stopped at 664 questions, 13 of them without an answer. |
| NoDotsAreVisited | Not proven. The best run ended with one failure, "what is trusted of WhereFirst is not known to be possible". IsFirst then went back to its older form and FollowsFromItsOwn was added. The run after that was stopped at 1,612 questions, with no failure so far. |
| OnlyDotsAreLeftOut | Not proven. Stopped at 876 questions, with no failure so far. |
| NoDotsAreNamed, OnlyDotsAreNotNamed | Not proven. |

Of more than two of "." and ".." in a row, nothing is claimed at all. How the
error's text is made and that memchr finds the first byte are trusted.

## Planted mistakes

`plants.py` has the 15 of crux's proofs. With earlier texts, 8 of the 10 for
EachIsVisited made it fail; whether the solver had a real answer for each was not
checked. None of the 5 for the dots has a result. A plant counts only if the
report does not say "(the solver has no answer)".

## Left to do

1. Run the five claims to their ends.
2. Run all 15 plants.
3. Give FollowsFromItsOwn a test and a line in the engine's README.
4. Only then drop crux's proofs. The last commit of this branch does that, so
   leave that commit out until the first two are done. It needs a `Weakens` line
   for `bedrock/syscalls_proof/dirents_proof_test.cc`, and the proof a `Grows`
   line for `any_listing.txt`, as the error's text is trusted.
5. Delete this directory.

## Scripts

They are kept for how they work. Their paths (`/tmp/w/...`) are of a machine that
is gone.

- `plants.py`: the planted mistakes. `scr.py` and `scrrun.sh` build a target for
  each and run them on BuildBuddy.
- `prof.sh`: logs each question to Z3 with its time. `slice.py`: asks one again
  with fewer facts.

## What was learned

- What makes the proof slow is the number of ways. Clang at -O0 makes a way of
  each `?:`, `&&` and `||`; All(...) and Any(...) in `any_listing.cc` do not. But
  state an equality of addresses on its own, not in All(...): only then is it used
  for what comes after.
- Z3's `sat.euf` and `smt.bv.solver=2` gave wrong "unsat" answers.
- A trusted function should return an index, not a pointer into its argument.
