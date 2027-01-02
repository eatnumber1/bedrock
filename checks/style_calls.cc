// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "checks/style_calls.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/attributes.h"
#include "absl/base/no_destructor.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "checks/source_tree.h"
#include "checks/starlark.h"
#include "checks/tree_refusal.h"
#include "groundrules/refusal.h"
#include "re2/re2.h"

namespace groundrules {
namespace {

constexpr Rule kStyleRule("docs/rules/style/structural-style-checks.md");
constexpr std::string_view kStyleCall = "style_findings_here";
constexpr std::string_view kStyleTest = "style_checks_test";

using Names = absl::btree_set<std::string>;

// The names that the calls in `node` call, by which the file `file` loads them.
Names CalledNames(const StarlarkNode &node, const StarlarkNode &file) {
  absl::btree_map<std::string_view, std::string_view> aliases;
  for (const StarlarkNode *load : CallsOf(file, "load")) {
    for (const StarlarkNode &argument : load->children) {
      if (argument.kind != StarlarkKind::kKeyword) continue;
      aliases[argument.text] = argument.children.front().text;
    }
  }
  Names names;
  for (const StarlarkNode *call : NodesOfKind(node, StarlarkKind::kCall)) {
    auto alias = aliases.find(CalledName(*call));
    names.emplace(alias == aliases.end() ? CalledName(*call) : alias->second);
  }
  return names;
}

// Whether one of `names` is of a C++ rule or of a macro among `macros`.
bool DeclaresCxx(const Names &names, const Names &macros) {
  return absl::c_any_of(names, [&macros](std::string_view name) {
    return name.ends_with("cc_library") || name.ends_with("cc_binary") ||
           name.ends_with("cc_test") || macros.contains(name);
  });
}

// The macros of the .bzl files `files` that declare a C++ target.
Names CxxMacros(const std::vector<StarlarkNode> &files) {
  absl::btree_map<std::string, Names> calls;
  for (const StarlarkNode &file : files) {
    for (const StarlarkNode &statement : file.children) {
      if (statement.kind != StarlarkKind::kDef) continue;
      calls[statement.text].merge(CalledNames(statement, file));
    }
  }
  Names macros;
  size_t before = 0;
  do {
    before = macros.size();
    for (const auto &[macro, names] : calls) {
      if (DeclaresCxx(names, macros)) macros.insert(macro);
    }
  } while (macros.size() > before);
  return macros;
}

bool IsStyleCall(const StarlarkNode &statement) {
  return statement.kind == StarlarkKind::kCall &&
         CalledName(statement) == kStyleCall;
}

// Whether nothing is below the style call of `file`, which has one, or only the
// call that reads what that one made, and declares no C++ target.
bool EndsWithStyleCall(const StarlarkNode &file) {
  auto last = file.children.rbegin();
  if (last->kind == StarlarkKind::kCall &&
      CalledName(*last) == "proof_list_here") {
    ++last;
  }
  return IsStyleCall(*last);
}

class StyleCalls {
 public:
  explicit StyleCalls(const SourceTree &tree ABSL_ATTRIBUTE_LIFETIME_BOUND)
      : tree_(tree) {}

  std::vector<TreeRefusal> Judge() && {
    for (const auto &[path, unused] : tree_.files()) {
      if (!IsCxxFile(path)) continue;
      with_cxx_.emplace(NearestPackage(tree_, path).value_or(""));
    }
    std::vector<StarlarkNode> macros;
    absl::btree_map<std::string, StarlarkNode> builds;
    for (const auto &[path, text] : FilesOf(tree_, [](std::string_view path) {
           return path.ends_with(".bzl") || BaseName(path) == "BUILD.bazel";
         })) {
      absl::StatusOr<StarlarkNode> file = ParseStarlark(text);
      if (!file.ok()) {
        Refuse(
            path, Phrase("make it valid Starlark"),
            "does not parse, so its C++ targets cannot be read: ",
            file.status().ToString(absl::StatusToStringMode::kWithNoExtraData));
      } else if (path.ends_with(".bzl")) {
        macros.push_back(*std::move(file));
      } else {
        builds.emplace(path, *std::move(file));
      }
    }
    Names cxx_macros = CxxMacros(macros);
    for (const auto &[path, file] : builds) {
      JudgeCall(path, file, DeclaresCxx(CalledNames(file, file), cxx_macros));
      ReadTests(path, file);
    }
    JudgeTests();
    return std::move(refusals_);
  }

 private:
  template <typename... Rest>
  void Refuse(std::string_view path, const Phrase &fix, Literal what,
              const Rest &...rest) {
    refusals_.push_back({.path = std::string(path),
                         .refusal = Refusal(Phrase::About(path, what, rest...),
                                            fix, kStyleRule)});
  }

  void JudgeCall(const std::string &path, const StarlarkNode &file,
                 bool declares_cxx) {
    std::string package(NearestPackage(tree_, path).value_or(""));
    auto calls = absl::c_count_if(file.children, IsStyleCall);
    if (calls > 0) with_call_.emplace(package, path);
    if (calls > 1 || (calls == 1 && !EndsWithStyleCall(file))) {
      Refuse(path, Phrase("move the call to the end of the file"),
             "style_findings_here() is not the last statement, so the targets "
             "declared after it get no style checks");
    } else if (calls == 0 && declares_cxx && with_cxx_.contains(package)) {
      Refuse(path,
             Phrase("end the file with style_findings_here(), and add the "
                    "package's :style_findings to the findings of the "
                    "project's style_checks_test"),
             "declares C++ targets and calls no style_findings_here()");
    }
  }

  // Adds the packages that each style_checks_test of `file` reads.
  void ReadTests(const std::string &path, const StarlarkNode &file) {
    static const absl::NoDestructor<RE2> kFindings(
        R"((?://([^:]*))?:style_findings)");
    std::string package(NearestPackage(tree_, path).value_or(""));
    for (const StarlarkNode *test : CallsOf(file, kStyleTest)) {
      const StarlarkNode *findings = KeywordArgument(*test, "findings");
      if (findings == nullptr) continue;
      for (const StarlarkNode *item :
           NodesOfKind(*findings, StarlarkKind::kString)) {
        std::optional<std::string> other;
        if (!RE2::FullMatch(item->text, *kFindings, &other)) continue;
        read_.emplace(other.value_or(package), path);
      }
    }
  }

  // Compares the packages that a test reads with those that have the call.
  void JudgeTests() {
    for (const auto &[package, path] : with_call_) {
      if (read_.contains(package)) continue;
      Refuse(path,
             Phrase("add //", package,
                    ":style_findings to the findings of the project's "
                    "style_checks_test"),
             "calls style_findings_here(), but no style_checks_test has its "
             "style_findings, so nothing reads them");
    }
    for (const auto &[package, path] : read_) {
      if (with_call_.contains(package)) continue;
      Refuse(path, Phrase("take it off the findings, or add the call"),
             "has a style_checks_test of //", package,
             ":style_findings, and that package has no call");
    }
  }

  const SourceTree &tree_;
  Names with_cxx_;  // the packages that have a .cc or a .h
  // The build file of each package that calls style_findings_here(), and of the
  // test that reads each package.
  absl::btree_map<std::string, std::string> with_call_;
  absl::btree_map<std::string, std::string> read_;
  std::vector<TreeRefusal> refusals_;
};

}  // namespace

std::vector<TreeRefusal> StyleFindingsLast(const SourceTree &tree) {
  return StyleCalls(WithoutNestedModules(tree)).Judge();
}

}  // namespace groundrules
