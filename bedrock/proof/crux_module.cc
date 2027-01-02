// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/crux_module.h"

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "bedrock/proof/by_value.h"
#include "bedrock/proof/guid_list.h"
#include "bedrock/proof/narrow_integers.h"
#include "bedrock/proof/planted_proof.h"
#include "bedrock/proof/stable_names.h"
#include "bedrock/proof/stand_ins.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/files.h"
#include "bedrock/testonly/process.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

// What the module must keep of the linked bitcode: what `main` reaches, the
// variant's dispatchers and the aliases of constructors and destructors that
// llvm-extract does not follow, and the stubs' own state (stubs.cc names them
// proof_).
constexpr std::initializer_list<std::string_view> kExtract = {
    "--recursive",
    "--keep-const-init",
    "--func=main",
    "--rglob=proof_.*",
    "--rfunc=proof_.*",
    "--rfunc=_ZNSt3__116__variant_detail.*",
    "--rfunc=_ZN4absl.*StatusBuilder3Rep[CD]2.*",
    "--ralias=_ZN4absl.*StatusBuilder3Rep[CD]1.*",
    "--rfunc=_ZNSt3__112basic_string.*D2Ev",
    "--ralias=_ZNSt3__112basic_string.*D1Ev",
};

// The copies of a length that is a value go to the stubs' loop (stubs.cc, 5).
void RewriteCopies(std::string &line) {
  static const absl::NoDestructor<RE2> kCopy(
      R"re(call void @llvm\.(memmove|memcpy)\.p0\.p0\.i64\()re"
      R"re(ptr ([^%,]*)(%[A-Za-z0-9_.]+|null), )re"
      R"re(ptr ([^%,]*)(%[A-Za-z0-9_.]+|null), )re"
      R"re(i64 (%[A-Za-z0-9_.]+), i1 (false|true)\))re");
  RE2::Replace(&line, *kCopy,
               R"(call void @proof_\1_n(ptr \3, ptr \5, i64 \6))");
}

// The text of a check, as crux names it.
constexpr std::string_view kUndefinedArgument = "@proof_undefined_argument";

// How much deeper in brackets `c` is than what is before it.
int DepthOf(char c) {
  if (absl::StrContains("([{<", c)) return 1;
  return absl::StrContains(")]}>", c) ? -1 : 0;
}

