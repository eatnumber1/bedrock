// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/blocking/call_graph.h"

#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "re2/re2.h"

namespace dcfs {
namespace {

// The length of the quoted text that `text` begins with, both quotes
// included. LLVM writes a quote inside one as \22.
size_t QuotedLength(std::string_view text) {
  size_t end = text.find('"', 1);
  return end == std::string_view::npos ? text.size() : end + 1;
}

// Takes the name that `text` begins with, after its @ or %.
std::string_view TakeName(std::string_view &text) {
  size_t length = 0;
  if (absl::StartsWith(text, "\"")) {
    length = QuotedLength(text);
  } else {
    while (length < text.size() &&
           (absl::ascii_isalnum(static_cast<unsigned char>(text[length])) ||
            absl::StrContains("._$-", text[length]))) {
      ++length;
    }
  }
  std::string_view name = text.substr(0, length);
  text.remove_prefix(length);
  absl::ConsumePrefix(&name, "\"");
  absl::ConsumeSuffix(&name, "\"");
  return name;
}

// The symbols that `text` mentions, outside quoted text.
std::vector<std::string_view> SymbolsIn(std::string_view text) {
  std::vector<std::string_view> symbols;
  while (!text.empty()) {
    if (text.front() == '"') {
      text.remove_prefix(QuotedLength(text));
      continue;
    }
    char at = text.front();
    text.remove_prefix(1);
    if (at == '@') {
      symbols.push_back(TakeName(text));
    }
  }
  return symbols;
}

int DepthStep(char at) {
  if (absl::StrContains("([{", at)) {
    return 1;
  }
  return absl::StrContains(")]}", at) ? -1 : 0;
}

// The text of a call, after the word `call`.
struct CallText {
  std::string_view callee;  // Its symbol, or empty for a pointer or assembly.
  std::string_view assembly;
  std::string_view rest;  // From the ( of its arguments.
};

// What is called stands outside any bracket, with the ( of its arguments right
// after it; a type does not.
CallText ParseCall(std::string_view text) {
  CallText call;
  int depth = 0;
  while (!text.empty()) {
    if (depth == 0 && absl::ConsumePrefix(&text, "asm ")) {
      call.assembly = text;
      return call;
    }
    char at = text.front();
    if (at == '"') {
      text.remove_prefix(QuotedLength(text));
      continue;
    }
    text.remove_prefix(1);
    depth += DepthStep(at);
    if (at != '@' && at != '%') {
      continue;
    }
    std::string_view name = TakeName(text);
    if (depth == 0 && absl::StartsWith(text, "(")) {
      call.callee = at == '@' ? name : "";
      call.rest = text;
      return call;
    }
  }
  return call;
}

// The values of the arguments in `text`, which begins with their (: of each
// its last word, such as %5.
std::vector<std::string_view> ArgumentValues(std::string_view text) {
  std::vector<std::string_view> values;
  int depth = 0;
  size_t word = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '"') {
      i += QuotedLength(text.substr(i)) - 1;
      continue;
    }
    if (text[i] == ' ' && depth == 1) {
      word = i + 1;
    }
    depth += DepthStep(text[i]);
    if (depth == 0 || (depth == 1 && text[i] == ',')) {
      values.push_back(text.substr(word, i - word));
    }
    if (depth == 0) {
      break;
    }
  }
  return values;
}

bool TakesACallThatMayBlock(std::string_view symbol) {
  return absl::StartsWith(symbol, "_ZN2co8BlockingC") ||
         absl::StartsWith(symbol, "_ZN2co6OnRingC");
}

bool MakesAFunctionRef(std::string_view symbol) {
  return absl::StartsWith(symbol, "_ZN4absl") &&
         absl::StrContains(symbol, "11FunctionRefI");
}

struct RawUse {
  std::string name;
  std::string debug;  // The number of its DILocation.
  std::string made;   // The variable that a FunctionRef is made in.
};

