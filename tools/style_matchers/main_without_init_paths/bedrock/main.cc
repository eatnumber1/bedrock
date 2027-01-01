// Known-good input of main_without_init.query.
#include "bedrock/init.h"

#include <span>

#include "absl/base/nullability.h"

int main(int argc, char *absl_nonnull *absl_nonnull argv) {
  std::span<char *absl_nonnull> words = bedrock::Init(argc, argv);
  return words.size() == 1 ? 0 : 2;
}
