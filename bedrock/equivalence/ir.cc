// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/ir.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/fixed_array.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/functional/function_ref.h"
#include "absl/numeric/int128.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/equivalence/crux_proofs.h"
#include "bedrock/equivalence/twins.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {

namespace {

// source: C's char on every target of ours, 8 bits.
constexpr int kByte = 8;
// source: the System V ABI of x86-64: an address has 64 bits.
constexpr int kPointerBits = 64;
// source: C's __int128, the widest integer that is read. Clang takes one of
// more than 64 bits also to add a signed number and an unsigned one.
constexpr int kWideBits = 128;
// source: the ABI of x86-64: a `long double` is one of the x87, in 16 bytes.
constexpr int kLongDoubleBits = 80;

uint64_t RoundUp(uint64_t size, uint64_t alignment) {
  return (size + alignment - 1) / alignment * alignment;
}

bool IsNameCharacter(char c) {
  return absl::ascii_isalnum(static_cast<unsigned char>(c)) || c == '_' ||
         c == '.' || c == '$' || c == '-';
}

// Words, names with their % or @, numbers, texts ("..."), and marks of one
// character. `...` is one word.
class Tokens {
 public:
  explicit Tokens(std::string_view text ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : text_(text) {
    Advance();
  }

  std::string_view token() const { return token_; }
  // Whether a line begins with it.
  bool begins_line() const { return begins_line_; }
  bool at_end() const { return token_.empty(); }

  std::string_view Take() {
    std::string_view token = token_;
    Advance();
    return token;
  }
  bool TakeIf(std::string_view token) {
    if (token_ != token) return false;
    Advance();
    return true;
  }
  absl::Status Expect(std::string_view token) {
    if (TakeIf(token)) return absl::OkStatus();
    return Unknown(absl::StrCat("no ", token));
  }
  // To the end of the function that begins here.
  void SkipFunction() {
    while (!at_end() && !(begins_line_ && token_ == "}")) Advance();
    Advance();
  }
  void SkipLine() {
    do {
      Advance();
    } while (!at_end() && !begins_line_);
  }
  // Nothing if the line is over already.
  void SkipLineRest() {
    while (!at_end() && !begins_line_) Advance();
  }
  // Whether a colon follows the token.
  bool IsLabel() const {
    return at_ < text_.size() && text_[at_] == ':' &&
           (IsNameCharacter(token_[0]) || token_[0] == '"');
  }
  absl::Status Unknown(std::string_view what) const {
    auto line = 1 + absl::c_count(text_.substr(0, at_), '\n');
    return UnimplementedErrorBuilder()
           << "line " << line << ": " << what << " at '" << token_ << "'";
  }

 private:
  void Advance() {
    SkipSpace();
    size_t begin = at_;
    if (at_ == text_.size()) {
      token_ = {};
      return;
    }
    char c = text_[at_++];
    if ((c == '%' || c == '@' || c == '!' || c == '#' || c == 'c') &&
        at_ < text_.size() && text_[at_] == '"') {
      c = text_[at_++];
    }
    if (c == '"') {
      at_ = std::min(text_.find('"', at_), text_.size() - 1) + 1;
    } else if (IsNameCharacter(c) || c == '%' || c == '@' || c == '!' ||
               c == '#' || c == '+') {
      bool is_number =
          absl::ascii_isdigit(static_cast<unsigned char>(c)) || c == '-';
      while (IsPartOfWord(is_number)) ++at_;
    }
    token_ = text_.substr(begin, at_ - begin);
  }

  // To the next token, past any comment. Within a line LLVM writes those of C.
  void SkipSpace() {
    begins_line_ = at_ == 0;
    while (at_ < text_.size()) {
      char c = text_[at_];
      if (c == '\n') begins_line_ = true;
      if (c == ';') {
        at_ = std::min(text_.find('\n', at_), text_.size());
      } else if (text_.substr(at_).starts_with("/*")) {
        at_ = std::min(text_.find("*/", at_), text_.size() - 2) + 2;
      } else if (absl::ascii_isspace(static_cast<unsigned char>(c))) {
        ++at_;
      } else {
        break;
      }
    }
  }

  // Whether the word goes on. The sign of 1.500000e+00 is part of the number.
  bool IsPartOfWord(bool is_number) const {
    return at_ < text_.size() &&
           (IsNameCharacter(text_[at_]) ||
            (is_number && text_[at_] == '+' && text_[at_ - 1] == 'e'));
  }

  std::string_view text_;
  size_t at_ = 0;
  std::string_view token_;
  bool begins_line_ = false;
};

// Without its % or @ and quotation marks.
std::string NameOf(std::string_view token) {
  token = token.substr(std::min(token.size(), size_t{1}));
  if (token.starts_with('"')) token = token.substr(1, token.size() - 2);
  return std::string(token);
}

// Whether the symbol of `name` stands in `assembly`, not as a part of another.
bool Names(std::string_view assembly, std::string_view name) {
  // Before a name that is a symbol as it is.
  absl::ConsumePrefix(&name, "\\01");
  return absl::StrContains(assembly, name) &&
         RE2::PartialMatch(assembly,
                           absl::StrCat(R"((^|[^\w.$]))", RE2::QuoteMeta(name),
                                        R"(($|[^\w.$]))"));
}

// Of the float that `number` is. A cast would change what is no number.
uint32_t BitsOfFloat(double number) {
  if (!std::isnan(number)) {
    return std::bit_cast<uint32_t>(static_cast<float>(number));
  }
  // source: IEEE 754: the fraction of a float is the first part of the one of a
  // double. What stands before it is the sign, and the same as of infinity.
  constexpr int kFraction = std::numeric_limits<float>::digits - 1;
  constexpr int kCut = std::numeric_limits<double>::digits - 1 - kFraction;
  constexpr float kInfinity = std::numeric_limits<float>::infinity();
  float infinity = std::signbit(number) ? -kInfinity : kInfinity;
  uint64_t fraction = std::bit_cast<uint64_t>(number) >> kCut;
  return std::bit_cast<uint32_t>(infinity) |
         static_cast<uint32_t>(fraction & ((uint64_t{1} << kFraction) - 1));
}

// How a read of a register is named, as assembly is by its text.
constexpr std::string_view kReadRegister = "the register";
// How a write of one is named until it is known to change nothing.
constexpr std::string_view kWriteRegister = "a write to a register";

// Whether the one result of `assembly` is what the stack pointer has then.
bool GivesStackPointer(const Instruction &assembly) {
  if (assembly.callee.kind != Value::Kind::kAssembly) return false;
  // The last text is what it takes and gives. No text has a quote in it.
  std::vector<std::string_view> texts =
      absl::StrSplit(assembly.callee.name, '"');
  if (texts.size() < 2) return false;
  std::string_view constraints = texts[texts.size() - 2];
  return absl::ConsumePrefix(&constraints, "={rsp}") &&
         (constraints.empty() || constraints.starts_with(','));
}

// Whether something in `function` may go to `block`. Clang writes `br i1
// false`.
bool IsReached(const Function &function, std::string_view block) {
  auto goes_there = [&](const Block &from) {
    if (from.instructions.empty()) return true;
    const Instruction &last = from.instructions.back();
    bool is_known = last.code == Code::kBranch && !last.operands.empty() &&
                    last.operands[0].kind == Value::Kind::kNumber;
    if (is_known) {
      return last.labels[last.operands[0].number == 0 ? 1 : 0] == block;
    }
    return absl::c_linear_search(last.labels, block);
  };
  return function.blocks.front().name == block ||
         absl::c_any_of(function.blocks, goes_there);
}

// The one value that a phi of `block` can give to the register `name`, or
// nothing.
std::optional<Value> OnlyValue(const Function &function, const Block &block,
                               std::string_view name) {
  auto phi = absl::c_find_if(block.instructions, [&](const auto &made) {
    return made.code == Code::kPhi && made.result == name;
  });
  if (phi == block.instructions.end()) return std::nullopt;
  std::vector<Value> values;
  for (size_t i = 0; i < phi->labels.size(); ++i) {
    if (!IsReached(function, phi->labels[i])) continue;
    values.push_back(phi->operands[i]);
  }
  if (values.size() != 1) return std::nullopt;
  return values[0];
}

// A call through a constant pointer to a member is one of that member. Clang
// writes both ways of calling one, and never goes to that of a virtual one.
void NameMembers(Function &function) {
  for (Block &block : function.blocks) {
    for (Instruction &call : block.instructions) {
      if (call.code != Code::kCall) continue;
      if (call.callee.kind != Value::Kind::kRegister) continue;
      std::optional<Value> callee =
          OnlyValue(function, block, call.callee.name);
      if (callee.has_value() && callee->kind == Value::Kind::kGlobal &&
          callee->number == 0) {
        call.callee = *std::move(callee);
      }
    }
  }
}

class Parser {
 public:
  enum class Mode : uint8_t {
    kStrict,
    kLenient,       // what is not known is listed
    kWholeProgram,  // strict, but for what a linker may replace
  };
  Parser(std::string_view text ABSL_ATTRIBUTE_LIFETIME_BOUND,
         std::span<const std::string> entries ABSL_ATTRIBUTE_LIFETIME_BOUND,
         Mode mode,
         std::span<const std::string> without_body
             ABSL_ATTRIBUTE_LIFETIME_BOUND = {})
      : tokens_(text),
        entries_(entries),
        without_body_(without_body),
        mode_(mode) {}

  absl::StatusOr<Module> Parse() {
    void_ = NewType({.kind = Type::Kind::kVoid});
    pointer_ = NewType({.kind = Type::Kind::kPointer, .bits = kPointerBits});
    double_ = NewType({.kind = Type::Kind::kFloat, .bits = kPointerBits});
    long_double_ =
        NewType({.kind = Type::Kind::kFloat, .bits = kLongDoubleBits});
    types_of_words_ = {{"void", void_},
                       {"ptr", pointer_},
                       {"float", NewType({.kind = Type::Kind::kFloat,
                                          .bits = kPointerBits / 2})},
                       {"double", double_},
                       {"x86_fp80", long_double_},
                       {"token", NewType({.kind = Type::Kind::kToken})}};
    while (!tokens_.at_end()) RETURN_IF_ERROR(ParseLine());
    RETURN_IF_ERROR(names_);
    OpenAliased();
    NameTypes();
    ReplaceAliases();
    RETURN_IF_ERROR(LeaveOutWhatAssemblyMayDefine());
    RETURN_IF_ERROR(entries_.empty() ? CheckTypes() : KeepNeeded());
    for (auto &[name, function] : module_.functions) {
      RETURN_IF_ERROR(CheckNames(function));
      NameAllAttributes(function);
    }
    for (const Promised &load : promised_) {
      if (!module_.functions.contains(load.function)) continue;
      RETURN_IF_ERROR(SetPromised(load));
    }
    RETURN_IF_ERROR(CheckAddresses());
    return std::move(module_);
  }

 private:
  // One that begins here, or more if it goes on.
  absl::Status ParseLine() {
    std::string_view token = tokens_.token();
    if (token == "source_filename" || token == "target" ||
        token.starts_with('$')) {
      tokens_.SkipLine();
      return absl::OkStatus();
    }
    if (token == "module") return ParseAssembly();
    if (token == "attributes") {
      ParseGroup();
      return absl::OkStatus();
    }
    if (token.starts_with('!')) return ParseMetadata();
    if (token.starts_with('%')) {
      return ParseOne([this] { return ParseStruct(); });
    }
    if (token.starts_with('@')) {
      return ParseOne([this] { return ParseGlobal(); });
    }
    if (token == "declare" || token == "define") {
      return ParseOne([this] { return ParseFunction(); });
    }
    return tokens_.Unknown("an unknown line");
  }

