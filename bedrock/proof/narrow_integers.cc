// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/narrow_integers.h"

#include <cstddef>
#include <string>
#include <string_view>

#include "absl/base/no_destructor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "re2/re2.h"

namespace bedrock {
namespace {

// `line` with each narrow integer inside a struct or an array as i8. One
// outside is the type of an index, and one in a vector is as wide as it says: a
// vector's elements lie bit by bit.
std::string WidenHeld(std::string_view line) {
  static const absl::NoDestructor<RE2> kNarrow(R"(^(i[2-7])[^\w.])");
  std::string widened;
  int depth = 0;
  int vectors = 0;
  bool quoted = false;
  char before = ' ';
  while (!line.empty()) {
    char at = line.front();
    quoted = quoted != (at == '"');
    if (!quoted) {
      depth += static_cast<int>(at == '{' || at == '[');
      depth -= static_cast<int>(at == '}' || at == ']');
      // `<{ }>` is a packed struct.
      vectors += static_cast<int>(at == '<' && !line.starts_with("<{"));
      vectors -= static_cast<int>(at == '>' && before != '}');
    }
    std::string_view narrow;
    if (depth > 0 && vectors == 0 && !quoted && before == ' ' &&
        RE2::PartialMatch(line, *kNarrow, &narrow)) {
      widened += "i8";
      line.remove_prefix(narrow.size());
      before = '8';
      continue;
    }
    widened += at;
    before = at;
    line.remove_prefix(1);
  }
  return widened;
}

}  // namespace

std::string WidenNarrowIntegers(std::string_view module) {
  static const absl::NoDestructor<RE2> kLoad(
      R"((\s*)(%[\w.$-]+|%"[^"]*") = load (i[2-7])(, .*))");
  static const absl::NoDestructor<RE2> kStore(
      R"((\s*)store (i[2-7]) ([^ ,]+)(, .*))");
  static const absl::NoDestructor<RE2> kHolds(
      R"(^%.* = type |^\s+%.* = (alloca|getelementptr) )");
  size_t made = 0;
  std::string widened;
  std::string_view between;
  for (std::string_view line : absl::StrSplit(module, '\n')) {
    absl::StrAppend(&widened, between);
    between = "\n";
    std::string_view indent;
    std::string_view name;
    std::string_view type;
    std::string_view rest;
    if (RE2::FullMatch(line, *kLoad, &indent, &name, &type, &rest)) {
      ++made;
      absl::StrAppend(&widened, indent, "%wide.", made, " = load i8", rest,
                      "\n", indent, name, " = trunc i8 %wide.", made, " to ",
                      type);
    } else if (RE2::FullMatch(line, *kStore, &indent, &type, &name, &rest)) {
      ++made;
      absl::StrAppend(&widened, indent, "%wide.", made, " = zext ", type, " ",
                      name, " to i8\n", indent, "store i8 %wide.", made, rest);
    } else if (RE2::PartialMatch(line, *kHolds)) {
      absl::StrAppend(&widened, WidenHeld(line));
    } else {
      absl::StrAppend(&widened, line);
    }
  }
  return widened;
}

}  // namespace bedrock
