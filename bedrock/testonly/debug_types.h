// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef BEDROCK_TESTONLY_DEBUG_TYPES_H_
#define BEDROCK_TESTONLY_DEBUG_TYPES_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/base/nullability.h"
#include "absl/container/btree_map.h"

namespace bedrock {

// Where the members of a program's types are, from its debug information. Types
// have the names that a demangled function has for them, and spaces and the
// suffixes of numbers don't matter.
class DebugTypes {
 public:
  // Of what `llvm-dwarfdump --debug-info` prints. It keeps views of `dump`.
  explicit DebugTypes(std::string_view dump);

  // The member that has the byte `offset` of an array of `type`, such as
  // `.nodes_.shards_[].mutex`, and nothing if the type isn't known. The path
  // ends at the last member that isn't a library's (of the standard library or
  // Abseil), and leaves those between out: who uses a std::array doesn't know
  // what its member is called. Of a library's own type it has the first member
  // that has a name.
  std::optional<std::string> MemberAt(std::string_view type,
                                      uint64_t offset) const;

  // The bytes of an object of `type`, and nothing if the type isn't known.
  std::optional<uint64_t> SizeOfType(std::string_view type) const;

  // The type of the slots of the Abseil hash table that an object of `type` has
  // in itself. Nothing if it has none, or several that differ.
  std::optional<std::string> TableSlotOf(std::string_view type) const;

 private:
  // An entry of the dump.
  struct Entry {
    std::string_view tag = {};
    std::string_view name = {};
    std::optional<uint64_t> size = {};
    // Of a member: where it is in what it is in.
    uint64_t at = 0;
    // Of an array: how many it has.
    uint64_t count = 0;
    bool is_declaration = false;
    bool is_static = false;
    // The entry of its type. 0 for none.
    uint64_t type = 0;
    // The entry that it is in. 0 for none.
    uint64_t within = 0;
    std::vector<uint64_t> members = {};
  };
  // One step on the way to a member.
  struct Step {
    std::string record;
    std::string_view member;
  };

  void ReadLine(std::string_view line);
  void ReadTag(std::string_view line);
  static void SetAttribute(std::string_view key, std::string_view value,
                           Entry &entry);
  const Entry *absl_nullable Find(uint64_t offset) const;
  // Past typedefs, const and the like.
  const Entry *absl_nullable Plain(uint64_t offset) const;
  uint64_t SizeOf(uint64_t offset) const;
  std::string NameOf(const Entry &entry) const;
  const Entry *absl_nullable Named(std::string_view type) const;
  // The member or base of `record` that has the byte `offset`.
  const Entry *absl_nullable MemberOf(const Entry &record,
                                      uint64_t offset) const;
  // The type of the slots of `table`, a raw_hash_set.
  std::optional<std::string> SlotOf(const Entry &table) const;
  // The types of what an object of `type` has in itself.
  std::vector<const Entry *absl_nullable> PartsOf(const Entry &type) const;
  std::vector<Step> StepsTo(const Entry &type, uint64_t offset) const;
  // What MemberAt says of the way `steps`.
  static std::string PathOf(const std::vector<Step> &steps);

  // By their offsets, of which none is 0.
  absl::btree_map<uint64_t, Entry> entries_;
  // While the dump is read, those that the next one may be in, with how deep
  // each is. One that says nothing of a type is not in `entries_`, and here is
  // the one that it is in.
  std::vector<std::pair<size_t, uint64_t>> within_;
  // The one whose attributes come, or 0.
  uint64_t open_ = 0;
  absl::btree_map<std::string, uint64_t> by_name_;
};

// `text` up to the `>` or `,` that ends the template argument at its start.
std::string_view FirstTemplateArgument(std::string_view text);

// The demangled `function` without its parameters and ABI tags. A result that
// stands before it stays.
std::string FunctionName(std::string_view function);

// The class whose member the function with that name is, or its namespace.
// Empty if it has neither.
std::string_view ScopeOf(std::string_view function_name);

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_DEBUG_TYPES_H_