  // The rest of `module asm "nop"`, where what it is compiled for may stand in
  // parentheses, and more texts behind the first one.
  absl::Status ParseAssembly() {
    tokens_.Take();
    RETURN_IF_ERROR(tokens_.Expect("asm"));
    if (tokens_.token() == "(") TakeParentheses();
    if (!tokens_.token().starts_with('"')) return tokens_.Unknown("no text");
    while (tokens_.token().starts_with('"')) {
      ASSIGN_OR_RETURN(std::string text, TakeText());
      absl::StrAppend(&module_.assembly, text, "\n");
    }
    return absl::OkStatus();
  }

  // What the program only declares and its assembly names is not known, as it
  // may be defined there. Nobody asks for the body of what is `without_body_`.
  absl::Status LeaveOutWhatAssemblyMayDefine() {
    if (mode_ == Mode::kWholeProgram) return absl::OkStatus();
    std::vector<std::string> named;
    auto add = [&](const std::string &name, bool is_defined) {
      if (!is_defined && Names(module_.assembly, name) &&
          !absl::c_linear_search(without_body_, name)) {
        named.push_back(name);
      }
    };
    for (const auto &[name, function] : module_.functions) {
      add(name, !function.blocks.empty());
    }
    for (const auto &[name, global] : module_.globals) {
      add(name, global.is_defined);
    }
    for (const std::string &name : named) {
      std::string why = "the assembly of the program may define it";
      if (entries_.empty()) {
        return UnimplementedErrorBuilder() << name << ": " << why;
      }
      unread_.emplace(name, std::move(why));
    }
    return absl::OkStatus();
  }

  // That each type that is used has a line.
  absl::Status CheckTypes() const {
    for (const auto &[name, type] : module_.structs) {
      if (!type->is_defined) {
        return UnimplementedErrorBuilder() << "an unknown type " << name;
      }
    }
    return absl::OkStatus();
  }

  // That each address in a variable is of something, and no constant one is
  // past its end.
  absl::Status CheckAddresses() const {
    for (const auto &[name, global] : module_.globals) {
      for (const auto &[offset, address] : global.addresses) {
        RETURN_IF_ERROR(CheckName(address, {}));
      }
    }
    for (const Value &address : inside_) {
      auto global = module_.globals.find(address.name);
      if (global != module_.globals.end() && global->second.is_defined &&
          address.number > global->second.bytes.size()) {
        return UnimplementedErrorBuilder()
               << "an address outside of " << address.name;
      }
    }
    return absl::OkStatus();
  }

  // Calls `parse` for a function, a variable or a type. If only some are
  // needed, one that is not known here is an error only if it is one of those.
  absl::Status ParseOne(absl::FunctionRef<absl::Status()> parse) {
    if (entries_.empty()) return parse();
    Tokens begin = tokens_;
    absl::Status names = names_;
    size_t promised = promised_.size();
    used_.clear();
    absl::Status status = parse();
    if (status.ok()) status = names_;
    std::string name = NameOfLine(begin);
    // What LLVM gives a meaning is needed though nothing names it.
    bool is_needed = begin.token().starts_with("@llvm.");
    if (!status.ok() && is_needed) return status;
    if (!status.ok()) {
      names_ = std::move(names);
      promised_.resize(promised);
      bool is_function = begin.token() == "define";
      tokens_ = begin;
      is_function ? tokens_.SkipFunction() : tokens_.SkipLine();
      unread_.emplace(std::move(name), absl::StrCat(status));
      return absl::OkStatus();
    }
    types_of_[name] = std::move(used_);
    return absl::OkStatus();
  }

  // What the line that begins at `tokens` is about. A type has its mark, as a
  // function may have the same name.
  static std::string NameOfLine(Tokens tokens) {
    bool is_type = tokens.token().starts_with('%');
    while (!is_type && !tokens.token().starts_with('@') && !tokens.at_end()) {
      tokens.Take();
    }
    return absl::StrCat(is_type ? "%" : "", NameOf(tokens.token()));
  }

  // Whether something in `type` is not known.
  // NOLINTBEGIN(misc-no-recursion): it goes as deep as types are in types.
  static const Type *absl_nullable FindUnknown(
      TypeRef type ABSL_ATTRIBUTE_LIFETIME_BOUND) {
    if (type->kind == Type::Kind::kStruct && !type->is_defined) return type;
    for (TypeRef member : type->members) {
      if (const Type *unknown = FindUnknown(member)) return unknown;
    }
    return nullptr;
  }
  // NOLINTEND(misc-no-recursion)

  void DropBody(const std::string &name) {
    auto function = module_.functions.find(name);
    if (function == module_.functions.end()) return;
    function->second.blocks.clear();
    function->second.block_index.clear();
    types_of_.erase(name);
    std::erase_if(promised_,
                  [&](const Promised &load) { return load.function == name; });
  }

  // Drops what the entries do not need.
  absl::Status KeepNeeded() {
    for (const std::string &name : without_body_) DropBody(name);
    absl::btree_set<std::string> needed = NeededBy(module_, entries_);
    if (mode_ == Mode::kLenient) {
      module_.constructors.clear();
    } else {
      KeepConstructors(needed);
    }
    std::vector<std::string> unknown;
    for (const std::string &name : needed) {
      std::string why = WhyUnknown(name);
      if (why.empty()) continue;
      if (mode_ == Mode::kLenient && !absl::c_linear_search(entries_, name)) {
        module_.unread.emplace(name, why);
      } else {
        unknown.push_back(absl::StrCat(name, ": ", why));
      }
    }
    for (const auto &[name, why] : module_.unread) needed.erase(name);
    if (!unknown.empty()) {
      return UnimplementedErrorBuilder() << absl::StrJoin(unknown, "\n");
    }
    auto is_dropped = [&](const auto &named) {
      return !needed.contains(named.first);
    };
    absl::erase_if(module_.functions, is_dropped);
    absl::erase_if(module_.globals, is_dropped);
    absl::erase_if(module_.structs, [](const auto &named) {
      return FindUnknown(named.second) != nullptr;
    });
    // Named by what is known.
    for (const auto &[name, why] : module_.unread) {
      module_.functions.emplace(name, Function{.name = name, .result = void_});
    }
    return absl::OkStatus();
  }

  // What runs before the entries matters if it uses a variable that is needed,
  // or something that is not known. What it uses is then needed, too.
  void KeepConstructors(absl::btree_set<std::string> &needed) {
    std::vector<Constructor> open = std::move(module_.constructors);
    absl::FixedArray<bool> is_kept(open.size(), false);
    for (bool changed = true; changed;) {
      changed = false;
      for (size_t i = 0; i < open.size(); ++i) {
        std::array root = {open[i].function};
        absl::btree_set<std::string> used = NeededBy(module_, root);
        if (is_kept[i] || !Matters(used, needed)) continue;
        is_kept[i] = true;
        changed = true;
        needed.insert(used.begin(), used.end());
      }
    }
    module_.constructors.clear();
    for (size_t i = 0; i < open.size(); ++i) {
      if (is_kept[i]) module_.constructors.push_back(std::move(open[i]));
    }
  }

  bool Matters(const absl::btree_set<std::string> &used,
               const absl::btree_set<std::string> &needed) const {
    return absl::c_any_of(used, [&](const std::string &name) {
      auto global = module_.globals.find(name);
      return unread_.contains(name) ||
             (global != module_.globals.end() && !global->second.is_constant &&
              needed.contains(name));
    });
  }

  // Why the function or the variable `name` is not known, or nothing if it is.
  std::string WhyUnknown(const std::string &name) const {
    if (auto found = unread_.find(name); found != unread_.end()) {
      return found->second;
    }
    auto types = types_of_.find(name);
    if (types == types_of_.end()) return "";
    for (TypeRef type : types->second) {
      const Type *inner = FindUnknown(type);
      if (inner == nullptr) continue;
      auto why = unread_.find(absl::StrCat("%", inner->name));
      return absl::StrCat("the type ", inner->name, ": ",
                          why == unread_.end() ? "opaque" : why->second);
    }
    return "";
  }

  // What is said of an instruction by the metadata `name`, which comes later:
  // of a load, that its number is in the range there, or a multiple of it, and
  // of a read or a write of a register, which one it is.
  struct Promised {
    enum class Kind : uint8_t { kRange, kMultiple, kRegister, kStackPointer };
    std::string function = {};
    size_t block = 0;
    size_t instruction = 0;
    Kind kind = Kind::kRange;
    std::string name = {};
  };

  absl::Status SetPromised(const Promised &load) {
    using enum Promised::Kind;
    if (load.kind == kStackPointer) {
      auto text = texts_.find(load.name);
      if (text != texts_.end() && text->second == "!\"rsp\"") {
        return absl::OkStatus();
      }
      return UnimplementedErrorBuilder()
             << kWriteRegister << " that is not the stack pointer";
    }
    const std::vector<uint64_t> &numbers = numbers_[load.name];
    Instruction &instruction = module_.functions.at(load.function)
                                   .blocks[load.block]
                                   .instructions[load.instruction];
    if (load.kind == kRegister) {
      auto text = texts_.find(load.name);
      if (text == texts_.end()) {
        return UnimplementedErrorBuilder() << "an unknown register";
      }
      absl::StrAppend(&instruction.callee.name, " ", text->second);
    } else if (load.kind == kRange && numbers.size() == 2 &&
               numbers[0] < numbers[1]) {
      instruction.range = std::pair(numbers[0], numbers[1]);
    } else if (load.kind == kMultiple && numbers.size() == 1 &&
               numbers[0] > 0) {
      instruction.multiple = numbers[0];
    } else {
      return UnimplementedErrorBuilder() << "an unknown range " << load.name;
    }
    return absl::OkStatus();
  }

  TypeRef NewType(Type type) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    module_.types.push_back(std::move(type));
    return &module_.types.back();
  }

  TypeRef Integer(int bits) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    const Type *&type = integers_[bits];
    if (type == nullptr) {
      type = NewType({.kind = Type::Kind::kInteger, .bits = bits});
    }
    return type;
  }

  // The name that the next token has to be. One that begins with another mark,
  // and a global one with a colon, is refused: terms give those a meaning.
  std::string TakeName() {
    std::string_view token = tokens_.token();
    std::string name = NameOf(token);
    bool is_name = (token.starts_with('%') || token.starts_with('@')) &&
                   !name.empty() && IsNameCharacter(name[0]) &&
                   (token[0] == '%' || !absl::StrContains(name, ':'));
    if (!is_name && names_.ok()) names_ = tokens_.Unknown("no name");
    tokens_.Take();
    return name;
  }

  // That something has the name that `value` is.
  absl::Status CheckName(
      const Value &value,
      const absl::flat_hash_set<std::string> &registers) const {
    bool is_known = value.kind == Value::Kind::kRegister
                        ? registers.contains(value.name)
                        : value.kind != Value::Kind::kGlobal ||
                              module_.globals.contains(value.name) ||
                              module_.functions.contains(value.name);
    if (is_known) return absl::OkStatus();
    return UnimplementedErrorBuilder() << "an unknown name " << value.name;
  }

  // That each name that is used is there. Whoever runs the function relies on
  // it, and on what LLVM checks: that a register is set before it is used, and
  // that a phi has each block before its own.
  absl::Status CheckNames(const Function &function) {
    absl::flat_hash_set<std::string> registers;
    for (const Value &parameter : function.parameters) {
      registers.insert(parameter.name);
    }
    for (const Block &block : function.blocks) {
      for (const Instruction &instruction : block.instructions) {
        registers.insert(instruction.result);
      }
    }
    for (const Block &block : function.blocks) {
      for (const Instruction &instruction : block.instructions) {
        RETURN_IF_ERROR(CheckName(instruction.callee, registers));
        for (const Value &operand : instruction.operands) {
          RETURN_IF_ERROR(CheckName(operand, registers));
        }
        for (const std::string &label : instruction.labels) {
          if (!function.block_index.contains(label)) {
            return UnimplementedErrorBuilder() << "an unknown block " << label;
          }
        }
      }
    }
    return absl::OkStatus();
  }

