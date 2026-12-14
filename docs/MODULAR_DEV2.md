# EChat v0.12.0-dev2 — functional plugin foundation

Cumulative base: v0.12.0-dev1; original private client v0.11.0, Chinese PR #1 and relay DEV9 remain included. The Internet client adapter remains a stub. This is a development checkpoint, not a stable release.

## API 1 extension: counters
A counter plugin is a declarative, local `plugin.json` with no executable or asset. Install the sample from `examples/plugins/incoming-counter` in the same per-user plugins directory as themes and language packs (see MODULAR_DEV1.md). Restart EChat, then select Settings > Event counters > Incoming text counter > Enable event counting. Confirm the permission dialog. A counter starts at zero; counts can be viewed/reset from either window. Turning it off immediately clears its count. The approval is saved for the plugin ID and event; a different event requires separate approval. Safe mode suppresses all external plugins without erasing preferences. Counters are volatile, not history statistics; the saved flag is only permission to count in future sessions.

```json
{"api":1,"id":"example.incoming-counter","name":"Incoming text counter","kind":"counter","permission":"events.aggregate","event":"incoming.text","action":"count"}
```

Supported events: `local.text`, `incoming.text`, `local.file_offer`, `incoming.file_offer`. A local event means the application's message-added signal, not remote delivery. A file offer is not a completed transfer. Counters do not include historical messages, acknowledgments, edits or retransmissions that do not emit messageAdded. Counters are scoped to the current running client process, shared between Light and Full. This is not a delivery metric.

## Contract and safety
`PluginRuntime.h` is deliberately independent of Qt. It receives a typed enum only, not text, sender, file path, keys, or the database. Supports bounded registration (64), explicit enable/disable, synchronous dispatch, and saturating unsigned counters. Plugin manifests cannot supply arbitrary executable actions. The event bridge in main.cpp maps existing core signals to an enum; no core code changed. Registry validates permission, action, event, and plugin ID. No process sandbox is implied; a plugin is a declaration interpreted by host code. Explicit approval identifies the ID and event, not a cryptographic signature of its directory. Only install trusted plugins. Future executable extensions must use a separate permission/IPC design and cannot reuse this permission to gain additional capabilities. No plugin gets arbitrary network access. The Qt bridge must remain on the GUI thread; the runtime itself is not thread-safe.

## Build and verification
`g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -I src tests/PluginRuntimeSelfTest.cpp -o /tmp/ec_runtime_test && /tmp/ec_runtime_test` tests the real pure C++ runtime, independently of Qt. Full CMake/CTest must still validate Qt integration; the C++ test runner registers PluginRuntime, PluginRegistry, Crypto and Reliability.

Run `python scripts/validate_client.py` from a machine with Qt >=6.8, Qt Connectivity and LinguistTools, libsodium and a supported C++20 compiler. See generated log in the build directory. Then test the sample using two peers: default-disabled; enable and send one incoming text; confirm count equals 1 in both UI modes, reset from either; disable and verify no counting; restart and verify disabled; enable then run safe mode and ensure no plugin menu entries. Test all four languages and theme selection as a regression. Bluetooth/LAN hardware tests are separate from this build gate.
