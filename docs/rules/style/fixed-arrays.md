---
id: rule-fixed-arrays
kind: local
mechanized: groundrules:fixed_arrays
audience: [author, style-review]
strength: rule
section: 1.2
order: 130
layout: bullet
title: absl::FixedArray for a buffer sized once
index: style
index_order: 210
index_with: std-optional-string-view
index_label: `absl::FixedArray`, not `std::vector`, for a buffer sized once (russ, 2026-10-10)
---

Code must hold a fixed-size buffer in an `absl::FixedArray`.

<!-- background -->

**`absl::FixedArray`, not `std::vector`, for a buffer whose size is known
when it is made** (russ, 2026-10-10). A `std::vector<T> v(n)` that is
never pushed to or resized says the wrong thing: it advertises growth
that never happens and pays for it (a heap allocation even for a few
elements, a capacity field, the push_back surface). `absl::FixedArray<T>
v(n)` says "n elements, decided once", keeps small arrays inline
(`absl/container/fixed_array.h`; `@absl//absl/container:fixed_array`),
and has no `push_back` to misuse. Rule of thumb: the size comes from a
syscall's answer, a header field or a count argument, and the array is
filled once and read: FixedArray. The size changes after construction,
or the container is returned to a caller who expects a vector: vector
(an `absl::InlinedVector` where the usual size is small and known).
`std::string(n, '\0')` as a byte buffer handed to a syscall is the same
smell when the result is not a string: a `FixedArray<char>` or
`FixedArray<uint8_t>`. The example that set the rule: `GetGroups`
(`backing.cc`, `std::vector<gid_t> groups(n)` for `getgroups(n, ...)`).
Mechanically: `fixed_arrays` of `checks/code_checks.h` in groundrules
refuses `std::vector<T> name(expr);` and `std::string name(expr, '\0');`
in what is no test, outside a project's list of exceptions, which only
shrinks. It does not see that the size changes later.
