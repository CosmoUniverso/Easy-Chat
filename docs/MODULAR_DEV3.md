# EChat v0.12.0-dev3 — consent and lifecycle hardening

Baseline: DEV2 Hotfix 2. External Fedora 45 / GCC 16.2.1 / Qt 6.12.1 / libsodium 1.0.22, LAN TCP fallback without MsQuic: 4/4 CTest passed, total 0.14 s (user-supplied log, 13 Dec 2026). This validates the four tests, not GUI, hardware, Windows or Internet interoperability.

## Changes
- Counter grants are bound to SHA-256 of exact manifest bytes at discovery, not just ID and event. An edited manifest requires fresh consent unless it is restored byte-for-byte to the currently approved snapshot. Approval of a new snapshot replaces the previous grant. The previous DEV2 boolean grants do not activate counters. No signature or publisher authentication is claimed.
- `CounterPermissions.h` owns grant keys and storage. Organization/system QSettings fallback is disabled during grant operations. Revocation clears session state immediately; if preferences cannot be written the UI warns to use safe mode on restart. A failed disk write cannot guarantee persistent revocation. No consent migration from legacy boolean keys; re-enable manually.
- Global counter revocation disables and clears all running counters and removes saved grants, including for currently absent plugins. Both UI modes share runtime and settings. Revocation targets counters, not themes or language packs.
- Discovery fails closed before parsing manifests if more than 256 visible candidate subdirectories are found. Runtime validates IDs and event enum values, retains 64 counter cap and saturating counts. Diagnostics are local. Hidden entries are not considered; directory traversal itself is not a wall-clock sandbox.
- No executable plugins, callbacks, arbitrary filesystem/network API or native ABI. Themes and language packs remain trusted local data extensions, not sandboxed. This does not isolate a malicious local user or process, or provide integrity protection for QSettings. Manifest snapshot applies only to declarative counters. No live reload: restart to discover changed manifests. No network/wire, database, cryptography, relay or routing modifications.

## Validation
Pure C++ runtime, Python source checks and SQLite regressions executed in packaging environment. Qt registry tests extended to exercise old grant rejection, persisted grant reload, modified manifests, replacement, revocation and directory cap. Qt desktop build/CTest must be run externally for this checkpoint. The four DEV2 tests are retained. Qt is not available in the packaging environment.

## External collaudo
Extract to a fresh directory, or use `unzip -o` and `touch` modified source files (ZIP timestamps can be older than existing objects). Run `python3 scripts/validate_client.py --build-dir build-dev3`. Then optionally exercise counter enable, restart, manifest edit, reapproval and global revocation from Light/Full. Use a disposable user profile for GUI tests if desired. No GitHub publication.
