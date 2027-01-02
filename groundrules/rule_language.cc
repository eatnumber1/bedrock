// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "groundrules/rule_language.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/inlined_vector.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "absl/types/span.h"
#include "bedrock/status.h"

namespace groundrules {
namespace {

constexpr std::array<std::string_view, 24> kPrepositions = {
    "about", "after",  "against", "as",     "at",      "before",
    "by",    "during", "for",     "from",   "in",      "inside",
    "into",  "on",     "outside", "over",   "through", "to",
    "under", "until",  "with",    "within", "without", "instead of"};

constexpr std::array<std::string_view, 6> kDeterminers = {"a",    "an", "any",
                                                          "each", "no", "the"};

// What ends a clause: the comma of a condition, or the verb of the sentence
// after a subject's `that`.
constexpr std::array<std::string_view, 5> kClauseEnds = {",", "is", "may",
                                                         "must", "should"};

// The grammar's own words, which no word list may define again.
constexpr std::array<std::string_view, 15> kGrammarWords = {
    "and", "be",   "does", "is",     "may",  "must", "never",  "not",
    "of",  "only", "or",   "should", "that", "when", "whether"};

// The prepositions that a narrower noun does not make narrower: whoever does a
// thing without a large test may do it with another test.
constexpr std::array<std::string_view, 4> kExcluding = {"before", "outside",
                                                        "until", "without"};

template <size_t kSize>
bool Contains(const std::array<std::string_view, kSize> &words,
              std::string_view word) {
  return std::ranges::find(words, word) != words.end();
}

bool IsReserved(std::string_view word) {
  return Contains(kPrepositions, word) || Contains(kDeterminers, word) ||
         Contains(kGrammarWords, word);
}

// A line of a word list that is of no kind.
absl::Status Unreadable() {
  return bedrock::InvalidArgumentErrorBuilder()
         << "is none of 'term T : KINDS', 'verb BASE FORM [: KINDS]', "
         << "'verb BASE FORM : not VERB', 'state S [: not STATE]' and "
         << "'say WORD : INSTEAD OF'";
}

bool IsCode(std::string_view token) { return absl::StartsWith(token, "`"); }

// The words, names in backticks and commas of `text`. `instead of` is one
// token.
absl::StatusOr<std::vector<std::string>> Tokens(std::string_view text) {
  std::vector<std::string> tokens;
  text = absl::StripLeadingAsciiWhitespace(text);
  while (!text.empty()) {
    size_t length = 1;
    if (text[0] == '`') {
      length = text.find('`', 1);
      if (length == std::string_view::npos) {
        return bedrock::InvalidArgumentErrorBuilder()
               << "has a backtick with no partner";
      }
      ++length;
    } else if (text[0] != ',') {
      length = std::min(text.find_first_of(" \t\n,`"), text.size());
    }
    std::string_view token = text.substr(0, length);
    if (token == "of" && !tokens.empty() && tokens.back() == "instead") {
      tokens.back() = "instead of";
    } else {
      tokens.emplace_back(token);
    }
    text = absl::StripLeadingAsciiWhitespace(text.substr(length));
  }
  return tokens;
}

struct NounList {
  std::vector<RuleNoun> nouns;
  bool all = false;     // `and` joins them
  bool either = false;  // `or` does
  bool commas = false;  // a comma does, before the `and` or `or`
};

class Parser {
 public:
  Parser(std::vector<std::string> tokens,
         const WordList &words ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : tokens_(std::move(tokens)), words_(words) {}

  absl::StatusOr<RuleSentence> Sentence();
  // One clause, and nothing after it.
  absl::StatusOr<RuleClause> WholeClause();

 private:
  std::string_view Peek(size_t ahead = 0) const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return next_ + ahead < tokens_.size() ? tokens_[next_ + ahead]
                                          : std::string_view();
  }
  bool Consume(std::string_view token) {
    if (Peek() != token) return false;
    ++next_;
    return true;
  }
  // The tokens from `begin` up to the next one, as text.
  std::string TextSince(size_t begin) const {
    return absl::StrJoin(absl::MakeSpan(tokens_).subspan(begin, next_ - begin),
                         " ");
  }
  // The error for a token that is not the `wanted` one.
  absl::Status Unexpected(std::string_view wanted) const;

  bool AtFiniteVerb() const {
    return Peek() == "is" || Peek() == "does" || Peek() == "never" ||
           words_.IsVerbForm(Peek());
  }

