// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/test_cases.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/functional/function_ref.h"
#include "absl/strings/ascii.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/types/span.h"
#include "re2/re2.h"
#include "tools/style/cxx_text.h"

namespace groundrules {
namespace {

using Tokens = absl::Span<const std::string>;

bool Opens(std::string_view token) {
  return token == "(" || token == "[" || token == "{";
}

bool Closes(std::string_view token) {
  return token == ")" || token == "]" || token == "}";
}

bool IsWord(std::string_view token) {
  return absl::ascii_isalpha(static_cast<unsigned char>(token.front())) ||
         token.front() == '_';
}

bool IsCapital(std::string_view token) {
  return absl::ascii_isupper(static_cast<unsigned char>(token.front()));
}

bool IsCheck(std::string_view token) {
  return token.starts_with("EXPECT_") || token.starts_with("ASSERT_");
}

// The tokens of `code`, whose comments and literals are blank. `text` is the
// same but for its literals, each of which is a token too.
std::vector<std::string> TokensOf(std::string_view code,
                                  std::string_view text) {
  static const absl::NoDestructor<RE2> kToken(
      R"(([A-Za-z_]\w*|\d(?:[\w.]|'\w)*|::|->|\+\+|--|[=!<>]=|&&|\|\||\S))");
  std::vector<std::string> tokens;
  size_t read = 0;
  auto add_literal_before = [&](size_t at) {
    std::string_view between =
        absl::StripAsciiWhitespace(text.substr(read, at - read));
    if (!between.empty()) tokens.emplace_back(between);
  };
  std::string_view rest = code;
  std::string_view token;
  while (RE2::FindAndConsume(&rest, *kToken, &token)) {
    size_t end = code.size() - rest.size();
    add_literal_before(end - token.size());
    tokens.emplace_back(token);
    read = end;
  }
  add_literal_before(code.size());
  return tokens;
}

// Whether the token at `at` is a literal or the name of a constant.
bool IsValue(Tokens tokens, size_t at) {
  static const absl::NoDestructor<RE2> kConstant(
      R"(k[A-Z]\w*|[A-Z][A-Z0-9_]+|true|false)");
  static const absl::NoDestructor<RE2> kNumberOrText(R"re((?s)\d.*|.*["'])re");
  const std::string &token = tokens[at];
  if (RE2::FullMatch(token, *kNumberOrText)) return true;
  bool is_called = at + 1 < tokens.size() && tokens[at + 1] == "(";
  return !is_called && RE2::FullMatch(token, *kConstant);
}

// How many of `tokens`, which start with the name of a check, are before what
// it expects: the end of its first argument.
size_t BeforeTheExpected(Tokens tokens) {
  int depth = 0;
  for (size_t at = 0; at < tokens.size(); ++at) {
    if (Opens(tokens[at])) ++depth;
    if (Closes(tokens[at]) && --depth == 0) return at;
    if (tokens[at] == "," && depth == 1) return at;
  }
  return tokens.size();
}

// The offset behind the bracket that closes the first one of `tokens`.
size_t BehindTheCall(Tokens tokens) {
  int depth = 0;
  for (size_t at = 0; at < tokens.size(); ++at) {
    if (Opens(tokens[at])) ++depth;
    if (Closes(tokens[at]) && --depth == 0) return at + 1;
  }
  return tokens.size();
}

// Whether `token` is a function that finds its second argument in its first.
bool IsSearch(std::string_view token) {
  return token == "StrContains" || token == "StartsWith" || token == "EndsWith";
}

// `tokens` with every value blanked but those that a check expects.
std::string WithoutValues(Tokens tokens) {
  std::vector<std::string_view> kept;
  size_t expected_from = 0;
  size_t expected_to = 0;
  for (size_t at = 0; at < tokens.size(); ++at) {
    if (at >= expected_to && IsCheck(tokens[at])) {
      expected_from = at + BeforeTheExpected(tokens.subspan(at));
      expected_to = at + BehindTheCall(tokens.subspan(at));
    }
    // `EXPECT_TRUE(StrContains(a, "b"))` expects the text.
    if (at < expected_from && IsSearch(tokens[at])) {
      expected_from = at + BeforeTheExpected(tokens.subspan(at));
    }
    bool is_expected = expected_from <= at && at < expected_to;
    kept.push_back(!is_expected && IsValue(tokens, at)
                       ? std::string_view("value")
                       : std::string_view(tokens[at]));
  }
  return absl::StrJoin(kept, "\n");
}

// The statements of a body, each with its `;` or its last `}`.
std::vector<Tokens> StatementsOf(Tokens body) {
  std::vector<Tokens> statements;
  int depth = 0;
  size_t begin = 0;
  for (size_t at = 0; at < body.size(); ++at) {
    if (Opens(body[at])) ++depth;
    if (Closes(body[at])) --depth;
    if (depth == 0 && (body[at] == ";" || body[at] == "}")) {
      statements.push_back(body.subspan(begin, at + 1 - begin));
      begin = at + 1;
    }
  }
  // What no `;` ends, such as a macro's call.
  if (begin < body.size()) statements.push_back(body.subspan(begin));
  return statements;
}

// Whether `statement` expects something of what it only reads.
bool IsExpectationOfARead(Tokens statement) {
  if (!statement.front().starts_with("EXPECT_")) return false;
  // `a.Close()` acts wherever it is. A matcher has no object before it.
  for (size_t at = 1; at + 1 < statement.size(); ++at) {
    if ((statement[at - 1] == "." || statement[at - 1] == "->") &&
        statement[at + 1] == "(" && IsCapital(statement[at])) {
      return false;
    }
  }
  // Behind the name of the check and its bracket.
  Tokens read = statement.first(BeforeTheExpected(statement)).subspan(2);
  if (absl::c_any_of(read, [](std::string_view token) {
        return token == "=" || token == "++" || token == "--" || token == "{";
      })) {
    return false;
  }
  for (size_t at = 1; at + 1 < read.size(); ++at) {
    if (read[at] != "(" || !IsWord(read[at - 1])) continue;
    bool has_an_argument = read[at + 1] != ")";
    // An accessor is named like a variable: `size()`, and not `Close()`.
    if (has_an_argument || IsCapital(read[at - 1])) return false;
  }
  return true;
}

// What a case does before the checks that it ends in, or nullopt if a check may
// do something itself, or if there is nothing or no check.
std::optional<std::string> DoneBeforeTheChecks(const TestCase &test) {
  std::vector<Tokens> statements = StatementsOf(test.tokens);
  auto first_check = absl::c_find_if(statements, [](Tokens statement) {
    return statement.front().starts_with("EXPECT_");
  });
  auto before = static_cast<size_t>(first_check - statements.begin());
  absl::Span<const Tokens> all = statements;
  if (before == 0 || before == all.size() ||
      !absl::c_all_of(all.subspan(before), IsExpectationOfARead)) {
    return std::nullopt;
  }
  std::string done;
  for (Tokens statement : all.first(before)) {
    absl::StrAppend(&done, absl::StrJoin(statement, "\n"), "\n");
  }
  return done;
}

// Each case of `cases` with the first one that has its fixture and its key.
// One without a key, or with the body of an earlier one, is like none.
std::vector<AlikeCases> AlikeBy(
    const std::vector<TestCase> &cases,
    absl::FunctionRef<std::optional<std::string>(const TestCase &)> key_of) {
  absl::btree_map<std::pair<std::string, std::string>, const TestCase *> firsts;
  absl::btree_set<std::pair<std::string, std::vector<std::string>>> bodies;
  std::vector<AlikeCases> alike;
  for (const TestCase &test : cases) {
    if (!bodies.emplace(test.fixture, test.tokens).second) continue;
    std::optional<std::string> key = key_of(test);
    if (!key.has_value()) continue;
    auto [first, is_new] =
        firsts.try_emplace({test.fixture, *std::move(key)}, &test);
    if (!is_new) alike.push_back({.first = *first->second, .second = test});
  }
  return alike;
}

// What the brackets that open `tokens` first hold, split at its commas.
std::vector<Tokens> ItemsOf(Tokens tokens) {
  std::vector<Tokens> items;
  int depth = 0;
  size_t begin = 0;
  for (size_t at = 0; at < tokens.size(); ++at) {
    if (Opens(tokens[at]) && depth++ == 0) begin = at + 1;
    bool ends = Closes(tokens[at]) && --depth == 0;
    if (!ends && (tokens[at] != "," || depth != 1)) continue;
    if (at > begin) items.push_back(tokens.subspan(begin, at - begin));
    if (ends) break;
    begin = at + 1;
  }
  return items;
}

// The offset of the first `token` in `tokens`, or their size.
size_t FirstOf(Tokens tokens, std::string_view token) {
  return static_cast<size_t>(absl::c_find(tokens, token) - tokens.begin());
}

// The rows of the braces that open the first time in `tokens`, if that is
// before the statement ends. `is_array` if what they set is a std::array.
std::optional<int> BracedRows(Tokens tokens, bool is_array = false) {
  size_t open = FirstOf(tokens, "{");
  if (open == tokens.size() || FirstOf(tokens, ";") < open) return std::nullopt;
  std::vector<Tokens> items = ItemsOf(tokens.subspan(open));
  // std::array<T, N> has a second pair around all of them.
  if (items.size() == 1 && items.front().front() == "{" &&
      (is_array || FirstOf(tokens.first(open), "array") < open)) {
    items = ItemsOf(items.front());
  }
  return static_cast<int>(items.size());
}

// Whether the statement that declares `file[at]` names std::array before it.
bool IsDeclaredArray(Tokens file, size_t at) {
  for (size_t back = at; back > 0; --back) {
    std::string_view token = file[back - 1];
    if (token == ";" || token == "{" || token == "}") break;
    if (token == "array") return true;
  }
  return false;
}

// The rows that `rest`, which follows a name, gives it: braces that it is set
// to, or those that it returns if it is a function without arguments.
std::optional<int> RowsDeclared(Tokens rest, bool is_array) {
  if (rest.front() == "(") {
    // The three tokens `(`, `)` and `{` of such a function.
    constexpr size_t kHead = 3;
    if (absl::StrJoin(rest.first(std::min(rest.size(), kHead)), "") != "(){") {
      return std::nullopt;
    }
    return BracedRows(rest.subspan(FirstOf(rest, "return")));
  }
  if (rest.front() != "=" && rest.front() != "[" && rest.front() != "{") {
    return std::nullopt;
  }
  return BracedRows(rest, is_array);
}

// The rows of the table `name` in `file`.
std::optional<int> RowsOfTable(Tokens file, std::string_view name) {
  for (size_t at = 0; at + 1 < file.size(); ++at) {
    if (file[at] != name) continue;
    std::optional<int> rows =
        RowsDeclared(file.subspan(at + 1), IsDeclaredArray(file, at));
    if (rows.has_value()) return rows;
  }
  return std::nullopt;
}

// The rows of what `ValuesIn` is given in `call`, from its bracket on.
std::optional<int> RowsOfRange(Tokens call, Tokens file) {
  // The table is there, whatever commas its type has.
  if (FirstOf(call, "{") < call.size()) return BracedRows(call);
  std::vector<Tokens> arguments = ItemsOf(call);
  if (arguments.size() != 1) return std::nullopt;
  Tokens table = arguments.front();
  // A name, or a call without arguments.
  if (table.size() > 1 && absl::StrJoin(table.subspan(1), "") != "()") {
    return std::nullopt;
  }
  return RowsOfTable(file, table.front());
}

// The values that `generator` gives if it is Values() or Bool().
std::optional<int> ListedRows(Tokens generator) {
  size_t open = FirstOf(generator, "(");
  if (open == 0 || open == generator.size()) return std::nullopt;
  std::string_view kind = generator[open - 1];
  if (kind == "Bool") {
    constexpr int kBoth = 2;
    return kBoth;
  }
  if (kind != "Values") return std::nullopt;
  return static_cast<int>(ItemsOf(generator.subspan(open)).size());
}

// The values that `generator`, such as `testing::Values(1, 2)`, gives.
std::optional<int> RowsOf(Tokens generator, Tokens file) {
  size_t open = FirstOf(generator, "(");
  // `ValuesIn<Row>(...)` names its type.
  if (FirstOf(generator.first(open), "ValuesIn") < open) {
    return RowsOfRange(generator.subspan(open), file);
  }
  if (open == 0 || open == generator.size() ||
      generator[open - 1] != "Combine") {
    return ListedRows(generator);
  }
  int product = 1;
  for (Tokens argument : ItemsOf(generator.subspan(open))) {
    std::optional<int> rows = ListedRows(argument);
    if (!rows.has_value()) return std::nullopt;
    product *= *rows;
  }
  return product;
}

}  // namespace

std::vector<Instantiation> ReadInstantiations(std::string_view text) {
  std::vector<std::string> tokens =
      TokensOf(dcfs::CodeText(text), dcfs::WithoutComments(text));
  Tokens file = tokens;
  std::vector<Instantiation> instantiations;
  for (size_t at = 0; at < file.size(); ++at) {
    if (file[at] != "INSTANTIATE_TEST_SUITE_P") continue;
    std::vector<Tokens> arguments = ItemsOf(file.subspan(at + 1));
    // The prefix, the suite, what gives the values and what names them.
    constexpr size_t kValues = 2;
    if (arguments.size() <= kValues || arguments[0].size() != 1 ||
        arguments[1].size() != 1) {
      continue;
    }
    instantiations.push_back({.prefix = arguments[0].front(),
                              .suite = arguments[1].front(),
                              .rows = RowsOf(arguments[kValues], file)});
  }
  return instantiations;
}

std::vector<TestCase> ReadTestCases(std::string_view text) {
  static const absl::NoDestructor<RE2> kCase(
      R"((?m)^(TEST|TEST_F|TEST_P|TYPED_TEST)\(\s*(\w+)\s*,\s*(\w+)\s*\)\s*(\{))");
  std::string code = dcfs::CodeText(text);
  std::string literals = dcfs::WithoutComments(text);
  std::vector<TestCase> cases;
  std::string_view rest = code;
  std::string_view macro;
  std::string_view suite;
  std::string_view name;
  std::string_view brace;
  while (RE2::FindAndConsume(&rest, *kCase, &macro, &suite, &name, &brace)) {
    size_t open = code.size() - rest.size() - 1;
    size_t start = static_cast<size_t>(macro.data() - code.data());
    size_t close =
        dcfs::ClosingOffset(code, open, '{', '}').value_or(code.size());
    size_t size = close - open - 1;
    cases.push_back(
        {.suite = std::string(suite),
         .name = std::string(name),
         .line = static_cast<int>(absl::c_count(
                     std::string_view(code).substr(0, start), '\n')) +
                 1,
         .fixture = macro == "TEST" ? std::string(macro)
                                    : absl::StrCat(macro, " ", suite),
         .tokens =
             TokensOf(std::string_view(code).substr(open + 1, size),
                      std::string_view(literals).substr(open + 1, size))});
  }
  return cases;
}

std::vector<AlikeCases> DuplicateCases(const std::vector<TestCase> &cases) {
  absl::btree_map<std::pair<std::string, std::vector<std::string>>,
                  const TestCase *>
      firsts;
  std::vector<AlikeCases> alike;
  for (const TestCase &test : cases) {
    auto [first, is_new] =
        firsts.try_emplace({test.fixture, test.tokens}, &test);
    if (!is_new) alike.push_back({.first = *first->second, .second = test});
  }
  return alike;
}

std::vector<AlikeCases> VariantCases(const std::vector<TestCase> &cases) {
  return AlikeBy(cases, [](const TestCase &test) {
    return std::optional<std::string>(WithoutValues(test.tokens));
  });
}

std::vector<AlikeCases> NeighbourCases(const std::vector<TestCase> &cases) {
  return AlikeBy(cases, DoneBeforeTheChecks);
}

}  // namespace groundrules