  // A struct may be used before its line.
  Type &Named(const std::string &name) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    if (auto found = named_.find(name); found != named_.end()) {
      return *found->second;
    }
    module_.types.push_back(
        {.kind = Type::Kind::kStruct, .name = name, .is_defined = false});
    named_[name] = &module_.types.back();
    module_.structs.emplace(name, &module_.types.back());
    return module_.types.back();
  }

  absl::Status ParseStruct() {
    Type &type = Named(TakeName());
    RETURN_IF_ERROR(tokens_.Expect("="));
    RETURN_IF_ERROR(tokens_.Expect("type"));
    // One that nothing looks into: its use is an error.
    if (tokens_.TakeIf("opaque")) {
      module_.structs.erase(type.name);
      return absl::OkStatus();
    }
    ASSIGN_OR_RETURN(TypeRef body, ParseType());
    if (body->kind != Type::Kind::kStruct) return tokens_.Unknown("no struct");
    type.members = body->members;
    type.is_packed = body->is_packed;
    type.is_defined = true;
    return absl::OkStatus();
  }

  // NOLINTBEGIN(misc-no-recursion): it goes as deep as the text nests.
  // The rest of `{ i32, ptr }`, or of `<{ i32, ptr }>`.
  absl::StatusOr<TypeRef> ParseMembers(bool is_packed) {
    Type type = {.kind = Type::Kind::kStruct, .is_packed = is_packed};
    while (!tokens_.TakeIf("}")) {
      ASSIGN_OR_RETURN(TypeRef member, ParseType());
      type.members.push_back(member);
      tokens_.TakeIf(",");
    }
    if (is_packed) RETURN_IF_ERROR(tokens_.Expect(">"));
    return NewType(std::move(type));
  }

  // The rest of `[4 x i32]`.
  absl::StatusOr<TypeRef> ParseArray() {
    Type type = {.kind = Type::Kind::kArray};
    if (!absl::SimpleAtoi(tokens_.Take(), &type.count)) {
      return tokens_.Unknown("no size");
    }
    RETURN_IF_ERROR(tokens_.Expect("x"));
    ASSIGN_OR_RETURN(TypeRef member, ParseType());
    type.members.push_back(member);
    RETURN_IF_ERROR(tokens_.Expect("]"));
    return NewType(std::move(type));
  }

  // The rest of `<4 x i32>`.
  absl::StatusOr<TypeRef> ParseVector() {
    Type type = {.kind = Type::Kind::kVector};
    if (!absl::SimpleAtoi(tokens_.Take(), &type.count) || type.count == 0) {
      return tokens_.Unknown("no size of a vector");
    }
    RETURN_IF_ERROR(tokens_.Expect("x"));
    ASSIGN_OR_RETURN(TypeRef member, ParseType());
    if (!IsScalar(member)) return tokens_.Unknown("no element of a vector");
    type.members.push_back(member);
    RETURN_IF_ERROR(tokens_.Expect(">"));
    return NewType(std::move(type));
  }

  absl::StatusOr<TypeRef> ParseType() {
    std::string_view token = tokens_.Take();
    int bits = 0;
    auto word = types_of_words_.find(token);
    if (word != types_of_words_.end()) return Known(word->second);
    if (token.starts_with('i') && absl::SimpleAtoi(token.substr(1), &bits)) {
      if (bits > kWideBits) {
        return tokens_.Unknown("a wide integer");
      }
      return Integer(bits);
    }
    if (token.starts_with('%')) {
      used_.push_back(&Named(NameOf(token)));
      return used_.back();
    }
    if (token == "[") return ParseArray();
    if (token == "{") return ParseMembers(false);
    if (token == "<") {
      return tokens_.TakeIf("{") ? ParseMembers(true) : ParseVector();
    }
    return tokens_.Unknown(absl::StrCat("the type ", token));
  }
  // NOLINTEND(misc-no-recursion)

  // NOLINTBEGIN(misc-no-recursion): it goes as deep as the text nests.
  absl::StatusOr<Value> ParseValue(TypeRef type) {
    std::string_view token = tokens_.Take();
    Value value = {.type = type};
    if (token.starts_with('%')) {
      value.kind = Value::Kind::kRegister;
      value.name = NameOf(token);
      return value;
    }
    if (token.starts_with('@')) {
      value.kind = Value::Kind::kGlobal;
      value.name = NameOf(token);
      return value;
    }
    bool is_no_token = token == "none" && type->kind == Type::Kind::kToken;
    if (token == "undef" || token == "poison" || is_no_token) {
      value.kind = Value::Kind::kUndefined;
      return value;
    }
    if (token == "getelementptr") return ParseConstantAddress();
    if (token == "ptrtoint" || token == "inttoptr") return ParseSameBits();
    if (token == "sub") return ParseBefore();
    if (type->kind == Type::Kind::kVector ||
        type->kind == Type::Kind::kStruct) {
      return ParseElements(type, token);
    }
    value.kind = Value::Kind::kNumber;
    if (type->kind == Type::Kind::kFloat) return ParseFloat(type, token);
    if (token == "null" || token == "false") return value;
    if (token == "true") {
      value.number = 1;
      return value;
    }
    return ParseInteger(type, token);
  }

  // The rest of `getelementptr (%struct.a, ptr @b, i64 1, i32 2)`.
  absl::StatusOr<Value> ParseConstantAddress() {
    bool in_bounds = false;
    while (tokens_.token() != "(" && !tokens_.at_end()) {
      in_bounds = in_bounds || tokens_.token() == "inbounds";
      // Which entries of a virtual table are read by it.
      if (tokens_.Take() == "inrange") TakeParentheses();
    }
    RETURN_IF_ERROR(tokens_.Expect("("));
    ASSIGN_OR_RETURN(TypeRef indexed, ParseType());
    RETURN_IF_ERROR(tokens_.Expect(","));
    ASSIGN_OR_RETURN(Value value, ParseTypedValue());
    std::vector<uint64_t> indices;
    while (tokens_.TakeIf(",")) {
      ASSIGN_OR_RETURN(Value index, ParseTypedValue());
      if (index.kind != Value::Kind::kNumber) {
        return tokens_.Unknown("an unknown index");
      }
      indices.push_back(index.number);
    }
    RETURN_IF_ERROR(tokens_.Expect(")"));
    if (value.kind != Value::Kind::kGlobal || indices.empty()) {
      return tokens_.Unknown("an unknown address");
    }
    ASSIGN_OR_RETURN(uint64_t distance, DistanceOf(indexed, indices));
    value.number += distance;
    if (in_bounds) inside_.push_back(value);
    return value;
  }
  // NOLINTEND(misc-no-recursion)

  absl::StatusOr<uint64_t> DistanceOf(TypeRef indexed,
                                      std::span<const uint64_t> indices) const {
    uint64_t distance = indices[0] * SizeOf(indexed);
    for (uint64_t index : indices.subspan(1)) {
      if (indexed->kind == Type::Kind::kStruct) {
        if (index >= indexed->members.size()) {
          return tokens_.Unknown("an unknown member");
        }
        distance += OffsetOf(indexed, index);
        indexed = indexed->members[index];
      } else if (indexed->kind == Type::Kind::kArray) {
        indexed = indexed->members[0];
        distance += index * SizeOf(indexed);
      } else {
        return tokens_.Unknown("an unknown index");
      }
    }
    return distance;
  }

  // The rest of `ptrtoint (ptr @a to i64)`.
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as the text nests.
  absl::StatusOr<Value> ParseSameBits() {
    RETURN_IF_ERROR(tokens_.Expect("("));
    ASSIGN_OR_RETURN(Value value, ParseTypedValue());
    RETURN_IF_ERROR(tokens_.Expect("to"));
    ASSIGN_OR_RETURN(TypeRef made, ParseType());
    RETURN_IF_ERROR(tokens_.Expect(")"));
    if (made->bits != kPointerBits || Known(value.type)->bits != made->bits) {
      return tokens_.Unknown("a part of an address");
    }
    value.type = made;
    return value;
  }

  // The rest of `sub (i64 ptrtoint (ptr @a to i64), i64 1)`: clang has it in
  // each call by a pointer to a member, for one that is virtual.
  // NOLINTNEXTLINE(misc-no-recursion): it goes as deep as the text nests.
  absl::StatusOr<Value> ParseBefore() {
    RETURN_IF_ERROR(tokens_.Expect("("));
    ASSIGN_OR_RETURN(Value value, ParseTypedValue());
    RETURN_IF_ERROR(tokens_.Expect(","));
    ASSIGN_OR_RETURN(Value distance, ParseTypedValue());
    RETURN_IF_ERROR(tokens_.Expect(")"));
    if (value.kind != Value::Kind::kGlobal ||
        distance.kind != Value::Kind::kNumber) {
      return tokens_.Unknown("an unknown address");
    }
    value.number -= distance.number;
    return value;
  }

  absl::StatusOr<Value> ParseInteger(TypeRef type,
                                     std::string_view token) const {
    Value value = {.kind = Value::Kind::kNumber, .type = type};
    absl::uint128 number = 0;
    absl::int128 negative = 0;
    if (!absl::SimpleAtoi(token, &number)) {
      if (!absl::SimpleAtoi(token, &negative)) {
        return tokens_.Unknown(absl::StrCat("the value ", token));
      }
      number = static_cast<absl::uint128>(negative);
    }
    value.number = absl::Uint128Low64(number);
    uint64_t high = absl::Uint128High64(number);
    if (type->bits > kPointerBits) {
      value.high = high & (~uint64_t{0} >> (kWideBits - type->bits));
    } else if (high != 0 && high != ~uint64_t{0}) {
      return tokens_.Unknown("a number that is too large");
    }
    return value;
  }

  // The value of a vector or a struct, which begins with `token`.
  // NOLINTBEGIN(misc-no-recursion): it goes as deep as the text nests.
  absl::StatusOr<Value> ParseElements(TypeRef type, std::string_view token) {
    Value value = {.kind = Value::Kind::kElements, .type = type};
    bool is_vector = type->kind == Type::Kind::kVector;
    if (token == "zeroinitializer") return ZerosOf(type);
    if (token == "splat" && is_vector) {
      RETURN_IF_ERROR(tokens_.Expect("("));
      ASSIGN_OR_RETURN(Value one, ParseElement());
      value.elements.assign(type->count, one);
      RETURN_IF_ERROR(tokens_.Expect(")"));
      return value;
    }
    if (token != (is_vector ? "<" : "{")) return tokens_.Unknown("no value");
    for (size_t i = 0; i < ElementsOf(type); ++i) {
      if (i > 0) RETURN_IF_ERROR(tokens_.Expect(","));
      ASSIGN_OR_RETURN(Value one, ParseElement());
      value.elements.push_back(std::move(one));
    }
    RETURN_IF_ERROR(tokens_.Expect(is_vector ? ">" : "}"));
    return value;
  }

  absl::StatusOr<Value> ParseElement() {
    ASSIGN_OR_RETURN(Value one, ParseTypedValue());
    bool is_known = one.kind == Value::Kind::kGlobal
                        ? may_hold_addresses_
                        : one.kind == Value::Kind::kNumber ||
                              one.kind == Value::Kind::kUndefined;
    if (!is_known) {
      return tokens_.Unknown("no number in a value");
    }
    return one;
  }
  // NOLINTEND(misc-no-recursion)

  static size_t ElementsOf(TypeRef type) {
    return type->kind == Type::Kind::kVector ? type->count
                                             : type->members.size();
  }

  absl::StatusOr<Value> ZerosOf(TypeRef type) const {
    Value value = {.kind = Value::Kind::kElements, .type = type};
    for (size_t i = 0; i < ElementsOf(type); ++i) {
      TypeRef element =
          type->members[type->kind == Type::Kind::kVector ? 0 : i];
      if (!IsScalar(element)) return tokens_.Unknown("a struct in a value");
      value.elements.push_back({.kind = Value::Kind::kNumber, .type = element});
    }
    return value;
  }

  // Such as 1.500000e+00, or the bits of a double, 0x3FF8000000000000, also
  // for a float, or its own bits, f0x3FC00000.
  absl::StatusOr<Value> ParseFloat(TypeRef type, std::string_view token) {
    if (type == long_double_) return ParseLongDouble(type, token);
    Value value = {.kind = Value::Kind::kNumber, .type = type};
    double number = 0;
    uint64_t bits = 0;
    if (absl::ConsumePrefix(&token, "f0x")) {
      if (!absl::SimpleHexAtoi(token, &value.number)) {
        return tokens_.Unknown("no bits of a number");
      }
      return value;
    }
    if (absl::ConsumePrefix(&token, "0x")) {
      if (!absl::SimpleHexAtoi(token, &bits)) {
        return tokens_.Unknown("no bits of a number");
      }
      number = std::bit_cast<double>(bits);
    } else if (absl::SimpleAtod(token, &number)) {
      bits = std::bit_cast<uint64_t>(number);
    } else {
      return tokens_.Unknown(absl::StrCat("the value ", token));
    }
    value.number = type == double_ ? bits : BitsOfFloat(number);
    return value;
  }

  // Such as 1.000000e+00. LLVM writes as bits what no double is.
  absl::StatusOr<Value> ParseLongDouble(TypeRef type, std::string_view token) {
    double number = 0;
    bool is_read = absl::SimpleAtod(token, &number);
    bool is_zero = std::fpclassify(number) == FP_ZERO;
    if (!is_read || (!is_zero && !std::isnormal(number))) {
      return tokens_.Unknown("a long double");
    }
    Value value = {.kind = Value::Kind::kNumber, .type = type};
    value.high = std::signbit(number) ? uint64_t{1} << kExponentBits : 0;
    if (is_zero) return value;
    // It is a fraction from 1/2 up to 1, times a power of two.
    int power = 0;
    double fraction = std::frexp(std::abs(number), &power);
    value.number = static_cast<uint64_t>(std::ldexp(fraction, kPointerBits));
    value.high |= static_cast<uint64_t>(power + kExponentOfHalf);
    return value;
  }
  // source: Intel's manual, volume 1, 4.2.2: what stands for the power of two
  // has 15 bits below the sign, and is 16383 of 1. The fraction has 64 bits,
  // and the first one is the 1 before the point.
  static constexpr int kExponentBits = 15;
  // source: the same, of a number with the fraction 1/2 and the power 0.
  static constexpr int kExponentOfHalf = 16382;

  // What stands beside a parameter, an argument or a result.
  struct Attributes {
    Extension extension = Extension::kNone;
    // What is undefined if it is not so.
    std::vector<std::string> promises = {};
    bool is_fast = false;  // of what stands beside the result
  };

  // What a linker may replace, such as `weak`, is not known here.
  // chosen: more than any function of a compiler has, for all of them.
  static constexpr int kAllAttributes = 1000;
  Attributes TakeAttributes(int most = kAllAttributes) {
    static const absl::NoDestructor<absl::btree_set<std::string_view>>
        kHarmless({"noundef",      "signext",      "zeroext",
                   "immarg",       "dso_local",    "internal",
                   "private",      "unnamed_addr", "hidden",
                   "external",     "tail",         "local_unnamed_addr",
                   "fastcc",       "notail",       "dso_preemptable",
                   "linkonce_odr", "thread_local", "extern_weak",
                   "weak_odr",     "noundefined",  "available_externally"});
    static const absl::NoDestructor<absl::btree_set<std::string_view>>
        kPromising({"noalias",
                    "nonnull",
                    "readonly",
                    "writeonly",
                    "readnone",
                    "returned",
                    "nocapture",
                    "captures",
                    "align",
                    "dereferenceable",
                    "dereferenceable_or_null",
                    "nofree",
                    "writable",
                    "initializes",
                    "dead_on_return",
                    "sret",
                    "byval",
                    "inreg",
                    "dead_on_unwind",
                    "range",
                    "elementtype"});
    Attributes attributes;
    for (; most > 0; --most) {
      bool is_promise = kPromising->contains(tokens_.token());
      if (!is_promise && !kHarmless->contains(tokens_.token())) break;
      std::string text(tokens_.Take());
      if (text == "signext") attributes.extension = Extension::kSigned;
      if (text == "zeroext") attributes.extension = Extension::kUnsigned;
      if (text == "fastcc") attributes.is_fast = true;
      if (tokens_.token() == "(") {
        absl::StrAppend(&text, TakeParentheses());
      } else if (text == "align") {
        absl::StrAppend(&text, " ", tokens_.Take());
      }
      if (is_promise) attributes.promises.push_back(std::move(text));
    }
    return attributes;
  }

  std::string TakeParentheses() {
    std::string text;
    int depth = 0;
    do {
      std::string_view token = tokens_.Take();
      absl::StrAppend(&text, token);
      if (token == "(") ++depth;
      if (token == ")") --depth;
    } while (depth > 0 && !tokens_.at_end());
    return text;
  }

  // NOLINTBEGIN(misc-no-recursion): it goes as deep as the text nests.
  absl::StatusOr<Value> ParseTypedValue() {
    ASSIGN_OR_RETURN(TypeRef type, ParseType());
    Attributes attributes = TakeAttributes();
    ASSIGN_OR_RETURN(Value value, ParseValue(type));
    value.extension = attributes.extension;
    value.promises = std::move(attributes.promises);
    return value;
  }
  // NOLINTEND(misc-no-recursion)

  void SkipWords(std::initializer_list<std::string_view> words) {
    while (absl::c_linear_search(words, tokens_.token())) tokens_.Take();
  }

  // The words of a variable before what kind it is.
  void TakeWordsOf(Global &global) {
    while (tokens_.token() != "constant" && tokens_.token() != "global") {
      if (tokens_.token() == "unnamed_addr") global.is_unnamed = true;
      std::string_view attribute = tokens_.token();
      TakeAttributes(1);
      if (tokens_.token() == attribute) break;
    }
  }

  // source: LLVM's language: what a linker has to keep. No code reads it.
  static bool IsKept(std::string_view name) {
    return name == "llvm.used" || name == "llvm.compiler.used";
  }

  absl::Status ParseGlobal() {
    Global global = {.name = TakeName()};
    RETURN_IF_ERROR(tokens_.Expect("="));
    bool is_external =
        tokens_.token() == "external" || tokens_.token() == "extern_weak";
    NoteLinkage(TakeLinkage(), global.name);
    global.is_internal = BeginsInternal();
    TakeWordsOf(global);
    std::string_view kind = tokens_.Take();
    if (kind == "alias") return ParseAlias(global.name);
    if (kind == "appending" && IsKept(global.name)) {
      tokens_.SkipLineRest();
      return absl::OkStatus();
    }
    // source: LLVM's language: functions that run before the program.
    bool is_constructors =
        kind == "appending" && global.name == "llvm.global_ctors";
    if (is_constructors) kind = tokens_.Take();
    if (kind != "constant" && kind != "global") {
      return tokens_.Unknown(absl::StrCat("a ", kind));
    }
    global.is_constant = kind == "constant";
    ASSIGN_OR_RETURN(global.type, ParseType());
    if (!is_external) {
      global.is_defined = true;
      global.bytes.resize(SizeOf(Known(global.type)));
      RETURN_IF_ERROR(ParseInitializer(Known(global.type), 0, global));
    }
    tokens_.SkipLineRest();
    if (is_constructors) return AddConstructors(global);
    std::string name = global.name;
    module_.globals.emplace(std::move(name), std::move(global));
    return absl::OkStatus();
  }

  // Such as `alias void (ptr), ptr @other`.
  absl::Status ParseAlias(const std::string &name) {
    ASSIGN_OR_RETURN(TypeRef type, ParseType());
    static_cast<void>(type);
    if (tokens_.token() == "(") TakeParentheses();
    RETURN_IF_ERROR(tokens_.Expect(","));
    RETURN_IF_ERROR(tokens_.Expect("ptr"));
    if (!tokens_.token().starts_with('@')) return tokens_.Unknown("no alias");
    std::string other = TakeName();
    aliased_.insert(other);
    aliases_[name] = std::move(other);
    tokens_.SkipLineRest();
    return absl::OkStatus();
  }

  void RenameAlias(std::string &name) const {
    auto alias = aliases_.find(name);
    // chosen: far more than clang makes of one another.
    constexpr int kMost = 10;
    for (int i = 0; i < kMost && alias != aliases_.end(); ++i) {
      name = alias->second;
      alias = aliases_.find(name);
    }
  }

  // Whether what comes is for no other object.
  bool BeginsInternal() const {
    return tokens_.token() == "internal" || tokens_.token() == "private";
  }

  // What a linker may do with a name, which the text says before it.
  struct Linkage {
    bool is_weak = false;
    bool is_replaceable = false;
  };
  Linkage TakeLinkage() {
    return {.is_weak = tokens_.token() == "extern_weak",
            .is_replaceable =
                mode_ == Mode::kWholeProgram && tokens_.TakeIf("weak")};
  }
  void NoteLinkage(const Linkage &linkage, const std::string &name) {
    if (linkage.is_weak) module_.weak.insert(name);
    if (linkage.is_replaceable) module_.replaceable.insert(name);
  }

  // What has another name may be known to all by that.
  void OpenAliased() {
    for (const std::string &name : aliased_) {
      auto function = module_.functions.find(name);
      if (function != module_.functions.end()) {
        function->second.is_internal = false;
      }
      auto global = module_.globals.find(name);
      if (global != module_.globals.end()) global->second.is_internal = false;
    }
  }

  // Puts what they are other names of for the aliases.
  void ReplaceAliases() {
    if (aliases_.empty()) return;
    auto replace = [&](Value &value) {
      if (value.kind == Value::Kind::kGlobal) RenameAlias(value.name);
    };
    for (Constructor &constructor : module_.constructors) {
      RenameAlias(constructor.function);
    }
    for (auto &[name, global] : module_.globals) {
      for (auto &[offset, address] : global.addresses) replace(address);
    }
    for (auto &[name, function] : module_.functions) {
      for (Block &block : function.blocks) {
        for (Instruction &instruction : block.instructions) {
          replace(instruction.callee);
          absl::c_for_each(instruction.operands, replace);
        }
      }
    }
  }

  // `global` is an array of structs: when, the function, and data or null.
  absl::Status AddConstructors(const Global &global) {
    TypeRef type = Known(global.type)->members.at(0);
    for (const auto &[offset, function] : global.addresses) {
      uint64_t begin = offset - (offset % SizeOf(type));
      if (offset - begin != OffsetOf(type, 1)) {
        return tokens_.Unknown("a constructor with data");
      }
      Constructor constructor = {.function = function.name};
      for (uint64_t i = OffsetOf(type, 1); i-- > 0;) {
        constructor.priority =
            constructor.priority << kByte | global.bytes[begin + i];
      }
      module_.constructors.push_back(std::move(constructor));
    }
    return absl::OkStatus();
  }

  // NOLINTBEGIN(misc-no-recursion): it goes as deep as the text nests.
  absl::Status ParseInitializer(TypeRef type, uint64_t offset, Global &global) {
    if (tokens_.TakeIf("zeroinitializer")) return absl::OkStatus();
    if (tokens_.TakeIf("undef") || tokens_.TakeIf("poison")) {
      global.undefined.emplace_back(offset, SizeOf(type));
      return absl::OkStatus();
    }
    if (type->kind == Type::Kind::kArray || type->kind == Type::Kind::kVector) {
      if (tokens_.token().starts_with("c\"")) {
        return ParseBytes(offset, global);
      }
      return ParseItems(type, offset, global);
    }
    if (type->kind == Type::Kind::kStruct) {
      return ParseStructItems(type, offset, global);
    }
    ASSIGN_OR_RETURN(Value value, ParseValue(type));
    if (value.kind == Value::Kind::kGlobal) {
      global.addresses.emplace(offset, std::move(value));
      return absl::OkStatus();
    }
    if (value.kind != Value::Kind::kNumber) {
      return tokens_.Unknown("an unknown initial value");
    }
    absl::uint128 number = absl::MakeUint128(value.high, value.number);
    for (uint64_t i = 0; i < SizeOf(type); ++i) {
      global.bytes[offset + i] = static_cast<uint8_t>(number);
      number >>= kByte;
    }
    return absl::OkStatus();
  }

  absl::Status ParseStructItems(TypeRef type, uint64_t offset, Global &global) {
    if (type->is_packed) RETURN_IF_ERROR(tokens_.Expect("<"));
    RETURN_IF_ERROR(tokens_.Expect("{"));
    for (size_t i = 0; i < type->members.size(); ++i) {
      ASSIGN_OR_RETURN(TypeRef member, ParseType());
      RETURN_IF_ERROR(
          ParseInitializer(member, offset + OffsetOf(type, i), global));
      tokens_.TakeIf(",");
    }
    RETURN_IF_ERROR(tokens_.Expect("}"));
    return type->is_packed ? tokens_.Expect(">") : absl::OkStatus();
  }

  // Of an array or a vector.
  absl::Status ParseItems(TypeRef type, uint64_t offset, Global &global) {
    bool is_vector = type->kind == Type::Kind::kVector;
    RETURN_IF_ERROR(tokens_.Expect(is_vector ? "<" : "["));
    for (uint64_t i = 0; i < type->count; ++i) {
      ASSIGN_OR_RETURN(TypeRef member, ParseType());
      RETURN_IF_ERROR(
          ParseInitializer(member, offset + (i * SizeOf(member)), global));
      tokens_.TakeIf(",");
    }
    return tokens_.Expect(is_vector ? ">" : "]");
  }
  // NOLINTEND(misc-no-recursion)

  absl::Status ParseBytes(uint64_t offset, Global &global) {
    ASSIGN_OR_RETURN(std::string text, TakeText());
    for (char c : text) {
      if (offset >= global.bytes.size()) return tokens_.Unknown("a long text");
      global.bytes[offset++] = static_cast<uint8_t>(c);
    }
    return absl::OkStatus();
  }

  // What is between the quotation marks of `"..."` or `c"..."`.
  absl::StatusOr<std::string> TakeText() {
    std::string_view text = absl::StripPrefix(tokens_.Take(), "c");
    text = absl::StripSuffix(absl::StripPrefix(text, "\""), "\"");
    std::string bytes;
    for (size_t i = 0; i < text.size(); ++i) {
      std::string byte(1, text[i]);
      if (text.substr(i).starts_with(R"(\\)")) {
        ++i;
      } else if (text[i] == '\\') {
        if (i + 2 >= text.size() ||
            !absl::HexStringToBytes(text.substr(i + 1, 2), &byte)) {
          return tokens_.Unknown("an unknown text");
        }
        i += 2;
      }
      bytes += byte;
    }
    return bytes;
  }

  absl::Status ParseFunction() {
    bool is_defined = tokens_.Take() == "define";
    Linkage linkage = TakeLinkage();
    Function function = {.is_internal = BeginsInternal()};
    Attributes of_result = TakeAttributes();
    function.extension = of_result.extension;
    function.promises = std::move(of_result.promises);
    function.is_fast = of_result.is_fast;
    ASSIGN_OR_RETURN(function.result, ParseType());
    function.name = TakeName();
    NoteLinkage(linkage, function.name);
    RETURN_IF_ERROR(ParseParameters(function));
    TakeAttributes();
    while (tokens_.token().starts_with('#')) {
      function.attributes.emplace_back(tokens_.Take());
    }
    if (is_defined) {
      if (tokens_.TakeIf("section")) tokens_.Take();
      // A linker keeps or drops it with all others of the group in parentheses.
      if (tokens_.TakeIf("comdat") && tokens_.token() == "(") TakeParentheses();
      TakeAttributes();
      if (tokens_.TakeIf("prefalign")) TakeParentheses();
      RETURN_IF_ERROR(tokens_.Expect("{"));
      RETURN_IF_ERROR(ParseBlocks(function));
    } else {
      tokens_.SkipLineRest();
    }
    std::string name = function.name;
    module_.functions.emplace(std::move(name), std::move(function));
    return absl::OkStatus();
  }

  absl::Status ParseParameters(Function &function) {
    RETURN_IF_ERROR(tokens_.Expect("("));
    while (!tokens_.TakeIf(")")) {
      if (tokens_.TakeIf("...")) {
        function.is_variadic = true;
        continue;
      }
      // Only an intrinsic is given any, which is then no operand here.
      if (tokens_.TakeIf("metadata")) {
        tokens_.TakeIf(",");
        continue;
      }
      ASSIGN_OR_RETURN(TypeRef type, ParseType());
      Attributes attributes = TakeAttributes();
      Value parameter = {.kind = Value::Kind::kRegister,
                         .type = type,
                         .extension = attributes.extension,
                         .promises = std::move(attributes.promises)};
      if (tokens_.token().starts_with('%')) {
        parameter.name = TakeName();
      }
      function.parameters.push_back(std::move(parameter));
      tokens_.TakeIf(",");
    }
    return absl::OkStatus();
  }

  absl::Status ParseBlocks(Function &function) {
    while (!tokens_.TakeIf("}")) {
      if (tokens_.at_end()) return tokens_.Unknown("no end");
      std::string_view token = tokens_.token();
      if (tokens_.begins_line() && !token.starts_with('%') &&
          tokens_.IsLabel()) {
        std::string name(
            token.starts_with('"') ? token.substr(1, token.size() - 2) : token);
        tokens_.Take();
        RETURN_IF_ERROR(tokens_.Expect(":"));
        AddBlock(std::move(name), function);
        continue;
      }
      // LLVM leaves out the label of a first block that has only a number.
      if (function.blocks.empty()) AddBlock(NumberBehind(function), function);
      ASSIGN_OR_RETURN(Instruction instruction, ParseInstruction());
      RETURN_IF_ERROR(ParseHints(instruction, function));
      RETURN_IF_ERROR(AddInstruction(std::move(instruction), function));
    }
    NameMembers(function);
    return absl::OkStatus();
  }

  static void AddBlock(std::string name, Function &function) {
    function.block_index[name] = function.blocks.size();
    function.blocks.push_back({.name = std::move(name)});
  }

  // The number that comes after those of the parameters without a name.
  static std::string NumberBehind(const Function &function) {
    return absl::StrCat(
        absl::c_count_if(function.parameters, [](const Value &parameter) {
          return absl::c_all_of(parameter.name, absl::ascii_isdigit);
        }));
  }

  absl::Status AddInstruction(Instruction instruction, Function &function) {
    Block &block = function.blocks.back();
    if (instruction.callee.name == kWriteRegister) {
      return LeaveOutWrite(std::move(instruction), function);
    }
    if (instruction.callee.name == kReadRegister) {
      Promise(Promised::Kind::kRegister, std::exchange(instruction.word, {}),
              function);
    }
    if (instruction.word == "callbr") {
      AddWays(std::move(instruction), block.name, block.instructions);
    } else if (instruction.code == Code::kStore &&
               HoldsGlobal(instruction.operands[0])) {
      AddStores(instruction, block.name, block.instructions);
    } else {
      block.instructions.push_back(std::move(instruction));
    }
    return absl::OkStatus();
  }

  // Clang writes to the stack pointer what the assembly right before says that
  // it has, where C gives that assembly the register as a variable to change.
  // That changes nothing, so it is left out, and no other write is read.
  absl::Status LeaveOutWrite(Instruction write, const Function &function) {
    const std::vector<Instruction> &before =
        function.blocks.back().instructions;
    const Value &written = write.operands[0];
    if (before.empty() || !GivesStackPointer(before.back()) ||
        written.kind != Value::Kind::kRegister ||
        written.name != before.back().result ||
        written.type != Integer(kPointerBits)) {
      return tokens_.Unknown(kWriteRegister);
    }
    Promise(Promised::Kind::kStackPointer, std::move(write.word), function);
    return absl::OkStatus();
  }

  static bool HoldsGlobal(const Value &value) {
    return absl::c_any_of(value.elements, [](const Value &element) {
      return element.kind == Value::Kind::kGlobal;
    });
  }

  // A struct with the address of a global in it is stored member by member, so
  // that who asks where such an address goes has to know stores of one alone.
  void AddStores(const Instruction &store, std::string_view block,
                 std::vector<Instruction> &to) {
    const Value &whole = store.operands[0];
    TypeRef type = Known(whole.type);
    uint64_t alignment =
        store.alignment != 0 ? store.alignment : AlignmentOf(type);
    for (size_t i = 0; i < whole.elements.size(); ++i) {
      // No register has a space in its name.
      Value place = {.kind = Value::Kind::kRegister,
                     .type = pointer_,
                     .name = absl::StrCat("store ", to.size(), " of ", block)};
      to.push_back({.code = Code::kAddress,
                    .result = place.name,
                    .type = type,
                    .operands = {store.operands[1],
                                 {.kind = Value::Kind::kNumber,
                                  .type = Integer(kPointerBits)},
                                 {.kind = Value::Kind::kNumber,
                                  .type = Integer(kPointerBits),
                                  .number = i}}});
      uint64_t offset = OffsetOf(type, i);
      to.push_back({.code = Code::kStore,
                    .type = whole.elements[i].type,
                    .operands = {whole.elements[i], std::move(place)},
                    .is_volatile = store.is_volatile,
                    // What divides both.
                    .alignment = std::gcd(alignment, offset)});
    }
  }

  // Assembly that goes on at one of its labels is a call of it, and then one
  // that gives which label: a number that nothing is known of.
  void AddWays(Instruction jump, std::string_view block,
               std::vector<Instruction> &to) {
    Instruction to_labels = {.code = Code::kSwitch,
                             .labels = std::exchange(jump.labels, {})};
    Instruction way = jump;
    // No register has a space in its name.
    way.result = absl::StrCat("way of ", block);
    way.type = Integer(kPointerBits);
    way.extension = Extension::kNone;
    way.promises.clear();
    absl::StrAppend(&way.callee.name, " goes to");
    for (size_t i = 0; i < to_labels.labels.size(); ++i) {
      // The first is where it goes with any other number.
      to_labels.operands.push_back(
          {.kind = i == 0 ? Value::Kind::kRegister : Value::Kind::kNumber,
           .type = way.type,
           .name = i == 0 ? way.result : "",
           .number = i});
    }
    to.push_back(std::move(jump));
    to.push_back(std::move(way));
    to.push_back(std::move(to_labels));
  }

  // That `name`, which comes later, says `kind` of the next instruction of
  // `function`.
  void Promise(Promised::Kind kind, std::string name,
               const Function &function) {
    promised_.push_back(
        {.function = function.name,
         .block = function.blocks.size() - 1,
         .instruction = function.blocks.back().instructions.size(),
         .kind = kind,
         .name = std::move(name)});
  }

  // Of `!range` or `!align`.
  static Promised::Kind KindOf(std::string_view hint) {
    return hint == "!range" ? Promised::Kind::kRange
                            : Promised::Kind::kMultiple;
  }

  // What may stand behind an instruction of `function`, and says how to
  // optimize.
  absl::Status ParseHints(Instruction &instruction, const Function &function) {
    while (!tokens_.begins_line() && tokens_.token() != "}") {
      if (tokens_.token().starts_with('#')) {
        instruction.attributes.emplace_back(tokens_.Take());
        continue;
      }
      RETURN_IF_ERROR(tokens_.Expect(","));
      if (!tokens_.TakeIf("align")) {
        RETURN_IF_ERROR(ParseHint(instruction, function));
      } else if (!absl::SimpleAtoi(tokens_.token(), &instruction.alignment)) {
        return tokens_.Unknown("no alignment");
      }
      tokens_.Take();
    }
    return absl::OkStatus();
  }

  // A hint such as `!range !7`, but for its last token.
  absl::Status ParseHint(Instruction &instruction, const Function &function) {
    // They promise nothing, but for two. With !noundef a number that nobody set
    // is no error yet, but is never the same as one of the old program. And a
    // variable with !coro.outside.frame ends when its coroutine first waits,
    // which no proof gets to (machine.cc, Intrinsic).
    static const absl::NoDestructor<absl::btree_set<std::string_view>> kKnown(
        {"!tbaa.struct", "!llvm.loop", "!srcloc", "!prof", "!dbg", "!noundef",
         "!annotation", "!nosanitize", "!coro.outside.frame"});
    std::string_view hint = tokens_.token();
    if (!hint.starts_with('!')) return tokens_.Unknown("no hint");
    tokens_.Take();
    bool is_load = instruction.code == Code::kLoad;
    if (is_load && hint == "!nonnull") {
      instruction.is_nonnull = true;
    } else if (is_load && (hint == "!range" || hint == "!align")) {
      Promise(KindOf(hint), std::string(tokens_.token()), function);
    } else if (hint == "!tbaa") {
      instruction.lies_there = TypeNamedBy(tokens_.token());
    } else if (!kKnown->contains(hint)) {
      return tokens_.Unknown("more than the instruction");
    }
    return absl::OkStatus();
  }

  // The rest of `[ "align"(ptr %p, i64 8), "nonnull"(ptr %q) ]`.
  absl::Status ParseBundles(Instruction &instruction) {
    while (!tokens_.TakeIf("]")) {
      std::string what(
          absl::StripPrefix(absl::StripSuffix(tokens_.Take(), "\""), "\""));
      RETURN_IF_ERROR(tokens_.Expect("("));
      size_t before = instruction.operands.size();
      while (!tokens_.TakeIf(")")) {
        RETURN_IF_ERROR(ParseOperand(instruction));
        tokens_.TakeIf(",");
      }
      instruction.bundles.emplace_back(std::move(what),
                                       instruction.operands.size() - before);
      tokens_.TakeIf(",");
    }
    return absl::OkStatus();
  }

  // A line such as `attributes #7 = { nounwind memory(none) "a"="b" }`.
  void ParseGroup() {
    tokens_.Take();
    std::vector<std::string> &group = groups_[std::string(tokens_.Take())];
    static const absl::NoDestructor<absl::btree_set<std::string_view>> kKnown(
        {"memory", "willreturn", "noreturn", "speculatable", "allocsize",
         "allockind"});
    while (!tokens_.at_end() && !tokens_.begins_line()) {
      std::string text(tokens_.Take());
      bool is_known = kKnown->contains(text);
      if (tokens_.token() == "(") absl::StrAppend(&text, TakeParentheses());
      if (is_known) group.push_back(std::move(text));
    }
  }

  void NameAllAttributes(Function &function) {
    NameAttributes(function.attributes);
    for (Block &block : function.blocks) {
      for (Instruction &instruction : block.instructions) {
        NameAttributes(instruction.attributes);
      }
    }
  }

  // Puts what is in the groups for their names.
  void NameAttributes(std::vector<std::string> &attributes) {
    std::vector<std::string> named;
    for (const std::string &group : attributes) {
      const std::vector<std::string> &all = groups_[group];
      named.insert(named.end(), all.begin(), all.end());
    }
    attributes = std::move(named);
  }

  // The name of the type that the metadata `tag` is about, which comes later.
  const std::string *absl_nonnull TypeNamedBy(std::string_view tag)
      ABSL_ATTRIBUTE_LIFETIME_BOUND {
    std::string *&name = tags_[std::string(tag)];
    if (name == nullptr) {
      module_.type_names.emplace_back();
      name = &module_.type_names.back();
    }
    return name;
  }

  // source: LLVM's language, "tbaa": a tag such as `!{!5, !7, i64 8}` is of a
  // member of !5 that has the type !7, and a type begins with its name.
  void NameTypes() {
    for (auto &[tag, name] : tags_) {
      auto type = second_.find(tag);
      if (type == second_.end()) continue;
      auto text = texts_.find(type->second);
      if (text == texts_.end()) continue;
      *name = absl::StripSuffix(absl::StripPrefix(text->second, "!\""), "\"");
    }
  }

  // A line such as `!7 = !{i8 0, i8 2}`.
  absl::Status ParseMetadata() {
    std::string name(tokens_.Take());
    RETURN_IF_ERROR(tokens_.Expect("="));
    if (tokens_.TakeIf("!")) {
      RETURN_IF_ERROR(tokens_.Expect("{"));
      std::vector<uint64_t> numbers;
      while (tokens_.token().starts_with('i')) {
        ASSIGN_OR_RETURN(Value value, ParseTypedValue());
        numbers.push_back(value.number);
        tokens_.TakeIf(",");
      }
      numbers_[name] = std::move(numbers);
      if (tokens_.token().starts_with("!\"")) {
        texts_[name] = std::string(tokens_.token());
      } else if (tokens_.token().starts_with('!')) {
        tokens_.Take();
        tokens_.TakeIf(",");
        second_[name] = std::string(tokens_.token());
      }
    }
    tokens_.SkipLineRest();
    return absl::OkStatus();
  }

  absl::StatusOr<Instruction> ParseInstruction() {
    std::string result;
    if (tokens_.token().starts_with('%')) {
      result = TakeName();
      RETURN_IF_ERROR(tokens_.Expect("="));
    }
    SkipWords({"tail", "notail"});
    std::string word(tokens_.Take());
    Instruction instruction = {
        .code = Code::kBinary, .result = std::move(result), .word = word};
    ASSIGN_OR_RETURN(bool is_known, ParseCalculation(word, instruction));
    if (!is_known) {
      ASSIGN_OR_RETURN(is_known, ParseUseOfMemory(word, instruction));
    }
    if (!is_known) {
      ASSIGN_OR_RETURN(is_known, ParseUseOfElement(word, instruction));
    }
    if (!is_known) {
      ASSIGN_OR_RETURN(is_known, ParseWay(word, instruction));
    }
    if (is_known) return instruction;
    return tokens_.Unknown(absl::StrCat("the instruction ", word));
  }

  // Each of these reads the rest of an instruction that begins with `word`, or
  // says that it is another one.
  absl::StatusOr<bool> ParseCalculation(std::string_view word,
                                        Instruction &instruction) {
    static const absl::NoDestructor<absl::btree_set<std::string_view>> kBinary(
        {"add", "sub", "mul", "udiv", "sdiv", "urem", "srem", "shl", "lshr",
         "ashr", "and", "or", "xor"});
    static const absl::NoDestructor<absl::btree_set<std::string_view>> kFloats(
        {"fadd", "fsub", "fmul", "fdiv", "frem", "fneg"});
    static const absl::NoDestructor<absl::btree_set<std::string_view>> kCasts(
        {"zext", "sext", "trunc", "ptrtoint", "inttoptr", "bitcast", "fptosi",
         "fptoui", "sitofp", "uitofp", "fpext", "fptrunc"});
    if (kBinary->contains(word)) {
      ParseFlags(instruction);
      RETURN_IF_ERROR(ParseOperands(instruction, 2));
      instruction.type = instruction.operands[0].type;
    } else if (kFloats->contains(word)) {
      TakeFloatFlags(instruction.word);
      RETURN_IF_ERROR(ParseOperands(instruction, word == "fneg" ? 1 : 2));
      instruction.type = instruction.operands[0].type;
    } else if (kCasts->contains(word)) {
      instruction.code = Code::kCast;
      ParseFlags(instruction);
      TakeFloatFlags(instruction.word);
      RETURN_IF_ERROR(ParseOperands(instruction, 1));
      RETURN_IF_ERROR(tokens_.Expect("to"));
      ASSIGN_OR_RETURN(instruction.type, ParseType());
    } else if (word == "icmp" || word == "fcmp") {
      RETURN_IF_ERROR(ParseCompare(word == "fcmp", instruction));
    } else if (word == "select") {
      instruction.code = Code::kSelect;
      TakeFloatFlags(instruction.word);
      // The condition, and what is chosen by it.
      RETURN_IF_ERROR(ParseOperand(instruction));
      RETURN_IF_ERROR(ParseNextOperand(instruction));
      RETURN_IF_ERROR(ParseNextOperand(instruction));
      instruction.type = instruction.operands[1].type;
    } else if (word == "freeze") {
      instruction.code = Code::kFreeze;
      RETURN_IF_ERROR(ParseOperands(instruction, 1));
      instruction.type = instruction.operands[0].type;
    } else {
      return false;
    }
    return true;
  }

  absl::Status ParseCompare(bool is_float, Instruction &instruction) {
    static const absl::NoDestructor<absl::btree_set<std::string_view>>
        kCompares({"eq", "ne", "ult", "ule", "ugt", "uge", "slt", "sle", "sgt",
                   "sge"});
    static const absl::NoDestructor<absl::btree_set<std::string_view>>
        kFloatCompares({"oeq", "ogt", "oge", "olt", "ole", "one", "ord", "ueq",
                        "ugt", "uge", "ult", "ule", "une", "uno"});
    instruction.code = Code::kCompare;
    if (is_float) TakeFloatFlags(instruction.word);
    if (!(is_float ? kFloatCompares : kCompares)->contains(tokens_.token())) {
      return tokens_.Unknown("a comparison");
    }
    std::string_view word = tokens_.Take();
    instruction.word = is_float ? absl::StrCat(instruction.word, " ", word)
                                : std::string(word);
    RETURN_IF_ERROR(ParseOperands(instruction, 2));
    instruction.type = Compared(Known(instruction.operands[0].type));
    return absl::OkStatus();
  }

  absl::StatusOr<bool> ParseUseOfMemory(std::string_view word,
                                        Instruction &instruction) {
    if (word == "alloca") {
      instruction.code = Code::kAlloca;
      ASSIGN_OR_RETURN(instruction.type, ParseType());
    } else if (word == "load" || word == "store") {
      RETURN_IF_ERROR(ParseLoadOrStore(word == "load", instruction));
    } else if (word == "cmpxchg") {
      RETURN_IF_ERROR(ParseExchange(instruction));
    } else if (word == "atomicrmw") {
      RETURN_IF_ERROR(ParseAtomic(instruction));
    } else if (word == "fence") {
      instruction.code = Code::kFence;
      instruction.is_atomic = true;
      RETURN_IF_ERROR(SkipOrdering());
    } else if (word == "getelementptr") {
      instruction.code = Code::kAddress;
      ParseFlags(instruction);
      if (instruction.no_unsigned_wrap && !instruction.in_bounds) {
        return tokens_.Unknown("nuw without inbounds");
      }
      ASSIGN_OR_RETURN(instruction.type, ParseType());
      while (IsOperandNext()) RETURN_IF_ERROR(ParseNextOperand(instruction));
      if (absl::c_any_of(instruction.operands, [](const Value &operand) {
            return Known(operand.type)->kind == Type::Kind::kVector;
          })) {
        return tokens_.Unknown("several addresses");
      }
    } else {
      return false;
    }
    return true;
  }

  // Whether an operand comes behind the comma, and not a hint.
  bool IsOperandNext() const {
    if (tokens_.token() != ",") return false;
    Tokens behind = tokens_;
    behind.Take();
    return !behind.token().starts_with('!');
  }

  absl::Status ParseLoadOrStore(bool is_load, Instruction &instruction) {
    // There is one thread.
    instruction.is_atomic = tokens_.TakeIf("atomic");
    instruction.is_volatile = tokens_.TakeIf("volatile");
    if (is_load) {
      instruction.code = Code::kLoad;
      ASSIGN_OR_RETURN(instruction.type, ParseType());
    } else {
      instruction.code = Code::kStore;
      may_hold_addresses_ = true;
      absl::Status status = ParseOperand(instruction);
      may_hold_addresses_ = false;
      RETURN_IF_ERROR(status);
      instruction.type = instruction.operands[0].type;
      if (HoldsGlobal(instruction.operands[0]) &&
          !IsOfNumbers(Known(instruction.type))) {
        return tokens_.Unknown("an address in a struct with gaps");
      }
    }
    RETURN_IF_ERROR(ParseNextOperand(instruction));
    return instruction.is_atomic ? SkipOrdering() : absl::OkStatus();
  }

  absl::Status ParseAtomic(Instruction &instruction) {
    static const absl::NoDestructor<absl::btree_set<std::string_view>> kAtomics(
        {"xchg", "add", "sub", "and", "or", "xor"});
    instruction.code = Code::kAtomic;
    instruction.is_atomic = true;
    instruction.word = std::string(tokens_.Take());
    if (!kAtomics->contains(instruction.word)) {
      return tokens_.Unknown("an atomic operation");
    }
    RETURN_IF_ERROR(ParseOperand(instruction));
    RETURN_IF_ERROR(ParseNextOperand(instruction));
    instruction.type = instruction.operands[1].type;
    return SkipOrdering();
  }

  absl::Status ParseExchange(Instruction &instruction) {
    instruction.code = Code::kExchange;
    instruction.is_atomic = true;
    instruction.is_weak = tokens_.TakeIf("weak");
    RETURN_IF_ERROR(ParseOperand(instruction));
    RETURN_IF_ERROR(ParseNextOperand(instruction));
    RETURN_IF_ERROR(ParseNextOperand(instruction));
    // If it does so, and if not.
    RETURN_IF_ERROR(SkipOrdering());
    RETURN_IF_ERROR(SkipOrdering());
    instruction.type =
        NewType({.kind = Type::Kind::kStruct,
                 .members = {Known(instruction.operands[1].type), Integer(1)}});
    return absl::OkStatus();
  }

  absl::StatusOr<bool> ParseUseOfElement(std::string_view word,
                                         Instruction &instruction) {
    bool inserts = word == "insertvalue" || word == "insertelement";
    if (word == "shufflevector") {
      RETURN_IF_ERROR(ParseShuffle(instruction));
      return true;
    }
    if (!inserts && word != "extractvalue" && word != "extractelement") {
      return false;
    }
    RETURN_IF_ERROR(ParseOperand(instruction));
    if (inserts) RETURN_IF_ERROR(ParseNextOperand(instruction));
    TypeRef type = Known(instruction.operands[0].type);
    if (word.ends_with("value")) {
      instruction.code = inserts ? Code::kInsertValue : Code::kExtractValue;
      ASSIGN_OR_RETURN(size_t member, ParseMemberNumber(type));
      instruction.indices.push_back(static_cast<int64_t>(member));
      instruction.type = inserts ? type : type->members[member];
      return true;
    }
    instruction.code = inserts ? Code::kInsertElement : Code::kExtractElement;
    if (type->kind != Type::Kind::kVector) return tokens_.Unknown("no vector");
    RETURN_IF_ERROR(ParseNextOperand(instruction));
    instruction.type = inserts ? type : type->members[0];
    return true;
  }

  // Behind a comma, of the struct `type`.
  absl::StatusOr<size_t> ParseMemberNumber(TypeRef type) {
    RETURN_IF_ERROR(tokens_.Expect(","));
    size_t member = 0;
    if (type->kind != Type::Kind::kStruct ||
        !absl::SimpleAtoi(tokens_.Take(), &member) ||
        member >= type->members.size()) {
      return tokens_.Unknown("no member of a value");
    }
    return member;
  }

  absl::Status ParseShuffle(Instruction &instruction) {
    instruction.code = Code::kShuffle;
    RETURN_IF_ERROR(ParseOperand(instruction));
    RETURN_IF_ERROR(ParseNextOperand(instruction));
    RETURN_IF_ERROR(ParseNextOperand(instruction));
    Value mask = std::move(instruction.operands.back());
    instruction.operands.pop_back();
    TypeRef type = Known(instruction.operands[0].type);
    if (type->kind != Type::Kind::kVector ||
        Known(mask.type)->kind != Type::Kind::kVector ||
        mask.kind != Value::Kind::kElements) {
      return tokens_.Unknown("no vector");
    }
    for (const Value &index : mask.elements) {
      if (index.number >= 2 * type->count) {
        return tokens_.Unknown("no element of the two");
      }
      instruction.indices.push_back(index.kind == Value::Kind::kNumber
                                        ? static_cast<int64_t>(index.number)
                                        : -1);
    }
    instruction.type = NewType({.kind = Type::Kind::kVector,
                                .count = mask.elements.size(),
                                .members = {type->members[0]}});
    return absl::OkStatus();
  }

  // Calls, and where a block begins and ends.
  absl::StatusOr<bool> ParseWay(std::string_view word,
                                Instruction &instruction) {
    if (word == "phi") {
      RETURN_IF_ERROR(ParsePhi(instruction));
    } else if (word == "call") {
      instruction.code = Code::kCall;
      RETURN_IF_ERROR(ParseCall(instruction));
    } else if (word == "callbr") {
      instruction.code = Code::kCall;
      RETURN_IF_ERROR(ParseCall(instruction));
      RETURN_IF_ERROR(ParseLabels(instruction));
    } else if (word == "br") {
      RETURN_IF_ERROR(ParseBranch(instruction));
    } else if (word == "switch") {
      instruction.code = Code::kSwitch;
      RETURN_IF_ERROR(ParseSwitch(instruction));
    } else if (word == "ret") {
      instruction.code = Code::kReturn;
      if (!tokens_.TakeIf("void")) RETURN_IF_ERROR(ParseOperand(instruction));
    } else if (word == "unreachable") {
      instruction.code = Code::kUnreachable;
    } else {
      return false;
    }
    return true;
  }

  absl::Status ParsePhi(Instruction &instruction) {
    instruction.code = Code::kPhi;
    TakeFloatFlags(instruction.word);
    ASSIGN_OR_RETURN(TypeRef type, ParseType());
    instruction.type = type;
    do {
      RETURN_IF_ERROR(tokens_.Expect("["));
      ASSIGN_OR_RETURN(Value value, ParseValue(type));
      instruction.operands.push_back(std::move(value));
      RETURN_IF_ERROR(tokens_.Expect(","));
      instruction.labels.push_back(TakeName());
      RETURN_IF_ERROR(tokens_.Expect("]"));
    } while (tokens_.TakeIf(","));
    return absl::OkStatus();
  }

  absl::Status ParseBranch(Instruction &instruction) {
    instruction.code = Code::kBranch;
    if (tokens_.token() != "label") {
      RETURN_IF_ERROR(ParseOperand(instruction));
      RETURN_IF_ERROR(tokens_.Expect(","));
      RETURN_IF_ERROR(tokens_.Expect("label"));
      instruction.labels.push_back(TakeName());
      RETURN_IF_ERROR(tokens_.Expect(","));
    }
    RETURN_IF_ERROR(tokens_.Expect("label"));
    instruction.labels.push_back(TakeName());
    return absl::OkStatus();
  }

  absl::Status ParseOperand(Instruction &instruction) {
    ASSIGN_OR_RETURN(Value operand, ParseTypedValue());
    instruction.operands.push_back(std::move(operand));
    return absl::OkStatus();
  }
  absl::Status ParseNextOperand(Instruction &instruction) {
    RETURN_IF_ERROR(tokens_.Expect(","));
    return ParseOperand(instruction);
  }

  // What a comparison of two values of `type` gives.
  TypeRef Compared(TypeRef type) ABSL_ATTRIBUTE_LIFETIME_BOUND {
    if (type->kind != Type::Kind::kVector) return Integer(1);
    return NewType({.kind = Type::Kind::kVector,
                    .count = type->count,
                    .members = {Integer(1)}});
  }

  // How exact a number has to be, which becomes part of `word`.
  void TakeFloatFlags(std::string &word) {
    static const absl::NoDestructor<absl::btree_set<std::string_view>> kFlags(
        {"nnan", "ninf", "nsz", "arcp", "contract", "afn", "reassoc", "fast"});
    while (kFlags->contains(tokens_.token())) {
      absl::StrAppend(&word, " ", tokens_.Take());
    }
  }

  absl::Status SkipOrdering() {
    static const absl::NoDestructor<absl::btree_set<std::string_view>>
        kOrderings({"unordered", "monotonic", "acquire", "release", "acq_rel",
                    "seq_cst"});
    if (tokens_.TakeIf("syncscope")) TakeParentheses();
    if (!kOrderings->contains(tokens_.token())) {
      return tokens_.Unknown("no order");
    }
    tokens_.Take();
    return absl::OkStatus();
  }

  void ParseFlags(Instruction &instruction) {
    for (;;) {
      if (tokens_.TakeIf("nsw")) {
        instruction.no_signed_wrap = true;
      } else if (tokens_.TakeIf("nuw")) {
        instruction.no_unsigned_wrap = true;
      } else if (tokens_.TakeIf("exact") || tokens_.TakeIf("disjoint") ||
                 tokens_.TakeIf("nneg")) {
        instruction.is_exact = true;
      } else if (tokens_.TakeIf("inbounds")) {
        instruction.in_bounds = true;
      } else {
        return;
      }
    }
  }

  // Of one type, which stands before the first.
  absl::Status ParseOperands(Instruction &instruction, int count) {
    ASSIGN_OR_RETURN(TypeRef type, ParseType());
    for (int i = 0; i < count; ++i) {
      if (i > 0) RETURN_IF_ERROR(tokens_.Expect(","));
      ASSIGN_OR_RETURN(Value operand, ParseValue(type));
      instruction.operands.push_back(std::move(operand));
    }
    return absl::OkStatus();
  }

  absl::Status ParseCallee(Instruction &call) {
    if (tokens_.TakeIf("asm")) {
      call.callee = {.kind = Value::Kind::kAssembly, .name = "assembly"};
      while (!tokens_.at_end() && !tokens_.begins_line() &&
             tokens_.token() != "(") {
        absl::StrAppend(&call.callee.name, " ", tokens_.Take());
      }
      return absl::OkStatus();
    }
    ASSIGN_OR_RETURN(call.callee, ParseValue(Known(pointer_)));
    // So who asks for one of LLVM's functions by its name asks for no more.
    if (call.callee.kind == Value::Kind::kRegister &&
        call.callee.name.starts_with("llvm.")) {
      return UnimplementedErrorBuilder()
             << "a call through a register named " << call.callee.name;
    }
    return absl::OkStatus();
  }

  absl::Status ParseCall(Instruction &instruction) {
    TakeFloatFlags(instruction.word);
    Attributes attributes = TakeAttributes();
    instruction.extension = attributes.extension;
    instruction.promises = std::move(attributes.promises);
    instruction.is_fast = attributes.is_fast;
    ASSIGN_OR_RETURN(instruction.type, ParseType());
    // The type of a function with any number of arguments.
    if (tokens_.token() == "(") {
      instruction.is_variadic = TakeParentheses().ends_with("...)");
    }
    RETURN_IF_ERROR(ParseCallee(instruction));
    RETURN_IF_ERROR(tokens_.Expect("("));
    if (instruction.callee.name.starts_with("llvm.read_register.")) {
      return ParseRegister(instruction);
    }
    if (instruction.callee.name.starts_with("llvm.write_register.")) {
      return ParseWrite(instruction);
    }
    while (!tokens_.TakeIf(")")) {
      RETURN_IF_ERROR(ParseOperand(instruction));
      tokens_.TakeIf(",");
    }
    if (instruction.callee.name != "llvm.assume") return absl::OkStatus();
    // What it is given to call it with, which are no attributes.
    while (tokens_.token().starts_with('#')) {
      instruction.attributes.emplace_back(tokens_.Take());
    }
    return tokens_.TakeIf("[") ? ParseBundles(instruction) : absl::OkStatus();
  }

  // The rest of `(metadata !0)`. What a register has is known as little as what
  // assembly gives, so it is taken for that. SetPromised adds which one it is.
  absl::Status ParseRegister(Instruction &instruction) {
    RETURN_IF_ERROR(tokens_.Expect("metadata"));
    instruction.callee = {.kind = Value::Kind::kAssembly,
                          .name = std::string(kReadRegister)};
    instruction.word = std::string(tokens_.Take());
    return tokens_.Expect(")");
  }

  // The rest of `(metadata !0, i64 %a)`.
  absl::Status ParseWrite(Instruction &instruction) {
    RETURN_IF_ERROR(tokens_.Expect("metadata"));
    instruction.callee.name = std::string(kWriteRegister);
    instruction.word = std::string(tokens_.Take());
    RETURN_IF_ERROR(tokens_.Expect(","));
    ASSIGN_OR_RETURN(Value written, ParseTypedValue());
    instruction.operands.push_back(std::move(written));
    return tokens_.Expect(")");
  }

  // The rest of `to label %a [label %b, label %c]`, behind some attributes.
  absl::Status ParseLabels(Instruction &instruction) {
    if (instruction.callee.kind != Value::Kind::kAssembly) {
      return tokens_.Unknown("no assembly");
    }
    while (tokens_.token().starts_with('#')) {
      instruction.attributes.emplace_back(tokens_.Take());
    }
    RETURN_IF_ERROR(tokens_.Expect("to"));
    RETURN_IF_ERROR(tokens_.Expect("label"));
    instruction.labels.push_back(TakeName());
    RETURN_IF_ERROR(tokens_.Expect("["));
    while (!tokens_.TakeIf("]")) {
      RETURN_IF_ERROR(tokens_.Expect("label"));
      instruction.labels.push_back(TakeName());
      tokens_.TakeIf(",");
    }
    return absl::OkStatus();
  }

  absl::Status ParseSwitch(Instruction &instruction) {
    RETURN_IF_ERROR(ParseOperand(instruction));
    RETURN_IF_ERROR(tokens_.Expect(","));
    RETURN_IF_ERROR(tokens_.Expect("label"));
    instruction.labels.push_back(TakeName());
    RETURN_IF_ERROR(tokens_.Expect("["));
    while (!tokens_.TakeIf("]")) {
      RETURN_IF_ERROR(ParseOperand(instruction));
      RETURN_IF_ERROR(tokens_.Expect(","));
      RETURN_IF_ERROR(tokens_.Expect("label"));
      instruction.labels.push_back(TakeName());
    }
    return absl::OkStatus();
  }

  Tokens tokens_;
  std::span<const std::string> entries_;
  std::span<const std::string> without_body_;
  Mode mode_;
  Module module_;
  absl::flat_hash_map<std::string, std::string> aliases_;
  absl::btree_set<std::string> aliased_;  // what those are names of
  // Why something is not known, by its name.
  absl::flat_hash_map<std::string, std::string> unread_;
  std::vector<TypeRef> used_;  // the structs in what is read now
  absl::flat_hash_map<std::string, std::vector<TypeRef>> types_of_;
  std::vector<Value> inside_;  // addresses that are inside of their globals
  std::vector<Promised> promised_;
  absl::flat_hash_map<std::string, std::vector<std::string>> groups_;
  absl::flat_hash_map<std::string, std::vector<uint64_t>> numbers_;
  // The same: a text that it begins with, and what it names after something.
  absl::flat_hash_map<std::string, std::string> texts_;
  absl::flat_hash_map<std::string, std::string> second_;
  // The tags of what is loaded and stored.
  absl::btree_map<std::string, std::string *absl_nullable> tags_;
  absl::Status names_;  // the first token that is no name, but had to be
  const Type *absl_nullable void_ = nullptr;
  const Type *absl_nullable pointer_ = nullptr;
  const Type *absl_nullable double_ = nullptr;
  const Type *absl_nullable long_double_ = nullptr;
  absl::flat_hash_map<std::string_view, const Type *absl_nullable>
      types_of_words_;
  // Whether what is read now may be a struct with the address of a global.
  bool may_hold_addresses_ = false;
  absl::flat_hash_map<int, const Type *absl_nullable> integers_;
  absl::flat_hash_map<std::string, Type *absl_nonnull> named_;
};

