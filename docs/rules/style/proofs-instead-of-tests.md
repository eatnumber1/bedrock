---
id: rule-proofs-instead-of-tests
kind: local
mechanized: none
audience: [author, style-review, correctness]
strength: rule
purpose: A test checks some values, and a proof checks every one (russ, 2026-12-28: "I want proofs instead of tests.").
who: [everyone]
applies_when: You are about to write a test, or read one that a proof could replace.
section: 2
order: 5
layout: bullet
title: Proofs instead of tests
index: tests
index_order: 5
index_text: Prove a behaviour instead of testing it; a test is only for what cannot be proved, and says what was tried (russ, 2026-12-28).
---

When a proof is possible, an author must write the proof instead of a test.
When a proof is impossible, an author may write a test. The comment of the
test must state each attempted proof and the reason. When a proof subsumes a
test, an author must delete the test. A failing proof is a failing test.

<!-- background -->

russ, 2026-12-28: "I want proofs instead of tests. Tests only where proofs are
impossible, and I want us to try very hard to get proofs before we give up." The
same day russ was told that this would be the rule for all of dcfs, "so a test
stays only where we have written down what we tried and why a proof isn't
possible", and answered: "Correct. "proofs instead of tests" is the rule for all
of dcfs." russ then asked for it here, where every project has it.

What follows is an agent's reading, not russ's words.

- **How to prove.** `bedrock/proof` proves a C++ function for every input
  ([Proofs](https://github.com/eatnumber1/bedrock/blob/main/README.md#proofs)),
  and any project that has bedrock can use it. A
  project without a proof yet is no reason for a test. A model (TLA+) proves a
  protocol or an order of steps, which crux-llvm cannot, since it runs one
  thread.
- **A `PROVED_TEST` is a proof.** gtest also runs its body on some values, so it
  gives coverage and a quick failure at little cost.
- **Try hard.** A proof that is slow, or that reaches a call it cannot run, is
  not impossible yet. Split the function, take the logic out from between the
  system calls, write a stand-in, bound the input and say so, or fix one value
  for each proof.
- **What stays a test.** Examples are what the real kernel, a disk or another
  program does, the assumptions that a stand-in makes about them, and speed.
  Prove the rest of that behaviour, and test only this part.
- **Say why, once.** The comment says what was tried and what stopped it. One
  comment at the top of a file serves all its tests that have the same reason.
- **Tests from before this rule** need a proof or that comment too, but not in
  the change that happens to touch their file.
- **Deleting a test.** Compare what it asserts with what the proof proves, and
  plant a mistake that the test finds: the proof must find it too. The commit
  names the proof in its `Weakens` line
  ([test weakening](/docs/rules/process/test-weakening.md)).
- **Test first holds.** Quote the failure of the proof on the unchanged code
  ([test first](/docs/rules/style/test-first.md)).

**Mechanically:** `weakens_tool` refuses a range of commits that adds a C++ test
case without the comment ([the Weakens
check](/groundrules/README.md#the-weakens-check)). It looks for the words
"no proof" and "tried", right above the case, or above the first `#include` for
the whole file:

```cpp
// No proof: tried crux-llvm, which has no stand-in for RE2.
```

It does not see whether the reason is true, or whether anything was tried when
the comment says that nothing was. The review reads that. Nor does it see a test
in another language, or one that a project's own macro makes.
