// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
//
// No proof: none tried, as crux-llvm has no body of std::string or of
// absl::btree_set.
#include "bedrock/machine_code/glibc_code_source.h"

#include <elf.h>
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): include-cleaner finds WEXITSTATUS here

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/environment.h"
#include "bedrock/span_of.h"
#include "bedrock/subprocess.h"
#include "bedrock/testonly/assert_ok_and_assign.h"
#include "bedrock/testonly/files.h"
#include "bedrock/whole_file.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"

namespace bedrock {
namespace {

using std::literals::string_view_literals::operator""sv;

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::absl_testing::StatusIs;
using ::testing::AllOf;
using ::testing::Eq;
using ::testing::HasSubstr;
using ::testing::Not;

constexpr std::string_view kRet = "\xc3";
constexpr std::string_view kNopAndRet = "\x90\xc3";
constexpr std::string_view kSyscall = "\x0f\x05";
constexpr std::string_view kJumpToItself = "\xeb\xfe";

// chosen: where the code is in memory, and the word with the guard's address.
constexpr uint64_t kCodeAddress = 0x2000;
constexpr uint64_t kGuardAddress = 0x5008;
// chosen: longer than an instruction, so that the two functions are two pieces.
constexpr size_t kApart = 32;

template <typename T>
void Append(std::string &to, const T &value) {
  std::string bytes(sizeof(value), '\0');
  Store(std::span<char>(bytes), value);
  to += bytes;
}

// The names, and where each begins.
constexpr std::string_view kNames =
    "\0_setjmp\0__pointer_chk_guard\0longjmp\0"sv;
uint32_t PlaceOf(std::string_view name) {
  return static_cast<uint32_t>(kNames.find(name));
}

// The parts of the library below, by their numbers in its tables.
// Sections.
constexpr uint16_t kOfSymbols = 0;
constexpr uint16_t kSymbols = 1;
constexpr uint16_t kText = 2;
constexpr uint16_t kOfNone = 3;
constexpr uint16_t kSections = 4;
// Symbols; 0 is none.
constexpr uint16_t kGuard = 1;
constexpr uint16_t kSetjmp = 2;
constexpr uint16_t kLongjmp = 3;
constexpr uint16_t kEveryName = 4;
// Relocations.
constexpr uint16_t kRelative = 0;
constexpr uint16_t kOther = 1;
constexpr uint16_t kOfGuard = 2;
constexpr uint16_t kRelocations = 3;
// Segments.
constexpr uint16_t kNote = 0;
constexpr uint16_t kReadOnly = 1;
constexpr uint16_t kCode = 2;
constexpr uint16_t kSegments = 3;

template <typename T, size_t kSize>
void AppendAll(std::string &to, const std::array<T, kSize> &values) {
  for (const T &value : values) Append(to, value);
}

// The smallest C library that has what is read. `setjmp` and `longjmp` are
// their machine code.
//
// What is read first is first, so that a file cut short lacks one thing.
std::string FakeGlibc(std::string_view setjmp, std::string_view longjmp) {
  std::array<Elf64_Shdr, kSections> sections = {};
  std::array<Elf64_Rela, kRelocations> relocations = {};
  std::array<Elf64_Sym, kEveryName> symbols = {};
  std::array<Elf64_Phdr, kSegments> segments = {};
  std::string code(setjmp);
  code.resize(kApart, '\0');
  code += longjmp;

  Elf64_Ehdr header = {};
  header.e_ident[EI_CLASS] = ELFCLASS64;
  header.e_machine = EM_X86_64;
  header.e_shoff = sizeof(header);
  header.e_shnum = kSections;
  sections.at(kOfSymbols).sh_type = SHT_RELA;
  sections.at(kOfSymbols).sh_offset = header.e_shoff + sizeof(sections);
  sections.at(kOfSymbols).sh_size = sizeof(relocations);
  sections.at(kOfSymbols).sh_link = kSymbols;
  sections.at(kSymbols).sh_type = SHT_DYNSYM;
  sections.at(kSymbols).sh_offset =
      sections.at(kOfSymbols).sh_offset + sizeof(relocations);
  sections.at(kSymbols).sh_size = sizeof(symbols);
  sections.at(kSymbols).sh_link = kText;
  sections.at(kText).sh_type = SHT_STRTAB;
  sections.at(kText).sh_offset =
      sections.at(kSymbols).sh_offset + sizeof(symbols);
  sections.at(kOfNone).sh_type = SHT_RELA;
  sections.at(kOfNone).sh_link = kText;
  header.e_phoff = sections.at(kText).sh_offset + kNames.size();
  header.e_phnum = kSegments;

  symbols.at(kGuard).st_name = PlaceOf("__pointer_chk_guard");
  symbols.at(kSetjmp).st_name = PlaceOf("_setjmp");
  symbols.at(kSetjmp).st_value = kCodeAddress;
  symbols.at(kLongjmp).st_name = PlaceOf("longjmp");
  symbols.at(kLongjmp).st_value = kCodeAddress + kApart;
  relocations.at(kRelative).r_info =
      ELF64_R_INFO(uint64_t{kGuard}, R_X86_64_RELATIVE);
  relocations.at(kOther).r_info =
      ELF64_R_INFO(uint64_t{kSetjmp}, R_X86_64_GLOB_DAT);
  relocations.at(kOfGuard).r_info =
      ELF64_R_INFO(uint64_t{kGuard}, R_X86_64_GLOB_DAT);
  relocations.at(kOfGuard).r_offset = kGuardAddress;

  segments.at(kNote).p_type = PT_NOTE;
  segments.at(kReadOnly).p_type = PT_LOAD;
  segments.at(kReadOnly).p_flags = PF_R;
  segments.at(kCode).p_type = PT_LOAD;
  segments.at(kCode).p_flags = PF_R | PF_X;
  segments.at(kCode).p_offset = header.e_phoff + sizeof(segments);
  segments.at(kCode).p_vaddr = kCodeAddress;
  segments.at(kCode).p_filesz = code.size();

  std::string elf;
  Append(elf, header);
  AppendAll(elf, sections);
  AppendAll(elf, relocations);
  AppendAll(elf, symbols);
  absl::StrAppend(&elf, kNames);
  AppendAll(elf, segments);
  return absl::StrCat(elf, code);
}

TEST(GlibcCodeSourceTest, HasTheCodeThatRuns) {
  EXPECT_THAT(
      GlibcCodeSource(FakeGlibc(kNopAndRet, kRet)),
      IsOkAndHolds(AllOf(
          HasSubstr("constexpr auto kPiece0 = std::to_array<uint8_t>({\n"
                    "    0x90, 0xc3,"),
          HasSubstr("constexpr auto kPiece1 = std::to_array<uint8_t>({\n"
                    "    0xc3,\n});"),
          HasSubstr("{.offset = 0x2000, .bytes = kPiece0},\n"
                    "    {.offset = 0x2020, .bytes = kPiece1},"),
          HasSubstr(".setjmp = 0x2000"), HasSubstr(".longjmp = 0x2020"),
          HasSubstr(".guard_address = 0x5008"))));
}

TEST(GlibcCodeSourceTest, AFileCutShortIsAnError) {
  std::string elf = FakeGlibc(kRet, kRet);
  for (size_t size = 0; size < elf.size(); ++size) {
    EXPECT_THAT(GlibcCodeSource(elf.substr(0, size)), Not(IsOk())) << size;
  }
}

TEST(GlibcCodeSourceTest, AnotherMachineIsAnError) {
  Elf64_Ehdr header = {};
  header.e_ident[EI_CLASS] = ELFCLASS64;
  header.e_machine = EM_AARCH64;
  std::string elf;
  Append(elf, header);
  EXPECT_THAT(GlibcCodeSource(elf),
              StatusIs(absl::StatusCode::kInvalidArgument));
  header.e_ident[EI_CLASS] = ELFCLASS32;
  elf.clear();
  Append(elf, header);
  EXPECT_THAT(GlibcCodeSource(elf),
              StatusIs(absl::StatusCode::kInvalidArgument));
}

TEST(GlibcCodeSourceTest, WhatTheModelCannotRunIsAnError) {
  EXPECT_THAT(
      GlibcCodeSource(FakeGlibc(kSyscall, kRet)),
      StatusIs(absl::StatusCode::kUnimplemented, HasSubstr("in setjmp")));
  EXPECT_THAT(
      GlibcCodeSource(FakeGlibc(kRet, kJumpToItself)),
      StatusIs(absl::StatusCode::kUnimplemented, HasSubstr("in longjmp")));
}

absl::StatusOr<ProgramRun> RunMain(const std::vector<std::string> &args) {
  absl::flat_hash_map<std::string, std::string> environment;
  ASSIGN_OR_RETURN(environment, ReadEnvironment());
  std::vector<std::string> argv = {environment["GLIBC_CODE_MAIN"]};
  argv.insert(argv.end(), args.begin(), args.end());
  return RunProgram(argv.front(), argv, Capture::kOutput);
}

TEST(GlibcCodeMainTest, WritesTheSource) {
  ASSERT_OK_AND_ASSIGN(std::string directory,
                       MakeTempDirectory(testing::TempDir(), "glibc_code"));
  std::string library = absl::StrCat(directory, "/libc.so.6");
  std::string output = absl::StrCat(directory, "/output.cc");
  std::string elf = FakeGlibc(kRet, kRet);
  ASSERT_THAT(WriteStringToFile(library, elf), IsOk());
  ASSERT_OK_AND_ASSIGN(ProgramRun run, RunMain({library, output}));
  EXPECT_THAT(WEXITSTATUS(run.wait_status), Eq(0)) << run.output;
  ASSERT_OK_AND_ASSIGN(std::string source, GlibcCodeSource(elf));
  EXPECT_THAT(ReadFileToString(output), IsOkAndHolds(Eq(source)));
}

TEST(GlibcCodeMainTest, SaysWhatIsWrong) {
  ASSERT_OK_AND_ASSIGN(ProgramRun run, RunMain({"/nonexistent", "/none"}));
  EXPECT_THAT(WEXITSTATUS(run.wait_status), Eq(1));
  EXPECT_THAT(run.output, HasSubstr("/nonexistent: NOT_FOUND"));
  ASSERT_OK_AND_ASSIGN(run, RunMain({}));
  EXPECT_THAT(WEXITSTATUS(run.wait_status), Eq(2));
  EXPECT_THAT(run.output, HasSubstr("usage: glibc_code_main"));
  ASSERT_OK_AND_ASSIGN(run, RunMain({"/proc/self/exe", "/none"}));
  EXPECT_THAT(WEXITSTATUS(run.wait_status), Eq(1));
}

}  // namespace
}  // namespace bedrock