struct Block {
  std::vector<RawUse> uses;
  std::vector<std::string> pointer_calls;  // As RawUse::debug.
  std::vector<std::string> next;
  bool ends_the_process = false;
};

// A function while its lines are read.
struct Body {
  std::string name;
  std::string attributes;  // The number of its group.
  std::string debug;       // The number of its DISubprogram.
  absl::btree_map<std::string, Block> blocks;
  std::string block;  // The one that is being read.
  // The variable of the function that a value was read from.
  absl::flat_hash_map<std::string, std::string> variable_of;
  // The variables whose FunctionRef goes to co::Blocking or co::OnRing.
  absl::flat_hash_set<std::string> handed;
};

// Marks each block whose every way on ends the process.
void SpreadEnds(absl::btree_map<std::string, Block> &blocks) {
  bool changed = true;
  while (changed) {
    changed = false;
    for (auto &[name, block] : blocks) {
      if (block.ends_the_process || block.next.empty()) {
        continue;
      }
      block.ends_the_process =
          absl::c_all_of(block.next, [&blocks](const std::string &next) {
            auto found = blocks.find(next);
            return found != blocks.end() && found->second.ends_the_process;
          });
      changed = changed || block.ends_the_process;
    }
  }
}

// Gives an invoke its place, which is at the end of its second line.
void PlaceInvoke(std::string_view debug, Block &block) {
  for (RawUse &use : block.uses) {
    use.debug = use.debug.empty() ? debug : use.debug;
  }
  for (std::string &call : block.pointer_calls) {
    call = call.empty() ? debug : call;
  }
}

class Reader {
 public:
  void Read(std::string_view line);
  CallGraph Finish() &&;

 private:
  void Begin(std::string_view line);
  void End();
  void ReadInstruction(std::string_view line);
  void ReadValue(std::string_view line);
  void ReadCall(std::string_view text, std::string_view debug);
  void ReadVariable(std::string_view line);
  void ReadMetadata(std::string_view line);
  std::string PlaceOf(const std::string &debug) const;

  bool in_body_ = false;
  Body body_;  // While in_body_.
  CallGraph graph_;
  // The groups of attributes that a coroutine has.
  absl::flat_hash_set<std::string> coroutine_attributes_;
  absl::flat_hash_map<std::string, std::string> attributes_of_;
  // Of debug information, by number: the line, the scope around it, the file.
  absl::flat_hash_map<std::string, std::string> lines_;
  absl::flat_hash_map<std::string, std::string> scopes_;
  absl::flat_hash_map<std::string, std::string> file_of_;
  absl::flat_hash_map<std::string, std::string> files_;
};

void Reader::Read(std::string_view line) {
  static const absl::NoDestructor<RE2> kAttributes(
      R"(^attributes #(\d+) = \{.*\bpresplitcoroutine\b)");
  std::string group;
  if (in_body_) {
    ReadInstruction(line);
  } else if (absl::StartsWith(line, "define ")) {
    Begin(line);
  } else if (absl::StartsWith(line, "declare ")) {
    std::vector<std::string_view> symbols = SymbolsIn(line);
    if (!symbols.empty()) {
      graph_.declared.emplace(symbols.front());
    }
  } else if (absl::StartsWith(line, "@")) {
    ReadVariable(line);
  } else if (absl::StartsWith(line, "!")) {
    ReadMetadata(line);
  } else if (RE2::PartialMatch(line, *kAttributes, &group)) {
    coroutine_attributes_.insert(group);
  }
}

void Reader::Begin(std::string_view line) {
  static const absl::NoDestructor<RE2> kAttributes(R"(\) .*?#(\d+) )");
  static const absl::NoDestructor<RE2> kDebug(R"( !dbg !(\d+) \{$)");
  body_ = Body();
  in_body_ = true;
  std::vector<std::string_view> symbols = SymbolsIn(line);
  if (!symbols.empty()) {
    body_.name = symbols.front();
  }
  RE2::PartialMatch(line, *kAttributes, &body_.attributes);
  RE2::PartialMatch(line, *kDebug, &body_.debug);
  body_.blocks.try_emplace("");
}

