// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/status.h"

#include <cerrno>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/cord.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"

namespace bedrock {

void LogIfFailed(const absl::Status &status, std::string_view what_is_lost) {
  if (!status.ok()) LOG(WARNING) << what_is_lost << ": " << status;
}

absl::Status OkIfErrno(const absl::Status &status, int expected) {
  return CarriedErrno(status) == expected ? absl::OkStatus() : status;
}

absl::Status ErrnoToStatus(int error_number, std::string_view message) {
  // As absl::ErrnoToStatus, which makes a string of the description first.
  // Its description is strerror_r's: these words, in a process that has set no
  // locale of messages. It has a number for an errno that glibc does not know.
  std::string_view description = absl::NullSafeStringView(
      // NOLINTNEXTLINE(misc-include-cleaner): <cstring> declares it, for glibc
      strerrordesc_np(error_number));
  absl::Status status =
      description.empty()
          ? absl::ErrnoToStatus(error_number, message)
          : absl::Status(absl::ErrnoToStatusCode(error_number),
                         absl::StrCat(message, ": ", description));
  status.SetPayload(kErrnoTypeUrl, absl::Cord(ErrnoToErrorName(error_number)));
  return status;
}

absl::Status ProducedErrnoToStatus(int error_number, std::string_view message) {
  absl::Status status = ErrnoToStatus(error_number, message);
  status.SetPayload(kOriginTypeUrl, absl::Cord("dcfs"));
  return status;
}

bool ProducedByDcfs(const absl::Status &status) {
  if (status.ok()) return false;
  if (status.GetPayload(kOriginTypeUrl).has_value()) return true;
  std::optional<absl::Cord> payload = status.GetPayload(kErrnoTypeUrl);
  if (!payload.has_value()) return true;
  // Errnos that describe dcfs's own process, not the backing filesystem's
  // answer: running out of descriptors or memory, or a bug.
  absl::StatusOr<int> err = ErrorNameToErrno(std::string(*payload));
  if (!err.ok()) return true;
  switch (*err) {
    case EMFILE:
    case ENFILE:
    case ENOMEM:
    case EBADF:
    case EFAULT:
      return true;
    default:
      return false;
  }
}

absl::Status MarkProducedByDcfs(absl::Status status) {
  status.SetPayload(kOriginTypeUrl, absl::Cord("dcfs"));
  return status;
}

absl::StatusOr<int> GetErrnoFromStatus(const absl::Status &status) {
  if (status.ok()) return 0;

  std::optional<absl::Cord> payload = status.GetPayload(kErrnoTypeUrl);
  if (!payload) {
    return NotFoundErrorBuilder()
           << "Cannot get errno from Status: no payload in Status: " << status;
  }

  // A name is one piece, so there is nothing to copy.
  std::optional<std::string_view> name = payload->TryFlat();
  return ErrorNameToErrno(name.has_value() ? *name : std::string(*payload));
}

int CarriedErrno(const absl::Status &status) {
  absl::StatusOr<int> carried = GetErrnoFromStatus(status);
  // That there is none is the answer: a payload is always an errno's name.
  return carried.ok() ? *carried : 0;
}

namespace {

// StatusCode -> errno fallback used by StatusToErrno when a status carries
// no errno payload, so that all status<->errno logic lives in one place.
int StatusCodeToErrno(absl::StatusCode code) {
  switch (code) {
    case absl::StatusCode::kOk:
      return 0;
    case absl::StatusCode::kInvalidArgument:
      return EINVAL;
    case absl::StatusCode::kDeadlineExceeded:
      return ETIMEDOUT;
    case absl::StatusCode::kNotFound:
      return ENOENT;
    case absl::StatusCode::kAlreadyExists:
      return EEXIST;
    case absl::StatusCode::kPermissionDenied:
      [[fallthrough]];
    case absl::StatusCode::kUnauthenticated:
      return EPERM;
    case absl::StatusCode::kOutOfRange:
      return ERANGE;
    case absl::StatusCode::kFailedPrecondition:
      return EBUSY;
    case absl::StatusCode::kResourceExhausted:
      return ENOSPC;
    case absl::StatusCode::kCancelled:
      return ECANCELED;
    case absl::StatusCode::kAborted:
      return EDEADLK;
    case absl::StatusCode::kUnimplemented:
      return ENOSYS;
    case absl::StatusCode::kUnavailable:
      return EAGAIN;
    case absl::StatusCode::kDataLoss:
      return ENOTRECOVERABLE;
    case absl::StatusCode::kInternal:
      return ELIBBAD;
    case absl::StatusCode::kUnknown:
      [[fallthrough]];
    default:
      return EPROTO;
  }
}

}  // namespace

int StatusToErrno(const absl::Status &status) {
  if (status.ok()) return 0;
  if (absl::StatusOr<int> eno = GetErrnoFromStatus(status); eno.ok()) {
    return *eno;
  }
  return StatusCodeToErrno(status.code());
}

}  // namespace bedrock