  absl::StatusOr<RuleNoun> Noun();
  // Nouns joined by `and` and `or`, and by commas where `commas` allows them:
  // in a condition the comma is its end.
  absl::StatusOr<NounList> Nouns(bool commas);
  // Reads what joins a noun of `list` to the next: whether one follows.
  absl::StatusOr<bool> Joint(NounList &list, bool commas);
  // A verb that agrees with the noun before it, and then what follows it. Each
  // adds what it reads to `clause`.
  absl::Status FiniteVerb(RuleClause &clause);
  absl::Status FiniteVerbPhrase(RuleClause &clause);
  // One object, state or phrase of it: whether it was an object.
  absl::StatusOr<bool> ClausePart(RuleClause &clause);
  absl::StatusOr<RuleClause> Clause();
  absl::StatusOr<RulePhrase> Phrase(bool commas);
  bool AtPhrase() const {
    return Contains(kPrepositions, Peek()) || Peek() == "whether" ||
           (Peek() == "only" && Contains(kPrepositions, Peek(1)));
  }
  // One state or more: `present, absent or unknown`.
  void States(RuleSentence &sentence);
  // What follows a verb.
  absl::Status Complement(RuleSentence &sentence);
  absl::StatusOr<RuleModal> Modal(bool only);
  // The parts of a sentence, in order; each adds what it reads to `sentence`.
  absl::Status Condition(RuleSentence &sentence);
  absl::Status Subjects(RuleSentence &sentence);
  absl::Status Verbs(RuleSentence &sentence);

