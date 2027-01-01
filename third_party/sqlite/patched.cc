// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Compiles only on a SQLite that has the patches (README.md): they bring this
// file.
#if !__has_include(<sqlite3_wal_header.h>)
#error "SQLite lacks the patches; fix: third_party/sqlite/README.md of bedrock"
#endif