std::vector<const Value *absl_nonnull> ValuesOf(const Function &function) {
  std::vector<const Value *absl_nonnull> values;
  for (const Block &block : function.blocks) {
    for (const Instruction &instruction : block.instructions) {
      values.push_back(&instruction.callee);
      for (const Value &operand : instruction.operands) {
        values.push_back(&operand);
      }
    }
  }
  return values;
}

// The names that the function or the variable `name` has in it.
std::vector<std::string> NamedBy(const Module &module,
                                 const std::string &name) {
  std::vector<const Value *absl_nonnull> values;
  if (auto global = module.globals.find(name); global != module.globals.end()) {
    for (const auto &[offset, address] : global->second.addresses) {
      values.push_back(&address);
    }
  }
  if (auto function = module.functions.find(name);
      function != module.functions.end()) {
    absl::c_copy(ValuesOf(function->second), std::back_inserter(values));
  }
  std::vector<std::string> names;
  for (const Value *value : values) {
    if (value->kind == Value::Kind::kGlobal) names.push_back(value->name);
  }
  return names;
}

// With what `text` says of the module beside its code.
absl::StatusOr<Module> WithNotes(absl::StatusOr<Module> module,
                                 std::string_view text) {
  if (!module.ok()) return module;
  module->twins = TwinsIn(text);
  module->crux_proofs = CruxProofsIn(text);
  module->names_may_be_lost = NamesMayBeLost(text);
  return module;
}

}  // namespace

