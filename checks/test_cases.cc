// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/test_cases.h"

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

}  // namespace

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