// The arguments of the call in `line`, as they are written there, but for what
// is in quotes: what is between the commas that stand in no other bracket.
std::vector<std::string> ArgumentsOf(std::string_view line) {
  static const absl::NoDestructor<RE2> kCallee(
      R"re([@%]("[^"]*"|[-A-Za-z0-9_.$]+)\()re");
  static const absl::NoDestructor<RE2> kQuoted(R"re("[^"]*")re");
  if (!RE2::FindAndConsume(&line, *kCallee)) return {};
  std::string text(line);
  RE2::GlobalReplace(&text, *kQuoted, "");
  std::vector<std::string> arguments = {""};
  int depth = 1;
  for (char c : text) {
    depth += DepthOf(c);
    if (depth == 0) break;
    if (depth == 1 && c == ',') {
      arguments.emplace_back();
    } else {
      arguments.back() += c;
    }
  }
  return arguments;
}

// Whether the call in `line` is undefined, as it is given poison, or a vector
// with some, where none may be.
bool IsGivenUndefined(std::string_view line) {
  static const absl::NoDestructor<RE2> kMayNotBe(
      R"(\bnoundef\b.*[ <\[{]poison\b)");
  static const absl::NoDestructor<RE2> kAssumed(
      R"(@llvm\.assume\(i1 poison\b)");
  return RE2::PartialMatch(line, *kAssumed) ||
         absl::c_any_of(ArgumentsOf(line), [](std::string_view argument) {
           return RE2::PartialMatch(argument, *kMayNotBe);
         });
}

// A struct that a function returns in registers starts as undef, any value,
// where LLVM starts it, or one field, as poison, which crux-llvm refuses to
// touch (a field that is then never set stays unknown, and a check of it is
// disproved). So does an argument that is poison, as of a struct's field that
// is not set. But where it may not be poison (noundef, llvm.assume's) the call
// is undefined: clang leaves that of a program that is. Then a check fails
// ahead of the call, if something comes to it. (Of the poison itself crux ends
// without a verdict, also where the values that come to it are none.)
void RewritePoison(std::string &line) {
  static const absl::NoDestructor<RE2> kWhole(
      R"((insertvalue \{[^}]*\}) poison,)");
  static const absl::NoDestructor<RE2> kField(
      R"((insertvalue \{[^}]*\} \{[^}]*) poison( \}))");
  static const absl::NoDestructor<RE2> kTakesPoison(
      R"((= (insertelement|shufflevector)|^ .*call) )");
  static const absl::NoDestructor<RE2> kPoison(R"(\bpoison\b)");
  RE2::Replace(&line, *kWhole, R"(\1 undef,)");
  RE2::Replace(&line, *kField, R"(\1 undef\2)");
  if (!RE2::PartialMatch(line, *kTakesPoison)) return;
  bool is_undefined = IsGivenUndefined(line);
  RE2::GlobalReplace(&line, *kPoison, "undef");
  if (!is_undefined) return;
  line = absl::StrCat("  call void @crucible_assert(i8 zeroext 0, ptr ",
                      kUndefinedArgument, ", i32 0)\n", line);
}

// The text that RewritePoison's check has, and crucible_assert, if `module`
// uses the one and lacks the other.
void DefineWhatChecksUse(std::string &module) {
  if (!absl::StrContains(module, kUndefinedArgument)) return;
  static const absl::NoDestructor<RE2> kDeclared(
      R"re((?m)^declare [^@\n]*@crucible_assert\()re");
  if (!RE2::PartialMatch(module, *kDeclared)) {
    absl::StrAppend(&module,
                    "\ndeclare void @crucible_assert(i8 zeroext, ptr, i32)\n");
  }
  absl::StrAppend(&module, "\n", kUndefinedArgument,
                  " = private constant [22 x i8] "
                  "c\"an undefined argument\\00\"\n");
}

void RewriteLine(std::string &line) {
  // An empty asm that hands back its operand (absl's barrier against an
  // optimization) is that operand.
  static const absl::NoDestructor<RE2> kBarrier(
      R"re(call noundef (i[0-9]+) asm "", "=r,0,[^"]*")re"
      R"re(\(i[0-9]+ (%[A-Za-z0-9_.]+)\).*)re");
  static const absl::NoDestructor<RE2> kTailOr("= tail or ");
  // An "align" operand bundle of llvm.assume is dropped: an assumption less, so
  // a weaker proof.
  static const absl::NoDestructor<RE2> kAlign(R"re( \[ "align"\([^)]*\) \])re");
  // crux-llvm runs one thread, so a thread_local is a variable like others.
  static const absl::NoDestructor<RE2> kThreadLocal(
      R"re((tail )?call [a-z0-9 ]*ptr @llvm\.threadlocal\.address\.p0\()re"
      R"re(ptr [a-z0-9 ]*(@[A-Za-z0-9_.$]+)\))re");
  RewritePoison(line);
  RE2::Replace(&line, *kBarrier, R"(or \1 \2, 0)");
  RE2::Replace(&line, *kTailOr, "= or ");
  RE2::Replace(&line, *kAlign, "");
  RE2::Replace(&line, *kThreadLocal, R"(getelementptr i8, ptr \2, i64 0)");
  RewriteCopies(line);
}

void RewriteLineFromLlvm23(std::string &line) {
  // ptrtoaddr is ptrtoint, the same number: what ptrtoint does besides,
  // exposing the pointer, only takes assumptions from the optimizer.
  static const absl::NoDestructor<RE2> kAddress(
      R"(^(  %[A-Za-z0-9_.]+) = ptrtoaddr ptr )");
  // An exchange of a pointer is one of its 64 bits.
  static const absl::NoDestructor<RE2> kExchange(
      R"(^  %([A-Za-z0-9_.]+) = atomicrmw xchg ptr (.*), ptr )"
      R"(([^ ]+) ([a-z_]+), align 8(, .*)?$)");
  // Dropped as an "align" one is.
  static const absl::NoDestructor<RE2> kNonNull(
      R"re( \[ "nonnull"\([^)]*\) \])re");
  // The module's asm, which crux-llvm skips, is not said to be of a processor.
  static const absl::NoDestructor<RE2> kAsm(
      R"re(^module asm\([^"]*"[^"]*"(, [a-z_]+: "[^"]*")*\)$)re");
  RE2::Replace(&line, *kAddress, R"(\1 = ptrtoint ptr )");
  RE2::Replace(&line, *kExchange,
               "  %proof_in.\\1 = ptrtoint ptr \\3 to i64\n"
               "  %proof_out.\\1 = atomicrmw xchg ptr \\2, i64 "
               "%proof_in.\\1 \\4, align 8\n"
               "  %\\1 = inttoptr i64 %proof_out.\\1 to ptr");
  RE2::Replace(&line, *kNonNull, "");
  RE2::Replace(&line, *kAsm, "module asm");
}

