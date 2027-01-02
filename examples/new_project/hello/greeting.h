// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#ifndef HELLO_GREETING_H_
#define HELLO_GREETING_H_

#include <string>
#include <string_view>

namespace hello {

// What the program says to `name`.
std::string Greeting(std::string_view name);

}  // namespace hello

#endif  // HELLO_GREETING_H_
