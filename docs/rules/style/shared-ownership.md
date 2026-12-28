---
id: rule-shared-ownership
kind: local
mechanized: groundrules:shared_ownership_without_reason
audience: [author, style-review]
strength: rule
section: 1.2
order: 221
layout: bullet
title: One owner, not shared ownership
index: style
index_order: 241
index_text: An object has one owner and is passed by reference; shared ownership carries a comment with its reason, and data that never changes is none (russ, 2026-12-28).
---

An object should have a single owner. Code should pass a borrowed object as a
reference. Each use of shared ownership must carry a comment. The comment of
shared ownership must state the reason. An immutable object must not be the
reason of shared ownership.

<!-- background -->

russ, 2026-12-28, was asked whether to "require a comment that gives the reason
for each shared-ownership design", and answered: "Yes, do it." Of data that
never changes, which refold shares, russ said: "that still isn't good enough
reason to do it. Immutable data can still be owned in one place, and passed via
reference to all its consumers."

This is stricter than the [Google style
guide](https://google.github.io/styleguide/cppguide.html#Ownership_and_Smart_Pointers),
which says "Do not design your code to use shared ownership without a very good
reason" and takes an immutable object that is expensive to copy as one.

What follows is an agent's reading, not russ's words.

- **What to do instead.** Something that outlives every use owns the object: a
  member, a `std::unique_ptr`, or a container whose elements stay put. The
  others get a `const T &`. Work that runs later is ended before its owner is.
- **What may be a reason.** Nobody on our side decides which use ends last, so
  no owner can be named that outlives them all. An example is a node that the
  kernel can forget while a coroutine still serves a request on it.
- **What is none.** The object never changes, a copy is expensive, or the
  lifetime is hard to work out.
- **Say it once.** Give the type an alias, such as
  `using HeldNode = std::shared_ptr<Node>;`, with the comment above it. A use of
  the alias needs no comment.
- **Other forms.** A reference count written by hand is shared ownership too.
  The check does not see one, so the review does.

**Mechanically:** `groundrules:shared_ownership_without_reason` reports a line
with `std::shared_ptr`, `std::make_shared`, `std::allocate_shared` or
`std::enable_shared_from_this`, tests included, if no comment on the line, or in
the block just above it, speaks of owners or of sharing. A `std::weak_ptr` owns
nothing and is not reported. Whether the reason is good is for the review.
Code from before the check is in the project's `source_checks.txt`, which only
shrinks.
