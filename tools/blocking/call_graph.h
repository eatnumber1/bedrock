// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef DCFS_TOOLS_BLOCKING_CALL_GRAPH_H_
#define DCFS_TOOLS_BLOCKING_CALL_GRAPH_H_

#include <string>
#include <string_view>
#include <vector>

#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"

namespace dcfs {

// A call of a function by its name, or a mention of the name: what takes the
// address of a function may call it.
struct Use {
  std::string name;
  std::string place;  // "dcfs/a.cc:12", or empty where nothing says it.

  friend bool operator==(const Use &, const Use &) = default;
};

// A function with a body. A variable is one too, and an alias: they use what
// their value mentions, such as the functions of a table.
struct Definition {
  bool coroutine = false;
  std::string place;
  std::vector<Use> uses;
  // The places of the calls through a pointer.
  std::vector<std::string> pointer_calls;
};

// By their symbols.
struct CallGraph {
  absl::btree_map<std::string, Definition> definitions;
  // The functions that are only declared.
  absl::btree_set<std::string> declared;
};

// Reads the text of an LLVM module (llvm-dis) that clang wrote without running
// a pass (-Xclang -disable-llvm-passes), so that nothing is in line and a
// coroutine is still one function. Three uses are left out:
// - one that ends the process: every way on from it reaches `unreachable`,
//   such as the message of a CHECK that failed;
// - the call that co::Blocking and co::OnRing are given, their last argument,
//   which is made where it may block;
// - an intrinsic of LLVM.
// A system call in inline assembly is a use of kInlineSyscall.
CallGraph ReadCallGraph(std::string_view module);

inline constexpr std::string_view kInlineSyscall = "asm syscall";

}  // namespace dcfs

#endif  // DCFS_TOOLS_BLOCKING_CALL_GRAPH_H_
