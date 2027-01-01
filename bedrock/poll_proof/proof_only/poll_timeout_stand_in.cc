// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/poll_timeout.h"
#include "bedrock/proof/contracted.h"

template struct bedrock::StandInFor<&bedrock::syscalls::PollMilliseconds>;
