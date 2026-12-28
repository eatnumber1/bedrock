// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/wrap_binds.h"

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "groundrules/refusal.h"

namespace groundrules {
namespace {

constexpr Rule kRule("docs/rules/design/link-time-fault-injection.md");
constexpr std::string_view kWrapPrefix = "__wrap_";
// The static of each wrapper's WrapperCalls (bedrock/testonly/wrapper_calls.h).
constexpr std::string_view kCounterPrefix = "__dcfs_wrapper_calls_";
// What wrapped_qemu_cc_test defines in the binary it declares a check for.
constexpr std::string_view kDeclaredPrefix = "__dcfs_check_declared_";
// The macro that declares a target's check (test/qemu/wrapper_calls.bzl).
constexpr std::string_view kDeclaringMacro = "wrapped_qemu_cc_test";
// The same, where no guest is needed.
constexpr std::string_view kNativeDeclaringMacro = "wrapped_cc_test";
// The leading `-Wl,` of a linkopt, and the spellings of the option after it.
constexpr std::string_view kLinkerPrefix = "-Wl,";
constexpr std::array<std::string_view, 4> kWrapOptions = {"--wrap=", "--wrap,",
                                                          "-wrap=", "-wrap,"};

// The __wrap_ symbols glibc's libm defines for itself (the compatibility
// entry points of scalbn): no test asks for them and they wrap nothing.
// Measured in every static test binary of dircachefs.
bool IsLibcWrapper(std::string_view name) {
  return name == "scalbn" || name == "scalbnf" || name == "scalbnl";
}

// nm's type letters of a symbol that is not defined here: undefined, and the
// two weak undefined ones.
bool IsUndefinedType(char type) {
  return type == 'U' || type == 'w' || type == 'v';
}

// What a counted binary's wrappers lack: a __dcfs_wrapper_calls_X for each
// wrapped name, and the declaration of what their check covers.
std::vector<Refusal> CountingProblems(const WrapTarget &target,
                                      const NmSymbols &symbols,
                                      const std::vector<std::string> &names) {
  std::vector<Refusal> problems;
  if (!target.counts) return problems;
  for (const std::string &name : names) {
    if (!symbols.defined.contains(absl::StrCat(kCounterPrefix, name))) {
      problems.emplace_back(
          Phrase::About(
              target.label, "--wrap=", name, " has no ", kCounterPrefix, name,
              ": its wrapper does not say when it fired (a WrapperCalls, "
              "bedrock/testonly/wrapper_calls.h), so a test that never "
              "reaches it passes"),
          Phrase("add a WrapperCalls named ", kCounterPrefix, name,
                 " in the wrapper's source and call Fired() where it does "
                 "its work"),
          kRule);
    }
  }
  if (!names.empty() &&
      !absl::c_any_of(symbols.defined, [](const std::string &symbol) {
        return absl::StartsWith(symbol, kDeclaredPrefix);
      })) {
    problems.emplace_back(
        Phrase::About(
            target.label, "has wraps and no ", kDeclaredPrefix,
            "<mode>: its target does not say what its wrappers' check "
            "covers (wrapped_cc_test, wrapped_qemu_cc_test, "
            "test/qemu/wrapper_calls.bzl), so the check may be off "
            "for it"),
        Phrase("make the target with wrapped_cc_test (a native test) or "
               "wrapped_qemu_cc_test (a guest's) and wrappers = "
               "\"suite\", \"scenario\" or \"off\""),
        kRule);
  }
  if (!names.empty() && target.generator != kDeclaringMacro &&
      target.generator != kNativeDeclaringMacro) {
    problems.emplace_back(
        Phrase::About(
            target.label, "was made by \"", target.generator, "\", not ",
            kNativeDeclaringMacro, " or ", kDeclaringMacro,
            ": its run gets no --dcfs_wrappers, so nothing is checked "
            "whatever symbols the binary has"),
        Phrase("make it with ", kNativeDeclaringMacro, " (a native test) or ",
               kDeclaringMacro,
               " (a guest's) (test/qemu/wrapper_calls.bzl) instead"),
        kRule);
  }
  return problems;
}

}  // namespace

std::vector<std::string> WrappedNames(const WrapTarget &target,
                                      std::vector<Refusal> &problems) {
  std::vector<std::string> names;
  for (const std::string &opt : target.linkopts) {
    std::string_view rest = opt;
    bool parsed = false;
    if (absl::ConsumePrefix(&rest, kLinkerPrefix)) {
      for (std::string_view option : kWrapOptions) {
        std::string_view name = rest;
        if (absl::ConsumePrefix(&name, option) && !name.empty() &&
            !absl::StrContains(name, ',')) {
          names.emplace_back(name);
          parsed = true;
          break;
        }
      }
    }
    if (!parsed) {
      problems.emplace_back(
          Phrase::About(
              target.label, "linkopt ", opt,
              " mentions wrap but is not -Wl,--wrap=NAME, a form this "
              "check cannot see"),
          Phrase("write it as -Wl,--wrap=NAME, one name per linkopt"), kRule);
    }
  }
  return names;
}

NmSymbols ReadNmSymbols(std::string_view posix_nm) {
  NmSymbols symbols;
  for (std::string_view line : absl::StrSplit(posix_nm, '\n')) {
    // `name type [value [size]]`; a line that is not that (a blank line, the
    // `binary:` header of an archive) is not a symbol.
    std::vector<std::string_view> fields =
        absl::StrSplit(line, ' ', absl::SkipEmpty());
    if (fields.size() < 2 || fields[1].size() != 1) continue;
    // A dynamic link may print an import with its version: read@GLIBC_2.2.5.
    std::string_view name = fields[0].substr(0, fields[0].find('@'));
    (IsUndefinedType(fields[1][0]) ? symbols.undefined : symbols.defined)
        .emplace(name);
  }
  return symbols;
}

std::vector<Refusal> CheckWrapBinary(const WrapTarget &target,
                                     const NmSymbols &symbols) {
  std::vector<Refusal> problems;
  std::vector<std::string> names = WrappedNames(target, problems);
  absl::flat_hash_set<std::string> wrapped(names.begin(), names.end());
  for (const std::string &name : names) {
    if (!symbols.defined.contains(absl::StrCat(kWrapPrefix, name))) {
      problems.emplace_back(
          Phrase::About(
              target.label, "--wrap=", name, " has no defined ", kWrapPrefix,
              name,
              " in the binary: the wrapper is missing or named otherwise"),
          Phrase("define ", kWrapPrefix, name,
                 " in a source the binary links, or correct the name in its "
                 "--wrap linkopt"),
          kRule);
    }
    if (!symbols.defined.contains(name) && !symbols.undefined.contains(name)) {
      problems.emplace_back(
          Phrase::About(
              target.label, "--wrap=", name,
              " names a symbol that is not in the binary: the name is "
              "misspelt or stale, and nothing is wrapped"),
          Phrase("name the function the code calls in its --wrap linkopt, or "
                 "drop the linkopt"),
          kRule);
    }
  }
  for (Refusal &problem : CountingProblems(target, symbols, names)) {
    problems.push_back(std::move(problem));
  }
  std::vector<std::string> unasked;
  for (const std::string &symbol : symbols.defined) {
    std::string_view name = symbol;
    if (absl::ConsumePrefix(&name, kWrapPrefix) && !wrapped.contains(name) &&
        !IsLibcWrapper(name)) {
      unasked.push_back(symbol);
    }
  }
  absl::c_sort(unasked);
  for (const std::string &symbol : unasked) {
    std::string wrapped_name = symbol.substr(kWrapPrefix.size());
    problems.emplace_back(
        Phrase::About(target.label, "defines ", symbol,
                      " but has no -Wl,--wrap=", wrapped_name,
                      ": that function runs unwrapped"),
        Phrase("add -Wl,--wrap=", wrapped_name,
               " to the binary's linkopts, or delete the function"),
        kRule);
  }
  return problems;
}

}  // namespace groundrules
