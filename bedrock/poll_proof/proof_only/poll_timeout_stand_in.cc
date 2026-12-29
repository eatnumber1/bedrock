// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/poll_timeout.h"
#include "bedrock/proof/promised.h"

template struct bedrock::StandInFor<&bedrock::syscalls::PollMilliseconds>;
