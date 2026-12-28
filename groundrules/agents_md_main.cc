// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Prints AGENTS.md as its template and the rule files make it
// (groundrules/agents_md.h):
//
//   agents_md [SHARED] TEMPLATE FILE...
//   agents_md check PAGE BUILT
//   agents_md index FILE...
//
// A FILE docs/rules/TOPIC/NAME.md is the project's own rule. One with a
// directory before that, as a file of another Bazel module has, is shared, and
// the page links it as URL/COMMIT/docs/rules/TOPIC/NAME.md. SHARED is then
//
//   --shared_url=URL --module_file=MODULE.bazel --shared_template=PAGE
//   [--without=FILE] [--shared_commit=COMMIT]
//
// where MODULE.bazel is the project's and COMMIT is the one at which it pins
// bedrock, the module of the shared rules: a page then can't link to
// another version of a rule than the one it quotes. A COMMIT that is given must
// be that one. PAGE is groundrules's own template, whose sections stand where
// TEMPLATE has the line `<!-- shared rules -->`. FILE names the shared rules
// that the project leaves out, in lines `TOPIC/NAME: REASON`.
//
// With --output=FILE the page goes there instead, so that a build step needs no
// shell to redirect it.
//
// `index` prints the page that lists each FILE.
//
// `check` prints nothing, and fails unless the file PAGE is the same as BUILT,
// the page that the build made.

#include <fcntl.h>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/strip.h"
#include "bedrock/backing_syscalls.h"
#include "bedrock/fd.h"
#include "bedrock/status.h"
#include "bedrock/subprocess.h"
#include "bedrock/syscalls.h"
#include "groundrules/agents_md.h"
#include "groundrules/left_out.h"

// NOLINTBEGIN(misc-use-internal-linkage): the flag objects ABSL_FLAG defines
// are looked up by name from other translation units.
ABSL_FLAG(std::string, shared_url, "",
          "where the versions of the shared rule files are, such as "
          "https://github.com/OWNER/REPOSITORY/blob");
ABSL_FLAG(std::string, shared_commit, "",
          "the commit of the shared rule files, 40 digits; if not given, the "
          "one that --module_file pins");
ABSL_FLAG(std::string, module_file, "",
          "the project's MODULE.bazel, which pins bedrock");
ABSL_FLAG(std::string, shared_template, "",
          "the template whose sections every project's page has");
ABSL_FLAG(std::string, without, "",
          "a file that names the shared rules to leave out");
ABSL_FLAG(std::string, output, "",
          "the file that the page is written to, instead of standard output");
// NOLINTEND(misc-use-internal-linkage)

namespace {

constexpr std::string_view kRuleDirectory = "docs/rules/";
constexpr std::string_view kIndex = "docs/rules/index.md";
constexpr size_t kCommitLength = 40;  // the hexadecimal digits of a SHA-1

absl::StatusOr<std::string> ReadFile(std::string_view path) {
  ASSIGN_OR_RETURN(bedrock::FileDescriptor fd,
                   bedrock::syscalls::open(path, O_RDONLY));
  return bedrock::ReadAll(fd);
}

absl::Status WriteFile(const std::string &path, std::string_view contents) {
  ASSIGN_OR_RETURN(
      bedrock::FileDescriptor fd,
      bedrock::syscalls::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644));
  while (!contents.empty()) {
    ASSIGN_OR_RETURN(size_t written, bedrock::BackingWrite(fd, contents.data(),
                                                           contents.size()));
    contents.remove_prefix(written);
  }
  return absl::OkStatus();
}

// Where a reader of the page finds the rule file `path`, called `name` in the
// module it is of.
absl::StatusOr<std::string> Link(std::string_view path, std::string_view name,
                                 std::string_view commit) {
  if (path == name) return std::string(name);
  std::string url = absl::GetFlag(FLAGS_shared_url);
  if (url.empty() || commit.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << path
           << " is a shared rule, which needs --shared_url and --shared_commit "
           << "or --module_file";
  }
  return absl::StrCat(url, "/", commit, "/", name);
}

