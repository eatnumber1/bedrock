# One prover for all projects: requirements and prior art

russ, 2026-12-29: "let's write this all down, starting with a list of
requirements". This page is a copy of the working document of that day and has
taken its place. "I" is Claude, who wrote it.

russ chose the first step on 2026-12-29 at 02:45: the thin slice, [step 1
below](#build-in-this-order).

## Conclusion

**Nothing that I found meets all the requirements, so there is something to
build, but much less than a whole prover.** Every prover I found that reads C++
source and proves our own properties rejects or lacks coroutines. The provers
that read LLVM IR accept our code, but none of them combines threads, any size
and proofs that can be checked.

- **Build** the front: properties written once in C++, stand-ins made from them,
  one list of what is proved, one Bazel aspect. Nobody has this for our kind of
  code, and it works with the engines we have now.
- **Reuse** almost everything under it. Most of the parts exist: loop
  invariants, a tested description of x86-64, a logic for threads, a way to
  carry liveness over, and seed provers already proved down to machine code.
- **Build later, after a trial,** our own engine on LLVM IR whose proofs Lean
  checks. This is the large and uncertain part.
- **Every prover we use today can go behind the front**, fusewire's kernel
  extractor included. None has to stop first.

Two parts have no prior art that I could find: finding a stand-in's state from
the original code (R16), and proving a caching file system equal to the native
one (part of R6). A remote NFS server will always stay an assumption.

## Requirements

There are 24 requirements: 18 that russ stated on 2026-12-28 and 29, and 6
(marked "added") that follow from them or from our own proofs. russ agreed to
those at 02:47: "Yes I agree with the additional requirements". R25 to R28 came
later that day, and R30 and R31 on 2027-01-01. Quotes are russ's words, times
are UTC on 2026-12-29.

### What it proves

| # | Requirement | Where it comes from |
| --- | --- | --- |
| R1 | It runs on our real C++: C++20 with coroutines, templates, Abseil and libc++, compiled by the pinned Clang 23. No rewritten copy of the code | "the key being that it can run against C++" (01:33) |
| R2 | It proves C++ free of undefined behaviour, soundly | "We can require zero undefined behavior... A sound prover of no UB would likely also be useful" (01:38) |
| R3 | It proves machine code: x86-64 is lifted to the same intermediate language as the C++, and the lifter is proved too | "We can 'decompile' the x86 assembly to IR first", "Can't we prove the lifter too?" (01:50) |
| R4 | It proves protocols of several threads and processes: every interleaving of a state machine | Our TLA+ models do this today; "Could we translate our existing TLA proofs of the fuse protocol into this?" (01:55) |
| R5 | It proves liveness (something eventually happens), stated in C++ | "can't we allow you to write liveness claims in the C++?" (01:59) |
| R6 | It proves two programs equivalent: two versions of a library, and dcfs against the native file system | "Could we do the same between dcfs and the native fs?" (02:08) |
| R7 | It proves complexity: bounds on counted steps, such as system calls or loop turns, against the input's size | "I think complexity can be calculated?" (02:08) |
| R8 | Failures are part of the proof: power loss, a lost NFS server, disk errors | "the model should include power loss, NFS disconnects, etc as part of the proof" (02:08) |
| R9 | It proves for every size, by induction and loop invariants, not only up to a bound | Added. crux's bounds are the limit we work around most |
| R10 | It proves threads that share memory, for the real C++ and not only a model of it | Added. ringwork's pool and queues need it |
| R11 | It proves that the C++ follows the protocol model (R4), so the two can't drift apart | Added. Today only trace tests connect them |
| R30 | It proves code built for other targets than x86-64, such as 32-bit mips | russ, 2027-01-01: "yes but low-priority", and "as a general-purpose library fusewire should cover it eventually". fusewire claims that a request ends at most once, in a kernel with 32-bit numbers |
| R31 | It proves that no value passes from one request to another but by a field on a list | russ, 2027-01-01: "yes. central requirement". dcfs's requests share the daemon's objects |

### How properties are written and shared

| # | Requirement | Where it comes from |
| --- | --- | --- |
| R12 | One tool in front, which may use others behind it. Each property is stated once | "fit into one tool (that can use the others) so that properties only need to be stated once" (01:53) |
| R13 | Properties are written in C++, so our style rules and lint apply | "ideally in C++ so all our existing style rules apply" (01:53) |
| R14 | It generates stand-ins for code outside the proof, by static analysis of the code that calls them | "deriving the constraints through static analysis of the prover code, to generate a stand in" (01:20) |
| R15 | It improves a stand-in from counterexamples: a wrong answer the real code can't give becomes a proved rule | "That's a useful technique, and I do want it" (01:20) |
| R16 | It finds the state that a stand-in must keep from the original code | "can we not detect that from the original code, and substitute in our own version?" (01:33) |
| R17 | It extracts facts from large C code such as the Linux kernel, as fusewire's extractor does | "can unify all the provers we currently have (e.g. fusewire...)" (01:33) |
| R26 | It derives how long the kernel keeps what a daemon gave it (lookups, forgets, opens, releases) from the kernel's own source. The rules miss nothing that the kernel can do (sound) and allow nothing that it can't (complete) | "extract the lifetime constraints from the kernel itself? In a sound way?" (06:00), "one which is both sound and complete when run over the Linux kernel" (06:01), both by voice |
| R27 | Where the kernel's code guarantees more than Linux documents, a proof may rely only on what is documented | "if it finds that the kernel provides a wider guarantee than they document that they provide, we should probably introduce the documented restriction into the tool" (06:02, by voice) |
| R28 | One tool answers what Linux guarantees, for each interface that it is pointed at. fusewire's extractor becomes its first use | "Is there a generalization over these two tools that we could make? Some sort of like extract guaranteed API thingy from Linux?" (06:04, by voice; the answer below was agreed at 06:05) |

### What we have to trust

| # | Requirement | Where it comes from |
| --- | --- | --- |
| R18 | Nothing is assumed but the hardware, and perhaps its drivers | "No assumptions besides the hardware itself and maybe the drivers" (02:08) |
| R19 | The prover is proved: a small seed prover first, and each stage proves the next | "Then we only need to prove the seed prover" (02:10) |
| R20 | Proofs are written out, and a small separate checker verifies them. Solver answers are included | Added. It is what makes R19 possible |
| R21 | One list shows what is proved, by which tool, and what is only trusted, with a reason. The presubmit refuses anything on neither side. What can't be proved is trusted only by russ's word, case by case. A proof that still assumes something is not done | Added. "Letting code in without a proof is equivalent to letting code in without tests", "I'll approve case by case the cases which can't be proven", "I want proofs for all of it" (2026-12-31) |
| R29 | Code that does I/O is proved over stand-ins that are themselves proved against the kernel. Where that can't be done, the tool generates tests from the code | "I/O code should ideally get stand-ins that are themselves proven against the kernel, and if you can't do that then the prover tool should be able to generate tests using the code" (2026-12-31) |

### How it runs

| # | Requirement | Where it comes from |
| --- | --- | --- |
| R22 | It is a general tool, for refold and everything else as well as dcfs, and replaces every prover we use now | "nothing dcfs specific" (02:09), "make sure our tool can replace all of them" (02:14) |
| R23 | It runs as Bazel rules beside `cc_library`, and its results, stand-ins included, are cached and reused | "run it over the kernel once and then reuse that for dcfs tests" (02:02), "a bazel rule that lives alongside the cc\_library" (02:03); an aspect over `cc_library` does that with no target to write or forget |
| R24 | It is hermetic, gives the same answer each time, finishes in presubmit time, refuses vacuous proofs and finds planted mistakes | Added. All of our proofs meet this today |

One exception to R18 can't be removed: a remote NFS server is another machine,
so its behaviour stays an assumption. R2 can't be proved from optimised bitcode,
because the optimiser has already used the undefined behaviour. It needs Clang's
output before optimisation, or the source.

**Added at 02:38 (R25):** the tool's own parts are in C or C++ where possible,
so that it can prove itself. russ: "let's prefer tooling built in C or C++".

### Why proofs are written out

To find a proof is hard, so the program that does it is large and changes often.
To check one that is written out is easy: a small program confirms each step. So
a mistake in the large one, or in Z3, gives a bad proof that the checker
refuses, and only the checker has to be proved (R19, R20). Where a written proof
would be too large, a stage of the prover can be proved itself instead, and then
its plain yes is believed. No checker sees whether the property is the right
one, or whether the meaning of C++ and of the machine is described rightly.

## What we prove with today

The six repositories have eleven different uses of a prover, on seven engines.
They were read on main on 2026-12-29, except the machine code proof, which is in
bedrock PR 243. fsgauntlet has none. A new tool must do what the last column
says before it can replace the use.

| # | Use | Engine | Where, and how much | What the new tool must be able to do |
| --- | --- | --- | --- | --- |
| U1 | dcfs's request handlers, step by step: the reply, the errno, the cache invariant | crux-llvm 0.12 with Z3 4.15 | dircachefs `tools/parser_proof`: 103 harness files | Run optimised C++ with Abseil and libc++, replace functions with stand-ins, merge paths |
| U2 | Message parsers and encoders, against a table | crux-llvm | fusewire `proofs`, `fusewire/proof` | Unknown message lengths and bytes; expectations generated from data |
| U3 | Stand-ins for system calls, against the kernel's own C | crux-llvm, on kernel bitcode made with LKL | dircachefs `tools/kernel_proof`: 9 families of calls, on Linux 6.12, 6.18 and 7.3 | Read kernel C, inline assembly aside; pointers used as numbers; keep GPL code out of dcfs's modules |
| U4 | dcfs's cache operations over the real SQLite, with one failing system call | crux-llvm | dircachefs `tools/sqlite_proof`: 33 `snapshot_proof` calls, up to about 15 GB each | Run a very large C library from a prepared memory image |
| U5 | refold's codecs and commit gate; bedrock's and ringwork's small libraries, coroutines included | crux-llvm | refold 47 `core_proof` calls, bedrock 22 and ringwork 2 `proof` calls | One test body that both runs and is proved; one step from any state; coroutines |
| U6 | Any size and any number of objects, by induction | Lean 4.37 | refold `core/proof/lean`: 10 files, 2,571 lines | Induction over lists, trees and graphs. Today people check by hand that the Lean text says what crux proved |
| U7 | Two versions of zlib do the same | Our own tool on LLVM IR, with Z3 | bedrock `bedrock/equivalence`, used by refold | Walk two programs side by side, loops of any length included; list intended differences |
| U8 | Protocols under every interleaving, power loss and crash, with liveness | TLC 1.7.4 | dircachefs `formal`: 441 modules, 29,023 lines; fusewire 3 modules, bedrock 6 | Explicit exploration with symmetry and views; `~>` and fairness; crash refinement; known bugs that must be found |
| U9 | Recorded runs of dcfs are behaviours of the model | TLC | dircachefs `Trace`, `LifetimeTrace`, `IdentTrace`, `RevalTrace` | Replay a trace whose hidden variables are filled in |
| U10 | Two models at every value of their constants | Apalache 0.63 with Z3 | dircachefs `FullCacheInd`, `WritebackClockInd` | An inductive invariant over unbounded integers and sets |
| U11 | What `fs/fuse` sends and accepts, on each kernel | Our own abstract interpreter on Clang | fusewire `kernel/extract`: about 55,000 lines with tests, giving a table of about 1,500 rows | Whole-directory analysis that refuses what it can't follow, and output as data that other proofs read |

Two smaller ones belong to the same list:

- **Work between two waits.** bedrock's `tools/bounded` proves, with LLVM's own
  loop analysis, that a coroutine never computes for long. It is our only
  complexity proof (R7).
- **Machine code.** bedrock PR 243 runs a C++ model of the x86-64 instructions
  that glibc's `setjmp` and `longjmp` use through crux, for each glibc that
  Debian has packaged from 2.38 to 2.44. It is the seed of R3.

The audit adds three things that the requirements didn't say: replaying recorded
traces (U9), starting from a prepared memory image (U4) and keeping GPL code
apart from ours (U3).

### What crux makes us work around

- **Bounds.** It has no loop invariants, so any length needs a hand-made
  induction step, and Lean or an argument on paper for the rest.
- **Memory.** Pointers as numbers, short strings, relative tables and vector
  code stop it, so we compile specially and rewrite the bitcode.
- **No concurrency.** It runs one thread.
- **Undefined behaviour.** It sees code after `-O2`, and `--lax-pointers` turns
  some checks off.
- **Trust.** Its answer and Z3's are believed; neither writes a proof that can
  be checked.

### What we tried or ruled out before

- **ESBMC and CBMC** were dropped on reading, never run: they were said to
  handle C++20 and Abseil poorly.
- **KLEE 3.3** ran three of our decoders after a patch of 28 lines, and proved
  nothing that crux doesn't (tag `archive/klee-llvm22`).
- **SAW 1.5** can't prove glibc's `setjmp`: it doesn't know `%fs`, and takes a
  return only on the stack it entered on.

## Prior art, tool by tool

This comes from the tools' own pages and papers, read on 2026-12-29. None of the
tools was run, except those we already use. "Not found" means that I found no
mention of it, not that it is impossible.

### Provers that read C++ source

- **[CppVerify](https://github.com/SwayamInSync/cpp-verify)** is the closest in
  form: contracts written in C++, Z3 or cvc5 behind them, checks for undefined
  behaviour on by default, a proof cache and an export to Lean. It is a changed
  Clang 23. [Its
  limits](https://swayaminsync.github.io/cpp-verify/language/limitations.html)
  rule out our code: no coroutines, lambdas, destructors, virtual functions,
  function pointers, atomics or standard containers. Its way of writing
  contracts is worth copying.
- **[ESBMC](http://esbmc.github.io/docs/c-cpp/supported-features/)** has grown
  since we dropped it. It calls its C++20 support broad and its C++23 support
  selected. It still doesn't model coroutines, and it replaces the standard
  library with its own version, so it would not prove the libc++ we ship. [Its
  liveness check](https://esbmc.github.io/docs/ltl) looks at finite prefixes of
  a run.
- **[BRiCk](https://skylabsai.github.io/BRiCk/features.html)** proves C++ in
  Rocq, with proofs a small checker verifies. It rejects coroutines, gives
  `reinterpret_cast` no meaning and has only sequentially consistent atomics.
- **[Astree](https://www.absint.com/astree)** is a commercial, sound analyser
  for undefined behaviour and data races, for C++ up to C++23. It proves no
  properties of our own. Its pages don't mention coroutines.
- **[IKOS](https://github.com/NASA-SW-VnV/ikos)** is a free, sound analyser for
  undefined behaviour on LLVM's intermediate language (LLVM IR). It proves no
  properties of our own either.
- **[Frama-Clang](https://frama-c.com/fc-plugins/frama-clang.html)** calls
  itself early and incomplete. Frama-C itself is good evidence for R12, since
  several analysers share one property language there.
- **CBMC** proves C with contracts and is used at AWS.
  [AProver](https://www.alphaxiv.org/abs/2605.21434.md) puts an AI agent in
  front of it that proposes contracts and stand-ins. Both are bounded, and I
  found no C++ support at our level.

### Provers that read LLVM IR

This level suits us best. Clang has already turned templates, destructors and
coroutines into plain functions there, which is why crux can prove our
coroutines.

- **[Crucible](https://arxiv.org/html/2410.18280v1)**, the engine inside crux,
  can do more than crux shows. It has cutpoints, which are loop invariants, and
  can ask cvc5 which missing fact would make a proof pass. That is a building
  block for R14 and R15. crux-llvm 0.13 is out, and we are on 0.12. It has no
  threads, and its answers can't be checked.
- **[Vellvm](https://github.com/vellvm/vellvm)** is LLVM IR's meaning written in
  Rocq, with undefined and poison values and [pointers used as
  numbers](https://perso.ens-lyon.fr/yannick.zakowski/papers/two-phase-mm.pdf).
  It has no threads, and its memory paper leaves out floating point.
- **[Agents that prove C-to-Rust
  translations](https://arxiv.org/pdf/2611.18036)** use a variant of Vellvm.
  They proved 486 of 519 programs, at $2.91 and 23 minutes on average, with
  checked proofs and loops of any length. This is the best evidence for R6. It
  covers single functions and no C++.
- **[klee-rocq](https://davidtr1037.github.io/files/cpp2026.pdf)** makes KLEE
  write a proof that Rocq checks. It shows that a fast engine can be kept out of
  the trusted part, but it handles only integers and still trusts the solver.
- **[Dartagnan](https://github.com/hernanponcedeleon/Dat3M)** and **GenMC**
  explore threads under weak memory models, on LLVM IR. Both are bounded.
- **Lean-MLIR** has the meaning of LLVM's integer instructions in Lean, without
  memory.
- **SeaHorn** finds loop invariants by itself, but is on LLVM 14. **Alive2**
  checks compiler optimisations.

### Whole systems, concurrency and liveness

- **[xv6iris](https://arxiv.org/pdf/2609.04043)** (MIT) proves a whole small
  kernel, 6,657 lines, from a RISC-V model up to the finished binary. It covers
  8 processors, weak memory, a disk and power loss. Claude Code wrote most of it
  in 102 days, as 1.6 million lines of Rocq. It shows that R3, R8, R10 and R18
  can be reached together. It proves no liveness, and holds only for that one
  binary.
- **[Iris in Lean](https://arxiv.org/pdf/2609.24252)**: the logic behind xv6iris
  now exists in Lean, with its core complete.
- **[Trillium](https://arxiv.org/pdf/2109.07863v4)** proves that a program
  follows a TLA+-like model and carries the model's liveness over to the
  program. That is the theory for R5 and R11. It works on a small ML-like
  language, as do [Lawyer](https://iris-project.org/pdfs/2026-oopsla-lawyer.pdf)
  and [Lantana](https://people.csail.mit.edu/nickolai/papers/lee-lantana.pdf).
- **[Strata](https://github.com/strata-org/Strata)** (Lean, linked to AWS) has
  the architecture we want: several languages in front, one intermediate
  language, several provers behind. I found no C++ or LLVM IR in front, and it
  warns of breaking changes.
- **[Veil](https://conf.tlapl.us/2026-etaps/pirlea-2026.pdf)** checks protocol
  models in Lean, with a verified state explorer. Liveness and refinement are
  future work.
- **File systems.** FSCQ, Yggdrasil, DaisyNFS and Perennial's users prove new
  file systems safe across power loss, with the file system written for the
  proof. I found nobody who has proved a caching file system equal to the native
  one.

### Machine code

- **[sail-x86](https://arxiv.org/pdf/2611.40606)** (November 2026) describes
  4,043 of 4,218 x86-64 instructions, tested against Intel and AMD processors.
  It leaves out floating point arithmetic and memory order. I found no licence
  or download, so we may have to ask for it.
- **[K's x86-64 semantics](https://www.github.com/kframework/X86-64-semantics)**
  covers user-level instructions. [Checking an existing lifter with
  it](https://experts.illinois.edu/en/publications/scalable-validation-of-binary-lifters/)
  found 29 bugs, which is a good reason to prove ours.
- **[Remill](https://github.com/lifting-bits/remill)** lifts x86-64 to LLVM IR
  today. It is not proved. A paper from 2024 (Verbeek and others) calls checking
  a lift to LLVM IR "an unsolved open problem".

### A seed prover, and checking the solver

- **[Milawa](https://www.cl.cam.ac.uk/~mom22/2015-jar-milawa.pdf)** is exactly
  the recursive build in R19. A core of about 1,700 lines installs ten stronger
  checkers in turn, each proved by the one before. The core and its runtime are
  proved down to x86 machine code, apart from about 400 lines of C and assembly.
- **[Candle](https://research.chalmers.se/publication/531791)** is a prover for
  a fuller logic, that of HOL Light, and is also proved down to its machine
  code.
- **[Metamath Zero](https://arxiv.org/pdf/1910.10703)** is a tiny, fast checker.
  The proof of its own machine code wasn't finished in the paper I read.
- **[Lean4Lean](https://arxiv.org/html/2403.14064v3)** is a second checker for
  Lean, written in Lean. Its own soundness isn't fully proved.
- **Solver answers.** Lean's `bv_decide` checks a solver's certificate, but
  [with compiled code outside Lean's
  kernel](https://leanprover-community.github.io/archive/stream/270676-lean4/topic/Heads.20up.3A.20changes.20to.20native_decide.20%28and.20bv_decide%29.html),
  so that code is trusted too. [lean-smt](https://arxiv.org/pdf/2505.15796)
  rebuilds cvc5's proofs in Lean.

### Stand-ins, facts from C, and complexity

- **[Maximal specification
  synthesis](https://www.cs.utexas.edu/~isil/popl16-long.pdf)** (2016) is russ's
  idea in R14: it derives the weakest specification of an unknown function that
  still makes the caller's proof pass. It handles only linear arithmetic, not
  bits or memory.
- **[Elrond](https://arxiv.org/pdf/2108.04783)** improves such specifications
  from counterexamples (R15), but checks them by random tests of the library and
  not by proof.
- **[Klever](https://arxiv.org/pdf/2309.16427)** builds stand-ins for what
  surrounds Linux's drivers, partly generated and partly from about 20,000 lines
  of hand-written descriptions. It says that it misses some interleavings.
- **State from the original code (R16)**: I found no tool that does it.
- **[CrossCheck II](https://arxiv.org/pdf/2611.31449)** computes cost bounds of
  C and C++ functions through Clang, with a certificate that Lean checks (R7).
  Its translation of the C++ is not verified.
- **[Specula](https://arxiv.org/pdf/2607.25333)** lets agents write TLA+ from
  code. **[Bespoke
  compilation](https://will62794.github.io/verification/llms/compilation/2026/01/20/bespoke-compilation.html)**
  turns a TLA+ model into C++ that explores 19 to 59 times faster than TLC on
  one thread, and compares the reachable states with TLC's. We planned that same
  comparison for moving our models to C++.
- **[Apalache](https://apalache.informal.systems/docs/apalache/running.html)**
  takes models as JSON and can run as a server, according to its documentation.

### Could an existing tool replace the two we wrote?

russ asked this at 02:37. I found no replacement for either, though parts of
each job exist. Nothing here was run.

**bedrock's `equivalence`** must prove two versions of zlib alike for every
input, with loops of any length, changed structs and exact bits.

| Tool | Why it doesn't replace ours |
| --- | --- |
| [llreve](https://formal.kastel.kit.edu/~klebanov/pubs/vstte2016.pdf) | The closest in method: two programs side by side on LLVM IR, any loop length. Its paper treats integers as unbounded and has no general bit operations, which zlib is full of |
| [DiffKemp](https://www.fit.vut.cz/person/vojnar/public/Publications/mv-icst21-diffkemp.pdf) | Fast on whole kernels, and handles changed structs. It matches known patterns of change, and its authors don't claim that "equal" is always right |
| [Alive2](https://www.microsoft.com/en-us/research/publication/alive2-bounded-translation-validation-for-llvm/) | Bounded loops |
| [Trivet](https://arxiv.org/pdf/2609.19583) | Lean checks its proofs, but it has no memory, and only simple loops |
| [REGVER](https://arxiv.org/html/2607.10291) | C only, proves a chosen property rather than the same output, and was tried on programs of about 20 lines |

Not read: [pulse-equiv](https://github.com/t-k/pulse-equiv) (LLVM IR equivalence
with a verified proof checker) and [a paper on versions of large C
projects](https://dl.acm.org/doi/10.1145/3801958). Both pages could not be
fetched, and they should be read before the engine is designed.

**fusewire's `kernel/extract`** must say what every path in `fs/fuse` sends and
accepts, and refuse what it can't follow.

| Tool | Why it doesn't replace ours |
| --- | --- |
| Clang Static Analyzer | It was our first choice on 2026-12-21, replaced a day later by our own analysis. It drops paths silently when its budget ends |
| Smatch, Coccinelle, CodeQL | Smatch keeps ranges, not exact sizes. Coccinelle can't say what it missed. CodeQL's licence doesn't suit us (all from our survey of 2026-12-21) |
| [Netlifter](https://arxiv.org/pdf/2305.11781) | The closest: it derives message formats and their conditions from C, Linux's Bluetooth code included. It reads parsers only, not what the kernel sends or when |
| [Linux ioctl census](https://arxiv.org/pdf/2606.10290) | Lists commands and handlers, partly by heuristics, without the conditions |
| [Linux's own API specifications](https://docs.kernel.org/next/dev-tools/kernel-api-spec.html) | Written by hand and checked at run time |

**Merging them.** The two should not become one program. One reads Clang's
syntax tree of one program and lists facts, and needs the names in the source.
The other compares two programs in LLVM IR. Each should instead join the new
prover in its own way:

- **The equivalence tool becomes the start of our own engine.** About 7,000 of
  its 10,000 lines without tests already read LLVM IR, run it symbolically,
  simplify and ask Z3, in C++. "These two are alike" and "this property holds"
  can be two questions to one engine.
- **The extractor becomes a source of claims that the engine proves.** Today its
  30,000 lines without tests must be right. If each row became a property proved
  against the kernel's code, a wrong row would fail its proof. A missing row
  would still need a proof that the list is complete. This hasn't been tried.

## Tools against requirements

No tool passes every column. crux and Crucible read our code, but can't handle
threads or write proofs that can be checked. The tools that can do either don't
read our code.

| Tool | Our C++ (R1) | No undefined behaviour (R2) | Any size (R9) | Threads (R10) | Liveness (R5) | Checked proofs (R20) |
| --- | --- | --- | --- | --- | --- | --- |
| crux, as we use it | Yes, as LLVM IR | Partly | No | No | No | No |
| Crucible, if we extend it | Yes, as LLVM IR | Partly | Yes, cutpoints | No | No | No |
| CppVerify | No | Yes | Yes | No | No | Partly, Lean |
| ESBMC | No coroutines | Yes, on its own library | Partly, k-induction | Partly, bounded | Finite prefixes | No |
| BRiCk | No coroutines | Partly | Yes | Partly | Not found | Yes, Rocq |
| Astree | Not found for coroutines | Yes | Yes | Yes | No | No |
| Vellvm | Partly, as LLVM IR | Yes | Yes | No | Not found | Yes, Rocq |
| Dartagnan | Partly, as LLVM IR | Not found | No | Yes | Termination only | No |
| xv6iris | No, RISC-V code | Doesn't apply | Yes | Yes | No | Yes, Rocq |
| Strata | No | Not found | Yes | Not found | Not found | Partly, Lean |

### Who could take over each requirement

| # | Best thing to start from | What is missing |
| --- | --- | --- |
| R1 | LLVM IR from our own Clang | Nothing: crux works this way today |
| R2 | IKOS or Astree as a trial; Clang's own checks, proved unreachable | Clang's checks don't cover object lifetimes, aliasing or races |
| R3 | sail-x86, Remill | A proved lifter to LLVM IR; memory order |
| R4 | TLC, Apalache | A C++ way in |
| R5, R11 | Trillium's theory; TLC for models | Both for real C++ |
| R6 | bedrock's own `equivalence`; the C-to-Rust work | Whole programs that make system calls; dcfs against ext4 |
| R7 | bedrock's `tools/bounded`; CrossCheck II | Counting system calls, and a checked translation |
| R8 | Our TLA+ models; xv6iris and Perennial's crash logic | The same on real C++ |
| R9 | Crucible's cutpoints; Lean | A way to write invariants in C++ |
| R10 | Iris; Dartagnan for finding bugs | A meaning for LLVM IR with threads |
| R12, R13 | CppVerify's contracts, as a style to copy | All of it for our code. This is the main thing to build |
| R14, R15 | Crucible with cvc5; the 2016 synthesis paper | Bits, memory and proof against the real code |
| R16 | Nothing found | All of it |
| R17 | fusewire's `kernel/extract` | A general core without FUSE in it |
| R18 | xv6iris as the example | Our kernel stand-ins, extended call by call |
| R19 | Milawa or Candle | A bridge from our proofs to its logic |
| R20 | Lean, with lean-smt | LLVM IR's memory in Lean; engines that write proofs |
| R21, R23, R24 | Our Bazel proof rules and checks | One list, and one aspect over `cc_library` |

### Who could take over each use we have today

"Replace" can mean two things. At first the new tool runs the same engine behind
one front. Later its own engine takes over, once it proves the same properties
and finds the same planted mistakes.

| Use | At first | Later | The hard part |
| --- | --- | --- | --- |
| U1, U2, U5: C++ with crux | crux 0.13 | Own engine on LLVM IR | Speed on Abseil and long paths |
| U3: kernel calls | crux 0.13 | Own engine | Pointers used as numbers |
| U4: SQLite | crux 0.13 | Own engine, from a memory image | Up to about 15 GB a run today |
| U6: Lean in refold | Lean, with its statements generated from the C++ | Lean | Generating statements that match the C++ |
| U7: two zlibs | bedrock's `equivalence` | Own engine with checked proofs | Loops that don't match turn by turn |
| U8: TLA+ models | TLC, with TLA+ generated from C++ | TLC stays; Lean for the unbounded part | 441 modules to move, one at a time |
| U9: recorded runs | TLC | The C++ state machine itself | Hidden variables |
| U10: induction on models | Apalache | Lean | Finding the invariants again |
| U11: fusewire's extractor | The extractor as it is, its output read as facts | Its core made general, its answers checked | About 55,000 lines, FUSE and general parts mixed |
| Coroutine work bounds | `tools/bounded` as it is | The same, with a certificate | None known |
| Machine code | The C++ model of the processor | Proved lifter to LLVM IR | sail-x86's availability |

So every current use can go behind one tool, and none has to stop while the
engine is built.

## What to reuse, what to build, open questions

```text
Properties, written once in C++                                    (to build)
  each is a proof goal, a stand-in for callers, a check in tests
  and a rule of a model
      |
The front: a Bazel aspect over cc_library                          (to build)
  makes and caches stand-ins, picks the engine, keeps the list of
  what is proved and trusted
      |
      +-- C++ code:      crux now, an engine of our own later
      +-- Protocols:     TLC and Apalache, on TLA+ made from the C++
      +-- Equivalence:   bedrock/equivalence, used for zlib
      +-- Kernel facts:  fusewire's extractor, read by other proofs
      |
What LLVM IR, x86-64 and the models mean, written in Lean          (to build)
  engines write their proofs against it; the lifter from x86-64 is
  proved against it
      |
Small checkers: Lean's kernel first, later a proved seed
```

The front is what russ called the goal, and nothing like it exists for our C++.
Behind it, today's engines keep working until ours can replace them.

### Reuse

- **Now:** crux (moved to 0.13), TLC, Apalache, Lean, bedrock's `equivalence`
  and `bounded`, fusewire's extractor.
- **For the engine:** Crucible's cutpoints and cvc5's missing facts; Vellvm as
  the reference for what LLVM IR means; Iris in Lean for threads; Trillium's
  method for liveness.
- **For machine code:** sail-x86 and Remill.
- **For the seed:** Milawa or Candle, so we don't have to write and prove one.

### Build, in this order

1. **One thin slice, end to end** (built: `bedrock/poll_proof`). One property of
   one function, stated once in C++, used as the proof goal, as the stand-in for
   its callers and as a check in a test, with the list of what is proved and
   trusted. It runs on crux.
2. **An aspect over `cc_library`** (begun: `bedrock/proof/guarantees.bzl`, one
   proof for each library with a stated property, and a test that refuses a
   function of it with none, unless the BUILD file names it; not yet the kernel
   or an output for each function). It follows each library and what the library
   depends on, so nobody writes or forgets a second target. For each source file
   it finds the functions with a stated property, makes a stand-in of each from
   the property, and proves each function over the stand-ins of what it calls.
   There is one output for each function, so that a change repeats only the
   proofs that it reaches. A function with no property is listed. A rule stays
   for a claim that spans files, and for the kernel, which no `cc_library`
   builds; its proofs are run once and reused. Later, the aspect makes stand-ins
   from what callers need, improved from counterexamples.
3. **State machines in C++,** with liveness, from which TLA+ is generated
   (begun: `bedrock/state_machine`; its first machine is the pool of threads).
   Next `lifetime.tla`, and compare the reachable states with TLC's.
4. **Our own engine on LLVM IR** (tried, see below), with invariants for any
   size and proofs that Lean checks. Threads are part of its design from the
   start.
   [What it must be able to do](#what-the-engine-must-be-able-to-do) has an
   order of its own.
5. **The big claims:** the lifter, liveness of the real code, dcfs against the
   native file system, and the bridge to the seed. How a file system must
   behave is stated once, in C++, in fsgauntlet: for example, after a rename the
   old name is gone and the new one has the same inode. fsgauntlet tests the
   statement against any running file system, native ones included, which also
   checks the statement itself. The prover proves the same statement of dcfs's
   code. (russ agreed to this on 2026-12-29 at 05:33, as a design only.)
6. **One tool for what Linux guarantees** (R26 to R28;
   [below](#what-linux-guarantees-from-its-source)). It reads the kernel's
   source and its documentation. Its first two uses are the FUSE messages, as
   fusewire's extractor derives them now, and the kernel's side of the lifetime
   model: today a person writes in `lifetime.tla` when the kernel sends a FORGET
   or a RELEASE.

Steps 1 to 3 need no new engine, and nothing in them is lost if the engine turns
out differently. Step 4 is the uncertain one. xv6iris needed 1.6 million lines
of proof for 6,657 lines of C, so we can't prove everything at that depth by the
same method. So step 4 began with [a trial](#what-the-trial-of-our-own-engine-shows)
on a small version of the engine.

### What the engine must be able to do

The claims that projects wait for need seven abilities of step 4's engine,
`bedrock/equivalence`, which is the one prover for all of them (R12, R22). The
states are of 2027-01-01, from reading the engine: nothing of the kernel or of
the whole daemon has been tried.

| | Ability | Requirement | State |
| --- | --- | --- | --- |
| A | The IR of a whole program, also of the kernel's C | R1, R17, U3 | A library of Bazel with all that it depends on. Inline assembly is a call outside. The kernel's fs/fuse is read, and no proof of it is in a tree yet |
| B | An invariant of shared memory: it holds when a lock is taken, and is proved when the lock is given back | R10 | None. The engine has one thread, and lists each atomic operation as an assumption |
| C | Every store of a field, in the whole program | R10, R26, R31 ([any number of threads](#what-linux-guarantees-from-its-source)) | `stores.h` finds them and which bits each one stores, with what that rests on. A `who_stores_test` proves a list of them, and no proof uses it yet |
| D | The targets of a call through a pointer | R26, R31 ([function pointers](#what-linux-guarantees-from-its-source)) | `targets.h` finds them, and `lent.h` those that run only while who lends them a variable does. No proof uses either yet. In a proof only allocators and what takes their memory back are known. Any other target may do anything, and that the call is defined is an assumption |
| E | A 32-bit target | R30 | None. An address has 64 bits |
| F | The object that a pointer leads to is there, and until when | R2 | In work |
| G | Stand-ins made from guarantees | R14, and piece 11 of the front | In work |

| Who waits | Claim | Needs |
| --- | --- | --- |
| dcfs | No value passes from one request to the next but by a field on a list (R31) | A, C, D |
| fusewire | The daemon never reads a request that was given up | A, B, D, F |
| fusewire | INTERRUPT is only sent for a request that was sent and not answered | A, B, C, D, F |
| fusewire | The bytes of a request do not change while they are read | A, B, C, D, F |
| fusewire | A request ends at most once, with 32-bit numbers (R30) | A, B, D, E, F |
| dcfs | What the handlers answer, which 103 crux harnesses prove today | G |

The order: F, G, A with one function of `fs/fuse` as its trial, then the design
of B, then C with D, then the code of B, then E.

- F is first because most of what today's proofs assume is that a pointer leads
  to something.
- B's design comes before C and D are built, since threads are part of the
  engine's design from the start. Its code comes after them: an invariant under
  a lock is sound only if every store of its fields is known.
- E is last. One claim needs it, and it touches every address.

### What the trial of our own engine shows

Tried on 2026-12-29, on a branch, with `bedrock/equivalence` as the engine. That
program compares two versions of a function, for loops of any length. A property
of one program is such a comparison, too: a check that returns whether the
property holds, against one that returns true. A loop needs an invariant, which
is an ordinary C++ function. All else is followed as crux does.

**It proves what crux can't,** since crux unrolls each loop. This is `LogBuffer`
after any number of lines, each of any length, and `any` is any place in the
text:

```c++
bool SoFar(const Buffer &buffer, size_t any, size_t size, uint64_t lost,
           char expected) {
  return size <= kRoom && buffer.text().size() == size &&
         buffer.lost() == lost &&
         (any >= size || buffer.text()[any] == expected);
}
```

| Proof | crux | The trial |
| --- | --- | --- |
| `LogBuffer`, any number of lines of any length | not possible | 13 s |
| The largest of an array of any length | not possible | 0.4 s |
| `LogBuffer`, three short lines, crux's own proof unchanged | 5.6 s | 11 s |
| `numbers_test`, unchanged | 1.1 s | 0.4 s |
| A set of one CPU, unchanged | not measured | 0.3 s |
| A copy to another place (`Moves`), unchanged | not measured | 18 s |

It refused every planted mistake that it was given: the 8 that those crux proofs
have, 4 in the buffer for any number of lines, and those in the largest.

The first proof assumes one thing, and says so: the caller's lines do not lie in
the buffer itself, nor in the check's own variables.

**Most of bedrock's crux proofs do not pass in it yet.** Of the 21 tried, 4
hold. Most others had no answer in 20 to 25 seconds, among them `poll_timeout`,
`compute_line` and `setjmp`. The rest need something that it lacks. No proof of
dcfs has been tried.

**What made the difference** was what the engine knows without its solver:

- Two variables on the stack are in different places, and a pointer from before
  a variable existed does not point to it. The solver alone was too slow at
  this.
- Each load is made simple when it happens, and not when a question needs it.

**What is missing before its word counts:**

- Undefined behaviour of a single program. It asks only whether the new version
  has more of it than the old one. The two points above rely on there being
  none, so this comes first.
- Its answers rest on its own simplifications and on Z3, with nothing written
  out for Lean to check.
- That a loop ends, and threads.
- The first values of globals, new objects from the heap, calls with a variable
  number of arguments, and `volatile`.

**So step 4 goes on from `bedrock/equivalence`**, in this order: the property
of one program as a rule of its own, with undefined behaviour as an error; then
crux's proofs, one after the other, each run by both while they are compared.

### What Linux guarantees, from its source

russ asked for this on 2026-12-29, from 06:00 on (R26 to R28). It is a design
only.

**One tool.** It is given an interface of a kernel release, and answers with the
guarantees that a program may rely on, each marked as documented or as taken
from the code. It is fusewire's extractor with FUSE taken out of its core (R17),
and has three parts:

- **The core** knows C and the kernel: paths, locks, counters, function
  pointers, the list of unresolved cases.
- **An interface** says where to look: which functions are the kernel's side,
  and what counts as an event, such as a message sent or a call that returns.
- **The documented restrictions** of that interface, each with its source.

| Interface | State |
| --- | --- |
| FUSE's messages: layouts, conditions, answers | fusewire's extractor has them, from the code alone. The documented restrictions are to be added |
| FUSE's lifetimes: lookups, forgets, opens, releases | The extractor has rows for each and for the locks around them. Missing: requests that overlap, and a model made from the rows in place of the one written by hand |
| System calls | Nothing yet. What it answers would be the property that a call's stand-in is made from (R14, R18) |

The proof that dcfs follows the lifetime model (R11) is separate work.

**Still open from fusewire's extractor** (russ agreed at 06:06 to list them
here). The first three were planned for today's extractor and need no new
engine:

- Prove that each request ends exactly once, and that each open file is released
  exactly once. The allocator and `refcount_t` stay assumed.
- Derive the last facts that a person reads: the kernel's copy helpers and what
  is left of the rules for replies (fusewire's `user_memory_read.txt` and
  `reply_rules_read.txt`).
- Find the locks held around calls into `fs/fuse` from page faults, from
  unmounting and from other kernel code such as nfsd.
- Say which requests are harmless to repeat. This is an idea only: what only
  reads could come from the VFS's own checks for write access, and the rest
  needs a table by hand, tested by running each request twice on native file
  systems.

**Sound and complete.** Sound means that whatever the kernel can do, the rules
allow. Complete means that whatever the rules allow, that kernel can really do.
No tool can be both for every program, but that doesn't forbid it for one
program and a few chosen properties. So the aim is an empty list of unresolved
cases for each interface, the lifetimes of `fs/fuse` first, not for all of
Linux:

- Each rule that something **never** happens has a proof over the kernel's code.
- Each rule that something **can** happen has a witness: a run of that kernel in
  a guest that shows it, or a path that the solver found from a system call.
- A case with neither counts as "could happen", which russ accepts as the
  fallback. The tool lists it, and the list may only shrink. The rules stay
  sound, and the length of the list says how far they are from complete.

What makes it look possible for the lifetimes is that their rules rest on a few
counters (the lookups of an inode, the users of an open file) that change in few
functions, under few locks. Counters of any size need induction, so this waits
for step 4. The hard parts are:

- **Callers outside `fs/fuse`:** the VFS, nfsd, page faults, unmounting. Each
  call into `fs/fuse` must be known, with the locks that it holds.
- **Function pointers.** Each set of targets must be closed: every place that
  stores such a pointer is found, by the shape of the struct and the member, and
  a store that can't be told counts for every call. A module may fill a slot of
  a table, so in a kernel object a slot is never closed.
- **Any number of threads.** A step under a lock counts as one step only once it
  is proved that nothing else reads or writes there without the lock.
- **Modules from outside Linux** can call anything. They are an assumption.

**What Linux documents.** The rules from the code are one layer, and what Linux
documents is a second one over it, so that a later kernel can't break our proofs
within its documentation. The second layer allows more than the code does, on
purpose, so "complete" is only claimed of the first.

| The code against the documentation | What a proof may use |
| --- | --- |
| The code guarantees more | The documented guarantee (russ, R27) |
| The code guarantees less | What the code does. The difference is reported (my suggestion) |
| The documentation is silent | What the code does, listed as undocumented (russ agreed, 06:03) |

Each documented restriction names its source: the page or header, and the
kernel release. The third row will be the longest: [the kernel's page on
FUSE](https://www.kernel.org/doc/html/latest/filesystems/fuse/fuse.html) doesn't
mention FORGET or node ids at all (read on 2026-12-29). libfuse's headers say
much more, but they are another project's. I would list them as a source of
their own and never count them as Linux's word.

### SQL that the build checks, and SQLite's bytecode

russ asked on 2026-12-29 at 08:38 for the first part ("Yeah, I like that idea")
and wants to explore the second. Both are a design only. Nothing is built.

**A query builder in C++ that makes plain SQL.** Today dcfs's 179 statements are
strings, joined at compile time. A misspelt column or a value of the wrong type
shows only when a test prepares or runs the statement. Instead:

1. A build step gives the project's schema to the SQLite that the project pins,
   and writes each table and column as a C++ type: its kind of value and whether
   it may be NULL. So the schema file stays the one place where a table is
   stated.
2. A statement is a `constexpr` C++ expression over those types. It is compiled
   into plain SQL text and the types of its parameters and results. An unknown
   column, a comparison of two kinds, a parameter left out or a result read as
   another type doesn't compile.
3. A test prepares every statement with the pinned SQLite on that schema, as the
   builder may be wrong about SQL. dcfs's tests do this already for its strings.

SQLite sees the same SQL as before, so the planner, the triggers and SQLite's
own tests keep their worth. The stand-in for a statement can then be stated over
the typed rows (R13). [sqlpp23](https://github.com/rbock/sqlpp23) is the closest
existing library. It finds the same kinds of mistakes and has a connector for
SQLite, but it needs C++23, and we build C++20. Not looked at yet: whether it
can say our upserts, partial indexes and `RETURNING`, and whether it makes the
text at compile time.

**Open: may we rely on SQLite's bytecode?** SQLite compiles each statement into
a program for its own virtual machine. Its
[documentation](https://sqlite.org/opcode.html) says "Applications that use
SQLite should not depend on any of the details found in this document", since
they change from release to release. russ: "we lock the version, so no one
externally will upgrade it". That is right, and it takes away the danger of a
surprise. What is left is the work at an upgrade that we choose to make.

We rely on it a little already. Two of dcfs's tests read `EXPLAIN`: one finds
which tables a statement touches, the other which statements are so simple that
they need no exhaustive test. The second refuses a new version of SQLite until a
person has looked at its list of opcodes.

What changed for dcfs's 179 statements, measured on 2026-12-29 with the same
schema and three versions of SQLite:

| From | To | Programs that stayed the same | Opcodes, by name |
| --- | --- | --- | --- |
| 3.51.2 | 3.53.4 (pinned) | 147 of 179 | one no longer used, none new |
| 3.53.4 | 3.55.0 | 115 of 179 | the same 101 |

All programs together have about 8,800 instructions. The longest has 560, and 83
of the 179 have a loop. So the vocabulary is small and hardly changes, but a
third of the programs may change in one upgrade. This doesn't show whether an
opcode of the same name still does the same.

There are two ways to rely on it, and their costs are far apart:

- **We make the bytecode ourselves.** SQLite has no public way to load a
  program, so we would have to patch it and keep the patch. We would lose the
  planner, the code that keeps indexes, triggers and foreign keys right, and the
  use of SQLite's own tests for that part. A wrong program can damage the
  database. At each upgrade we would have to write the patch again and check
  every program. I advise against it.
- **SQLite makes it, and we prove things of it.** The build runs `EXPLAIN` with
  the pinned library and schema, and keeps the programs. Our prover then follows
  a program as it follows LLVM IR: which rows it reads and writes, that it ends,
  that it visits no more rows than its index allows (R7), and that it does what
  the C++ statement of it says. The program that runs is the one that SQLite
  tests, so a mistake of ours can make a proof wrong, but not the database.

The second way needs a meaning for each of the 101 opcodes. Written by hand it
would be one more thing to trust, and one that every upgrade could make wrong.
So state it once in C++ and prove it of the pinned `vdbe.c`, whose
`sqlite3VdbeExec` is C that our engine reads. `tools/sqlite_proof` runs that
function now, though only on one small memory image at a time. The B-tree below
would be a stand-in, proved by itself.

An upgrade then costs machine time, and work only where a proof fails: the
proofs of the opcodes whose code changed, and of the programs that changed (32
and 64 in the table). A proof about what a program does should not name its
registers or addresses, so most should pass again unchanged. That is a hope, and
the trial below has to show it.

What the build must hold fast, as each can change a program: the version and the
compile options of SQLite, the schema with its indexes and triggers, and the
planner's statistics (dcfs never runs `ANALYZE`, so it has none).

**What to try first,** after step 4 can run C++ with loops: one lookup, one
statement with a loop and one that fires a trigger. Prove what each does on
3.53.4, then run the same proofs on 3.55.0, and count what a person had to
change. That number answers the question. Others have only begun here: a
[formalisation of the virtual machine in
Lean](https://github.com/sivukhin/sqlite3-lean-proofs) had proved in January
2026 that one simple query ends.

### Open questions

- **May we rely on SQLite's bytecode?** Only to prove things of the programs
  that SQLite makes, I think. A trial has to show what an upgrade costs
  ([above](#sql-that-the-build-checks-and-sqlites-bytecode)).
- **Lean or Rocq underneath?** I would choose Lean: refold already uses it, Iris
  is now there, and Strata and CrossCheck II build on it. Rocq has the more
  mature base, since Vellvm and Trillium are written in it. We would have to
  write LLVM IR's memory in Lean ourselves. This only needs an answer at step 4.
- **Decided: the engine is written in C++.** russ, 02:38: "I really like the
  idea of the tool being able to prove itself. So let's prefer tooling built in
  C or C++". So we don't extend Crucible, which is Haskell. crux serves until
  our engine takes over, and then remains a second opinion to compare with.
- **How far does R18 go?** Proving the kernel, ext4 and the disk path completely
  is far more work than anything above. The list of trusted facts shows what is
  left, and we can remove them one by one.
- **R19 has a limit.** No prover can fully prove its own soundness. A seed
  proved in another system is as good as it gets, and what LLVM IR and x86-64
  mean stays trusted.

The engine starts from bedrock's `equivalence`, which already runs LLVM IR
symbolically in C++. Crucible's cutpoints and cvc5's missing facts are then
ideas to copy, not code to reuse.

What R25 means for the other parts:

- **Lean:** its kernel, the part we would trust, [is
  C++](<https://en.wikipedia.org/wiki/Lean_(proof_assistant)>). The rest is
  Lean. Rocq is mostly OCaml, so this is one more reason for Lean.
- **Solvers:** Z3 and cvc5 are C++. We need not prove them, if a small checker
  verifies their answers.
- **The seed:** Milawa is Lisp and Candle is CakeML. A small checker in C++ that
  our tool proves fits better. That proof is circular on its own, so Lean or
  Candle should check it once from outside.
- **TLC and Apalache:** TLC is Java and Apalache is Scala. They stay behind the
  front until a C++ explorer reaches the same states.

**Decided: we trust TLC for now** (russ, 02:42). It goes on the list of trusted
things (R21). What follows is a way to stop trusting it later.

TLC need not be trusted, and proving the JVM would not help, since TLC's own
Java would remain. TLC can write out the states it found. A small proved checker
in C++ then confirms that the starting states are listed, that every step stays
in the list and that the property holds in each state. Liveness needs other
evidence, and the largest models may have too many states to write out. This
hasn't been tried.