// NOLINTBEGIN(misc-no-recursion): it goes as deep as types are in types.
uint64_t AlignmentOf(TypeRef type) {
  switch (type->kind) {
    case Type::Kind::kVoid:
    case Type::Kind::kToken:
      return 1;
    case Type::Kind::kInteger:
    case Type::Kind::kPointer:
    case Type::Kind::kFloat:
    case Type::Kind::kVector:
      return SizeOf(type);
    case Type::Kind::kArray:
      return AlignmentOf(type->members[0]);
    case Type::Kind::kStruct: {
      uint64_t alignment = 1;
      if (type->is_packed) return alignment;
      for (TypeRef member : type->members) {
        alignment = std::max(alignment, AlignmentOf(member));
      }
      return alignment;
    }
  }
}
// NOLINTEND(misc-no-recursion)

// NOLINTBEGIN(misc-no-recursion): it goes as deep as types are in types.
int WidthOf(TypeRef type) {
  switch (type->kind) {
    case Type::Kind::kVoid:
    case Type::Kind::kToken:
      return 0;
    case Type::Kind::kInteger:
    case Type::Kind::kPointer:
    case Type::Kind::kFloat:
      return type->bits;
    case Type::Kind::kArray:
    case Type::Kind::kVector:
      return static_cast<int>(type->count) * WidthOf(type->members[0]);
    case Type::Kind::kStruct:
      return BitOf(type, type->members.size());
  }
}