  std::vector<std::string> tokens_;
  const WordList &words_;
  size_t next_ = 0;
  // Whether an `or` was read that joins states, or a state or phrase to what
  // stands before it.
  bool either_other_ = false;
};

absl::Status Parser::Unexpected(std::string_view wanted) const {
  if (Peek().empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "ends where " << wanted << " should follow";
  }
  std::string message =
      absl::StrCat("has '", Peek(), "' where ", wanted, " should stand");
  if (std::optional<std::string> preferred = words_.Preferred(Peek());
      preferred.has_value()) {
    absl::StrAppend(&message, "; say '", *preferred, "'");
  }
  return bedrock::InvalidArgumentErrorBuilder() << message;
}

// NOLINTBEGIN(misc-no-recursion): each level takes a token, so the depth is at
// most the number of words of one sentence.
absl::StatusOr<RuleNoun> Parser::Noun() {
  RuleNoun noun;
  if (Contains(kDeterminers, Peek())) {
    noun.every = Peek() == "each" || Peek() == "any";
    noun.none = Peek() == "no";
    ++next_;
  }

  size_t begin = next_;
  if (IsCode(Peek())) ++next_;
  next_ += words_.TermLength(absl::MakeSpan(tokens_).subspan(next_));
  if (next_ == begin) return Unexpected("a term of the word list");
  noun.term = TextSince(begin);

  size_t qualifier = next_;
  if (Consume("of")) {
    ASSIGN_OR_RETURN(RuleNoun of, Noun());
    noun.of.push_back(std::move(of));
  }
  if (Consume("that")) {
    size_t begin_that = next_;
    RuleClause that;
    if (!AtFiniteVerb()) {
      that.only = Consume("only");
      ASSIGN_OR_RETURN(RuleNoun subject, Noun());
      that.subjects.push_back(std::move(subject));
    }
    RETURN_IF_ERROR(FiniteVerbPhrase(that));
    that.text = TextSince(begin_that);
    noun.that.push_back(std::move(that));
  }
  noun.qualifier = TextSince(qualifier);
  return noun;
}

absl::StatusOr<bool> Parser::Joint(NounList &list, bool commas) {
  bool comma = commas && Consume(",");
  list.commas = list.commas || comma;
  if ((list.either && Peek() == "and") || (list.all && Peek() == "or")) {
    return Unexpected("a list with one of 'and' and 'or'");
  }
  if (Consume("and")) {
    list.all = true;
    return true;
  }
  if (Consume("or")) {
    list.either = true;
    return true;
  }
  if (!comma && list.commas && !list.all && !list.either) {
    return Unexpected("'and' or 'or'");
  }
  return comma;
}

absl::StatusOr<NounList> Parser::Nouns(bool commas) {
  NounList list;
  bool more = true;
  while (more) {
    // `must contain no timer` would be a second way to say `must not`.
    if (Peek() == "no") return Unexpected("a noun that is not denied");
    ASSIGN_OR_RETURN(RuleNoun noun, Noun());
    list.nouns.push_back(std::move(noun));
    ASSIGN_OR_RETURN(more, Joint(list, commas));
  }
  return list;
}

absl::Status Parser::FiniteVerb(RuleClause &clause) {
  if (Consume("is")) {
    clause.negated = Consume("not");
    clause.verb = "be";
    return absl::OkStatus();
  }
  if (Consume("does")) {
    if (!Consume("not")) return Unexpected("'not'");
    clause.negated = true;
    if (!words_.IsVerb(Peek())) return Unexpected("a verb of the word list");
    clause.verb = std::string(Peek());
  } else {
    clause.negated = Consume("never");
    if (!words_.IsVerbForm(Peek())) {
      return Unexpected("a verb of the word list");
    }
    clause.verb = words_.VerbBase(Peek());
  }
  ++next_;
  return absl::OkStatus();
}

absl::StatusOr<bool> Parser::ClausePart(RuleClause &clause) {
  if (AtPhrase()) {
    ASSIGN_OR_RETURN(RulePhrase phrase, Phrase(/*commas=*/false));
    clause.phrases.push_back(std::move(phrase));
    return false;
  }
  if (words_.IsState(Peek())) {
    clause.states.emplace_back(Peek());
    ++next_;
    return false;
  }
  ASSIGN_OR_RETURN(RuleNoun object, Noun());
  clause.objects.push_back(std::move(object));
  return true;
}

absl::Status Parser::FiniteVerbPhrase(RuleClause &clause) {
  RETURN_IF_ERROR(FiniteVerb(clause));
  // Whether an `or` came since the last part, and whether that is an object.
  bool after_or = false;
  bool after_object = false;
  // A comma ends the clause, so its nouns are joined by `and` and `or` alone.
  while (!Peek().empty() && !Contains(kClauseEnds, Peek())) {
    if (Peek() == "and" || Peek() == "or") {
      after_or = Peek() == "or";
      ++next_;
      continue;
    }
    ASSIGN_OR_RETURN(bool object, ClausePart(clause));
    if (after_or) {
      (object && after_object ? clause.either_object : either_other_) = true;
    }
    after_or = false;
    after_object = object;
  }
  return absl::OkStatus();
}

absl::StatusOr<RuleClause> Parser::Clause() {
  size_t begin = next_;
  RuleClause clause;
  clause.only = Consume("only");
  ASSIGN_OR_RETURN(RuleNoun subject, Noun());
  clause.subjects.push_back(std::move(subject));
  RETURN_IF_ERROR(FiniteVerbPhrase(clause));
  clause.text = TextSince(begin);
  return clause;
}

absl::StatusOr<RulePhrase> Parser::Phrase(bool commas) {
  size_t begin = next_;
  Consume("only");
  bool clause_only = Peek() == "whether";
  bool infinitive = Peek() == "to" && words_.IsVerb(Peek(1));
  bool clause_too =
      Peek() == "before" || Peek() == "after" || Peek() == "until";
  ++next_;
  RulePhrase phrase;
  phrase.preposition = TextSince(begin);
  if (clause_only) {
    RETURN_IF_ERROR(Clause().status());
  } else if (infinitive) {
    ++next_;
    RuleSentence rest;
    RETURN_IF_ERROR(Complement(rest));
  } else {
    ASSIGN_OR_RETURN(NounList list, Nouns(commas));
    phrase.nouns = std::move(list.nouns);
    phrase.all = list.all;
    if (clause_too && AtFiniteVerb()) {
      RuleClause unkept;
      RETURN_IF_ERROR(FiniteVerbPhrase(unkept));
      phrase.nouns.clear();
    }
  }
  phrase.text = TextSince(begin);
  return phrase;
}

void Parser::States(RuleSentence &sentence) {
  size_t end = next_;
  bool joined = false;
  while (words_.IsState(Peek())) {
    either_other_ = either_other_ || joined;
    sentence.states.emplace_back(Peek());
    ++next_;
    end = next_;
    joined = Consume(",");
    joined = Consume("or") || joined;
  }
  // What was no joint of two states is for the complement to refuse.
  next_ = end;
}

absl::Status Parser::Complement(RuleSentence &sentence) {
  while (!Peek().empty()) {
    if (AtPhrase()) {
      ASSIGN_OR_RETURN(RulePhrase phrase, Phrase(/*commas=*/true));
      sentence.phrases.push_back(std::move(phrase));
    } else if (words_.IsState(Peek())) {
      States(sentence);
    } else if (sentence.objects.empty()) {
      ASSIGN_OR_RETURN(NounList list, Nouns(/*commas=*/true));
      sentence.objects = std::move(list.nouns);
      sentence.either_object = list.either;
    } else {
      return Unexpected("a preposition, a state or the end");
    }
  }
  return absl::OkStatus();
}

absl::StatusOr<RuleModal> Parser::Modal(bool only) {
  if (only) {
    if (!Consume("may")) return Unexpected("'may', after 'Only',");
    return RuleModal::kOnlyMay;
  }
  if (Consume("may")) return RuleModal::kMay;
  if (Consume("must")) {
    return Consume("not") ? RuleModal::kMustNot : RuleModal::kMust;
  }
  if (Consume("should")) {
    return Consume("not") ? RuleModal::kShouldNot : RuleModal::kShould;
  }
  return Unexpected("'must', 'should', 'may' or 'is'");
}

absl::Status Parser::Condition(RuleSentence &sentence) {
  std::string_view word = Peek();
  if (Consume("when")) {
    ASSIGN_OR_RETURN(RuleClause clause, Clause());
    sentence.when.push_back(std::move(clause));
  } else if (Consume("before") || Consume("after")) {
    size_t begin = next_;
    RuleClause clause;
    ASSIGN_OR_RETURN(RuleNoun subject, Noun());
    clause.subjects.push_back(std::move(subject));
    if (AtFiniteVerb()) RETURN_IF_ERROR(FiniteVerbPhrase(clause));
    clause.text = TextSince(begin);
    sentence.when.push_back(std::move(clause));
  } else {
    return absl::OkStatus();
  }
  sentence.condition_word = std::string(word);
  sentence.condition = TextSince(0);
  return Consume(",") ? absl::OkStatus() : Unexpected("a comma");
}

absl::Status Parser::Subjects(RuleSentence &sentence) {
  ASSIGN_OR_RETURN(NounList list, Nouns(/*commas=*/true));
  sentence.subjects = std::move(list.nouns);
  sentence.either_subject = list.either;
  size_t begin = next_;
  std::vector<RulePhrase> phrases;
  while (AtPhrase()) {
    ASSIGN_OR_RETURN(RulePhrase phrase, Phrase(/*commas=*/true));
    phrases.push_back(std::move(phrase));
  }
  if (next_ == begin) return absl::OkStatus();
  for (RuleNoun &subject : sentence.subjects) {
    absl::StrAppend(&subject.qualifier, subject.qualifier.empty() ? "" : " ",
                    TextSince(begin));
    subject.phrases = phrases;
  }
  return absl::OkStatus();
}

absl::Status Parser::Verbs(RuleSentence &sentence) {
  // A state may stand before the verb: `must first write`.
  while (words_.IsState(Peek())) {
    sentence.states.emplace_back(Peek());
    ++next_;
  }
  while (words_.IsVerb(Peek())) {
    sentence.verbs.emplace_back(Peek());
    ++next_;
    // `print, log or send`: a verb after a comma or an `or`. Anything else
    // that stands there is for the complement to refuse.
    size_t joint = next_;
    Consume(",");
    Consume("or");
    if (next_ == joint || !words_.IsVerb(Peek())) {
      next_ = joint;
      return absl::OkStatus();
    }
  }
  return Unexpected("a verb of the word list");
}

absl::StatusOr<RuleSentence> Parser::Sentence() {
  RuleSentence sentence;
  RETURN_IF_ERROR(Condition(sentence));
  bool only = Consume("only");
  RETURN_IF_ERROR(Subjects(sentence));
  if (!only && Consume("is")) {
    sentence.negated = Consume("not");
  } else {
    ASSIGN_OR_RETURN(sentence.modal, Modal(only));
    RETURN_IF_ERROR(Verbs(sentence));
  }
  RETURN_IF_ERROR(Complement(sentence));
  sentence.either_other = either_other_;
  return sentence;
}

absl::StatusOr<RuleClause> Parser::WholeClause() {
  ASSIGN_OR_RETURN(RuleClause clause, Clause());
  if (!Peek().empty()) return Unexpected("the end");
  clause.either_other = either_other_;
  return clause;
}

// NOLINTEND(misc-no-recursion)

// The words of a sentence or a clause, without its full stop.
absl::StatusOr<std::vector<std::string>> SentenceTokens(std::string_view text,
                                                        const WordList &words) {
  if (!absl::ConsumeSuffix(&text, ".")) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "does not end with a full stop";
  }
  ASSIGN_OR_RETURN(std::vector<std::string> tokens, Tokens(text));
  // The first word of a sentence has a capital, unless it is a name that has
  // none, so a word of the grammar or of the list is found without it.
  if (!tokens.empty() && !IsCode(tokens[0]) &&
      words.TermLength(absl::MakeSpan(tokens)) == 0) {
    tokens[0][0] =
        absl::ascii_tolower(static_cast<unsigned char>(tokens[0][0]));
  }
  return tokens;
}

// One combination of what a sentence rules on.
struct Act {
  const RuleSentence &sentence;
  const RuleNoun &subject;
  std::string_view verb;
  const RuleNoun *absl_nullable object;  // null if the sentence names none
};

bool Forbids(RuleModal modal) {
  return modal == RuleModal::kMustNot || modal == RuleModal::kShouldNot;
}

bool IsDuty(RuleModal modal) {
  return modal == RuleModal::kMust || modal == RuleModal::kShould;
}

// What tells the acts of a sentence apart that are ruled on by themselves, for
// one of its subjects, verbs and objects.
std::tuple<size_t, size_t, size_t> GroupOf(const RuleSentence &sentence,
                                           size_t subject, size_t verb,
                                           size_t object) {
  if (!IsDuty(sentence.modal)) return {subject, verb, object};
  return {sentence.either_subject ? 0 : subject, 0,
          sentence.either_object ? 0 : object};
}

// What a sentence rules on. A duty is kept by one act of each group; any other
// sentence has each act in a group by itself.
std::vector<std::vector<Act>> Acts(const RuleSentence &sentence) {
  std::vector<const RuleNoun *absl_nullable> objects;
  objects.reserve(sentence.objects.size() + 1);
  for (const RuleNoun &object : sentence.objects) objects.push_back(&object);
  if (objects.empty()) objects.push_back(nullptr);

  absl::btree_map<std::tuple<size_t, size_t, size_t>, std::vector<Act>> groups;
  for (size_t s = 0; s < sentence.subjects.size(); ++s) {
    for (size_t v = 0; v < sentence.verbs.size(); ++v) {
      for (size_t o = 0; o < objects.size(); ++o) {
        groups[GroupOf(sentence, s, v, o)].push_back(
            {.sentence = sentence,
             .subject = sentence.subjects[s],
             .verb = sentence.verbs[v],
             .object = objects[o]});
      }
    }
  }
  std::vector<std::vector<Act>> acts;
  acts.reserve(groups.size());
  for (auto &[key, group] : groups) acts.push_back(std::move(group));
  return acts;
}

bool Within(const RuleNoun &narrow, const RuleNoun &broad,
            const WordList &words) {
  return words.IsKindOf(narrow.term, broad.term) &&
         (broad.qualifier.empty() || broad.qualifier == narrow.qualifier);
}

// Whether each noun of `narrow` is within one of `broad`.
bool EachWithin(absl::Span<const RuleNoun> narrow,
                absl::Span<const RuleNoun> broad, const WordList &words) {
  return absl::c_all_of(narrow, [&](const RuleNoun &noun) {
    return absl::c_any_of(broad, [&](const RuleNoun &other) {
      return Within(noun, other, words);
    });
  });
}

bool ObjectWithin(const Act &narrow, const Act &broad, const WordList &words) {
  if (broad.object == nullptr) return true;
  return narrow.object != nullptr &&
         Within(*narrow.object, *broad.object, words);
}

bool IsOnly(const RulePhrase &phrase) {
  return absl::StartsWith(phrase.preposition, "only ");
}

bool PhraseWithin(const RulePhrase &narrow, const RulePhrase &broad,
                  const WordList &words) {
  if (narrow.text == broad.text) return true;
  if (narrow.preposition != broad.preposition || narrow.nouns.empty() ||
      narrow.all || broad.all || IsOnly(narrow) ||
      Contains(kExcluding, narrow.preposition)) {
    return false;
  }
  return EachWithin(narrow.nouns, broad.nouns, words);
}

// Whether the phrases and states that narrow `broad` narrow `narrow` too.
bool MannerWithin(const RuleSentence &narrow, const RuleSentence &broad,
                  const WordList &words) {
  if (!broad.states.empty() && broad.states != narrow.states) return false;
  return absl::c_all_of(broad.phrases, [&](const RulePhrase &phrase) {
    return absl::c_any_of(narrow.phrases, [&](const RulePhrase &other) {
      return PhraseWithin(other, phrase, words);
    });
  });
}

bool ConditionWithin(const RuleSentence &narrow, const RuleSentence &broad) {
  return broad.condition.empty() || broad.condition == narrow.condition;
}

// Whether no one can do `duty` and keep `ban`, in some case that both speak
// of.
bool DutyConflicts(const Act &duty, const Act &ban, const WordList &words) {
  // A duty towards each thing of a kind meets a ban on some of them.
  bool some_banned = duty.object != nullptr && duty.object->every &&
                     ban.object != nullptr &&
                     Within(*ban.object, *duty.object, words);
  if (!some_banned && !ObjectWithin(duty, ban, words)) return false;
  if (!MannerWithin(duty.sentence, ban.sentence, words)) return false;
  if (!ConditionWithin(duty.sentence, ban.sentence) &&
      !ConditionWithin(ban.sentence, duty.sentence)) {
    return false;
  }
  if (ban.sentence.modal == RuleModal::kOnlyMay) {
    return !EachWithin({duty.subject}, ban.sentence.subjects, words);
  }
  return Within(duty.subject, ban.subject, words) ||
         Within(ban.subject, duty.subject, words);
}

// Whether `allowed` is, or includes, what `ban` forbids.
bool Conflicts(const Act &allowed, const Act &ban, const WordList &words) {
  RuleModal modal = allowed.sentence.modal;
  bool only = ban.sentence.modal == RuleModal::kOnlyMay;
  if (allowed.verb != ban.verb || Forbids(modal) ||
      (!only && !Forbids(ban.sentence.modal))) {
    return false;
  }
  if (IsDuty(modal)) return DutyConflicts(allowed, ban, words);

  if (!ObjectWithin(allowed, ban, words) ||
      !MannerWithin(allowed.sentence, ban.sentence, words) ||
      !ConditionWithin(allowed.sentence, ban.sentence)) {
    return false;
  }
  if (!only) return Within(allowed.subject, ban.subject, words);
  // Two rules may leave an act to a group and to a member of it.
  bool member =
      modal == RuleModal::kOnlyMay &&
      EachWithin(ban.sentence.subjects, allowed.sentence.subjects, words);
  return !member &&
         !EachWithin({allowed.subject}, ban.sentence.subjects, words);
}

// Whether whoever keeps `whole` keeps `part`.
bool Follows(const Act &part, const Act &whole, const WordList &words) {
  if (part.verb != whole.verb || part.sentence.modal != whole.sentence.modal ||
      !ConditionWithin(part.sentence, whole.sentence)) {
    return false;
  }
  if (IsDuty(part.sentence.modal)) {
    // Who does a narrower thing does the broader one, unless the duty is
    // towards each thing.
    bool every = part.object != nullptr && part.object->every;
    if (every && (whole.object == nullptr || !whole.object->every)) {
      return false;
    }
    return Within(part.subject, whole.subject, words) &&
           (every ? ObjectWithin(part, whole, words)
                  : ObjectWithin(whole, part, words)) &&
           MannerWithin(whole.sentence, part.sentence, words);
  }
  // Who may not do a thing may not do a narrower one; who may do it may. But
  // `only in a test` says more than the rule without it.
  bool subject =
      part.sentence.modal == RuleModal::kOnlyMay
          ? EachWithin(whole.sentence.subjects, part.sentence.subjects, words)
          : Within(part.subject, whole.subject, words);
  bool limits =
      absl::c_any_of(part.sentence.phrases, [&](const RulePhrase &phrase) {
        return IsOnly(phrase) &&
               absl::c_none_of(whole.sentence.phrases,
                               [&](const RulePhrase &other) {
                                 return other.text == phrase.text;
                               });
      });
  return subject && !limits && ObjectWithin(part, whole, words) &&
         MannerWithin(part.sentence, whole.sentence, words);
}

// Whether `ban` bans each way to keep some duty, or to use some permission,
// of `rule`.
bool SentenceConflicts(const RuleSentence &rule, const RuleSentence &ban,
                       const WordList &words) {
  std::vector<std::vector<Act>> bans = Acts(ban);
  return absl::c_any_of(Acts(rule), [&](const std::vector<Act> &group) {
    return absl::c_all_of(group, [&](const Act &act) {
      return absl::c_any_of(bans, [&](const std::vector<Act> &banned) {
        return absl::c_any_of(banned, [&](const Act &other) {
          return Conflicts(act, other, words);
        });
      });
    });
  });
}

// Whether each way to keep some group of `whole` keeps one group of `part`.
bool SentenceFollows(const RuleSentence &part, const RuleSentence &whole,
                     const WordList &words) {
  std::vector<std::vector<Act>> parts = Acts(part);
  return absl::c_any_of(Acts(whole), [&](const std::vector<Act> &ways) {
    return absl::c_any_of(parts, [&](const std::vector<Act> &group) {
      return absl::c_all_of(ways, [&](const Act &way) {
        return absl::c_any_of(
            group, [&](const Act &act) { return Follows(act, way, words); });
      });
    });
  });
}

}  // namespace

