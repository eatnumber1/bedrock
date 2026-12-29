// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/promise_code.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/status.h"
#include "re2/re2.h"

namespace bedrock {

absl::StatusOr<std::vector<std::string>> PromisedIn(std::string_view source) {
  static const absl::NoDestructor<RE2> kComment(R"re(//.*)re");
  static const absl::NoDestructor<RE2> kUse(R"re(\bPromise\s*<[^<>]*>\s*::)re");
  static const absl::NoDestructor<RE2> kSpecialization(
      R"re(\bstruct\s+Promise\s*<\s*&\s*([\w:]+)\s*>\s*\{)re");
  static const absl::NoDestructor<RE2> kOther(R"re((\bPromise\s*<[^\n]*))re");
  std::string code(source);
  RE2::GlobalReplace(&code, *kComment, "");
  RE2::GlobalReplace(&code, *kUse, "");
  std::vector<std::string> functions;
  std::string_view left = code;
  for (std::string function;
       RE2::FindAndConsume(&left, *kSpecialization, &function);) {
    functions.push_back(function);
  }
  RE2::GlobalReplace(&code, *kSpecialization, "");
  if (std::string other; RE2::PartialMatch(code, *kOther, &other)) {
    return InvalidArgumentErrorBuilder()
           << other
           << " is not of the form `struct Promise<&FUNCTION> {`, so nothing "
              "would prove it";
  }
  return functions;
}

std::string PromiseCode(std::span<const std::string> headers,
                        std::span<const std::string> functions) {
  std::string code;
  for (std::string_view header : headers) {
    absl::StrAppend(&code, "#include \"", header, "\"\n");
  }
  absl::StrAppend(&code,
                  "#include \"bedrock/proof/promised.h\"\n\n"
                  "namespace bedrock {\n"
                  "#ifdef BEDROCK_STAND_INS\n");
  for (std::string_view function : functions) {
    absl::StrAppend(&code, "template struct StandInFor<&", function, ">;\n");
  }
  absl::StrAppend(&code,
                  "#else\n"
                  "[[gnu::used]] void KeepPromises() asm(\"proof_promises\");\n"
                  "void KeepPromises() {\n"
                  "  bool all_kept = true;\n");
  for (std::string_view function : functions) {
    absl::StrAppend(&code, "  all_kept &= Promised<&", function,
                    ">::Keeps();\n");
  }
  absl::StrAppend(&code,
                  "  SOMETIMES(all_kept);\n"
                  "}\n"
                  "#endif\n"
                  "}  // namespace bedrock\n");
  return code;
}

}  // namespace bedrock
