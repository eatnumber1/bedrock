// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The names that the structs of a program lost when its files were linked.
//
// llvm-link gives structs with the same members one of their names, whatever
// they were called. What a specification permits for one of them would then
// be permitted for the others, too, and nothing in the linked program says so.
// So its text has a line for each of them, a comment to LLVM:
//   ; twin "struct.kept" "struct.lost"
// and one that says that somebody looked for them (kNamesWereRead).
#ifndef BEDROCK_EQUIVALENCE_TWINS_H_
#define BEDROCK_EQUIVALENCE_TWINS_H_

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"

namespace bedrock {

// Of a struct's name, without what clang and LLVM add to it: `.base`, for a
// class where it is the base of another and has room at its end, which the
// other uses, and the numbers of all but one of the structs that had a name.
std::string_view StructStem(std::string_view name);

// The lost names, by the kept one.
using Twins = absl::btree_map<std::string, absl::btree_set<std::string>>;

// Finds them, one file at a time.
class TwinFinder {
 public:
  // `linked` and `file` are what llvm-dis writes, or at least the beginning:
  // what comes after the types is not read.
  explicit TwinFinder(std::string_view linked);
  void Add(std::string_view file);

  const Twins &twins() const { return twins_; }

 private:
  using Shapes = absl::btree_map<std::string, int>;

  // The number of what each struct in `text` consists of, by name.
  Shapes ShapesIn(std::string_view text);
  // That of the struct `name`, which has `members`. Adds it to `shapes`.
  int ShapeOf(const std::string &name,
              const absl::btree_map<std::string, std::string_view> &members,
              Shapes &shapes);

  absl::flat_hash_map<std::string, int> shapes_;
  absl::flat_hash_map<int, std::vector<std::string>> kept_;
  Twins twins_;
};

// The lines for a program's text, and what they say there.
std::string TwinLines(const Twins &twins);
Twins TwinsIn(std::string_view program);

// What the text of a linked program has if each of its files was read for them.
constexpr std::string_view kNamesWereRead = "\n; names of structs were read\n";
// source: the name that llvm-link gives to what it writes.
constexpr std::string_view kLinkedByLlvmLink =
    "\nsource_filename = \"llvm-link\"\n";
// Whether `program` was linked and does not have that line. What was compiled
// alone has all names, and its text has the name of its source.
bool NamesMayBeLost(std::string_view program);

}  // namespace bedrock

#endif  // BEDROCK_EQUIVALENCE_TWINS_H_
