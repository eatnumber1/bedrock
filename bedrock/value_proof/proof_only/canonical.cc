// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
#include "bedrock/proof/guaranteed.h"
#include "bedrock/sqlite.h"

template struct bedrock::ClaimsOf<
    &bedrock::sqlite3::Sqlite3ErrorCodeToCanonical>;
