// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/shared_state/index.h"

#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_split.h"
#include "absl/types/span.h"
#include "bedrock/status.h"
#include "tools/shared_state/facts.h"

namespace bedrock {
namespace {

using Words = absl::Span<const std::string>;

std::vector<TypePart> PartsOf(Words words) {
  std::vector<TypePart> parts;
  for (size_t i = 0; i + 1 < words.size(); i += 2) {
    parts.push_back({.how = words[i], .what = words[i + 1]});
  }
  return parts;
}

// What the operands of a declaration are, before the parts of its type.
constexpr std::string Declaration::*absl_nonnull kOfDeclaration[] = {
    &Declaration::name,          &Declaration::storage, &Declaration::guard,
    &Declaration::pointee_guard, &Declaration::what,    &Declaration::place};

// A whole object written, by no name of a field.
struct Whole {
  std::string function;
  std::string record;
};

// Makes an index of one fact after the other.
class Indexer {
 public:
  // False for what is no fact.
  bool Add(std::string_view kind, Words operands) {
    return AddDeclaration(kind, operands) || AddFunction(kind, operands) ||
           AddWrite(kind, operands) || AddLayout(kind, operands);
  }

  ProgramIndex Finish() && {
    // What no file defines may write all of what it gets.
    for (const auto &[whole, function] : handed_) {
      if (!index_.functions.contains(function)) wholes_.push_back(whole);
    }
    for (const Whole &whole : wholes_) AddWhole(whole);
    return std::move(index_);
  }

 private:
  bool AddDeclaration(std::string_view kind, Words operands) {
    if (kind == "field" || kind == "variable") {
      return AddNamed(kind, operands);
    }
    // The class, the word `value` and its base.
    constexpr size_t kOfBase = 3;
    if (kind == "base" && operands.size() == kOfBase) {
      index_.bases[operands[0]].insert(operands[2]);
      index_.derived[operands[2]].insert(operands[0]);
    } else if (kind == "record" && operands.size() == 2) {
      index_.records.insert(operands[0]);
      if (operands[1] == "union") index_.unions.insert(operands[0]);
    } else {
      return false;
    }
    return true;
  }

  // A field or a variable.
  bool AddNamed(std::string_view kind, Words operands) {
    if (operands.size() < std::size(kOfDeclaration)) return false;
    Declaration read;
    // Not a copy of each: UBSan's check of nullability takes the pointer to the
    // first member, whose value is 0, for none.
    for (const auto &word : kOfDeclaration) {
      read.*word = operands.front();
      operands.remove_prefix(1);
    }
    read.parts = PartsOf(operands);
    if (kind == "variable") {
      index_.variables.push_back(std::move(read));
    } else {
      std::string record = read.name.substr(0, read.name.rfind("::"));
      index_.fields[record].push_back(std::move(read));
    }
    return true;
  }

  bool AddFunction(std::string_view kind, Words operands) {
    if (kind == "any-time" && operands.size() == 1) {
      index_.any_time.insert(operands[0]);
      return true;
    }
    if (operands.size() != 2) return false;
    if (kind == "calls") {
      index_.calls[operands[0]].insert(operands[1]);
      index_.callers[operands[1]].insert(operands[0]);
    } else if (kind == "names") {
      index_.named_by[operands[1]].insert(operands[0]);
    } else if (kind == "defined") {
      index_.functions.insert_or_assign(operands[0], operands[1]);
    } else {
      return false;
    }
    return true;
  }

  bool AddWrite(std::string_view kind, Words operands) {
    // The function, the record, and how or to whom it goes.
    constexpr size_t kOfWholes = 3;
    if (operands.size() == 2 && kind == "writes") {
      index_.writers[operands[1]].insert(operands[0]);
    } else if (operands.size() == 2 && kind == "unchecked") {
      index_.unchecked[operands[1]].insert(operands[0]);
    } else if (operands.size() == 2 && kind == "guard") {
      index_.guards[operands[0]].insert(operands[1]);
    } else if (operands.size() == 2 && kind == "unconst") {
      index_.casts[operands[0]].insert(operands[1]);
    } else if (operands.size() == kOfWholes && kind == "whole") {
      wholes_.push_back({.function = operands[0], .record = operands[1]});
    } else if (operands.size() == kOfWholes && kind == "hands") {
      handed_.emplace_back(
          Whole{.function = operands[0], .record = operands[1]}, operands[2]);
    } else {
      return false;
    }
    return true;
  }

  bool AddLayout(std::string_view kind, Words operands) {
    // The name, the record, and the three numbers.
    constexpr size_t kOfLayout = 5;
    if (kind != "lies" || operands.size() != kOfLayout) return false;
    Layout layout = {.record = operands[1]};
    absl::Span<const std::string> numbers = operands.subspan(2);
    if (!absl::SimpleAtoi(numbers[0], &layout.offset) ||
        !absl::SimpleAtoi(numbers[1], &layout.size) ||
        !absl::SimpleAtoi(numbers[2], &layout.record_size)) {
      return false;
    }
    index_.layouts[operands[0]].push_back(std::move(layout));
    return true;
  }

  void AddWhole(const Whole &whole) {
    std::vector<std::string> waiting = {whole.record};
    NameSet seen;
    while (!waiting.empty()) {
      std::string record = std::move(waiting.back());
      waiting.pop_back();
      if (!seen.insert(record).second) continue;
      absl::c_copy(NamesOf(index_.bases, record), std::back_inserter(waiting));
      for (const Declaration &field : index_.fields[record]) {
        index_.writers[field.name].insert(whole.function);
        for (const TypePart &part : field.parts) {
          if (part.how == "value") waiting.push_back(part.what);
        }
      }
    }
  }

  ProgramIndex index_;
  std::vector<Whole> wholes_;
  // And to which function.
  std::vector<std::pair<Whole, std::string>> handed_;
};

}  // namespace

const NameSet &NamesOf(const NameRelation &relation, std::string_view name) {
  static const absl::NoDestructor<NameSet> kNone;
  auto found = relation.find(name);
  return found == relation.end() ? *kNone : found->second;
}

void ProgramIndex::Trust(const std::vector<std::string> &locks) {
  auto trust = [this, &locks](Declaration &declared) {
    const NameSet &by = NamesOf(guards, declared.name);
    bool trusted = absl::c_all_of(by, [&locks](const std::string &type) {
      return absl::c_linear_search(locks, type);
    });
    if (by.empty() || !trusted) return;
    for (std::string *guard : {&declared.guard, &declared.pointee_guard}) {
      if (*guard == "misguarded") *guard = "guarded";
    }
  };
  absl::c_for_each(variables, trust);
  for (auto &[record, declared] : fields) absl::c_for_each(declared, trust);
  for (const std::string &lock : locks) {
    fields.erase(lock);
    bases.erase(lock);
  }
}

std::string ProgramIndex::Readable(std::string_view function) const {
  auto found = functions.find(function);
  return std::string(found == functions.end() ? function : found->second);
}

absl::StatusOr<ProgramIndex> IndexOf(const FactLines &facts) {
  Indexer indexer;
  for (const std::string &line : facts) {
    std::vector<std::string> words = absl::StrSplit(line, '\t');
    if (!indexer.Add(words.front(), absl::MakeConstSpan(words).subspan(1))) {
      return InvalidArgumentErrorBuilder() << "no fact: " << line;
    }
  }
  return std::move(indexer).Finish();
}

}  // namespace bedrock
