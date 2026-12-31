// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Plants whose texts follow moved code, which the weakens check reads as no
// changed expected value. A plant is a tuple in a BUILD file: a name, the
// check that catches it, the text to find in a source file and the text to
// put there. The rule is above PlantsOf (weakens_plants.cc).
#ifndef GROUNDRULES_WEAKENS_WEAKENS_PLANTS_H_
#define GROUNDRULES_WEAKENS_WEAKENS_PLANTS_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/flat_hash_set.h"

namespace groundrules {

// A plant whose texts a BUILD file's change changes, to the same break.
struct PlantMove {
  std::string old_find;
  std::string new_find;
  size_t plant = 0;  // which plant of the old file it is
};

// What the change of one BUILD file does to its plants.
struct Plants {
  std::vector<PlantMove> moves;
  // The base names of the C++ files that either side of the file names.
  absl::flat_hash_set<std::string> sources;
};

// Reads the plants of the two sides of a BUILD file.
Plants PlantsOf(std::string_view before, std::string_view after);

// Whether the text to find of `move` follows the change of a source file from
// `before` to `after`.
bool Follows(const PlantMove &move, std::string_view before,
             std::string_view after);

// The lines (counted from 1) of the old BUILD file that the moves `proved`
// (indices into PlantsOf's `moves`) explain.
absl::flat_hash_set<int> PlantLines(std::string_view before,
                                    std::string_view after,
                                    const absl::flat_hash_set<size_t> &proved);

}  // namespace groundrules

#endif  // GROUNDRULES_WEAKENS_WEAKENS_PLANTS_H_
