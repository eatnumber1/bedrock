// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef DCFS_TOOLS_BLOCKING_BLOCKING_CALLS_H_
#define DCFS_TOOLS_BLOCKING_BLOCKING_CALLS_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/status/status.h"
#include "tools/blocking/call_graph.h"

namespace dcfs {

// What is known of a function without reading it (calls.txt).
enum class Waiting {
  kUnknown,
  kWaits,     // It may wait.
  kNever,     // It never does.
  kAccepted,  // It may, and the list says why that is fine.
};

// The lists of such functions.
class KnownCalls {
 public:
  // Adds the lines of a list: `waits|NAME`, `never|NAME`, or
  // `accept|NAME|REASON`. A NAME that ends in * is of all that begin so. A
  // later line on the same NAME replaces the earlier.
  absl::Status Add(std::string_view list);

  // By the plain name (PlainName). `openat64` is openat, unless listed.
  Waiting Find(std::string_view name) const;

 private:
  absl::btree_map<std::string, Waiting> names_;
  absl::btree_map<std::string, Waiting> prefixes_;
};

// The name of a symbol as one writes it, with neither its arguments nor those
// of templates, nor the inline namespaces of libc++ and Abseil:
// `absl::Mutex::lock`. A C++ function of the global namespace is `::log`, so
// that it is not taken for the `log` of libc.
std::string PlainName(std::string_view symbol);

struct BlockingCall {
  std::string coroutine;  // Its plain name.
  std::string call;       // That of the function that ends the path.
  // Each call on the way, from the coroutine's.
  std::vector<std::string> path;
};

struct BlockingReport {
  size_t coroutines = 0;
  // For each function that a coroutine calls and that leads to one that waits,
  // the shortest way there. Another coroutine is not followed: it has findings
  // of its own.
  std::vector<BlockingCall> calls;
  // For each function that they reach, that has no body to read and that no
  // list names, the shortest way there.
  std::vector<BlockingCall> unknown;
  // The places of the calls through a pointer in what the coroutines reach. A
  // function that somebody else stored there is not seen.
  std::vector<std::string> pointer_calls;
};

BlockingReport FindBlockingCalls(const CallGraph &graph,
                                 const KnownCalls &known);

// The report as text: `COROUTINE -> CALL` and the path for each call.
std::string ReportText(const BlockingReport &report);

}  // namespace dcfs

#endif  // DCFS_TOOLS_BLOCKING_BLOCKING_CALLS_H_
