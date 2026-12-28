<!-- SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 -->
# Lines that no test can run

CI's check `coverage` refuses a changed line or branch that no test runs
(`diff_coverage.h`), unless a row here has its file, a part of its text and the
reason. The text `(no coverage record)` stands for a whole file that no measured
program links. Write a `|` in a cell as `\|`.

## Exempt changed lines

| File | Text of the line | Reason |
|---|---|---|
| `tools/coverage/diff_coverage_main.cc` | `ReadEnvironment()` | it fails only where a process cannot read its own `/proc/self/environ` |
| `tools/coverage/unchanged_lines_main.cc` | `ReadEnvironment()` | it fails only where a process cannot read its own `/proc/self/environ` |
