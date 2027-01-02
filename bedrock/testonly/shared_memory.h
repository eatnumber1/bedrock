// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Holds the memory that two requests share, when two threads answer them at
// once, to a list, in a shared_memory_test (shared_memory_test.bzl has an
// example). Each byte that one of them writes and the other reads or writes
// moves between their CPUs, so a server answers more requests with more CPUs
// only if there are few. valgrind sees each load and store, those of libc too,
// and the same program shares the same on every machine, however busy.
//
// What it can't say: README.md, "Memory that two requests share".
#ifndef BEDROCK_TESTONLY_SHARED_MEMORY_H_
#define BEDROCK_TESTONLY_SHARED_MEMORY_H_

#include <span>
#include <string_view>

#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"

namespace bedrock {

// Within ExpectSharedMemory's `run`, once: starts two threads, 0 and 1. On each
// it calls `make` with the thread's number, which gives the request that the
// thread answers, and destroys that there too. The threads answer in turn,
// several times so that each is warm, and the last turn of each is compared.
//
// What the requests use has to be on the heap, such as in a std::unique_ptr: of
// what is on the stack of `run` nobody can say what it is. And they have to do
// the same each time, so give them a fixed clock and fixed random numbers. One
// that has hardly an instruction fails the test, as it asked for nothing.
void AnswerInTurn(absl::FunctionRef<absl::AnyInvocable<void()>(int)> make);

// Fails the test unless each of `pairs` shares just what the list says. The
// name of one is of letters, digits, `_` and `+`, such as `getattr+lookup`. The
// failure says where both use what is new, and how to correct the list.
//
// It is all that a test does. valgrind runs the test again twice for each pair,
// with one or the other thread first, and there this calls `run` with it.
void ExpectSharedMemory(std::span<const std::string_view> pairs,
                        absl::FunctionRef<void(std::string_view)> run);

// The same in a guest, for one pair, which a shared_memory_guest names: prints
// what it shares, and the test on the host compares it with the list.
void PrintSharedMemory(absl::FunctionRef<void(std::string_view)> run);

}  // namespace bedrock

#endif  // BEDROCK_TESTONLY_SHARED_MEMORY_H_