// NOLINTNEXTLINE(misc-no-recursion): it goes as deep as types are in types.
bool ArePassedAlike(TypeRef a, TypeRef b) {
  auto is_whole = [](TypeRef type) {
    return type->kind == Type::Kind::kInteger ||
           type->kind == Type::Kind::kPointer;
  };
  if (is_whole(a) && is_whole(b)) return a->bits == b->bits;
  return a->kind == b->kind && a->bits == b->bits && a->count == b->count &&
         a->is_packed == b->is_packed &&
         absl::c_equal(a->members, b->members, ArePassedAlike);
}

int BitOf(TypeRef type, size_t member) {
  int bit = 0;
  for (size_t i = 0; i < member; ++i) bit += WidthOf(type->members[i]);
  return bit;
}
// NOLINTEND(misc-no-recursion)

bool IsOfNumbers(TypeRef type) {
  // chosen: more than any struct that clang passes as numbers.
  constexpr size_t kMost = 8;
  if (type->kind != Type::Kind::kStruct || type->members.size() > kMost) {
    return false;
  }
  uint64_t size = 0;
  for (TypeRef member : type->members) {
    if (!IsScalar(member)) return false;
    size += SizeOf(member);
  }
  return size == SizeOf(type);
}

// NOLINTBEGIN(misc-no-recursion): it goes as deep as types are in types.
uint64_t OffsetOf(TypeRef type, size_t member) {
  uint64_t offset = 0;
  for (size_t i = 0; i <= member; ++i) {
    TypeRef part = type->members[i];
    if (!type->is_packed) offset = RoundUp(offset, AlignmentOf(part));
    if (i < member) offset += SizeOf(part);
  }
  return offset;
}
// NOLINTEND(misc-no-recursion)

