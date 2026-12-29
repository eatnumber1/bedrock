// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The checks of what a line of C or C++ code says. Each has a refusal for each
// line of `text`, the contents of the file `path`, that breaks its rule. Those
// that look for a name read neither comments nor literals.
#ifndef GROUNDRULES_CHECKS_CODE_CHECKS_H_
#define GROUNDRULES_CHECKS_CODE_CHECKS_H_

#include <string_view>
#include <vector>

#include "groundrules/refusal.h"

namespace groundrules {

// A std type goes by its std name, not by Abseil's alias of it
// (docs/rules/style/std-optional-string-view.md).
std::vector<Refusal> AbslStdAliases(std::string_view path,
                                    std::string_view text);

// RETURN_IF_ERROR and ASSIGN_OR_RETURN are written without ABSL_
// (docs/rules/style/propagate-with-macros.md).
std::vector<Refusal> AbslPrefixedStatusMacros(std::string_view path,
                                              std::string_view text);

// No DLOG, DVLOG, DPLOG or DCHECK (docs/rules/style/abseil-logging.md).
std::vector<Refusal> DebugLogging(std::string_view path, std::string_view text);

// No code reads or changes the environment of its process
// (docs/rules/style/no-environment-variables.md). `path` may be Python or
// Starlark too. What a program gives a child as its environment is not refused.
// Of C and C++ a variable's name is refused too, where it is on one line with
// the call of a helper or the map that gives the value, if the name of either
// has "env" or "variable" in it. A name that third-party programs set or read,
// such as PATH, passes.
std::vector<Refusal> EnvironmentVariables(std::string_view path,
                                          std::string_view text);

// C++ outside the wrappers of the system calls uses no errno: a status is the
// only error channel (docs/rules/style/status-only-error-channel.md).
std::vector<Refusal> ErrnoOutsideWrappers(std::string_view path,
                                          std::string_view text);

// A local std::vector or std::string is not made with a size and left at it
// (docs/rules/style/fixed-arrays.md). That it is resized later is not seen: say
// so in the list of exceptions.
std::vector<Refusal> FixedArrays(std::string_view path, std::string_view text);

// [[nodiscard]] is on no function that returns a Status or a StatusOr
// (docs/rules/style/nodiscard.md).
std::vector<Refusal> NodiscardOnStatus(std::string_view path,
                                       std::string_view text);

// A comment beside or above a node_hash_map or a node_hash_set says why its
// keys must stay put too (docs/rules/style/hash-table-choice.md).
std::vector<Refusal> NodeHashWithoutReason(std::string_view path,
                                           std::string_view text);

// A comment beside or above a std::shared_ptr, or what makes one, speaks of the
// owners or of what is shared (docs/rules/style/shared-ownership.md). A use of
// an alias of the type needs none. Whether the reason is good is for a reader.
std::vector<Refusal> SharedOwnershipWithoutReason(std::string_view path,
                                                  std::string_view text);

// No generator is made without a seed, and nothing reads a source whose bytes
// nobody can say beforehand, such as /dev/urandom. `path` may be a script too.
// A file that needs such a number, as a key does, goes in the list of
// exceptions (docs/rules/process/nonreproducible-failure-ratchet.md). A
// standard engine made without a seed has a fixed one.
std::vector<Refusal> UnseededRandom(std::string_view path,
                                    std::string_view text);

// Nothing silences -Wunsafe-buffer-usage (docs/rules/style/span-of-factory.md).
std::vector<Refusal> UnsafeBufferPragma(std::string_view path,
                                        std::string_view text);

}  // namespace groundrules

#endif  // GROUNDRULES_CHECKS_CODE_CHECKS_H_
