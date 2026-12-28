---
id: rule-kernel-citation-form
kind: local
mechanized: groundrules:kernel_citation_form
audience: [author, style-review]
strength: rule
section: 1.9
order: 70
layout: bullet
title: How to cite the kernel
index: style
index_order: 820
index_with: comments-explain-why
index_note: (russ, 2026-10-17; russ, 2026-11-16, relayed by Brooks)
---

A kernel citation must name the path and the version. A kernel citation
should name the symbol. A kernel citation must not name a line.

<!-- background -->

**A kernel citation gives the path in the kernel tree, never a line
outside a review or a report ([cite by symbol](cite-by-symbol.md) item 3),
and the kernel version it was read at (once per comment); the form to use
adds the symbol, e.g. `fs/ext4/namei.c:ext4_rename` (Linux v6.18.59), and a
bare path is allowed; never a path on a developer's machine.** russ,
2026-10-17: "Yes."; and 2026-11-16, relayed by Brooks: "Remember that we are
moving away from line number citations, since that creates reviewer churn. It
is kernel-version + file:function." and "B. Only line numbers are wrong. A bare
path is allowed." The version is the exact release read, not a series.

The check `kernel_citation_form` reports a kernel path followed by `:LINE` or a
range, and a path on a developer's machine into the kernel tree. A review or a
report keeps `file:line`: `docs/plan/review-fixes.md`, `docs/plan/audits/`, run
logs, and notes named as reports, audits or reviews. A line citation of a path
that QEMU's tree also has (`block/`, `net/`, `crypto/` and `include/net/` in
QEMU v11.0.3) passes when the first version after it, on its line or the next
and before the next kernel path or line citation, is written `QEMU vX.Y.Z`. The
symbol and the version are not checked: a reviewer judges them.
