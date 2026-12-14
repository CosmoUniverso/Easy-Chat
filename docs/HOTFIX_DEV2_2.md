# DEV2 hotfix 2

External Fedora 45 / GCC 16.2.1 / Qt 6.12.1: clean build of hotfix1 succeeds, PluginRuntime, PluginRegistry and Crypto pass; Reliability fails at reply metadata persistence (exit 18 in test). MsQuic absent, TCP fallback.

Root cause identified in source: null optional QString values are bound to SQL NULL, despite NOT NULL DEFAULT '' in messages. Explicit NULL does not trigger a column default; INSERT OR IGNORE silently discards the entire row. Plain text, replies and file offers can be affected. Replace blanket IGNORE with ON CONFLICT(id) DO NOTHING, normalize nullable optional TEXT to empty strings at the SQL boundary (also draft and file transfer optional fields). No schema migration, no wire change. Required sender/other required SQL fields are not normalized. Already discarded rows cannot be recovered by this fix.

Added C++ regression checks for actual plain message storage, duplicate non-overwrite, invalid required field rejection, null draft clear, reply/file persistence and optional transfer fields. Updated baseline hashes only for the intentionally modified storage and reliability test; original hashes: {"src/storage/Database.cpp": "bbd4cc21873bd111be8ce1c59d0e16802da0c5119a8b9cf95c4c86dcac9bd852", "tests/ReliabilitySelfTest.cpp": "8631990ed23ba9c74f163c501d546c7a703daace78f894fc3f8f9f17746dd292"}.

SQLite reproduction is independently executed by tests/test_sql_persistence.py using the actual old/new SQL shape. This validates SQL semantics, not the Qt binding path. Full Qt CTest rerun is required. Runtime version stays 0.12.0-dev2; hotfix2 identifies the source archive. No GitHub publication.