absl::Status WordList::AddTerm(std::string_view term, std::string_view kinds) {
  std::vector<std::string> broader;
  for (std::string_view kind :
       absl::StrSplit(kinds, ',', absl::SkipWhitespace())) {
    broader.emplace_back(absl::StripAsciiWhitespace(kind));
  }
  if (!terms_.emplace(term, std::move(broader)).second) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "'" << term << "' is listed twice";
  }
  return absl::OkStatus();
}

namespace {

// What follows the `:` of a verb: the verbs it is a kind of, or `not` and the
// one it negates.
absl::Status ReadRelation(std::string_view relation,
                          std::vector<std::string> &kinds,
                          std::string_view &negated) {
  if (relation.empty()) return absl::OkStatus();
  std::vector<std::string_view> words =
      absl::StrSplit(relation, ' ', absl::SkipEmpty());
  // A line ends with no blank, so a relation that is not empty has a word.
  if (words.front() == "not") {
    if (words.size() != 2 || absl::StrContains(words[1], ',')) {
      return Unreadable();
    }
    negated = words[1];
    return absl::OkStatus();
  }
  for (std::string_view kind :
       absl::StrSplit(relation, ',', absl::SkipWhitespace())) {
    kind = absl::StripAsciiWhitespace(kind);
    // A negation stands alone, and a verb is one word.
    if (absl::StrContains(kind, ' ')) return Unreadable();
    kinds.emplace_back(kind);
  }
  return kinds.empty() ? Unreadable() : absl::OkStatus();
}

}  // namespace

