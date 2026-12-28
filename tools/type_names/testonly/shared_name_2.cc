// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Types that shared_name_1.cc has too (type_names_test.cc).
#include <cstdint>

#include "tools/type_names/testonly/shared_name.h"

namespace bedrock {

// NOLINTBEGIN(misc-use-internal-linkage): the names have to clash.
// NOLINTBEGIN(modernize-use-using): a typedef names a struct for the linker.

struct Clash {
  int64_t number = 0;
};

typedef struct {
  int64_t number;
} ClashingTypedef;

typedef struct {
  int64_t number;
} OnlyAnArgument;

enum class ClashingEnum : int { kOne };

// NOLINTEND(modernize-use-using)
// NOLINTEND(misc-use-internal-linkage)

namespace {
struct Unnamed {
  int64_t number = 0;
};
}  // namespace

int64_t Second() {
  struct Local {
    int64_t number = 0;
  };
  Clash clash;
  Unnamed unnamed;
  Local local;
  Same same;
  Pair<Unnamed> pair;
  Pair<Local *> local_pair = {.second = &local};
  Pair<Pair<Local>> local_pairs;
  Named<int64_t(Local)> function;
  Pair<OnlyAnArgument> argument;
  Holder<OnlyDeclared<Local>> holder;
  ClashingTypedef named = {.number = 0};
  return clash.number + static_cast<int64_t>(ClashingEnum::kOne) +
         unnamed.number + local.number + same.number + pair.second.number +
         local_pair.second->number + local_pairs.second.second.number +
         function.number + named.number + argument.second.number +
         holder.held.number;
}

}  // namespace bedrock
