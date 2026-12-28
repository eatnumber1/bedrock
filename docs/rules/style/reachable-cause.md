---
id: rule-reachable-cause
kind: local
mechanized: none
audience: [author, style-review, correctness]
strength: rule
waits_for: [F1179]
section: 1.10a
order: 10
layout: block
title: Every branch names its reachable cause
index: code
index_order: 270
index_text: Every branch names its reachable cause, and code nothing uses any more, including rows and text that agents read, is deleted, not kept for history (russ, 2026-10-10 and 2026-11-20).
---

Each conditional must handle a reachable case. When the reachable case is
unclear, a comment must name the reachable case. An author must delete code for
an impossible case. An author must delete an unused table entry or an unused
text. An author must resolve each surviving mutant with a test or a deletion.

<!-- background -->

russ, 2026-10-10, on `GetGroups`'s "another thread cannot change ours, but
be exact anyway" retry: "The loop in this method is obviously wrong and the
comment even says so ... it's unnecessary code, and writing unnecessary
code causes unnecessary cognitive overhead in comprehension of the code."

- **A branch exists for an input or event the author can name.** Every
  `if`, `else`, `continue`, early return and error path handles a case
  that some concrete input, syscall answer or concurrent event reaches, and
  where that is not obvious the comment says which. Code for a case that
  cannot happen is not defensive; it is false documentation that every
  reader must disprove for themselves. Delete it. If the impossibility is
  an invariant worth asserting, assert it: a `RET_CHECK` that names the
  invariant reports a violation as the bug it is, instead of handling it
  as if it were expected (section 1.6; never a crash, docs/style.md
  "No intentional crashes").
- **A confession in a comment marks a defect.** "Cannot happen", "can't
  happen", "shouldn't happen", "just in case", "be exact anyway",
  "defensive", "paranoia", "for safety" next to a branch mean the author
  knew the branch was unreachable and wrote it anyway.
  `checks/confession_comments.h` of groundrules refuses those phrases in the
  comments of the C and C++ that a project gives it. An impossible branch
  without such a comment is the reviewer's to find.
  To delete or reword the comment alone hides the defect. Change the design so
  that the case is impossible and the branch has nothing to handle: a type
  that cannot hold the case, a value passed once instead of read again, or
  two steps made one. Where no design can, a `RET_CHECK` names the invariant.
  (russ, 2026-12-28: "not to simply delete the comment, but to change the
  design so that the "cannot happen" branch is impossible".)
- **A surviving mutant is unnecessary code or a missing test, and either
  blocks the merge.** The mutation rotation
  (`.github/workflows/mutation.yml`, 26.5b/26.5d) deletes and flips the
  code, all of it once a week, and lists each mutant that no test kills.
  The job does not fail for one (russ, 2026-12-28: "drop the mutation testing
  requirement"), so the reviewer holds a change to this.
  A surviving mutant is resolved by a test that kills it, by deleting the
  code, or by an entry in `tools/mutation/equivalent.txt` with a reason (the
  existing mechanism for mutants that change no behaviour). An unreachable
  branch is exactly a mutant that survives forever, so this is the check that
  finds what nobody noticed.
- **Reviewers ask the reachability question.** For every branch in a diff,
  name the input that reaches it; a branch the reviewer cannot reach is a
  finding, whatever the comment says.
- **Delete what nothing uses any more; git history keeps it.** Rows, table
  entries, cases and text kept only for history are code: an agent reads
  them and acts on them, so unused ones are deleted, as an unreachable
  branch is. This covers text kept for a model, tool or path no longer in
  use (russ, 2026-11-20, on F1158's Argon rows: "You can delete historical
  things that aren't used anymore; that's what the git history is for.
  Keeping it would violate the combination of the two rules of 'no dead
  code' and 'English is code for AIs'."; and, on reading that as a rule
  about data: "To reiterate, this is not data. This is code that AIs
  read"). "No dead code" is this rule; "english is code for AIs" is russ's
  words.
  No check looks for unused text: it is the reviewer's judgement. Row F1179
  of dircachefs proposes one for the phrases "as history", "for history" and
  "(History:" in `docs/rules/**`, `tools/agents/config/**` and
  `docs/plan/notes/**`.