absl::Status WordList::AddVerb(std::string_view base, std::string_view form,
                               std::string_view relation) {
  std::vector<std::string> kinds;
  std::string_view negated;
  RETURN_IF_ERROR(ReadRelation(relation, kinds, negated));
  if (!verbs_.emplace(base).second) {
    return bedrock::AlreadyExistsErrorBuilder() << "the verb is listed";
  }
  auto [other, added] = verb_forms_.emplace(form, base);
  if (!added) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "'" << form << "' is the form of both '" << other->second
           << "' and '" << base << "'";
  }
  if (!kinds.empty()) broader_verbs_.emplace(base, std::move(kinds));
  if (!negated.empty()) negations_.emplace(base, negated);
  return absl::OkStatus();
}

absl::Status WordList::AddState(std::string_view state,
                                std::string_view relation) {
  if (!relation.empty()) {
    // A line ends with no blank, so a word follows `not `.
    if (!absl::ConsumePrefix(&relation, "not ") ||
        absl::StrContains(relation, ' ')) {
      return Unreadable();
    }
    state_negations_.emplace(state, relation);
  }
  if (!states_.insert(std::string(state)).second) {
    return bedrock::AlreadyExistsErrorBuilder() << "the state is listed";
  }
  return absl::OkStatus();
}