void Reader::ReadInstruction(std::string_view line) {
  static const absl::NoDestructor<RE2> kBlock(R"re(^("[^"]*"|[\w.$-]+):)re");
  static const absl::NoDestructor<RE2> kNext(
      R"re(\blabel %("[^"]*"|[\w.$-]+))re");
  static const absl::NoDestructor<RE2> kCall(
      R"(^\s+(?:%\S+ = )?(?:(?:tail|musttail|notail) )?(?:call|invoke) (.*))");
  static const absl::NoDestructor<RE2> kDebug(R"( !dbg !(\d+))");
  std::string_view text;
  if (line == "}") {
    End();
    return;
  }
  if (RE2::PartialMatch(line, *kBlock, &text)) {
    body_.block = text;
    body_.blocks.try_emplace(body_.block);
    return;
  }
  Block &block = body_.blocks[body_.block];
  if (absl::StartsWith(absl::StripLeadingAsciiWhitespace(line),
                       "unreachable")) {
    block.ends_the_process = true;
  }
  std::string_view debug;
  RE2::PartialMatch(line, *kDebug, &debug);
  std::string_view rest = line;
  if (absl::StartsWith(absl::StripLeadingAsciiWhitespace(line), "to label ")) {
    // Where an exception would go is no way on: a call that ends the process
    // has it too.
    PlaceInvoke(debug, block);
    rest = rest.substr(0, rest.find(" unwind "));
  }
  if (RE2::PartialMatch(line, *kCall, &text)) {
    ReadCall(text, debug);
  } else {
    for (std::string_view symbol : SymbolsIn(line)) {
      block.uses.push_back(
          {.name = std::string(symbol), .debug = std::string(debug)});
    }
    ReadValue(line);
  }
  while (RE2::FindAndConsume(&rest, *kNext, &text)) {
    block.next.emplace_back(text);
  }
}

void Reader::ReadValue(std::string_view line) {
  static const absl::NoDestructor<RE2> kVariable(R"(^\s+(%\S+) = alloca )");
  static const absl::NoDestructor<RE2> kFrom(
      R"(^\s+(%\S+) = (?:load|getelementptr) .*?\bptr (%[\w.$-]+))");
  std::string value;
  std::string from;
  if (RE2::PartialMatch(line, *kVariable, &value)) {
    std::string variable = value;
    body_.variable_of[value] = std::move(variable);
  } else if (RE2::PartialMatch(line, *kFrom, &value, &from)) {
    std::string variable = body_.variable_of[from];
    body_.variable_of[value] = std::move(variable);
  }
}

void Reader::ReadCall(std::string_view text, std::string_view debug) {
  Block &block = body_.blocks[body_.block];
  CallText call = ParseCall(text);
  if (!call.assembly.empty()) {
    if (absl::StrContains(call.assembly, "syscall")) {
      block.uses.push_back(
          {.name = std::string(kInlineSyscall), .debug = std::string(debug)});
    }
    return;
  }
  std::vector<std::string_view> values = ArgumentValues(call.rest);
  if (call.callee.empty()) {
    block.pointer_calls.emplace_back(debug);
  } else {
    RawUse use = {.name = std::string(call.callee),
                  .debug = std::string(debug)};
    if (MakesAFunctionRef(call.callee) && !values.empty()) {
      use.made = body_.variable_of[values.front()];
    }
    block.uses.push_back(std::move(use));
  }
  for (std::string_view symbol : SymbolsIn(call.rest)) {
    block.uses.push_back(
        {.name = std::string(symbol), .debug = std::string(debug)});
  }
  // A FunctionRef is passed as its two pointers, and the call is the last.
  if (TakesACallThatMayBlock(call.callee) && !values.empty()) {
    body_.handed.insert(body_.variable_of[values.back()]);
  }
}

