// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Writes a C file of random functions that hand out addresses in a struct,
// between calls, on ways and in loops (random_functions.h):
//
//   random_functions_main COUNT FILE
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <random>
#include <span>
#include <string>
#include <string_view>

#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/substitute.h"
#include "bedrock/span_of.h"
#include "bedrock/whole_file.h"
#include "tools/sink_addresses/testonly/random_functions.h"

namespace bedrock {
namespace {

class Writer {
 public:
  explicit Writer(std::mt19937_64 &random) : random_(random) {}

  std::string Function(int number) {
    text_.clear();
    absl::StrAppend(&text_, "void F", number,
                    "(Part *_Nonnull p, uint64_t n) {\n"
                    "Part *q = p->next;\n");
    Statements(kDeepest);
    absl::StrAppend(&text_, "q->places[0] ^= n;\n}\n");
    return text_;
  }

 private:
  // chosen: a loop in a loop in a loop.
  static constexpr int kDeepest = 3;
  // chosen: so that most addresses have the same base.
  static constexpr uint64_t kBases = 4;
  // chosen: enough for a call between two others.
  static constexpr uint64_t kMostStatements = 5;

  enum class Kind {
    kUse,
    kUseAgain,
    kKeep,
    kAdd,
    kUseOneOfTwo,
    kWays,
    kLoop,
    kEnd,
  };

  // From 0 to `end` - 1. The same on every machine, unlike a distribution.
  uint64_t Any(uint64_t end) { return random_() % end; }

  std::string_view Base() { return Any(kBases) == 0 ? "q" : "p"; }
  std::string Address() {
    return absl::StrCat("&", Base(), "->places[", Any(kPlaces), "]");
  }
  // A condition.
  std::string Bit() {
    constexpr uint64_t kBits = 64;
    return absl::StrCat("((n >> ", Any(kBits), ") & 1) != 0");
  }

  // NOLINTBEGIN(misc-no-recursion): `depth` is how deep it may still go.
  void Statements(int depth) {
    uint64_t count = 2 + Any(kMostStatements - 1);
    for (; count > 0; --count) Statement(depth);
  }

  void Statement(int depth) {
    Kind kind = static_cast<Kind>(
        Any(static_cast<uint64_t>(depth == 0 ? Kind::kWays : Kind::kEnd)));
    if (kind == Kind::kUse || kind == Kind::kUseAgain) {
      absl::StrAppend(&text_, "Use(", Address(), ");\n");
    } else if (kind == Kind::kKeep) {
      absl::StrAppend(&text_, Base(), "->kept = ", Address(), ";\n");
    } else if (kind == Kind::kAdd) {
      absl::StrAppend(&text_, "*(", Address(), ") += n;\n");
    } else if (kind == Kind::kUseOneOfTwo) {
      absl::StrAppend(&text_, "Use(", Bit(), " ? ", Address(), " : ", Address(),
                      ");\n");
    } else if (kind == Kind::kWays) {
      Ways(depth);
    } else {
      Loop(depth);
    }
  }

  void Ways(int depth) {
    absl::StrAppend(&text_, "if (", Bit(), ") {\n");
    Statements(depth - 1);
    absl::StrAppend(&text_, "} else {\n");
    Statement(depth - 1);
    absl::StrAppend(&text_, "}\n");
  }

  // Over some places, which an address of its own steps through.
  void Loop(int depth) {
    std::string_view base = Base();
    absl::StrAppend(
        &text_,
        absl::Substitute(
            "for (uint64_t &at$1 : std::span($0->places).first(n & 3)) {\n"
            "at$1 ^= n;\n",
            base, depth));
    Statements(depth - 1);
    absl::StrAppend(&text_, "}\n");
  }
  // NOLINTEND(misc-no-recursion)

  std::mt19937_64 &random_;
  std::string text_;
};

absl::Status Write(int count, std::string_view path) {
  // The same in each build on purpose, and nothing secret comes of it.
  // NOLINTNEXTLINE(bugprone-random-generator-seed,cert-msc32-c,cert-msc51-cpp)
  std::mt19937_64 random;
  Writer writer(random);
  std::string text =
      "#include <span>\n"
      "#include \"tools/sink_addresses/testonly/random_functions.h\"\n"
      "namespace bedrock {\nnamespace {\n";
  std::string cases;
  for (int number = 0; number < count; ++number) {
    absl::StrAppend(&text, writer.Function(number));
    absl::StrAppend(&cases, "case ", number, ": F", number,
                    "(part, n); return true;\n");
  }
  absl::StrAppend(&text,
                  "}\nbool CALL(int number, Part *_Nonnull part, uint64_t n)"
                  " {\nswitch (number) {\n",
                  cases, "default: return false;\n}\n}\n}\n");
  return WriteStringToFile(path, text);
}

}  // namespace
}  // namespace bedrock

// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> words =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  int count = 0;
  constexpr size_t kWords = 3;
  if (words.size() != kWords || !absl::SimpleAtoi(words[1], &count)) {
    absl::FPrintF(stderr, "usage: random_functions_main COUNT FILE\n");
    return 2;
  }
  absl::Status written = bedrock::Write(count, words[2]);
  if (written.ok()) return 0;
  absl::FPrintF(stderr, "%s\n", written.ToString());
  return 1;
}
