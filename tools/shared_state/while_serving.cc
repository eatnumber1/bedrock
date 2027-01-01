// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "tools/shared_state/while_serving.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "bedrock/status.h"
#include "tools/shared_state/index.h"

namespace bedrock {
namespace {

// A set of functions with all that they call.
class Callees {
 public:
  explicit Callees(const ProgramIndex &index) : index_(index) {}

  void Add(const std::string &function, std::string_view reason) {
    if (why_.try_emplace(function, reason).second) waiting_.push_back(function);
    while (!waiting_.empty()) {
      std::string caller = std::move(waiting_.back());
      waiting_.pop_back();
      for (const std::string &callee : NamesOf(index_.calls, caller)) {
        bool is_new =
            why_.try_emplace(callee,
                             absl::StrCat(index_.Readable(caller), " calls it"))
                .second;
        if (is_new) waiting_.push_back(callee);
      }
    }
  }

  bool Has(const std::string &function) const {
    return why_.contains(function);
  }
  WhileServing Functions() && { return std::move(why_); }

 private:
  const ProgramIndex &index_;
  WhileServing why_;
  std::vector<std::string> waiting_;
};

}  // namespace

absl::StatusOr<WhileServing> FunctionsWhileServing(const ProgramIndex &index,
                                                   std::string_view serving) {
  Callees callees(index);
  // What the facts name so runs whenever its caller does, which none says.
  constexpr std::string_view kUnknown[] = {"a library", "a field's default",
                                           "a pointer to a member"};
  for (std::string_view unknown : kUnknown) {
    callees.Add(std::string(unknown), "it runs at any time");
  }
  for (const std::string &function : index.any_time) {
    callees.Add(function, "it can be called from anywhere");
  }
  for (const auto &[function, by] : index.named_by) {
    callees.Add(function, absl::StrCat("its address is taken in ",
                                       index.Readable(*by.begin())));
  }
  NameSet serves;
  for (const auto &[function, readable] : index.functions) {
    if (readable == serving) serves.insert(function);
    if (function != "main" && NamesOf(index.callers, function).empty()) {
      callees.Add(function, "no call of it is seen");
    }
  }
  // What serves may also have a caller that none is seen to call.
  bool called = absl::c_any_of(serves, [&](const std::string &function) {
    return absl::c_any_of(
        NamesOf(index.callers, function),
        [&](const std::string &caller) { return !callees.Has(caller); });
  });
  if (!called) {
    return FailedPreconditionErrorBuilder()
           << "main and what it calls never call " << serving
           << ", so nothing says when the program serves";
  }
  for (const std::string &function : serves) callees.Add(function, "it serves");
  return std::move(callees).Functions();
}

}  // namespace bedrock
