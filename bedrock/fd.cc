// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/fd.h"

#include <string>
#include <utility>

#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "bedrock/fd_raw.h"
#include "bedrock/syscalls.h"

#if __has_feature(address_sanitizer)
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>

#include "absl/base/no_destructor.h"
#include "absl/base/nullability.h"
#include "absl/debugging/stacktrace.h"
#include "absl/debugging/symbolize.h"
#include "absl/strings/str_format.h"
#endif

namespace bedrock {

#if __has_feature(address_sanitizer)
namespace {

// Upper bound on descriptor numbers tracked for open stacks; descriptors above
// this bound still work, without an open stack.
constexpr int kMaxTrackedFds = 4096;
// Maximum frames saved per descriptor open.
constexpr int kMaxOpenStackFrames = 32;
// Buffer size for a single symbolized function name.
constexpr size_t kSymbolBufferBytes = 256;

struct OpenStackSlot {
  // Odd while a writer updates `depth` and `pcs`; even when quiescent.
  std::atomic<uint64_t> seq{0};
  std::atomic<int> depth{0};
  std::array<std::atomic<uintptr_t>, kMaxOpenStackFrames> pcs{};
};

std::array<OpenStackSlot, kMaxTrackedFds> &OpenStackTable() {
  static absl::NoDestructor<std::array<OpenStackSlot, kMaxTrackedFds>> table;
  return *table;
}

void StoreStack(OpenStackSlot &slot, std::span<const uintptr_t> pcs) {
  slot.seq.fetch_add(1, std::memory_order_acq_rel);
  slot.depth.store(static_cast<int>(pcs.size()), std::memory_order_relaxed);
  for (size_t i = 0; i < pcs.size(); ++i) {
    slot.pcs[i].store(pcs[i], std::memory_order_relaxed);
  }
  slot.seq.fetch_add(1, std::memory_order_release);
}

int LoadStack(const OpenStackSlot &slot,
              std::array<uintptr_t, kMaxOpenStackFrames> &out) {
  uint64_t before = slot.seq.load(std::memory_order_acquire);
  if ((before & 1U) != 0) return 0;
  int depth = slot.depth.load(std::memory_order_relaxed);
  if (depth <= 0 || depth > kMaxOpenStackFrames) return 0;
  for (int i = 0; i < depth; ++i) {
    out[static_cast<size_t>(i)] =
        slot.pcs[static_cast<size_t>(i)].load(std::memory_order_relaxed);
  }
  uint64_t after = slot.seq.load(std::memory_order_acquire);
  return before == after ? depth : 0;
}

}  // namespace

void RecordWrappedDescriptor(int fd) {
  if (fd < 0 || fd >= kMaxTrackedFds) return;
  std::array<void *absl_nullable, kMaxOpenStackFrames> raw = {};
  int depth = absl::GetStackTrace(raw.data(), kMaxOpenStackFrames, 1);
  if (depth < 0) depth = 0;
  std::array<uintptr_t, kMaxOpenStackFrames> pcs = {};
  for (int i = 0; i < depth; ++i) {
    pcs[static_cast<size_t>(i)] =
        reinterpret_cast<uintptr_t>(raw[static_cast<size_t>(i)]);
  }
  StoreStack(OpenStackTable()[static_cast<size_t>(fd)],
             std::span<const uintptr_t>(pcs).first(static_cast<size_t>(depth)));
}

void ForgetWrappedDescriptor(int fd) {
  if (fd < 0 || fd >= kMaxTrackedFds) return;
  StoreStack(OpenStackTable()[static_cast<size_t>(fd)], {});
}
#endif

FileDescriptor::FileDescriptor() = default;

FileDescriptor::FileDescriptor(FdKey, int fd) : fd_(fd) {}

FileDescriptor::FileDescriptor(Borrowed, int fd) : fd_(fd) {}

FileDescriptor::~FileDescriptor() {
  if (fd_ == -1) return;
  // Note that a failure to close is not recoverable. We must leak the fd.
  if (absl::Status st = syscalls::close(std::move(*this)); !st.ok()) {
    LOG(ERROR) << st;
  }
}

int FileDescriptor::operator*(FdKey) const { return fd_; }

int FileDescriptor::Release(FdKey) && {
  int fd = fd_;
  fd_ = -1;
  return fd;
}

void FileDescriptor::Leak() && { fd_ = -1; }

bool FileDescriptor::valid() const { return fd_ != -1; }

absl::Status FileDescriptor::Close() {
  if (fd_ == -1) {
    return absl::OkStatus();  // Already closed
  }
  // Move the fd to a temporary to avoid using fd_ after close
  FileDescriptor tmp(std::move(*this));
  return syscalls::close(std::move(tmp));
}

FileDescriptor::FileDescriptor(FileDescriptor &&o) noexcept : FileDescriptor() {
  *this = std::move(o);
}

FileDescriptor &FileDescriptor::operator=(FileDescriptor &&o) noexcept {
  // The old descriptor closes now, not when `o` dies: `o` is often an lvalue
  // that outlives the assignment. A self-move leaves it as it was.
  if (this == &o) return *this;
  FileDescriptor old;
  std::swap(old.fd_, fd_);
  std::swap(fd_, o.fd_);
  return *this;
}

BorrowedFd::BorrowedFd(int fd) : fd_(FileDescriptor::Borrowed{}, fd) {}

BorrowedFd::~BorrowedFd() { std::move(fd_).Leak(); }

std::string ProcFdPath(const FileDescriptor &fd) {
  return absl::StrCat("/proc/self/fd/", FdAccess::Get(fd));
}

std::string ProcFdInfoPath(const FileDescriptor &fd) {
  return absl::StrCat("/proc/self/fdinfo/", FdAccess::Get(fd));
}

// NOLINTNEXTLINE(modernize-use-string-view): returns dynamic text under ASan.
std::string FormatDescriptorOpenStack([[maybe_unused]] int fd) {
#if __has_feature(address_sanitizer)
  if (fd < 0 || fd >= kMaxTrackedFds) return {};
  std::array<uintptr_t, kMaxOpenStackFrames> pcs = {};
  int depth = LoadStack(OpenStackTable()[static_cast<size_t>(fd)], pcs);
  if (depth <= 0) return {};
  static std::once_flag init_once;
  std::call_once(init_once,
                 [] { absl::InitializeSymbolizer("/proc/self/exe"); });
  std::string out;
  for (int i = 0; i < depth; ++i) {
    uintptr_t pc = pcs[static_cast<size_t>(i)];
    std::array<char, kSymbolBufferBytes> name = {};
    if (absl::Symbolize(reinterpret_cast<const void *>(pc), name.data(),
                        static_cast<int>(name.size()))) {
      absl::StrAppendFormat(&out, "    #%d %s (0x%x)\n", i, name.data(), pc);
    } else {
      absl::StrAppendFormat(&out, "    #%d 0x%x\n", i, pc);
    }
  }
  return out;
#else
  return {};
#endif
}

}  // namespace bedrock