// The override of bedrock in the text of a MODULE.bazel, from its
// function's name to its closing parenthesis, without comments. Empty if there
// is none.
std::string Override(std::string_view module_file) {
  std::string code;
  for (std::string_view line : absl::StrSplit(module_file, '\n')) {
    absl::StrAppend(&code, line.substr(0, line.find('#')), "\n");
  }
  for (std::string_view call : absl::StrSplit(code, ')')) {
    size_t name = call.rfind("_override(");
    if (name == std::string_view::npos ||
        !absl::StrContains(call.substr(name), "\"bedrock\"")) {
      continue;
    }
    size_t before = call.find_last_of(" \n", name);
    return std::string(
        call.substr(before == std::string_view::npos ? 0 : before + 1));
  }
  return "";
}

// The first commit in `pin`: hexadecimal digits, as many as a commit has and no
// more, as the sha256 of an archive does. Empty if there is none.
std::string CommitIn(std::string_view pin) {
  for (std::string_view word :
       absl::StrSplit(pin, absl::ByAnyChar("\"/.- \n"))) {
    if (word.size() == kCommitLength &&
        absl::c_all_of(word, absl::ascii_isxdigit)) {
      return std::string(word);
    }
  }
  return "";
}

// The commit at which the page links the shared rules: the one at which
// --module_file pins bedrock, and an error if --shared_commit is given and
// is another. bedrock from a directory has no commit: its rules are linked
// at main, or at --shared_commit. Empty without --module_file.
absl::StatusOr<std::string> SharedCommit() {
  std::string commit = absl::GetFlag(FLAGS_shared_commit);
  std::string module_file = absl::GetFlag(FLAGS_module_file);
  if (commit.empty() && module_file.empty()) return "";
  ASSIGN_OR_RETURN(std::string contents, ReadFile(module_file));
  std::string pin = Override(contents);
  if (absl::StartsWith(pin, "local_path_override(")) {
    return commit.empty() ? "main" : commit;
  }
  std::string pinned = CommitIn(pin);
  if (commit.empty() && pinned.empty()) {
    return bedrock::FailedPreconditionErrorBuilder()
           << module_file << " names no commit of bedrock; fix: pin it with "
           << "a git_override or an archive_override that has all 40 digits";
  }
  if (commit.empty() || commit == pinned) return pinned;
  return bedrock::FailedPreconditionErrorBuilder()
         << "'" << commit << "' is not the commit of bedrock that "
         << module_file
         << " pins; fix: give agents_page() no commit, and it takes the one "
         << "that MODULE.bazel has";
}

// The rule files at `paths`, by their paths from the root of their module. A
// shared one is linked at `commit`.
absl::StatusOr<absl::btree_map<std::string, groundrules::RulePage>> RuleFiles(
    std::span<const std::string> paths, std::string_view commit) {
  absl::btree_map<std::string, groundrules::RulePage> files;
  for (const std::string &path : paths) {
    ASSIGN_OR_RETURN(std::string contents, ReadFile(path));
    size_t start = path.rfind(kRuleDirectory);
    std::string name = path.substr(start == std::string::npos ? 0 : start);
    ASSIGN_OR_RETURN(std::string link, Link(path, name, commit));
    bool added =
        files.insert({name, {.contents = std::move(contents), .link = link}})
            .second;
    if (!added) {
      return bedrock::InvalidArgumentErrorBuilder()
             << name << " is two files, the second " << path;
    }
  }
  return files;
}

// What the flags say of the shared rules, which are at `commit`.
absl::StatusOr<groundrules::SharedPage> Shared(std::string_view commit) {
  groundrules::SharedPage shared;
  if (std::string path = absl::GetFlag(FLAGS_shared_template); !path.empty()) {
    ASSIGN_OR_RETURN(shared.template_text, ReadFile(path));
  }
  if (std::string path = absl::GetFlag(FLAGS_without); !path.empty()) {
    ASSIGN_OR_RETURN(std::string left_out, ReadFile(path));
    ASSIGN_OR_RETURN(shared.left_out, groundrules::ParseLeftOut(left_out),
                     _.SetPrepend() << path << ": ");
  }
  shared.index_link =
      absl::StrCat(absl::GetFlag(FLAGS_shared_url), "/", commit, "/", kIndex);
  return shared;
}

