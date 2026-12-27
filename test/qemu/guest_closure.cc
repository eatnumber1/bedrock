// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "test/qemu/guest_closure.h"

#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "bedrock/status.h"
#include "test/qemu/cpio_newc.h"

namespace dcfs {
namespace {

// What guest/init runs to install a test in a systemd image.
constexpr std::string_view kSystemd = "systemd_install.sh";

// A character a file name does not start after or end before: the word the
// name is in would be another one (my_lib.sh, lib.sh.orig).
bool InWord(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' ||
         c == '.' || c == '-';
}

bool NamesHere(std::string_view line, std::string_view name) {
  for (size_t at = line.find(name); at != std::string_view::npos;
       at = line.find(name, at + 1)) {
    size_t end = at + name.size();
    if ((at == 0 || !InWord(line[at - 1])) &&
        (end == line.size() || !InWord(line[end]))) {
      return true;
    }
  }
  return false;
}

}  // namespace

std::vector<std::string> GuestClosureNames(std::string_view text,
                                           const GuestClosureTexts &texts) {
  absl::btree_set<std::string> names;
  for (std::string_view line : absl::StrSplit(text, '\n')) {
    line = absl::StripLeadingAsciiWhitespace(line);
    if (absl::StartsWith(line, "#")) continue;
    for (const auto &[name, ignored] : texts) {
      if (NamesHere(line, name)) names.insert(name);
    }
  }
  return {names.begin(), names.end()};
}

absl::btree_map<std::string, std::vector<std::string>> GuestClosures(
    const GuestClosureTexts &texts) {
  absl::btree_map<std::string, std::vector<std::string>> direct;
  for (const auto &[name, text] : texts) {
    direct[name] = GuestClosureNames(text, texts);
  }
  absl::btree_map<std::string, std::vector<std::string>> closures;
  for (const auto &[name, ignored] : direct) {
    absl::btree_set<std::string> seen;
    std::vector<std::string> pending = direct[name];
    while (!pending.empty()) {
      std::string next = pending.back();
      pending.pop_back();
      if (!seen.insert(next).second) continue;
      for (const std::string &deeper : direct[next]) pending.push_back(deeper);
    }
    seen.erase(name);
    closures[name] = {seen.begin(), seen.end()};
  }
  return closures;
}

absl::btree_set<std::string> GuestHelpersNamed(
    const GuestClosureTexts &texts, const std::vector<std::string> &files,
    const absl::btree_set<std::string> &rare) {
  absl::btree_set<std::string> named;
  for (const std::string &file : files) {
    for (std::string_view line : absl::StrSplit(texts.at(file), '\n')) {
      line = absl::StripLeadingAsciiWhitespace(line);
      if (absl::StartsWith(line, "#")) continue;
      for (const std::string &helper : rare) {
        if (NamesHere(line, helper)) named.insert(helper);
      }
    }
  }
  return named;
}

namespace {

// An error naming the line of `files` that builds a name under /bin/ from a
// variable, unless it says why that is no rare helper.
absl::Status CheckNoBuiltNames(const GuestClosureTexts &texts,
                               const std::vector<std::string> &files,
                               const absl::btree_set<std::string> &rare) {
  for (const std::string &file : files) {
    for (std::string_view line : absl::StrSplit(texts.at(file), '\n')) {
      std::string_view code = absl::StripLeadingAsciiWhitespace(line);
      bool built = absl::StrContains(code, "/bin/$") ||
                   absl::StrContains(code, "/bin/\"$");
      if (built && !absl::StartsWith(code, "#") &&
          !absl::StrContains(code, "# helper-name-ok")) {
        return absl::FailedPreconditionError(absl::StrCat(
            file, ": a name under bin/ built from a variable (", code,
            "), which no search of the scripts can follow; fix: write the "
            "program's name in the line, or end the line with ",
            "# helper-name-ok: <why it is not one of ",
            absl::StrJoin(rare, " "), ">"));
      }
    }
  }
  return absl::OkStatus();
}

}  // namespace

absl::Status CheckGuestHelpers(const GuestClosureTexts &texts,
                               const std::vector<std::string> &files,
                               const absl::btree_set<std::string> &rare,
                               const absl::btree_set<std::string> &provided) {
  if (absl::Status built = CheckNoBuiltNames(texts, files, rare); !built.ok()) {
    return built;
  }
  absl::btree_set<std::string> named = GuestHelpersNamed(texts, files, rare);
  for (const std::string &helper : named) {
    if (!provided.contains(helper)) {
      return absl::FailedPreconditionError(
          absl::StrCat("the guest's scripts name ", helper,
                       ", which its image does not hold; fix: add ", helper,
                       " to the script's entry of GUEST_HELPERS_OF_SCRIPT in "
                       "test/qemu/guest_helpers.bzl"));
    }
  }
  for (const std::string &helper : provided) {
    if (!rare.contains(helper)) {
      return absl::FailedPreconditionError(
          absl::StrCat(helper,
                       " is not a rare helper (RARE_GUEST_HELPERS in "
                       "test/qemu/guest_helpers.bzl)"));
    }
    if (!named.contains(helper)) {
      return absl::FailedPreconditionError(absl::StrCat(
          "the guest's image holds ", helper, " and none of its scripts (",
          absl::StrJoin(files, " "), ") names it; fix: delete ", helper,
          " from GUEST_HELPERS_OF_SCRIPT in test/qemu/guest_helpers.bzl"));
    }
  }
  return absl::OkStatus();
}

absl::StatusOr<GuestClosureScripts> GuestClosureScriptsFor(
    const GuestClosureTexts &texts, std::string_view script, bool systemd,
    const absl::btree_map<std::string, std::string> &helpers) {
  std::vector<std::string> wanted;
  if (!script.empty()) wanted.emplace_back(script);
  if (systemd) wanted.emplace_back(kSystemd);
  auto closures = GuestClosures(texts);
  absl::btree_set<std::string> files;
  for (const std::string &name : wanted) {
    auto closure = closures.find(name);
    if (closure == closures.end()) {
      return NotFoundErrorBuilder()
             << "the test needs guest/" << name << ", which its package does "
             << "not have";
    }
    files.insert(name);
    files.insert(closure->second.begin(), closure->second.end());
  }
  GuestClosureScripts scripts;
  scripts.list.assign(files.begin(), files.end());
  absl::btree_map<std::string, std::string> archived;
  for (const std::string &file : files) archived[file] = texts.at(file);
  scripts.archive = ScriptsArchive(archived, helpers);
  return scripts;
}

}  // namespace dcfs