void Reader::End() {
  SpreadEnds(body_.blocks);
  Definition &definition = graph_.definitions[body_.name];
  definition.place = body_.debug;
  for (auto &[name, block] : body_.blocks) {
    if (block.ends_the_process) {
      continue;
    }
    for (RawUse &use : block.uses) {
      if (absl::StartsWith(use.name, "llvm.") ||
          (!use.made.empty() && body_.handed.contains(use.made))) {
        continue;
      }
      definition.uses.push_back(
          {.name = std::move(use.name), .place = std::move(use.debug)});
    }
    absl::c_move(block.pointer_calls,
                 std::back_inserter(definition.pointer_calls));
  }
  attributes_of_[body_.name] = body_.attributes;
  in_body_ = false;
}

void Reader::ReadVariable(std::string_view line) {
  std::vector<std::string_view> symbols = SymbolsIn(line);
  if (symbols.size() < 2) {
    return;
  }
  Definition &definition = graph_.definitions[std::string(symbols.front())];
  for (size_t i = 1; i < symbols.size(); ++i) {
    definition.uses.push_back({.name = std::string(symbols[i]), .place = ""});
  }
}

void Reader::ReadMetadata(std::string_view line) {
  static const absl::NoDestructor<RE2> kLocation(
      R"(^!(\d+) = (?:distinct )?!DILocation\(line: (\d+),.* scope: !(\d+))");
  static const absl::NoDestructor<RE2> kFile(
      R"re(^!(\d+) = !DIFile\(filename: "([^"]*)")re");
  static const absl::NoDestructor<RE2> kScope(
      R"(^!(\d+) = (?:distinct )?!DI(?:Subprogram|LexicalBlock|LexicalBlockFile)\(.*\bfile: !(\d+))");
  static const absl::NoDestructor<RE2> kLine(R"([(, ]line: (\d+))");
  std::string number;
  std::string first;
  std::string second;
  if (RE2::PartialMatch(line, *kLocation, &number, &first, &second)) {
    lines_[number] = std::move(first);
    scopes_[number] = std::move(second);
  } else if (RE2::PartialMatch(line, *kFile, &number, &first)) {
    files_[number] = std::move(first);
  } else if (RE2::PartialMatch(line, *kScope, &number, &first)) {
    file_of_[number] = std::move(first);
    if (RE2::PartialMatch(line, *kLine, &second)) {
      lines_[number] = std::move(second);
    }
  }
}

std::string Reader::PlaceOf(const std::string &debug) const {
  auto line = lines_.find(debug);
  if (line == lines_.end()) {
    return "";
  }
  auto scope = scopes_.find(debug);
  auto file = file_of_.find(scope == scopes_.end() ? debug : scope->second);
  if (file == file_of_.end()) {
    return "";
  }
  auto name = files_.find(file->second);
  return name == files_.end() ? ""
                              : absl::StrCat(name->second, ":", line->second);
}

CallGraph Reader::Finish() && {
  for (auto &[name, definition] : graph_.definitions) {
    auto attributes = attributes_of_.find(name);
    definition.coroutine = attributes != attributes_of_.end() &&
                           coroutine_attributes_.contains(attributes->second);
    definition.place = PlaceOf(definition.place);
    for (Use &use : definition.uses) {
      use.place = PlaceOf(use.place);
    }
    for (std::string &place : definition.pointer_calls) {
      place = PlaceOf(place);
    }
  }
  return std::move(graph_);
}

}  // namespace

CallGraph ReadCallGraph(std::string_view module) {
  Reader reader;
  for (std::string_view line : absl::StrSplit(module, '\n')) {
    reader.Read(line);
  }
  return std::move(reader).Finish();
}

}  // namespace dcfs
