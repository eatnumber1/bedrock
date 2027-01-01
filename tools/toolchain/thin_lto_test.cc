// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A program of ours builds and runs with Bazel's feature `thin_lto`, warnings
// as errors. Its backend step compiles bitcode with all the flags of a source
// (//third_party/llvm/features).
//
// No proof, and none tried: it is about the flags of a build, which no prover
// reads.
#include "tools/toolchain/thin_lto_callee.h"

#include "gtest/gtest.h"

namespace {

TEST(ThinLtoTest, AProgramOfTwoFilesBuilds) {
  EXPECT_EQ(dcfs::CalledAcrossFiles(1), 2);
}

}  // namespace
