// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/machine_code/glibc_code_source.h"

#include <elf.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/jump_scene.h"
#include "bedrock/machine_code/x86_64.h"
#include "bedrock/span_of.h"
#include "bedrock/status.h"

namespace bedrock {
namespace {

// The most bytes that an instruction has (AMD64 Architecture Programmer's
// Manual, volume 3, 1.1).
constexpr uint64_t kLongest = 15;
// chosen: the bytes on a line, in 80 columns.
constexpr uint64_t kColumns = 8;

constexpr std::string_view kSource =
    R"(// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Written by glibc_code_main.
#include <array>
#include <cstdint>

#include "bedrock/machine_code/glibc_code.h"
#include "bedrock/machine_code/x86_64.h"

namespace bedrock {
namespace {

%s
constexpr std::array<Code, %d> kCode = {{
%s}};

constexpr GlibcCode kGlibc = {.code = kCode,
                              .setjmp = %#x,
                              .longjmp = %#x,
                              .getcontext = %#x,
                              .makecontext = %#x,
                              .setcontext = %#x,
                              .guard_address = %#x};

}  // namespace

const GlibcCode &LinkedGlibc() { return kGlibc; }

}  // namespace bedrock
)";

// What `elf` has from `offset` on.
std::string_view From(std::string_view elf, uint64_t offset) {
  return elf.substr(std::min<uint64_t>(offset, elf.size()));
}

// The structure T at `offset`.
template <typename T>
absl::StatusOr<T> At(std::string_view elf, uint64_t offset) {
  std::string_view rest = From(elf, offset);
  if (rest.size() < sizeof(T)) {
    return DataLossErrorBuilder() << "an ELF file cut short";
  }
  return Load<T>(std::span<const char>(rest));
}

// The NUL-terminated text at `offset`.
std::string_view TextAt(std::string_view elf, uint64_t offset) {
  std::string_view rest = From(elf, offset);
  return rest.substr(0, rest.find('\0'));
}

// What nothing writes to: its place in memory, and its bytes.
struct Segment {
  uint64_t place = 0;
  std::string_view bytes;
};

struct Found {
  GlibcCode glibc = {};
  std::vector<Segment> segments;
};

absl::StatusOr<Elf64_Shdr> SectionAt(std::string_view elf,
                                     const Elf64_Ehdr &header, uint64_t index) {
  return At<Elf64_Shdr>(elf, header.e_shoff + (index * sizeof(Elf64_Shdr)));
}

// A table of symbols, and the table of their names.
struct Symbols {
  Elf64_Shdr table;
  Elf64_Shdr names;
};

struct Symbol {
  std::string_view name;
  uint64_t place = 0;
};

absl::StatusOr<Symbol> SymbolAt(std::string_view elf, const Symbols &symbols,
                                uint64_t index) {
  ASSIGN_OR_RETURN(Elf64_Sym symbol,
                   At<Elf64_Sym>(elf, symbols.table.sh_offset +
                                          (index * sizeof(Elf64_Sym))));
  return Symbol{.name = TextAt(elf, symbols.names.sh_offset + symbol.st_name),
                .place = symbol.st_value};
}

struct Function {
  std::string_view name;
  uint64_t GlibcCode::*absl_nonnull place;
};
constexpr std::array<Function, 5> kFunctions = {{
    {.name = "_setjmp", .place = &GlibcCode::setjmp},
    {.name = "longjmp", .place = &GlibcCode::longjmp},
    {.name = "getcontext", .place = &GlibcCode::getcontext},
    {.name = "makecontext", .place = &GlibcCode::makecontext},
    {.name = "setcontext", .place = &GlibcCode::setcontext},
}};

absl::Status ReadFunctions(std::string_view elf, const Symbols &symbols,
                           Found &found) {
  uint64_t count = symbols.table.sh_size / sizeof(Elf64_Sym);
  for (uint64_t i = 0; i < count; ++i) {
    ASSIGN_OR_RETURN(Symbol symbol, SymbolAt(elf, symbols, i));
    for (const Function &function : kFunctions) {
      if (symbol.name == function.name) {
        found.glibc.*function.place = symbol.place;
      }
    }
  }
  return absl::OkStatus();
}

// `relocations` are of `symbols`.
absl::Status ReadGuardAddress(std::string_view elf,
                              const Elf64_Shdr &relocations,
                              const Symbols &symbols, Found &found) {
  uint64_t count = relocations.sh_size / sizeof(Elf64_Rela);
  for (uint64_t i = 0; i < count; ++i) {
    ASSIGN_OR_RETURN(
        Elf64_Rela relocation,
        At<Elf64_Rela>(elf, relocations.sh_offset + (i * sizeof(Elf64_Rela))));
    if (ELF64_R_TYPE(relocation.r_info) != R_X86_64_GLOB_DAT) continue;
    ASSIGN_OR_RETURN(Symbol symbol,
                     SymbolAt(elf, symbols, ELF64_R_SYM(relocation.r_info)));
    if (symbol.name == "__pointer_chk_guard") {
      found.glibc.guard_address = relocation.r_offset;
    }
  }
  return absl::OkStatus();
}

absl::Status ReadSection(std::string_view elf, const Elf64_Ehdr &header,
                         const Elf64_Shdr &section, Found &found) {
  if (section.sh_type != SHT_DYNSYM && section.sh_type != SHT_RELA) {
    return absl::OkStatus();
  }
  // Of symbols it is the table of names, of relocations that of symbols.
  ASSIGN_OR_RETURN(Elf64_Shdr linked, SectionAt(elf, header, section.sh_link));
  if (section.sh_type == SHT_DYNSYM) {
    return ReadFunctions(elf, {.table = section, .names = linked}, found);
  }
  if (linked.sh_type != SHT_DYNSYM) return absl::OkStatus();
  ASSIGN_OR_RETURN(Elf64_Shdr names, SectionAt(elf, header, linked.sh_link));
  return ReadGuardAddress(elf, section, {.table = linked, .names = names},
                          found);
}

absl::StatusOr<Found> Find(std::string_view elf) {
  ASSIGN_OR_RETURN(Elf64_Ehdr header, At<Elf64_Ehdr>(elf, 0));
  if (header.e_ident[EI_CLASS] != ELFCLASS64 || header.e_machine != EM_X86_64) {
    return InvalidArgumentErrorBuilder() << "not a program for x86-64";
  }
  Found found;
  for (uint64_t i = 0; i < header.e_shnum; ++i) {
    ASSIGN_OR_RETURN(Elf64_Shdr section, SectionAt(elf, header, i));
    RETURN_IF_ERROR(ReadSection(elf, header, section, found));
  }
  for (const Function &function : kFunctions) {
    if (found.glibc.*function.place == 0) {
      return NotFoundErrorBuilder() << "no " << function.name;
    }
  }
  for (uint64_t i = 0; i < header.e_phnum; ++i) {
    ASSIGN_OR_RETURN(
        Elf64_Phdr segment,
        At<Elf64_Phdr>(elf, header.e_phoff + (i * sizeof(Elf64_Phdr))));
    if (segment.p_type != PT_LOAD || (segment.p_flags & PF_W) != 0) continue;
    found.segments.push_back(
        {.place = segment.p_vaddr,
         .bytes = From(elf, segment.p_offset).substr(0, segment.p_filesz)});
  }
  return found;
}

// Runs `cpu` until the code is left, and adds the places of the instructions,
// and of what they read of the program, to `places`.
absl::Status AddPlaces(const Program &program, std::span<const Region> regions,
                       Cpu &cpu, absl::btree_set<uint64_t> &places) {
  Outcome outcome = Outcome::kDone;
  for (size_t i = 0; i < kMostSteps && outcome == Outcome::kDone; ++i) {
    uint64_t place = cpu.rip - program.base;
    outcome = Step(program, regions, cpu);
    // If it never was there, the file lacks what it says that it has.
    if (outcome == Outcome::kLeft && i > 0) return absl::OkStatus();
    places.insert(place);
    if (cpu.constant != 0) places.insert(cpu.constant - program.base);
  }
  return UnimplementedErrorBuilder()
         << "the model stops with outcome " << static_cast<int>(outcome)
         << ", at " << cpu.rip - program.base;
}

// The places of what the functions run and read.
absl::StatusOr<absl::btree_set<uint64_t>> PlacesRun(const Found &found) {
  std::vector<Code> code;
  code.reserve(found.segments.size());
  for (const Segment &segment : found.segments) {
    code.push_back({.offset = segment.place, .bytes = BlobOf(segment.bytes)});
  }
  const GlibcCode &glibc = found.glibc;
  Addresses at = kSomeAddresses;
  Memory memory;
  SetUpThread(at, memory);
  std::array<Region, kRegions> regions = memory.At(at, glibc);
  Program program = {.base = at.program, .code = code};
  absl::btree_set<uint64_t> places;
  Cpu cpu;
  cpu.fs_base = at.thread;
  auto call = [&](uint64_t function, uint64_t stack) {
    cpu.rip = at.program + function;
    cpu.At(Register::kRdi) = at.buffer;
    cpu.At(Register::kRsp) = StackPointerIn(stack);
    return AddPlaces(program, regions, cpu, places);
  };
  RETURN_IF_ERROR(call(glibc.setjmp, at.here)) << "in setjmp";
  RETURN_IF_ERROR(call(glibc.longjmp, at.there)) << "in longjmp";
  RETURN_IF_ERROR(call(glibc.getcontext, at.here)) << "in getcontext";
  SetUpContext(at, sizeof(Stack), /*link=*/0, memory);
  SetUpMakecontext(at, /*function=*/0, /*argument=*/0, cpu);
  RETURN_IF_ERROR(call(glibc.makecontext, at.here)) << "in makecontext";
  RETURN_IF_ERROR(call(glibc.setcontext, at.here)) << "in setcontext";
  return places;
}

// What `segments` have from `place` on.
std::string_view BytesAt(std::span<const Segment> segments, uint64_t place) {
  for (const Segment &segment : segments) {
    uint64_t at = place - segment.place;
    if (at < segment.bytes.size()) return segment.bytes.substr(at);
  }
  return {};
}

// The bytes from each place to where the longest instruction there would end,
// as one Code for each run of it.
std::string Written(const Found &found,
                    const absl::btree_set<uint64_t> &places) {
  std::string pieces;
  std::string list;
  uint64_t end = 0;
  size_t count = 0;
  for (uint64_t place : places) {
    if (place > end) {
      if (count > 0) absl::StrAppend(&pieces, "\n});\n");
      absl::StrAppend(&pieces, "constexpr auto kPiece", count,
                      " = std::to_array<uint8_t>({");
      absl::StrAppendFormat(&list, "    {.offset = %#x, .bytes = kPiece%d},\n",
                            place, count);
      ++count;
      end = place;
    }
    std::string_view bytes = BytesAt(found.segments, end);
    for (; end < place + kLongest && !bytes.empty(); ++end) {
      absl::StrAppendFormat(&pieces, "%s0x%02x,",
                            end % kColumns == 0 ? "\n    " : " ",
                            static_cast<uint8_t>(bytes.front()));
      bytes.remove_prefix(1);
    }
  }
  absl::StrAppend(&pieces, "\n});\n");
  const GlibcCode &glibc = found.glibc;
  return absl::StrFormat(kSource, pieces, count, list, glibc.setjmp,
                         glibc.longjmp, glibc.getcontext, glibc.makecontext,
                         glibc.setcontext, glibc.guard_address);
}

}  // namespace

absl::StatusOr<std::string> GlibcCodeSource(std::string_view elf) {
  ASSIGN_OR_RETURN(Found found, Find(elf));
  ASSIGN_OR_RETURN(absl::btree_set<uint64_t> places, PlacesRun(found));
  return Written(found, places);
}

}  // namespace bedrock