// Each line becomes 1111 and each column 11, as long as most are.
void ForgetLinesOfLine(std::string &line) {
  // std::source_location::current().
  static const absl::NoDestructor<RE2> kSourceLocation(
      R"re((%"struct\.std::__1::source_location::__impl(\.[0-9]+)?" )re"
      R"re(\{ ptr [^,]+, ptr [^,]+, i32 )[0-9]+, i32 [0-9]+ \})re");
  // LOG() and CHECK().
  static const absl::NoDestructor<RE2> kLogMessage(
      R"re((@_ZN4absl[A-Za-z0-9_]*log_internal[0-9]+LogMessage[A-Za-z]*)re"
      R"re(C[12]EPKci[A-Za-z0-9_]*\(ptr [^,]+, ptr [^,]+, )re"
      R"re(i32 noundef )[0-9]+([,)]))re");
  // __PRETTY_FUNCTION__ of a template that takes a lambda. The array's type has
  // its length, so each digit becomes a 1. The name of a type in such a
  // template too: where two then have one name, llvm-as refuses the module.
  static const absl::NoDestructor<RE2> kLambda(
      R"re(\(lambda at [^:)]+:([0-9]+:[0-9]+)\))re");
  // Where the assembler of a function stands, for an error of the assembler.
  static const absl::NoDestructor<RE2> kAssembler(R"(, !srcloc ![0-9]+)");
  // __FILE__ of a source that the build made, with a hash of the settings.
  static const absl::NoDestructor<RE2> kSettings(
      R"((bazel-out/[a-z0-9_-]+-ST-)[0-9a-f]{12}/)");
  RE2::GlobalReplace(&line, *kAssembler, "");
  RE2::GlobalReplace(&line, *kSettings, R"(\1111111111111/)");
  RE2::GlobalReplace(&line, *kSourceLocation, R"(\11111, i32 11 })");
  RE2::GlobalReplace(&line, *kLogMessage, R"(\11111\2)");
  std::string made = line;
  std::string_view rest = line;
  std::string_view place;
  while (RE2::FindAndConsume(&rest, *kLambda, &place)) {
    size_t start = static_cast<size_t>(place.data() - line.data());
    for (char &digit : std::span(made).subspan(start, place.size())) {
      if (digit != ':') digit = '1';
    }
  }
  line = std::move(made);
}

std::string EachLine(std::string_view module,
                     absl::FunctionRef<void(std::string &)> rewrite) {
  std::string rewritten;
  std::string_view between;
  for (std::string_view line : absl::StrSplit(module, '\n')) {
    std::string made(line);
    rewrite(made);
    absl::StrAppend(&rewritten, between, made);
    between = "\n";
  }
  return rewritten;
}

// The path of the bitcode whose text is read: `input`, or what is cut from it
// or linked with it.
absl::StatusOr<std::string> Prepare(const CruxModule &module) {
  std::vector<std::string> argv;
  std::string prepared = absl::StrCat(module.output, ".needed.bc");
  if (!module.extract.empty()) {
    argv = {module.extract, "-o", prepared};
    argv.insert(argv.end(), kExtract.begin(), kExtract.end());
    argv.push_back(module.input);
  } else if (!module.library.empty()) {
    argv = {module.link, "--only-needed", "-o",
            prepared,    module.input,    module.library};
  } else {
    return module.input;
  }
  RETURN_IF_ERROR(OutputOf(argv).status());
  return prepared;
}

