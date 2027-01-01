// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// A test whose thread stacks pass the limit of a planted program's memory on a
// host, which planted_threads_test runs in a guest and planted_probe_test on a
// host, each with mistakes planted in it.
// No proof: none was tried, as what counts towards the limit is the kernel's
// matter.
#include <pthread.h>

#include <cstddef>
#include <vector>

#include "gtest/gtest.h"

namespace {

TEST(ThreadsProbeTest, StartsThreadsWithMoreStackThanAHostsLimit) {
  pthread_attr_t attributes;
  ASSERT_EQ(pthread_attr_init(&attributes), 0);
  ASSERT_EQ(pthread_attr_setstacksize(&attributes, size_t{16} << 20), 0);
  std::vector<pthread_t> threads;
  // 512 MiB of stacks, which stay until the threads are joined.
  for (int i = 0; i < 32; ++i) {
    pthread_t thread = {};
    EXPECT_EQ(pthread_create(
                  &thread, &attributes,
                  [](void *) -> void * { return nullptr; }, nullptr),
              0);
    threads.push_back(thread);
  }
  for (pthread_t thread : threads) {
    if (thread != pthread_t{}) pthread_join(thread, nullptr);
  }
  pthread_attr_destroy(&attributes);
}

TEST(ThreadsProbeTest, StartsAsManyThreadsAsATestOfAPool) {
  std::vector<pthread_t> threads;
  // Of the default size, each of which stays until it is joined.
  for (int i = 0; i < 128; ++i) {
    pthread_t thread = {};
    ASSERT_EQ(pthread_create(
                  &thread, nullptr,
                  [](void *) -> void * { return nullptr; }, nullptr),
              0);
    threads.push_back(thread);
  }
  for (pthread_t thread : threads) pthread_join(thread, nullptr);
}

}  // namespace
