// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/equivalence/ir.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "bedrock/status.h"

namespace bedrock {

namespace {

// source: C's char on every target of ours, 8 bits.
constexpr int kByte = 8;
// source: the System V ABI of x86-64: an address has 64 bits.
constexpr int kPointerBits = 64;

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
  explicit Tokens(std::string_view text) : text_(text) { Advance(); }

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
    begins_line_ = at_ == 0;
    while (at_ < text_.size()) {
      char c = text_[at_];
      if (c == '\n') begins_line_ = true;
      if (c == ';') {
        at_ = std::min(text_.find('\n', at_), text_.size());
      } else if (absl::ascii_isspace(static_cast<unsigned char>(c))) {
        ++at_;
      } else {
        break;
      }
    }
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
               c == '#') {
      while (at_ < text_.size() && IsNameCharacter(text_[at_])) ++at_;
    }
    token_ = text_.substr(begin, at_ - begin);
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

class Parser {
 public:
  explicit Parser(std::string_view text) : tokens_(text) {}

  absl::StatusOr<Module> Parse() {
    void_ = NewType({.kind = Type::Kind::kVoid});
    pointer_ = NewType({.kind = Type::Kind::kPointer, .bits = kPointerBits});
    while (!tokens_.at_end()) {
      std::string_view token = tokens_.token();
      if (token == "source_filename" || token == "target" ||
          token.starts_with('$')) {
        tokens_.SkipLine();
      } else if (token == "attributes") {
        ParseGroup();
      } else if (token.starts_with('!')) {
        RETURN_IF_ERROR(ParseMetadata());
      } else if (token.starts_with('%')) {
        RETURN_IF_ERROR(ParseStruct());
      } else if (token.starts_with('@')) {
        RETURN_IF_ERROR(ParseGlobal());
      } else if (token == "declare" || token == "define") {
        RETURN_IF_ERROR(ParseFunction());
      } else {
        return tokens_.Unknown("an unknown line");
      }
    }
    RETURN_IF_ERROR(names_);
    for (const auto &[name, type] : module_.structs) {
      if (!type->is_defined) {
        return UnimplementedErrorBuilder() << "an unknown type " << name;
      }
    }
    for (auto &[name, function] : module_.functions) {
      RETURN_IF_ERROR(CheckNames(function));
      NameAttributes(function.attributes);
      for (Block &block : function.blocks) {
        for (Instruction &instruction : block.instructions) {
          NameAttributes(instruction.attributes);
        }
      }
    }
    for (const Promised &load : promised_) {
      const std::vector<uint64_t> &numbers = numbers_[load.name];
      Instruction &instruction = module_.functions.at(load.function)
                                     .blocks[load.block]
                                     .instructions[load.instruction];
      if (load.is_range && numbers.size() == 2 && numbers[0] < numbers[1]) {
        instruction.range = std::pair(numbers[0], numbers[1]);
      } else if (!load.is_range && numbers.size() == 1 && numbers[0] > 0) {
        instruction.multiple = numbers[0];
      } else {
        return UnimplementedErrorBuilder() << "an unknown range " << load.name;
      }
    }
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
    return std::move(module_);
  }

 private:
  // A load whose number is in the range that the metadata `name` has, or a
  // multiple of the number there.
  struct Promised {
    std::string function;
    size_t block;
    size_t instruction;
    bool is_range;
    std::string name;
  };

  TypeRef NewType(Type type) {
    module_.types.push_back(std::move(type));
    return &module_.types.back();
  }