namespace {

// Whether the words that a line lists are free for it to list.
absl::Status CheckNamed(absl::Span<const std::string> named) {
  if (named.empty()) {
    return bedrock::InvalidArgumentErrorBuilder() << "names no word";
  }
  for (const std::string &word : named) {
    if (IsReserved(word)) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "'" << word << "' belongs to the grammar";
    }
  }
  return absl::OkStatus();
}

}  // namespace

absl::Status WordList::AddLine(std::string_view line) {
  std::pair<std::string_view, std::string_view> halves =
      absl::StrSplit(line, absl::MaxSplits(" : ", 1));
  std::vector<std::string> left =
      absl::StrSplit(halves.first, ' ', absl::SkipEmpty());
  absl::Span<const std::string> named = absl::MakeSpan(left).subspan(1);
  RETURN_IF_ERROR(CheckNamed(named));

  std::string word = absl::StrJoin(named, " ");
  bool added = false;
  if (left[0] == "term") return AddTerm(word, halves.second);
  if (left[0] == "verb" && named.size() == 2) {
    absl::Status verb = AddVerb(named[0], named[1], halves.second);
    if (!absl::IsAlreadyExists(verb)) return verb;
  } else if (left[0] == "state" && named.size() == 1) {
    absl::Status state = AddState(word, halves.second);
    if (!absl::IsAlreadyExists(state)) return state;
  } else if (left[0] == "say" && !halves.second.empty()) {
    added = preferred_.emplace(halves.second, word).second;
  } else {
    return Unreadable();
  }
  if (!added) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "'" << line << "' says again what an earlier line says";
  }
  return absl::OkStatus();
}