// NOLINTBEGIN(misc-no-recursion): it goes as deep as types are in types.
uint64_t SizeOf(TypeRef type) {
  switch (type->kind) {
    case Type::Kind::kVoid:
    case Type::Kind::kToken:
      return 0;
    case Type::Kind::kInteger:
    case Type::Kind::kPointer:
    case Type::Kind::kFloat:
    case Type::Kind::kVector: {
      uint64_t size = 1;
      while (size * kByte < static_cast<uint64_t>(WidthOf(type))) size *= 2;
      return size;
    }
    case Type::Kind::kArray:
      return type->count * SizeOf(type->members[0]);
    case Type::Kind::kStruct: {
      if (type->members.empty()) return 0;
      size_t last = type->members.size() - 1;
      return RoundUp(OffsetOf(type, last) + SizeOf(type->members[last]),
                     AlignmentOf(type));
    }
  }
}
// NOLINTEND(misc-no-recursion)

absl::StatusOr<Module> ParseModule(std::string_view text,
                                   std::span<const std::string> entries) {
  return WithNotes(Parser(text, entries, Parser::Mode::kStrict).Parse(), text);
}

absl::StatusOr<Module> ParseProgram(std::string_view text) {
  return WithNotes(Parser(text, {}, Parser::Mode::kWholeProgram).Parse(), text);
}

