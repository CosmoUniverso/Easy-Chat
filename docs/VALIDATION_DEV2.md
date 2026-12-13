# Validation report — v0.12.0-dev2

- C++20 standalone PluginRuntimeSelfTest: PASS, built using GCC with -Wall -Wextra -Wpedantic -Werror. Tests event parsing, default disabled, forbidden events, duplicate/invalid IDs, missing IDs, isolation, dispatch, reset, revocation and capacity.
- Static Python client checks: 5/5 PASS.
- Relay regression tests: 55/55 PASS; relay source unchanged from DEV1.
- Compared all original DEV1 translation pairs: every value unchanged (including 211 Chinese entries). Five new menu entries in each of four languages.
- Compared all original files: core, crypto, storage, transport, original Light/Full window sources and relay byte-identical to DEV1.
- Qt/CMake configure: BLOCKED, no Qt6Config.cmake for required Qt 6.8; Qt integration test, full C++ build and GUI/hardware testing NOT RUN. `scripts/validate_client.py` provided for local validation.
- GitHub unchanged; no release or publish action.
