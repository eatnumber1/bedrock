// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Types that shared_name_2.cc has too (type_names_test.cc).
#include "tools/type_names/testonly/shared_name.h"

namespace bedrock {

// NOLINTBEGIN(misc-use-internal-linkage): the names have to clash.
// NOLINTBEGIN(modernize-use-using): a typedef names a struct for the linker.

struct Clash {
  int number = 0;
};

typedef struct {
  int number;
} ClashingTypedef;

typedef struct {
  int number;
} OnlyAnArgument;

enum class ClashingEnum : unsigned char { kOne };

// NOLINTEND(modernize-use-using)
// NOLINTEND(misc-use-internal-linkage)

namespace {
struct Unnamed {
  int number = 0;
};
}  // namespace

int First() {
  struct Local {
    int number = 0;
  };
  Clash clash;
  Unnamed unnamed;
  Local local;
  Same same;
  Pair<Unnamed> pair;
  Pair<Local *> local_pair = {.second = &local};
  Pair<Pair<Local>> local_pairs;
  Named<int(Local)> function;
  Pair<OnlyAnArgument> argument;
  Holder<OnlyDeclared<Local>> holder;
  ClashingTypedef named = {.number = 0};
  return clash.number + static_cast<int>(ClashingEnum::kOne) + unnamed.number +
         local.number + same.number + pair.second.number +
         local_pair.second->number + local_pairs.second.second.number +
         function.number + named.number + argument.second.number +
         holder.held.number;
}

}  // namespace bedrock