absl::btree_set<std::string> OnlyDefinitions(const Module &module) {
  absl::btree_set<std::string> lines;
  for (const std::string &name : module.replaceable) {
    lines.insert(absl::StrCat("weak ", name));
  }
  return lines;
}

std::vector<std::string> FunctionSymbols(std::string_view text) {
  std::vector<std::string> names;
  for (Tokens tokens(text); !tokens.at_end();) {
    bool defined = tokens.token() == "define";
    if (defined || tokens.token() == "declare") {
      while (!tokens.at_end() && !tokens.token().starts_with('@')) {
        tokens.Take();
      }
      if (!tokens.at_end()) names.push_back(NameOf(tokens.token()));
    }
    defined ? tokens.SkipFunction() : tokens.SkipLine();
  }
  return names;
}

absl::StatusOr<Module> ParseWhatIsKnown(
    std::string_view text, std::span<const std::string> entries,
    std::span<const std::string> without_body) {
  return WithNotes(
      Parser(text, entries, Parser::Mode::kLenient, without_body).Parse(),
      text);
}

absl::btree_set<std::string> NeededBy(const Module &module,
                                      std::span<const std::string> names) {
  absl::btree_set<std::string> needed;
  std::vector<std::string> open(names.begin(), names.end());
  while (!open.empty()) {
    std::string name = std::move(open.back());
    open.pop_back();
    if (!needed.insert(name).second) continue;
    absl::c_move(NamedBy(module, name), std::back_inserter(open));
  }
  return needed;
}

}  // namespace bedrock
