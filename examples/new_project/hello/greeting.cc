// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "hello/greeting.h"

#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"

namespace hello {

std::string Greeting(std::string_view name) {
  return absl::StrCat("hello, ", name);
}

}  // namespace hello