absl::Status WordList::CheckVerbReferences() const {
  for (const auto &[verb, kinds] : broader_verbs_) {
    for (const std::string &kind : kinds) {
      if (!IsVerb(kind)) {
        return bedrock::InvalidArgumentErrorBuilder()
               << "'" << kind << "', a kind of which is '" << verb
               << "', is no verb of the list";
      }
    }
  }
  for (const auto &[verb, negated] : negations_) {
    if (!IsVerb(negated)) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "'" << negated << "', which '" << verb
             << "' negates, is no verb of the list";
    }
    if (negations_.contains(negated)) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "'" << negated << "', which '" << verb
             << "' negates, negates another verb";
    }
  }
  return absl::OkStatus();
}

absl::Status WordList::CheckStateReferences() const {
  for (const auto &[state, negated] : state_negations_) {
    if (!IsState(negated)) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "'" << negated << "', which '" << state
             << "' negates, is no state of the list";
    }
    if (state_negations_.contains(negated)) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "'" << negated << "', which '" << state
             << "' negates, negates another state";
    }
  }
  return absl::OkStatus();
}

absl::Status WordList::CheckReferences() const {
  for (const auto &[term, kinds] : terms_) {
    for (const std::string &kind : kinds) {
      if (!terms_.contains(kind)) {
        return bedrock::InvalidArgumentErrorBuilder()
               << "'" << kind << "', a kind of which is '" << term
               << "', is no term of the list";
      }
      // Terms have no synonyms: `say` names the one word to use.
      if (IsKindOf(kind, term)) {
        return bedrock::InvalidArgumentErrorBuilder()
               << "'" << term << "' is a kind of itself, as it is one of '"
               << kind << "'";
      }
    }
  }
  RETURN_IF_ERROR(CheckVerbReferences());
  RETURN_IF_ERROR(CheckStateReferences());
  for (const auto &[instead, word] : preferred_) {
    if (terms_.contains(instead) || verbs_.contains(instead) ||
        states_.contains(instead)) {
      return bedrock::InvalidArgumentErrorBuilder()
             << "'" << instead << "' is both a word to use and one to replace";
    }
  }
  return absl::OkStatus();
}

absl::Status WordList::AddLines(std::string_view text) {
  size_t number = 0;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    ++number;
    line = absl::StripAsciiWhitespace(line);
    if (line.empty() || line[0] == '#') continue;
    RETURN_IF_ERROR(AddLine(line)).SetPrepend() << "line " << number << ": ";
  }
  return absl::OkStatus();
}

