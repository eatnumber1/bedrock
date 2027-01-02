// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TESTONLY_SHARED_PLACES_H_
#define BEDROCK_TESTONLY_SHARED_PLACES_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/statusor.h"
#include "bedrock/testonly/debug_types.h"
#include "bedrock/testonly/shared_trace.h"

namespace bedrock {

// A function that an instruction is in, and its line there.
struct SourcePlace {
  std::string function;
  // `FILE:LINE:COLUMN`.
  std::string line;
};

// The places of each address, the innermost inlined function first.
using SourcePlaces = absl::flat_hash_map<uint64_t, std::vector<SourcePlace>>;

// What `llvm-symbolizer --addresses` prints of addresses in the code.
SourcePlaces ParseSourcePlaces(std::string_view output);

// The same of `DATA ADDRESS`: for each the variable that has it and the offset
// in it, as `NAME+OFFSET`, and none for what is no variable's. Offsets are
// those of whole words, 8 bytes.
absl::StatusOr<absl::btree_map<uint64_t, std::string>> ParseVariables(
    std::string_view output);

// The addresses that PlacesOf asks for: of code, and of variables.
struct AskedAddresses {
  absl::btree_set<uint64_t> code;
  absl::btree_set<uint64_t> data;
};
void AddAddresses(const SharedBytes &shared, AskedAddresses &asked);

// How a request uses what is shared.
struct PlaceUse {
  // Where in the source, such as `p::Use at p/use.cc:7:3`.
  std::string place;
  bool is_read = false;
  bool is_written = false;
  friend bool operator==(const PlaceUse &, const PlaceUse &) = default;
};
struct SharedPlace {
  PlaceUse first;
  PlaceUse second;
};
// By who owns it.
using SharedPlaces = absl::btree_map<std::string, SharedPlace>;

// What two requests share, by who owns it:
//
//   bedrock::Counters.parts_[].mutex   a member of a type
//   table of TYPE.second.count         the same, in an Abseil hash table
//   memory of pcacheAlloc+16           C's, or mapped: the word in the block
//   unixBigLock+0                      a variable
//   malloc                             one gave back what the other got
//
// An error if nobody knows whose it is, as of what is on a stack: one row of
// the list would stand for all such memory.
absl::StatusOr<SharedPlaces> PlacesOf(
    const SharedBytes &shared, const SourcePlaces &code,
    const absl::btree_map<uint64_t, std::string> &variables,
    const DebugTypes &types);

// The rows of a pair of requests: what it shares when the first answers before
// the second and when the second does. Which is in the row only if the other
// has no such row. Each with where it is used.
absl::btree_map<std::string, std::string> RowsOf(
    std::string_view pair, const SharedPlaces &first_before,
    const SharedPlaces &second_before);

// The rows of the list `text`: its lines, without comments.
//
// `PAIR memory of FUNCTION`, without a word, stands for each word of the memory
// that the function got, in either order. It is for memory of which the words
// say nothing, as they are others with each change of who owns it.
absl::btree_set<std::string> ParseSharedList(std::string_view text);

// The list `text` as it would be right for `rows`: what is gone is taken out,
// and what is new is at the end. The comments stay.
std::string RenderSharedList(
    std::string_view text,
    const absl::btree_map<std::string, std::string> &rows);

// One text for each row that is new, with where it is used, for each that is
// gone, and for each that another row of the list stands for.
std::vector<std::string> CompareSharedList(
    const absl::btree_set<std::string> &list,
    const absl::btree_map<std::string, std::string> &rows);

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_SHARED_PLACES_H_