absl::StatusOr<std::string> Page(std::span<const std::string> arguments) {
  if (arguments.empty()) {
    return bedrock::InvalidArgumentErrorBuilder()
           << "usage: agents_md TEMPLATE FILE... or agents_md check PAGE BUILT"
           << " or agents_md index FILE...";
  }
  ASSIGN_OR_RETURN(std::string commit, SharedCommit());
  ASSIGN_OR_RETURN(std::string template_text, ReadFile(arguments[0]));
  ASSIGN_OR_RETURN(auto files, RuleFiles(arguments.subspan(1), commit));
  ASSIGN_OR_RETURN(groundrules::SharedPage shared, Shared(commit));
  for (const auto &[path, reason] : shared.left_out) {
    if (auto file = files.find(path);
        file != files.end() && file->second.link == path) {
      return bedrock::InvalidArgumentErrorBuilder()
             << path << " is no shared rule, and only those are left out; fix: "
             << "delete the file, or its entry in `without`";
    }
  }
  return groundrules::AgentsPage(template_text, files, shared);
}

// The index of the rule files at `paths`, which are of this project. A link in
// it starts at the root, because the index is not there.
absl::StatusOr<std::string> Index(std::span<const std::string> paths) {
  ASSIGN_OR_RETURN(auto files, RuleFiles(paths, ""));
  for (auto &[name, page] : files) page.link = absl::StrCat("/", name);
  return groundrules::RulesIndex(files);
}

// Whether the checked-in `path` is what the build made at `built`.
absl::Status CheckCurrent(const std::string &path, std::string_view built) {
  ASSIGN_OR_RETURN(std::string current, ReadFile(path));
  ASSIGN_OR_RETURN(std::string page, ReadFile(built));
  if (current == page) return absl::OkStatus();
  // BUILT is PACKAGE/NAME.md, which the target //PACKAGE:NAME makes.
  std::string_view package;
  std::string_view target = absl::StripSuffix(built, ".md");
  if (size_t slash = target.rfind('/'); slash != std::string_view::npos) {
    package = target.substr(0, slash);
    target.remove_prefix(slash + 1);
  }
  return bedrock::FailedPreconditionErrorBuilder()
         << path << " is not the page its template and the rule files make; "
         << "fix: change the rule file or the template, then bazel build //"
         << package << ":" << target << " && install -m 644 bazel-bin/" << built
         << " " << path;
}

absl::Status Run(std::span<const std::string> arguments) {
  constexpr size_t kCheckArguments = 3;  // check PAGE BUILT
  if (arguments.size() == kCheckArguments && arguments[0] == "check") {
    return CheckCurrent(arguments[1], arguments[2]);
  }
  bool index = !arguments.empty() && arguments[0] == "index";
  ASSIGN_OR_RETURN(std::string page,
                   index ? Index(arguments.subspan(1)) : Page(arguments));
  std::string output = absl::GetFlag(FLAGS_output);
  if (!output.empty()) return WriteFile(output, page);
  absl::PrintF("%s", page);
  return absl::OkStatus();
}

}  // namespace

// The standard library throws only on allocation failure, which this tool does
// not handle (no catch: style 1.2).
// NOLINTNEXTLINE(bugprone-exception-escape): only std::bad_alloc can escape.
int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::vector<std::string> arguments;
  for (std::string_view argument : absl::ParseCommandLine(argc, argv)) {
    arguments.emplace_back(argument);
  }
  absl::Status status = Run(std::span<const std::string>(arguments).subspan(1));
  if (!status.ok()) {
    absl::FPrintF(stderr, "agents_md: %s\n", status.ToString());
    return 1;
  }
  return 0;
}
