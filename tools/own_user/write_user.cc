// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// write_user FILE: writes the number of the user that it runs as to FILE,
// and exits with the code of the error, which is 0 for none.
#include <cstddef>
#include <span>

#include "absl/base/nullability.h"
#include "absl/strings/str_cat.h"
#include "bedrock/span_of.h"
#include "bedrock/syscalls.h"
#include "bedrock/whole_file.h"

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> arguments =
      bedrock::SpanOf(argv, static_cast<size_t>(argc));
  return bedrock::WriteStringToFile(arguments[1],
                                    absl::StrCat(bedrock::syscalls::geteuid()))
      .raw_code();
}
