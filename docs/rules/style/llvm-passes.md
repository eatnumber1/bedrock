---
id: rule-llvm-passes
kind: local
mechanized: none
audience: [author, correctness, orchestrator]
strength: rule
purpose: A pass makes each program faster, and the code stays plain (russ, 2027-01-01).
who: [everyone]
applies_when: You make code faster, and the faster code is harder to read.
section: llvm-passes
order: 10
layout: block
title: LLVM passes instead of complicated code
index: code
index_order: 762
index_text: Prefer a general-purpose LLVM pass over an optimization that complicates the code; russ reviews what only a special-purpose pass could do (russ, 2027-01-01).
---

- An author should write a general-purpose LLVM pass instead of an optimization
  that complicates code.
- When a special-purpose LLVM pass replaces an optimization that complicates
  code, russ must judge the optimization.
- Only russ may approve a special-purpose LLVM pass.

<!-- background -->

russ, 2027-01-01: "Please add a rule when doing optimization work to prefer
building general LLVM plugins over complicating dcfs code, but only if the
change is suitable as a general purpose LLVM pass. If there's anything that sits
in between (can be an LLVM pass but is not generic and without it it complicates
the code), I want to review it."

He said it of dircachefs. It is a shared rule because a pass serves every
project, and lives in bedrock.

- **A general-purpose pass** is right and useful for any C++ program. It knows
  no name, type or habit of ours. Example: a coroutine whose awaits are all
  ready makes no frame.
- **A special-purpose pass** works because of something that only our code
  promises, or helps only code of one shape of ours. Before you build either it
  or the complicated code, bring russ both, with what each costs and saves.
- **No pass can do it**: then this rule says nothing. Examples: one SQL statement
  in place of two, or a lock that is not taken. A change that makes the code no
  harder to read needs no pass either.
- **Look first** whether LLVM has the pass already, or a flag or an attribute
  that does it.
- **Until the pass is there**, keep the plain code. In dircachefs "future LLVM
  pass" is a reason for an exemption from the instruction ratchet (russ,
  2027-01-01), and each one is written down.
