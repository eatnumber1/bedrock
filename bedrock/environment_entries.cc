// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/environment_entries.h"

#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/span_of.h"

namespace bedrock {

absl::Mutex &EnvironmentMutex() {
  static absl::NoDestructor<absl::Mutex> mutex;
  return *mutex;
}

std::vector<std::string> EnvironmentEntries() {
  std::vector<std::string> entries;
  absl::MutexLock lock(EnvironmentMutex());
  char **const first = ::environ;
  if (first == nullptr) return entries;
  // A null-ended array with no count: ranges::find walks it to the null.
  auto count = std::distance(
      first, std::ranges::find(first, std::unreachable_sentinel, nullptr));
  for (const char *entry : SpanOf(first, static_cast<size_t>(count))) {
    entries.emplace_back(entry);
  }
  return entries;
}

}  // namespace bedrock