absl::StatusOr<WordList> WordList::Parse(std::string_view text) {
  WordList list;
  RETURN_IF_ERROR(list.AddLines(text));
  RETURN_IF_ERROR(list.CheckReferences());
  return list;
}

absl::StatusOr<WordList> WordList::ParseFiles(absl::Span<const File> files) {
  WordList list;
  for (const File &file : files) {
    RETURN_IF_ERROR(list.AddLines(file.contents)).SetPrepend()
        << file.path << " ";
  }
  RETURN_IF_ERROR(list.CheckReferences());
  return list;
}

size_t WordList::TermLength(absl::Span<const std::string> tokens) const {
  size_t longest = 0;
  std::string term;
  for (size_t length = 1; length <= tokens.size(); ++length) {
    if (IsReserved(tokens[length - 1]) || tokens[length - 1] == ",") break;
    absl::StrAppend(&term, length == 1 ? "" : " ", tokens[length - 1]);
    if (terms_.contains(term)) longest = length;
  }
  return longest;
}

std::optional<std::string> WordList::NegatesState(
    std::string_view state) const {
  auto negated = state_negations_.find(state);
  if (negated == state_negations_.end()) return std::nullopt;
  return negated->second;
}

std::string WordList::VerbBase(std::string_view form) const {
  if (form == "is") return "be";
  auto base = verb_forms_.find(form);
  return base == verb_forms_.end() ? std::string(form) : base->second;
}

bool WordList::IsVerbKindOf(std::string_view narrow,
                            std::string_view broad) const {
  absl::btree_set<std::string> seen;
  std::vector<std::string> left = {std::string(narrow)};
  while (!left.empty()) {
    std::string verb = std::move(left.back());
    left.pop_back();
    if (verb == broad) return true;
    if (!seen.insert(verb).second) continue;
    if (auto entry = broader_verbs_.find(verb); entry != broader_verbs_.end()) {
      left.insert(left.end(), entry->second.begin(), entry->second.end());
    }
  }
  return false;
}

std::optional<std::string> WordList::Negates(std::string_view verb) const {
  auto negated = negations_.find(verb);
  if (negated == negations_.end()) return std::nullopt;
  return negated->second;
}

std::optional<std::string> WordList::Preferred(std::string_view word) const {
  auto preferred = preferred_.find(word);
  if (preferred == preferred_.end()) return std::nullopt;
  return preferred->second;
}

std::vector<std::string> WordList::Terms() const {
  std::vector<std::string> terms;
  terms.reserve(terms_.size());
  for (const auto &[term, kinds] : terms_) terms.push_back(term);
  return terms;
}

bool WordList::IsKindOf(std::string_view narrow, std::string_view broad) const {
  // Nothing is copied: the questions of rule_logic.h ask this very often.
  absl::InlinedVector<std::string_view, 8> found = {narrow};
  auto add = [&](std::string_view term) {
    if (!absl::c_linear_search(found, term)) found.push_back(term);
  };
  size_t next = 0;
  while (next < found.size()) {
    std::string_view term = found[next++];
    if (term == broad) return true;
    if (auto entry = terms_.find(term); entry != terms_.end()) {
      for (const std::string &kind : entry->second) add(kind);
    }
    // The term it ends with. A name in backticks may hold spaces, but no term
    // of the list holds a backtick.
    for (size_t space = term.find(' '); space != std::string_view::npos;
         space = term.find(' ', space + 1)) {
      if (terms_.contains(term.substr(space + 1))) {
        add(term.substr(space + 1));
        break;
      }
    }
  }
  return false;
}

absl::StatusOr<RuleSentence> ParseRuleSentence(std::string_view text,
                                               const WordList &words) {
  ASSIGN_OR_RETURN(std::vector<std::string> tokens,
                   SentenceTokens(text, words));
  ASSIGN_OR_RETURN(RuleSentence parsed,
                   Parser(std::move(tokens), words).Sentence());
  parsed.text = std::string(text);
  return parsed;
}

absl::StatusOr<RuleClause> ParseRuleClause(std::string_view text,
                                           const WordList &words) {
  ASSIGN_OR_RETURN(std::vector<std::string> tokens,
                   SentenceTokens(text, words));
  return Parser(std::move(tokens), words).WholeClause();
}

RuleRelation CompareRules(const RuleSentence &first, const RuleSentence &second,
                          const WordList &words) {
  if (first.text == second.text) return RuleRelation::kRepeats;
  if (SentenceConflicts(first, second, words) ||
      SentenceConflicts(second, first, words)) {
    return RuleRelation::kConflict;
  }
  return SentenceFollows(first, second, words) ? RuleRelation::kRepeats
                                               : RuleRelation::kNone;
}

}  // namespace groundrules
