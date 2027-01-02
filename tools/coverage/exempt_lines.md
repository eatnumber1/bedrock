<!-- SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 -->
# Lines that no test can run

CI's check `coverage` refuses a changed line or branch that no test runs
(`diff_coverage.h`), unless a row here has its file, a part of its text and the
reason. The text `(no coverage record)` stands for a whole file that no measured
program links. Write a `|` in a cell as `\|`.

## Exempt changed lines

| File | Text of the line | Reason |
|---|---|---|
| `tools/base/waitexit.c` | `(no coverage record)` | it runs in guests alone (`//test/qemu:waitexit_test`), which the coverage run leaves out |
| `tools/base/testutil.c` | `(no coverage record)` | it runs in guests alone, which the coverage run leaves out |
| `tools/agents/process_table.cc` | `ASSIGN_OR_RETURN(std::optional<Entry> entry, Read(top));` | the walk to the agent has just read this entry, and read it well; it fails here only if the kernel fails between the two reads |
| `tools/agents/process_table.cc` | `ASSIGN_OR_RETURN(std::vector<pid_t> ancestors, Ancestors(pid));` | in IsCallers, AgentAbove has just walked the same entries without a failure; the failure in OwningDirectory is covered |
| `tools/agents/process_table.cc` | `ASSIGN_OR_RETURN(std::vector<pid_t> all, All());` | in WhyOrphan and HasLiveAgent /proc is a directory whose entries were just read, so it can be listed; the failure in Matching is covered |
| `tools/agents/process_table.cc` | `if (!*is_users) continue;` | a made table has a process of another user only if root made it, and this host test runs as anyone |
| `tools/agents/process_table.cc` | `ASSIGN_OR_RETURN(std::optional<Entry> entry, Read(pid));` | in HasLiveAgent, WhyOrphan has just read every entry of the table without a failure; the failures in WhyOrphan and IsCallers are covered |
| `tools/agents/process_table.cc` | `ASSIGN_OR_RETURN(bool is_users, IsUsers(pid));` | WhyOrphan has just read the `stat` file below this directory, so stat(2) of it fails only if the process ends between the two |
| `tools/agents/shell_command.cc` | `switch (token.kind) {` | the switch names every TokenKind, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside them |
| `tools/agents/guard_main.cc` | `ASSIGN_OR_RETURN(ProgramRun run, RunProgram(git, argv, Capture::kStdout));` | a file that is no program is covered and ends with an exit code; what else fails here is socketpair(2) or fork(2), for a full descriptor table or kernel memory |
| `tools/agents/guard_main.cc` | `program.ok() ? CheckIsCurrent(*program) : program.status();` | a process can read its own /proc/self/exe |
| `checks/source_checks_main.cc` | `ABSL_FLAG(std::string, library` | abseil reads a help text and a default that are constants when it compiles, so the functions that it makes to return them never run |
| `bedrock/curl_quote.h` | `IsSet(` | only a proof asks it: `bedrock_has_object` and `bedrock_is_set` have no body, and `//bedrock/curl_proof` proves the function and its caller with them |
| `bedrock/curl_quote.h` | `IsThere(std::span<const char> bytes)` | as the row above |
| `bedrock/curl_quote.h` | `return !answer.has_value() \|\|` | as the row above |
| `bedrock/curl_quote.h` | `UINTPTR_MAX - begin` | as the row above |
| `bedrock/curl_quote.h` | `bedrock_has_object(bytes.data()` | as the row above |
| `bedrock/curl_quote.h` | `bedrock_is_set(bytes.data()` | as the row above |
| `bedrock/equivalence/check.cc` | `ASSIGN_OR_RETURN(Thread worker,` | pthread_create(3) fails only at the limit on threads |
| `bedrock/equivalence/check.cc` | `reached.outside.contains(name);` | Reach has every name that a function calls, so all are reached; the line is there for when it does not |
| `bedrock/equivalence/check.cc` | `is not compared` | Reach has every name that a function calls, so all are reached; the line is there for when it does not |
| `bedrock/equivalence/ir.cc` | `switch (type->kind) {` | the switch names every Type::Kind, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `bedrock/equivalence/lent.cc` | `operator==(const Source &a, const Source &b) = default;` | clang writes the function, and counts no edge for a member that differs: `LentTest` compares sources of another kind and of another parameter, and left it at 0 |
| `bedrock/equivalence/stores.cc` | `switch (instruction.code) {` | the switch names every Code, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `bedrock/equivalence/term.cc` | `switch (term->op) {` | the switch names every Op, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `bedrock/equivalence/term.cc` | `case Op::kConstant:` | in NumbersIn, whose callers know of a constant themselves; -Wswitch wants it named |
| `bedrock/equivalence/term.cc` | `case Op::kSymbol:` | as the row above, of a variable or another number that is made of nothing |
| `bedrock/equivalence/term.cc` | `case Op::kAnyMemory:` | as the row above |
| `bedrock/equivalence/term.cc` | `case Op::kApply:` | as the row above, of a number that may be anything |
| `bedrock/equivalence/machine.cc` | `switch (target.kind) {` | the switch names every Target::Kind, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `bedrock/equivalence/machine.cc` | `ASSIGN_OR_RETURN(made, Calculated(machine, path, instruction, both));` | a calculation fails only for a promise, such as `nsw`, that is not kept, and LLVM's language has none for an atomic one |
| `bedrock/machine_code/x86_64.cc` | `switch (condition) {` | the switch names every Condition, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `bedrock/machine_code/x86_64.cc` | `switch (operation) {` | the switch names every Operation, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `bedrock/stack_unwinder.cc` | `if (FunctionOf(mended) == FunctionOf(frame)) frame = mended;` | `CrashTest` takes the other branch, for a function of one byte, in a process that the signal ends, which writes no coverage |
| `bedrock/init.cc` | `if (on_termination.ok()) {` | sigaction(2) fails only for a signal that does not exist, or that none may handle, and SIGTERM is neither |
| `bedrock/stack_unwinder.cc` | `if (unw_is_signal_frame(&frame) > 0 && pc != pc_before) {` | an interrupted frame has the address of the one before only if libunwind fails to leave a function whose tables it has just found, which takes tables that are broken |
| `bedrock/state_machine/pool_machine.cc` | `switch (state.at[thread]) {` | the switch names every At, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `bedrock/state_machine/pool_machine.h` | `operator==(const State &, const State &) = default;` | clang writes the function, and counts no edge for a member that differs: a test that compared two such states left it at 0 |
| `bedrock/state_machine/tla.cc` | `switch (claim.kind) {` | the switch names every Kind, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `bedrock/state_machine/pool_machine_tla_main.cc` | `ASSIGN_OR_RETURN(` | it fails only for a run with more states than its row says, and pool_machine_test compares the two |
| `bedrock/equivalence/mutants_main.cc` | `ASSIGN_OR_RETURN(bedrock::Thread worker,` | pthread_create(3) fails only at the limit on threads |
| `bedrock/equivalence/solver.cc` | `ASSIGN_OR_RETURN(ProgramRun run,` | a file that is no program is covered and ends with an exit code; what else fails here is socketpair(2) or fork(2), for want of memory or of descriptors |
| `bedrock/equivalence/solver.h` | `operator!(const absl::Mutex &mutex)` | only a thread safety annotation names it, which no program evaluates |
| `bedrock/equivalence/samples/assembly_before.c` | `(no coverage record)` | no program runs it: the tests compare its text in LLVM's language |
| `bedrock/equivalence/samples/assembly_now.c` | `(no coverage record)` | no program runs it: the tests compare its text in LLVM's language |
| `bedrock/equivalence/samples/attack.c` | `(no coverage record)` | a test reads its text in LLVM's language; `attack_runtime_test` runs a part of it, built without coverage, to show that it is false |
| `bedrock/equivalence/samples/before.c` | `(no coverage record)` | no program runs it: the tests compare its text in LLVM's language |
| `bedrock/equivalence/samples/flags.c` | `(no coverage record)` | no program runs it: a test reads its text in LLVM's language |
| `bedrock/equivalence/samples/now.c` | `(no coverage record)` | no program runs it: the tests compare its text in LLVM's language |
| `bedrock/equivalence/samples/predicates.c` | `(no coverage record)` | no program runs it: the tests compare its text in LLVM's language |
| `bedrock/equivalence/samples/property.c` | `(no coverage record)` | no program runs it: a test proves its text in LLVM's language |
| `bedrock/equivalence/samples/twin_kept.c` | `(no coverage record)` | no program runs it: a test reads its text in LLVM's language |
| `bedrock/equivalence/samples/twin_lost.c` | `(no coverage record)` | no program runs it: a test reads its text in LLVM's language |
| `bedrock/equivalence/samples/types.c` | `(no coverage record)` | no program runs it: a test reads its text in LLVM's language |
| `bedrock/equivalence/stand_ins/x86_64.c` | `(no coverage record)` | no program runs it: it is linked, in LLVM's language, with a program that is read |
| `bedrock/equivalence/stand_ins/x86_64_constant.c` | `(no coverage record)` | no program runs it: a test reads its machine code |
| `bedrock/equivalence/stand_ins/x86_64_counters.c` | `(no coverage record)` | no program runs it: it is linked, in LLVM's language, with a program that is read |
| `bedrock/equivalence/stand_ins/x86_64_counters_constant.c` | `(no coverage record)` | no program runs it: a test reads its machine code |
| `bedrock/equivalence/text_main.cc` | `ASSIGN_OR_RETURN(bedrock::ProgramRun run,` | a file that is no program is covered and ends with an exit code; what else fails here is socketpair(2) or fork(2), for a full descriptor table or kernel memory |
| `tools/redundant_tests/redundant_tests_main.cc` | `ABSL_FLAG(` | abseil reads a help text and a default that are constants when it compiles, so the functions that it makes to return them never run |
| `tools/redundant_tests/switched_mistakes.cc` | `switch (mistake.kind) {` | the switch names every MistakeKind, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside the enum |
| `tools/test_similarity/test_similarity_main.cc` | `ABSL_FLAG(` | abseil reads a help text and a default that are constants when it compiles, so the functions that it makes to return them never run |
| `tools/test_similarity/case_runs.cc` | `RunProgram(argv[0], argv, Capture::` | a file that is no program is covered and ends with an exit code; what else fails here is socketpair(2) or fork(2), for a full descriptor table or kernel memory |
| `tools/test_similarity/case_runs.cc` | `Thread::Start({.name = "case"}, work)` | pthread_create(3) fails only at the limit on threads |
| `checks/wrap_binds_main.cc` | `ASSIGN_OR_RETURN(` | a file that is no program is covered and ends with an exit code; what else fails here is socketpair(2) or fork(2), for a full descriptor table or kernel memory |
| `tools/type_names/type_names_main.cc` | `ASSIGN_OR_RETURN(` | a file that is no program is covered and ends with an exit code; what else fails here is socketpair(2) or fork(2), for a full descriptor table or kernel memory |
| `tools/toolchain/toolchain_probe_main.cc` | `if (run.ok()) return *std::move(run);` | a file that is no program is covered and ends with an exit code; what else fails here is socketpair(2) or fork(2), for a full descriptor table or kernel memory |
| `tools/toolchain/toolchain_probe_main.cc` | `return {.wait_status = -1` | as the row above |
| `bedrock/unforked_memory.cc` | `ASSIGN_OR_RETURN(` | proved, and so tested by nothing else (docs/rules/style/proofs-instead-of-tests.md): `UnforkedMemoryProofTest.IsWholeOrAnError` has every mmap(2) that fails |
| `bedrock/sqlite.cc` | `while (true) {` | the loop of ForEachRow ends by its returns alone, so the false edge does not exist |
| `bedrock/sqlite.cc` | `RET_CHECK_EQ(sqlite3_db_config(db` | sqlite3_db_config(3) fails only for an option that the library does not know, and ours is of the version that is linked |
| `bedrock/sqlite.cc` | `RET_CHECK_EQ(sqlite3_file_control(db_, "main", SQLITE_FCNTL_JOURNAL_POINTER,` | sqlite3_file_control(3) fails for this request only without a database "main", which every connection has |
| `bedrock/sqlite.cc` | `RET_CHECK_EQ(wal->pMethods->xFileSize(wal, &size), SQLITE_OK);` | xFileSize is fstat(2) of the open log, which fails on no file system that a test here has |
| `bedrock/sqlite.cc` | `RET_CHECK(wal != nullptr && wal->pMethods != nullptr)` | opening a database file in WAL mode, which ConnectionFactory does or fails, opens its log |
| `bedrock/sqlite.cc` | `DataVersion());` | DataVersion fails only without a database "main", which every connection has |
| `bedrock/sqlite.cc` | `RET_CHECK_EQ(rc, SQLITE_OK) << "every connection has a main database";` | sqlite3_file_control(3) fails for this request only without a database "main" |
| `bedrock/sqlite.cc` | `RET_CHECK(has_row) << "PRAGMA` | SQLite answers these two pragmas with one row, or fails |
| `bedrock/sqlite.cc` | `RET_CHECK_NE(rc, SQLITE_OK);` | sqlite3_open_v2(3) gives no handle only when it fails |
| `bedrock/sqlite.cc` | `ASSIGN_OR_RETURN(Statement pragma,` | it fails only without memory, and the pragmas before it in ConnectionFactory::Open have just had, and given back, more than it asks for (OutOfMemoryTest.AnOpenSaysSo, with steps of 16 bytes too) |
| `bedrock/sqlite.cc` | `ASSIGN_OR_RETURN(bool has_row, pragma.Step());` | it fails only without memory, and the pragmas before it in ConnectionFactory::Open have just had, and given back, more than it asks for (OutOfMemoryTest.AnOpenSaysSo, with steps of 16 bytes too) |
| `bedrock/sqlite.cc` | `ASSIGN_OR_RETURN(int frames, AutocheckpointFrames(conn));` | it fails only without memory, and the pragmas before it in ConnectionFactory::Open have just had, and given back, more than it asks for (OutOfMemoryTest.AnOpenSaysSo, with steps of 16 bytes too) |
| `bedrock/background_log.cc` | `ASSIGN_OR_RETURN(` | pthread_create(3) fails only at the limit on threads |
| `bedrock/background_log.cc` | `if (!thread_.has_value()) return;` | the same: a thread that did not start |
| `bedrock/background_log.cc` | `== absl::LogSeverity::kFatal` | a fatal line that lives on does not exist: `BackgroundLogTest.AFatalLineComesBehindThoseBeforeIt` runs it in a child that ends by abort(3), which writes no counts |
| `bedrock/background_log.cc` | `    Flush();` | `BackgroundLogTest.AFatalLineComesBehindThoseBeforeIt` runs it in a child that ends by abort(3), which writes no counts |
| `bedrock/background_log.cc` | `    WriteNow(entry);` | `BackgroundLogTest.AFatalLineComesBehindThoseBeforeIt` runs it in a child that ends by abort(3), which writes no counts |
| `bedrock/background_log.cc` | `entry.stacktrace().empty()` | a fatal line alone has a stack: `BackgroundLogTest.AFatalLineComesBehindThoseBeforeIt` runs it in a child that ends by abort(3), which writes no counts |
| `bedrock/proof/crux_module.cc` | `ASSIGN_OR_RETURN(ProgramRun run,` | a file that is no program is covered and ends with an exit code; what else fails here is socketpair(2) or fork(2), for a full descriptor table or kernel memory |
| `bedrock/proof/seeded_z3_main.cc` | `if (path == variables.end()) {` | `SeededZ3Test.WithoutAZ3ItSaysSo` runs it in a child without PATH, whose environment is replaced and so has none of Bazel's variables for coverage: it writes no counts |
| `bedrock/proof/seeded_z3_main.cc` | `"PATH is not set"` | `SeededZ3Test.WithoutAZ3ItSaysSo` runs it in a child without PATH, whose environment is replaced and so has none of Bazel's variables for coverage: it writes no counts |
| `bedrock/proof/seeded_z3_main.cc` | `  }` | closes the `if` of the row above, which only a child that writes no counts runs |
| `bedrock/proof/planted_proof_main.cc` | `run != environment.end()) {` | `PlantedProofMainTest.SaysHowTheProofEndsWithTheMistake` runs it in a child without TEST_RUN_NUMBER, whose environment is replaced and so has none of Bazel's variables for coverage: it writes no counts |
| `bedrock/proof/planted_proof_main.cc` | `if (tmp == environment.end()) {` | `PlantedProofMainTest.AnErrorIsNoEndOfTheProof` runs it in a child without TEST_TMPDIR, whose environment is replaced and so has none of Bazel's variables for coverage: it writes no counts |
| `bedrock/proof/planted_proof_main.cc` | `"TEST_TMPDIR is not set"` | `PlantedProofMainTest.AnErrorIsNoEndOfTheProof` runs it in a child without TEST_TMPDIR, whose environment is replaced and so has none of Bazel's variables for coverage: it writes no counts |
| `bedrock/proof/planted_proof_main.cc` | `  }` | closes the `if` of the row above, which only a child that writes no counts runs |
| `tools/coverage/only_closes/only_closes.h` | `case ` | proved, and so tested by nothing else (docs/rules/style/proofs-instead-of-tests.md): `OnlyClosesTest.AskedOfEveryLine` has every line of 6 bytes |
| `tools/coverage/only_closes/only_closes.h` | `return closes && at + 1 < line.size()` | the same proof |
| `bedrock/curl_quote.cc` | `if (size == out.size()) {` | no caller gives QuoteForCurl less than CurlQuotedSize, and `ClaudeCreditProof.AQuotedValueReadsBackAsTheText` shows that it is room enough |
| `bedrock/curl_quote.cc` | `full = true;` | no caller gives QuoteForCurl less than CurlQuotedSize, and `ClaudeCreditProof.AQuotedValueReadsBackAsTheText` shows that it is room enough |
| `bedrock/curl_quote.cc` | `return;` | no caller gives QuoteForCurl less than CurlQuotedSize, and `ClaudeCreditProof.AQuotedValueReadsBackAsTheText` shows that it is room enough |
| `bedrock/curl_quote.cc` | `}` | no caller gives QuoteForCurl less than CurlQuotedSize, and `ClaudeCreditProof.AQuotedValueReadsBackAsTheText` shows that it is room enough |
| `bedrock/curl_quote.cc` | `if (quoted.full) return std::nullopt;` | no caller gives QuoteForCurl less than CurlQuotedSize, and `ClaudeCreditProof.AQuotedValueReadsBackAsTheText` shows that it is room enough |
| `bedrock/curl_quote.cc` | `case '` | proved, and so tested by nothing else: `ClaudeCreditProof.AQuotedValueReadsBackAsTheText` (//tools/claude_credit/proof) |
| `bedrock/curl_quote.cc` | `letter = '` | proved, and so tested by nothing else: `ClaudeCreditProof.AQuotedValueReadsBackAsTheText` (//tools/claude_credit/proof) |
| `bedrock/curl_quote.cc` | `break;` | proved, and so tested by nothing else: `ClaudeCreditProof.AQuotedValueReadsBackAsTheText` (//tools/claude_credit/proof) |
| `bedrock/curl_quote.cc` | `default:` | proved, and so tested by nothing else: `ClaudeCreditProof.AQuotedValueReadsBackAsTheText` (//tools/claude_credit/proof) |
| `bedrock/curl_quote.cc` | `if (letter != c` | proved, and so tested by nothing else: `ClaudeCreditProof.AQuotedValueReadsBackAsTheText` (//tools/claude_credit/proof) |
| `bedrock/curl_quote.h` | `static bool Requires(std::string_view text` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `return CanBe(text) && CanBe(out);` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `std::span<char> out) {` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `.first = out.data()` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `std::optional<size_t> answer) {` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `*answer <= out.size();` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `static bool CanBe(` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `if (bytes.empty()) return true;` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `reinterpret_cast<uintptr_t>(bytes.data())` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `return begin != 0` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `bytes.size() <= UINTPTR_MAX - begin;` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `bedrock/curl_quote.h` | `  }` | of a guarantee, which only a proof reads: `quote_KeepsItsGuarantee_test`, `quote_ChangesNoMore_test` and `quote_SetsWhatItChanges_test` (//bedrock/curl_proof) run it for each text and buffer |
| `tools/claude_credit/claude_credit_main.cc` | `if (!info.ok() \|\| !S_ISREG` | fstat(2) of a descriptor that is open does not fail |
| `tools/claude_credit/claude_credit_main.cc` | `ASSIGN_OR_RETURN(std::string url,` | the URL is of constants and a UUID, and MakeCookieHeader refuses a NUL with every control byte (`ACookieWithAControlByte`) |
| `tools/claude_credit/claude_credit_main.cc` | `ASSIGN_OR_RETURN(std::string cookie,` | the URL is of constants and a UUID, and MakeCookieHeader refuses a NUL with every control byte (`ACookieWithAControlByte`) |
| `tools/claude_credit/claude_credit_main.cc` | `if (!config.ok()) {` | the URL is of constants and a UUID, and MakeCookieHeader refuses a NUL with every control byte (`ACookieWithAControlByte`) |
| `tools/claude_credit/claude_credit_main.cc` | `return Failure{.problem = CreditProblem::kRequestFailed,` | the URL is of constants and a UUID, and MakeCookieHeader refuses a NUL with every control byte (`ACookieWithAControlByte`) |
| `tools/claude_credit/claude_credit_main.cc` | `.cause = config.status().code()};` | the URL is of constants and a UUID, and MakeCookieHeader refuses a NUL with every control byte (`ACookieWithAControlByte`) |
| `tools/claude_credit/claude_credit_main.cc` | `}` | the URL is of constants and a UUID, and MakeCookieHeader refuses a NUL with every control byte (`ACookieWithAControlByte`) |
| `tools/claude_credit/claude_credit_main.cc` | `if (!reply.ok() \|\| reply->exit_status != 0) {` | a curl that is no program ends with an exit code; what else fails here is socketpair(2) or fork(2), for a full descriptor table or kernel memory |
| `tools/tidy_plugin/shared_state_types.cc` | `switch (LibraryKind(` | the switch names every Library, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `tools/tidy_plugin/shared_state_uses.cc` | `bool own = local != nullptr && local->hasLocalStorage() &&` | what has fields and is named is a variable; the check is there for what C++ may let be named else |
| `tools/claude_credit/credit.cc` | `if (i + 1 == line.size() && line[i] == '\r') size = i;` | proved, and so tested by nothing else: `ClaudeCreditProof.AFileWithoutATabGivesOneOfItsLines` |
| `tools/claude_credit/credit.cc` | `clean && byte >= kFirstPrintable` | proved, and so tested by nothing else: `ClaudeCreditProof.AFileWithoutATabGivesOneOfItsLines` |
| `tools/claude_credit/credit.cc` | `bool blank = text[i] == ' '` | proved, and so tested by nothing else: `ClaudeCreditProof.AFileWithoutATabGivesOneOfItsLines` |
| `tools/claude_credit/credit.cc` | `if (begin >= end)` | proved, and so tested by nothing else: `ClaudeCreditProof.AFileWithoutATabGivesOneOfItsLines` |
| `tools/claude_credit/credit.cc` | `if (size == out.size()) {` | the room is as long as the file, and the header of a file is no longer than it |
| `tools/claude_credit/credit.cc` | `full = true;` | the room is as long as the file, and the header of a file is no longer than it |
| `tools/claude_credit/credit.cc` | `return;` | the room is as long as the file, and the header of a file is no longer than it |
| `tools/claude_credit/credit.cc` | `}` | the room is as long as the file, and the header of a file is no longer than it |
| `tools/claude_credit/credit.cc` | `if (full) return` | the room is as long as the file, and the header of a file is no longer than it |
| `tools/claude_credit/credit.cc` | `if (text.empty() \|\| text.front() == '#'` | proved, and so tested by nothing else: `ClaudeCreditProof.AFileWithoutATabGivesOneOfItsLines` |
| `tools/claude_credit/credit.cc` | `switch (problem) {` | the switch names every CreditProblem, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `tools/claude_credit/credit.cc` | `case CreditProblem::kHeaderTooLong:` | the text of a problem that no file gives: the room is as long as the file, and the header of a file is no longer than it |
| `tools/claude_credit/credit.cc` | `return "has more cookies than fit";` | as the row above |
| `tools/claude_credit/credit.cc` | `return "failed";` | only a value outside of the enum reaches it |
| `tools/claude_credit/credit.cc` | `bool hex = IsDigit(text[i])` | proved, and so tested by nothing else: `ClaudeCreditProof.AnIdIsAUuidExactlyInItsForm` |
| `tools/claude_credit/credit.cc` | `has = has && (kForm[i] == '-'` | proved, and so tested by nothing else: `ClaudeCreditProof.AnIdIsAUuidExactlyInItsForm` |
| `tools/claude_credit/credit.cc` | `has = has && IsDigit(time[i]);` | proved, and so tested by nothing else: `ClaudeCreditProof.ATimeHasAKeyExactlyInItsForm` |
| `tools/claude_credit/credit.cc` | `has = has && time[i] == kForm[i];` | proved, and so tested by nothing else: `ClaudeCreditProof.ATimeHasAKeyExactlyInItsForm` |
| `tools/claude_credit/credit.cc` | `if (!has) return std::nullopt;` | proved, and so tested by nothing else: `ClaudeCreditProof.ATimeHasAKeyExactlyInItsForm` |
| `tools/claude_credit/credit.cc` | `if (tranche.remaining < 0 \|\| tranche.granted < 0) {` | proved, and so tested by nothing else: `ClaudeCreditProof.AReadingSumsExactlyWhatExpiresFirst` |
| `tools/claude_credit/credit.cc` | `if (__builtin_add_overflow(reading.left` | proved, and so tested by nothing else: `ClaudeCreditProof.AReadingSumsExactlyWhatExpiresFirst` |
| `tools/claude_credit/credit.cc` | `if (reading.granted == 0 \|\| reading.left > reading.granted) {` | proved, and so tested by nothing else: `ClaudeCreditProof.AReadingSumsExactlyWhatExpiresFirst` |
| `bedrock/curl.cc` | `ASSIGN_OR_RETURN(ProgramRun run,` | a curl that is no program ends with an exit code; what else fails here is socketpair(2) or fork(2), for a full descriptor table or kernel memory |
| `tools/tidy_plugin/unseen_lock_call.cc` | `while (!parents.empty() && parents[0]` | clang gives every expression that a matcher finds a declaration above it; the line refuses if it ever does not |
| `tools/tidy_plugin/unseen_lock_call.cc` | `if (parents.empty()) return true;` | as the row above |
| `tools/tidy_plugin/unstable_element.cc` | `switch (LibraryOf(*record)) {` | the switch names every Library, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `groundrules/rule_parallel.cc` | `ASSIGN_OR_RETURN(` | pthread_create(3) fails only at the limit on threads |
| `groundrules/rule_solver.cc` | `ASSIGN_OR_RETURN(` | a Z3 that does not run prints no answer, which AnswerOf() refuses; what fails here is socketpair(2) or fork(2), for a full descriptor table or kernel memory |
| `groundrules/rule_report.cc` | `switch (verdict) {` | the switch names every Verdict, so -Wswitch fails the build if one is added unhandled; its no-match edge is taken only by a value outside of the enum |
| `groundrules/rule_logic_main.cc` | `ABSL_FLAG(` | abseil reads a help text and a default that are constants when it compiles, so the functions that it makes to return them never run |
| `groundrules/rule_logic_main.cc` | `ASSIGN_OR_RETURN(std::vector<absl::StatusOr<groundrules::ExampleResult>>` | logic.JudgeAll fails only if pthread_create(3) does, at the limit on threads |
| `groundrules/rule_logic_main.cc` | `namespace {` | no code: the coverage record counts the lines after an ABSL_FLAG to a function that the macro makes, which never runs (the row above) |
| `groundrules/rule_logic_main.cc` | `constexpr int kNoReport` | as the row above |
| `bedrock/syscalls.cc` | `return done == -1 ? ErrnoToStatus(errno, "quotactl_fd") : absl::OkStatus();` | it succeeds only where the file system has quotas, which a test on any machine cannot know; `//bedrock/syscalls_proof:changes_by_name_proof_test` proves that the success is told |
| `bedrock/syscalls.cc` | `return answer == -1 ? errno : EUCLEAN;` | only a damaged XFS below a Linux before 6.18.61 gives the other answer; `SyscallsProofTest.Transfers` proves what comes of it |
| `tools/deb/deb.cc` | `if (size > kMostBytes) return InvalidArgumentErrorBuilder() << "Too large";` | a test would have to make a package of 10 GB |
