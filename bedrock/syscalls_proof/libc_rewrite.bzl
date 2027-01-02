# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""How a proof's module calls the stand-ins for functions of any arguments."""

# The C library's functions that take any arguments, each as one of its own
# (libc_stubs.cc, process_stubs.cc), which crux-llvm 0.12 can read.
_VARIADIC = [
    ("i32, i32", "fcntl64", "fcntl"),
    ("ptr, i32", "open64", "open"),
    ("i32, ptr, i32", "openat64", "openat"),
    ("i32", "prctl", "prctl"),
    ("i32, i64", "ioctl", "ioctl"),
]

# By their numbers on x86-64 (<sys/syscall.h>).
_NUMBERED = [
    (116, "setgroups"),
    (117, "setresuid"),
    (119, "setresgid"),
    (217, "getdents64"),
    (424, "pidfd_send_signal"),
    (434, "pidfd_open"),
    (437, "openat2"),
    (438, "pidfd_getfd"),
    (443, "quotactl_fd"),
    (452, "fchmodat2"),
    (457, "statmount"),
]

def libc_rewrite(stubs):
    """`proof`'s `rewrite`, for the stand-ins that are defined: proof_NAME."""

    # Before the fcntl of a number, which would match this call too.
    locks = [(
        "call (noundef )?i32 \\(i32, i32, \\.\\.\\.\\) @fcntl64\\(" +
        "(i32 [^,]+, i32 [^,]+, ptr )",
        "call i32 @proof_fcntl_lock(\\2",
    )] if "fcntl_lock" in stubs else []

    # Before the ioctl without an argument, for the same reason.
    at = [(
        "call (noundef )?i32 \\(i32, i64, \\.\\.\\.\\) @ioctl\\(" +
        "(i32 [^,]+, i64 [^,]+, ptr )",
        "call i32 @proof_ioctl_at(\\2",
    )] if "ioctl_at" in stubs else []
    return locks + at + [
        (
            "call (noundef )?i32 \\(%s, \\.\\.\\.\\) @%s\\(" % (types, name),
            "call i32 @proof_%s(" % stub,
        )
        for types, name, stub in _VARIADIC
        if stub in stubs
    ] + [
        (
            "call i64 \\(i64, \\.\\.\\.\\) @syscall\\(i64 noundef %d, " % number,
            "call i64 @proof_%s(" % stub,
        )
        for number, stub in _NUMBERED
        if stub in stubs
    ]