  TypeRef Integer(int bits) {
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
  absl::Status CheckName(const Value &value,
                         const absl::flat_hash_set<std::string> &registers) {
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
  Type &Named(const std::string &name) {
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
  absl::StatusOr<TypeRef> ParseType() {
    std::string_view token = tokens_.Take();
    int bits = 0;
    if (token == "void") return void_;
    if (token == "ptr") return pointer_;
    if (token.starts_with('i') && absl::SimpleAtoi(token.substr(1), &bits)) {
      if (bits > kPointerBits) return tokens_.Unknown("a wide integer");
      return Integer(bits);
    }
    if (token.starts_with('%')) return &Named(NameOf(token));
    if (token == "[") {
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
    bool is_packed = token == "<" && tokens_.token() == "{";
    if (is_packed) token = tokens_.Take();
    if (token == "{") {
      Type type = {.kind = Type::Kind::kStruct, .is_packed = is_packed};
      while (!tokens_.TakeIf("}")) {
        ASSIGN_OR_RETURN(TypeRef member, ParseType());
        type.members.push_back(member);
        tokens_.TakeIf(",");
      }
      if (is_packed) RETURN_IF_ERROR(tokens_.Expect(">"));
      return NewType(std::move(type));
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
    if (token == "undef" || token == "poison") {
      value.kind = Value::Kind::kUndefined;
      return value;
    }
    if (token == "getelementptr") {
      bool in_bounds = false;
      for (; tokens_.token() != "(" && !tokens_.at_end(); tokens_.Take()) {
        in_bounds = in_bounds || tokens_.token() == "inbounds";
      }
      RETURN_IF_ERROR(tokens_.Expect("("));
      ASSIGN_OR_RETURN(TypeRef indexed, ParseType());
      RETURN_IF_ERROR(tokens_.Expect(","));
      ASSIGN_OR_RETURN(value, ParseTypedValue());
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
      value.number += indices[0] * SizeOf(indexed);
      for (size_t i = 1; i < indices.size(); ++i) {
        if (indexed->kind == Type::Kind::kStruct) {
          if (indices[i] >= indexed->members.size()) {
            return tokens_.Unknown("an unknown member");
          }
          value.number += OffsetOf(indexed, indices[i]);
          indexed = indexed->members[indices[i]];
        } else if (indexed->kind == Type::Kind::kArray) {
          indexed = indexed->members[0];
          value.number += indices[i] * SizeOf(indexed);
        } else {
          return tokens_.Unknown("an unknown index");
        }
      }
      if (in_bounds) inside_.push_back(value);
      return value;
    }
    value.kind = Value::Kind::kNumber;
    if (token == "null" || token == "false") return value;
    if (token == "true") {
      value.number = 1;
      return value;
    }
    int64_t number = 0;
    if (absl::SimpleAtoi(token, &value.number)) return value;
    if (absl::SimpleAtoi(token, &number)) {
      value.number = static_cast<uint64_t>(number);
      return value;
    }
    return tokens_.Unknown(absl::StrCat("the value ", token));
  }
  // NOLINTEND(misc-no-recursion)

  // What stands beside a parameter, an argument or a result.
  struct Attributes {
    Extension extension = Extension::kNone;
    // What is undefined if it is not so.
    std::vector<std::string> promises = {};
  };

  // What a linker may replace, such as `weak`, is not known here.
  // chosen: more than any function of a compiler has, for all of them.
  static constexpr int kAllAttributes = 1000;
  Attributes TakeAttributes(int most = kAllAttributes) {
    static const absl::NoDestructor<absl::btree_set<std::string_view>>
        kHarmless({"noundef",
                   "signext",
                   "zeroext",
                   "immarg",
                   "dso_local",
                   "internal",
                   "private",
                   "unnamed_addr",
                   "hidden",
                   "external",
                   "tail",
                   "local_unnamed_addr",
                   "fastcc",
                   "notail",
                   "dso_preemptable",
                   "linkonce_odr",
                   "weak_odr",
                   "inreg",
                   "noundefined",
                   "available_externally"});
    static const absl::NoDestructor<absl::btree_set<std::string_view>>
        kPromising({"noalias", "nonnull", "readonly", "writeonly", "readnone",
                    "returned", "nocapture", "captures", "align",
                    "dereferenceable", "dereferenceable_or_null", "nofree",
                    "writable", "initializes", "dead_on_return"});
    Attributes attributes;
    for (; most > 0; --most) {
      bool is_promise = kPromising->contains(tokens_.token());
      if (!is_promise && !kHarmless->contains(tokens_.token())) break;
      std::string text(tokens_.Take());
      if (text == "signext") attributes.extension = Extension::kSigned;
      if (text == "zeroext") attributes.extension = Extension::kUnsigned;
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

  absl::Status ParseGlobal() {
    Global global = {.name = TakeName()};
    RETURN_IF_ERROR(tokens_.Expect("="));
    bool is_external = tokens_.token() == "external";
    while (tokens_.token() != "constant" && tokens_.token() != "global") {
      if (tokens_.token() == "unnamed_addr") global.is_unnamed = true;
      std::string_view attribute = tokens_.token();
      TakeAttributes(1);
      if (tokens_.token() == attribute) break;
    }
    std::string_view kind = tokens_.Take();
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
    std::string name = global.name;
    module_.globals.emplace(std::move(name), std::move(global));
    return absl::OkStatus();
  }

  // NOLINTBEGIN(misc-no-recursion): it goes as deep as the text nests.
  absl::Status ParseInitializer(TypeRef type, uint64_t offset, Global &global) {
    if (tokens_.TakeIf("zeroinitializer")) return absl::OkStatus();
    if (type->kind == Type::Kind::kArray) {
      if (tokens_.token().starts_with("c\"")) {
        return ParseBytes(offset, global);
      }
      RETURN_IF_ERROR(tokens_.Expect("["));
      for (uint64_t i = 0; i < type->count; ++i) {
        ASSIGN_OR_RETURN(TypeRef member, ParseType());
        RETURN_IF_ERROR(
            ParseInitializer(member, offset + (i * SizeOf(member)), global));
        tokens_.TakeIf(",");
      }
      return tokens_.Expect("]");
    }
    if (type->kind == Type::Kind::kStruct) {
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
    ASSIGN_OR_RETURN(Value value, ParseValue(type));
    if (value.kind == Value::Kind::kGlobal) {
      global.addresses.emplace(offset, std::move(value));
      return absl::OkStatus();
    }
    if (value.kind != Value::Kind::kNumber) {
      return tokens_.Unknown("an unknown initial value");
    }
    for (uint64_t i = 0; i < SizeOf(type); ++i) {
      global.bytes[offset + i] = static_cast<uint8_t>(value.number);
      value.number >>= kByte;
    }
    return absl::OkStatus();
  }
  // NOLINTEND(misc-no-recursion)

  absl::Status ParseBytes(uint64_t offset, Global &global) {
    std::string_view text = tokens_.Take();
    // source: the form c"...".
    constexpr size_t kAround = std::string_view("c\"\"").size();
    text = text.substr(2, text.size() - kAround);
    for (size_t i = 0; i < text.size(); ++i) {
      char c = text[i];
      if (c == '\\') {
        std::string byte;
        if (i + 2 >= text.size() ||
            !absl::HexStringToBytes(text.substr(i + 1, 2), &byte)) {
          return tokens_.Unknown("an unknown text");
        }
        c = byte[0];
        i += 2;
      }
      if (offset >= global.bytes.size()) return tokens_.Unknown("a long text");
      global.bytes[offset++] = static_cast<uint8_t>(c);
    }
    return absl::OkStatus();
  }

  absl::Status ParseFunction() {
    bool is_defined = tokens_.Take() == "define";
    Function function;
    Attributes of_result = TakeAttributes();
    function.extension = of_result.extension;
    function.promises = std::move(of_result.promises);
    ASSIGN_OR_RETURN(function.result, ParseType());
    function.name = TakeName();
    RETURN_IF_ERROR(tokens_.Expect("("));
    while (!tokens_.TakeIf(")")) {
      if (tokens_.TakeIf("...")) continue;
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
    TakeAttributes();
    while (tokens_.token().starts_with('#')) {
      function.attributes.emplace_back(tokens_.Take());
    }
    if (is_defined) {
      tokens_.TakeIf("comdat");
      TakeAttributes();
      RETURN_IF_ERROR(tokens_.Expect("{"));
      RETURN_IF_ERROR(ParseBlocks(function));
    } else {
      tokens_.SkipLineRest();
    }
    std::string name = function.name;
    module_.functions.emplace(std::move(name), std::move(function));
    return absl::OkStatus();
  }

  absl::Status ParseBlocks(Function &function) {
    while (!tokens_.TakeIf("}")) {
      if (tokens_.at_end()) return tokens_.Unknown("no end");
      std::string_view token = tokens_.token();
      if (tokens_.begins_line() && !token.starts_with('%') &&
          tokens_.IsLabel()) {
        Block block;
        block.name = token.starts_with('"')
                         ? std::string(token.substr(1, token.size() - 2))
                         : std::string(token);
        tokens_.Take();
        RETURN_IF_ERROR(tokens_.Expect(":"));
        function.block_index[block.name] = function.blocks.size();
        function.blocks.push_back(std::move(block));
        continue;
      }
      if (function.blocks.empty()) return tokens_.Unknown("no label");
      ASSIGN_OR_RETURN(Instruction instruction, ParseInstruction());
      RETURN_IF_ERROR(ParseHints(instruction, function));
      function.blocks.back().instructions.push_back(std::move(instruction));
    }
    return absl::OkStatus();
  }

  // What may stand behind an instruction of `function`, and says how to
  // optimize.
  absl::Status ParseHints(Instruction &instruction, const Function &function) {
    // They promise nothing, but for !noundef. There a number that nobody set is
    // no error yet, but is never the same as one of the old program.
    static const absl::NoDestructor<absl::btree_set<std::string_view>> kKnown(
        {"!tbaa", "!tbaa.struct", "!llvm.loop", "!srcloc", "!prof", "!dbg",
         "!noundef"});
    while (!tokens_.begins_line() && tokens_.token() != "}") {
      if (tokens_.token().starts_with('#')) {
        instruction.attributes.emplace_back(tokens_.Take());
        continue;
      }
      RETURN_IF_ERROR(tokens_.Expect(","));
      if (tokens_.TakeIf("align")) {
        if (!absl::SimpleAtoi(tokens_.token(), &instruction.alignment)) {
          return tokens_.Unknown("no alignment");
        }
        tokens_.Take();
        continue;
      }
      std::string_view hint = tokens_.token();
      if (!hint.starts_with('!')) return tokens_.Unknown("no hint");
      tokens_.Take();
      bool is_load = instruction.code == Code::kLoad;
      if (is_load && hint == "!nonnull") {
        instruction.is_nonnull = true;
      } else if (is_load && (hint == "!range" || hint == "!align")) {
        promised_.push_back(
            {.function = function.name,
             .block = function.blocks.size() - 1,
             .instruction = function.blocks.back().instructions.size(),
             .is_range = hint == "!range",
             .name = std::string(tokens_.token())});
      } else if (!kKnown->contains(hint)) {
        return tokens_.Unknown("more than the instruction");
      }
      tokens_.Take();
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

  // Puts what is in the groups for their names.
  void NameAttributes(std::vector<std::string> &attributes) {
    std::vector<std::string> named;
    for (const std::string &group : attributes) {
      const std::vector<std::string> &all = groups_[group];
      named.insert(named.end(), all.begin(), all.end());
    }
    attributes = std::move(named);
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
    static const absl::NoDestructor<absl::btree_set<std::string_view>> kBinary(
        {"add", "sub", "mul", "udiv", "sdiv", "urem", "srem", "shl", "lshr",
         "ashr", "and", "or", "xor"});
    static const absl::NoDestructor<absl::btree_set<std::string_view>> kCasts(
        {"zext", "sext", "trunc", "ptrtoint", "inttoptr", "bitcast"});
    static const absl::NoDestructor<absl::btree_set<std::string_view>>
        kCompares({"eq", "ne", "ult", "ule", "ugt", "uge", "slt", "sle", "sgt",
                   "sge"});
    if (kBinary->contains(word)) {
      ParseFlags(instruction);
      RETURN_IF_ERROR(ParseOperands(instruction, 2));
      instruction.type = instruction.operands[0].type;
    } else if (kCasts->contains(word)) {
      instruction.code = Code::kCast;
      ParseFlags(instruction);
      RETURN_IF_ERROR(ParseOperands(instruction, 1));
      RETURN_IF_ERROR(tokens_.Expect("to"));
      ASSIGN_OR_RETURN(instruction.type, ParseType());
    } else if (word == "icmp") {
      instruction.code = Code::kCompare;
      instruction.word = std::string(tokens_.Take());
      if (!kCompares->contains(instruction.word)) {
        return tokens_.Unknown("a comparison");
      }
      RETURN_IF_ERROR(ParseOperands(instruction, 2));
      instruction.type = Integer(1);
    } else if (word == "alloca") {
      instruction.code = Code::kAlloca;
      ASSIGN_OR_RETURN(instruction.type, ParseType());
    } else if (word == "load" || word == "store") {
      if (tokens_.token() == "volatile" || tokens_.token() == "atomic") {
        return tokens_.Unknown("no plain memory");
      }
      if (word == "load") {
        instruction.code = Code::kLoad;
        ASSIGN_OR_RETURN(instruction.type, ParseType());
      } else {
        instruction.code = Code::kStore;
        ASSIGN_OR_RETURN(Value value, ParseTypedValue());
        instruction.type = value.type;
        instruction.operands.push_back(std::move(value));
      }
      RETURN_IF_ERROR(tokens_.Expect(","));
      ASSIGN_OR_RETURN(Value address, ParseTypedValue());
      instruction.operands.push_back(std::move(address));
    } else if (word == "getelementptr") {
      instruction.code = Code::kAddress;
      ParseFlags(instruction);
      if (instruction.no_unsigned_wrap && !instruction.in_bounds) {
        return tokens_.Unknown("nuw without inbounds");
      }
      ASSIGN_OR_RETURN(instruction.type, ParseType());
      while (tokens_.TakeIf(",")) {
        ASSIGN_OR_RETURN(Value operand, ParseTypedValue());
        instruction.operands.push_back(std::move(operand));
      }
    } else if (word == "select") {
      instruction.code = Code::kSelect;
      // The condition, and what is chosen by it.
      for (bool is_first : {true, false, false}) {
        if (!is_first) RETURN_IF_ERROR(tokens_.Expect(","));
        ASSIGN_OR_RETURN(Value operand, ParseTypedValue());
        instruction.operands.push_back(std::move(operand));
      }
      instruction.type = instruction.operands[1].type;
    } else if (word == "freeze") {
      instruction.code = Code::kFreeze;
      RETURN_IF_ERROR(ParseOperands(instruction, 1));
      instruction.type = instruction.operands[0].type;
    } else if (word == "phi") {
      instruction.code = Code::kPhi;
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
    } else if (word == "call") {
      instruction.code = Code::kCall;
      RETURN_IF_ERROR(ParseCall(instruction));
    } else if (word == "br") {
      instruction.code = Code::kBranch;
      if (tokens_.token() != "label") {
        ASSIGN_OR_RETURN(Value condition, ParseTypedValue());
        instruction.operands.push_back(std::move(condition));
        RETURN_IF_ERROR(tokens_.Expect(","));
        RETURN_IF_ERROR(tokens_.Expect("label"));
        instruction.labels.push_back(TakeName());
        RETURN_IF_ERROR(tokens_.Expect(","));
      }
      RETURN_IF_ERROR(tokens_.Expect("label"));
      instruction.labels.push_back(TakeName());
    } else if (word == "switch") {
      instruction.code = Code::kSwitch;
      RETURN_IF_ERROR(ParseSwitch(instruction));
    } else if (word == "ret") {
      instruction.code = Code::kReturn;
      if (!tokens_.TakeIf("void")) {
        ASSIGN_OR_RETURN(Value value, ParseTypedValue());
        instruction.operands.push_back(std::move(value));
      }
    } else if (word == "unreachable") {
      instruction.code = Code::kUnreachable;
    } else {
      return tokens_.Unknown(absl::StrCat("the instruction ", word));
    }
    return instruction;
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

  absl::Status ParseCall(Instruction &instruction) {
    Attributes attributes = TakeAttributes();
    instruction.extension = attributes.extension;
    instruction.promises = std::move(attributes.promises);
    ASSIGN_OR_RETURN(instruction.type, ParseType());
    // The type of a function with any number of arguments.
    if (tokens_.token() == "(") TakeParentheses();
    ASSIGN_OR_RETURN(instruction.callee, ParseValue(Known(pointer_)));
    RETURN_IF_ERROR(tokens_.Expect("("));
    while (!tokens_.TakeIf(")")) {
      ASSIGN_OR_RETURN(Value argument, ParseTypedValue());
      instruction.operands.push_back(std::move(argument));
      tokens_.TakeIf(",");
    }
    return absl::OkStatus();
  }

  absl::Status ParseSwitch(Instruction &instruction) {
    ASSIGN_OR_RETURN(Value value, ParseTypedValue());
    instruction.operands.push_back(std::move(value));
    RETURN_IF_ERROR(tokens_.Expect(","));
    RETURN_IF_ERROR(tokens_.Expect("label"));
    instruction.labels.push_back(TakeName());
    RETURN_IF_ERROR(tokens_.Expect("["));
    while (!tokens_.TakeIf("]")) {
      ASSIGN_OR_RETURN(Value of_case, ParseTypedValue());
      instruction.operands.push_back(std::move(of_case));
      RETURN_IF_ERROR(tokens_.Expect(","));
      RETURN_IF_ERROR(tokens_.Expect("label"));
      instruction.labels.push_back(TakeName());
    }
    return absl::OkStatus();
  }

  Tokens tokens_;
  Module module_;
  std::vector<Value> inside_;  // addresses that are inside of their globals
  std::vector<Promised> promised_;
  absl::flat_hash_map<std::string, std::vector<std::string>> groups_;
  absl::flat_hash_map<std::string, std::vector<uint64_t>> numbers_;
  absl::Status names_;  // the first token that is no name, but had to be
  const Type *absl_nullable void_ = nullptr;
  const Type *absl_nullable pointer_ = nullptr;
  absl::flat_hash_map<int, const Type *absl_nullable> integers_;
  absl::flat_hash_map<std::string, Type *absl_nonnull> named_;
};

}  // namespace

// NOLINTBEGIN(misc-no-recursion): it goes as deep as types are in types.
uint64_t AlignmentOf(TypeRef type) {
  switch (type->kind) {
    case Type::Kind::kVoid:
      return 1;
    case Type::Kind::kInteger:
    case Type::Kind::kPointer:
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
      return 0;
    case Type::Kind::kInteger:
    case Type::Kind::kPointer: {
      uint64_t size = 1;
      while (size * kByte < static_cast<uint64_t>(type->bits)) size *= 2;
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

absl::StatusOr<Module> ParseModule(std::string_view text) {
  return Parser(text).Parse();
}

}  // namespace bedrock
