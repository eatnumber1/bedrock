// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/syscalls_environment.h"

#include <cerrno>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "absl/synchronization/mutex.h"
#include "bedrock/environment_entries.h"
#include "bedrock/escape.h"
#include "bedrock/status.h"

namespace bedrock::syscalls {

std::optional<std::string> getenv(std::string_view name) {
  std::string name_str(name);
  absl::MutexLock lock(EnvironmentMutex());
  // NOLINTNEXTLINE(concurrency-mt-unsafe): every user holds the mutex.
  const char *value = ::getenv(name_str.c_str());
  if (value == nullptr) return std::nullopt;
  return value;
}

absl::Status setenv(std::string_view name, std::string_view value,
                    bool overwrite) {
  std::string name_str(name);
  std::string value_str(value);
  absl::MutexLock lock(EnvironmentMutex());
  // Every user of the environment holds the mutex, and include-cleaner looks
  // for this POSIX function in <stdlib.h>, not <cstdlib>.
  // NOLINTNEXTLINE(concurrency-mt-unsafe,misc-include-cleaner)
  if (::setenv(name_str.c_str(), value_str.c_str(), overwrite ? 1 : 0) == -1) {
    return ErrnoToStatus(errno,
                         absl::StrCat("setenv(", EscapeBytes(name), ")"));
  }
  return absl::OkStatus();
}

absl::Status unsetenv(std::string_view name) {
  std::string name_str(name);
  absl::MutexLock lock(EnvironmentMutex());
  // Every user of the environment holds the mutex, and include-cleaner looks
  // for this POSIX function in <stdlib.h>, not <cstdlib>.
  // NOLINTNEXTLINE(concurrency-mt-unsafe,misc-include-cleaner)
  if (::unsetenv(name_str.c_str()) == -1) {
    return ErrnoToStatus(errno,
                         absl::StrCat("unsetenv(", EscapeBytes(name), ")"));
  }
  return absl::OkStatus();
}

}  // namespace bedrock::syscalls
