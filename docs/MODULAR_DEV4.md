# EChat v0.12.0-dev4 — trusted transport composition

Base: DEV3 archive SHA-256 `52fd303d42563683543ebbec4ddcccec2b24954867c9980061cb3c5e14ab4c79`. Latest fully verified Qt baseline remains DEV2 Hotfix 2 (Fedora, 4/4 CTest). DEV3 Qt tests are still pending.

## Implementation
- Shared `BuiltinTransports` assembles the same three built-in adapters in GUI and CLI. New compiled adapters must implement `Transport`; the manager registers at most one adapter per existing wire enum. No native external plugin loading or ABI stability is claimed.
- `TransportManager` rejects null/invalid/duplicate/late registration, checks thread affinity at registration, tracks non-owning lifetimes with `QPointer`, makes start/stop idempotent and suppresses routing and byte delivery when stopped. Registration stays sealed after first start. Built-in adapters must remain in the manager thread; no cross-thread or concurrent modification API. The remote advertised capability, local availability and actual reachability must all hold. Strict-only policies and deterministic tie order are retained; costs are bounded without signed overflow.
- `RelayWire.h` implements bounded ECR1 wrapping/unwrapping and the exact authentication transcript bytes, independent of Qt. It does NOT implement WebSocket connection, credential signing, capability discovery or ACK delivery. The codec is tested but is not connected to the client receive path.
- `RelayTransport` still reports unavailable. `protocol::hello` still advertises Internet=false. Server relay DEV9 remains unchanged. Do not equate transport custody with end-to-end delivery. Future integration must define durable/validated acceptance from the existing void receive signal, prevent premature custody ACK, handle replay, reconnect and identity discovery before enabling WSS.
- No changes to protocol v6, crypto, database, conversation logic, Bluetooth/LAN adapter implementation, plugins, translation catalogs or UI source. Baseline hash update covers exactly the two modified TransportManager files; old hashes retained in DEV4_BASELINE_TRANSPORT_HASHES.json.

## Verification
- C++20 standalone RelayWire tests pass under GCC with AddressSanitizer and UndefinedBehaviorSanitizer. Fixtures generated and verified against actual bundled Python relay implementations (SEND, DELIVER, ACK, auth proof transcript). Includes invalid UTF-8, size and length bounds, invalid op/reserved byte, all truncated prefixes, ACK constraints. No TLS/network interop or signature generation test is implied.
- PluginRuntime C++ standalone PASS; 6/6 static checks, 5/5 SQLite model tests, 1/1 Python vector test, 55/55 Python relay regressions PASS.
- New Qt TransportManagerSelfTest added, not run in this environment. Full Qt configure fails because Qt 6.8+ dev package absent. Six CTest tests expected on Fedora, including DEV3 changes. Windows, physical Bluetooth/LAN, MsQuic, packaging and GUI smoke tests remain unverified for DEV4.
- GitHub main inspected: `843cad0f9dff4d29c0eebf611cd139b482a0beb0`. Chinese catalog unchanged byte-for-byte from DEV3; first 165 source/translation pairs match the ordered FNV-1a check of the GitHub catalog (2418272786). No remote write. Before PR, verify exact source/translation map against current main, preserve attribution and merge ancestry.

## External validation
Use fresh extraction directory; do not overwrite DEV2. `python3 scripts/validate_client.py --build-dir build-validation`. Expect 6/6 CTest, then GUI smoke test Light/Full, language, plugin permission, safe-mode. Optional LAN two-client test using separate profiles/hosts; no Internet relay in this candidate. User approval before branch integration. See GITHUB_UPLOAD.md.
