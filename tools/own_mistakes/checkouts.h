// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Checkouts of HEAD beside the one that is judged, each with an output base of
// its own, so that a Bazel server of each runs at the same time.
#ifndef BEDROCK_TOOLS_OWN_MISTAKES_CHECKOUTS_H_
#define BEDROCK_TOOLS_OWN_MISTAKES_CHECKOUTS_H_

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/base/attributes.h"
#include "absl/base/nullability.h"
#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"
#include "absl/status/status.h"
#include "weakens/command_runner.h"

namespace bedrock {

// WorkersFor() (workers/workers.h) of a machine with `cpus`, whose
// /proc/loadavg and /proc/meminfo these are. One, if they say nothing of it.
int WorkersOn(unsigned int cpus, std::string_view loadavg,
              std::string_view meminfo);

// WorkersOn() of this machine, as it is now.
int WorkersHere();

// Makes a runner whose programs start in `tree`.
using RunnerIn =
    absl::AnyInvocable<absl_nonnull std::unique_ptr<groundrules::CommandRunner>(
        const std::string &tree) const>;

// One that was made.
struct Checkout {
  std::string tree = {};
  std::string output_base = {};
  // Bazel with its startup options, that of the output base among them.
  std::vector<std::string> bazel = {};
  absl_nonnull std::unique_ptr<groundrules::CommandRunner> runner;
};

class Checkouts {
 public:
  // `runner` runs git in `tree`, from which the others are made in `scratch`.
  // `say` gets a line for what cannot be removed.
  Checkouts(groundrules::CommandRunner &runner ABSL_ATTRIBUTE_LIFETIME_BOUND,
            std::string_view tree, std::span<const std::string> bazel,
            std::string_view scratch,
            absl::FunctionRef<void(std::string_view)> say
                ABSL_ATTRIBUTE_LIFETIME_BOUND);
  Checkouts(const Checkouts &) = delete;
  Checkouts &operator=(const Checkouts &) = delete;
  Checkouts(Checkouts &&) = delete;
  Checkouts &operator=(Checkouts &&) = delete;
  // Has Bazel remove the output base of each that Make() made, which stops its
  // server, and git the checkout. It removes nothing else.
  ~Checkouts();

  // Makes `count` more, each of which starts its programs by `runner_in`.
  absl::Status Make(int count, const RunnerIn &runner_in);

  const std::vector<Checkout> &all() const ABSL_ATTRIBUTE_LIFETIME_BOUND {
    return made_;
  }

 private:
  groundrules::CommandRunner *absl_nonnull runner_;
  std::string tree_;
  std::vector<std::string> bazel_;
  std::string scratch_;
  absl::FunctionRef<void(std::string_view)> say_;
  std::string made_in_;  // in `scratch_`, once there is one
  std::vector<Checkout> made_;
};

}  // namespace bedrock

#endif  // BEDROCK_TOOLS_OWN_MISTAKES_CHECKOUTS_H_