// Writes the module with that text to `module.output`.
absl::Status Assemble(const CruxModule &module, std::string_view text) {
  std::string rewritten = absl::StrCat(module.output, ".ll");
  std::string assembled = absl::StrCat(module.output, ".llvm23");
  RETURN_IF_ERROR(WriteStringToFile(rewritten, text));
  RETURN_IF_ERROR(OutputOf({module.as, rewritten, "-o", assembled}).status());
  ASSIGN_OR_RETURN(std::string bitcode, ReadFileToString(assembled));
  ASSIGN_OR_RETURN(bitcode, HideGuidList(std::move(bitcode)));
  return WriteStringToFile(module.output, bitcode);
}

}  // namespace

absl::StatusOr<std::string> OutputOf(const std::vector<std::string> &argv) {
  ASSIGN_OR_RETURN(ProgramRun run,
                   RunProgram(argv.front(), argv, Capture::kStdout));
  if (run.wait_status != 0) {
    return InternalErrorBuilder()
           << argv.front() << " " << DescribeWaitStatus(run.wait_status);
  }
  return std::move(run).output;
}

absl::StatusOr<Rewrite> ParseRewrite(std::string_view argument) {
  std::vector<std::string> sides = absl::StrSplit(argument, "=>");
  if (sides.size() != 2 || sides.front().empty()) {
    return InvalidArgumentErrorBuilder()
           << "'" << argument << "' is not PATTERN=>REPLACEMENT";
  }
  RE2 pattern(sides.front(), RE2::Quiet);
  std::string error = pattern.error();
  if (!pattern.ok() || !pattern.CheckRewriteString(sides.back(), &error)) {
    return InvalidArgumentErrorBuilder() << "'" << argument << "': " << error;
  }
  return Rewrite{.pattern = sides.front(), .replacement = sides.back()};
}

std::string RewriteForCrux(std::string_view module,
                           std::span<const Rewrite> rewrites) {
  std::vector<std::unique_ptr<RE2>> patterns;
  patterns.reserve(rewrites.size());
  for (const Rewrite &rewrite : rewrites) {
    patterns.push_back(std::make_unique<RE2>(rewrite.pattern));
  }
  std::string made = EachLine(module, [&](std::string &line) {
    for (size_t i = 0; i < rewrites.size(); ++i) {
      RE2::Replace(&line, *patterns[i], rewrites[i].replacement);
    }
    RewriteLine(line);
  });
  DefineWhatChecksUse(made);
  return made;
}

std::string RewriteFromLlvm23(std::string_view module) {
  return EachLine(module, RewriteLineFromLlvm23);
}

std::string ForgetLines(std::string_view module) {
  return EachLine(module, ForgetLinesOfLine);
}

std::string ForgetAccessTypes(std::string_view module) {
  static const absl::NoDestructor<RE2> kTypes(R"(, !tbaa(\.struct)? ![0-9]+)");
  std::string made(module);
  RE2::GlobalReplace(&made, *kTypes, "");
  return made;
}

absl::Status MakeCruxModule(const CruxModule &module) {
  ASSIGN_OR_RETURN(std::string prepared, Prepare(module));
  ASSIGN_OR_RETURN(std::string text,
                   OutputOf({module.dis, prepared, "-o", "-"}));
  ASSIGN_OR_RETURN(text, UseStandIns(text, module.unused_stand_ins));
  if (!module.ready) text = RewriteForCrux(text, module.rewrites);
  text = RewriteFromLlvm23(ForgetAccessTypes(ForgetLines(text)));
  ASSIGN_OR_RETURN(text, CopyByValueArguments(text));
  if (!module.ready) text = WidenNarrowIntegers(text);
  return Assemble(module, NumberNamesInOrder(text));
}

absl::StatusOr<std::string> TurnMistakeOn(const CruxModule &module,
                                          int number) {
  ASSIGN_OR_RETURN(std::string text,
                   OutputOf({module.dis, module.input, "-o", "-"}));
  text = WithMistakeOn(text, number);
  RETURN_IF_ERROR(Assemble(module, text));
  return text;
}

}  // namespace bedrock
