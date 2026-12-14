# DEV4.2 — field feedback, 2026-12-13

Base: DEV4.1 archive and GitHub development branch commit `4f0c0ec499d8bf9a7cc9516bf6424cef2baeaef4`. Fedora 6/6 CTest, GitHub Linux/Windows builds successful for DEV4.1; user reported real messages in both directions, duplicate text on rapid Enter, and manual Bluetooth connection when already on LAN. Exact duplicate message IDs and exclusive route were not captured; no claim that network-layer duplication has been disproved.

## Composer
Existing QLineEdit returnPressed connections did not filter auto-repeat. Synchronous messageAdded refreshes can rebuild chat lists, reselect a conversation and reload the persisted draft while sending. The shared ComposerSend guard filters auto-repeat on both widgets and suppresses reentrant callbacks. List refresh no longer fires selection signals; successful sends explicitly clear the persisted draft and refresh the list. Deliberate identical messages are still allowed. No core, DB, protocol or cryptographic changes.

## Bluetooth
LAN discovery establishes EChat identity and LAN address, not the Bluetooth adapter address. DEV4.2 attempts RFCOMM reconnection when the user explicitly selects BluetoothOnly/PreferBluetooth for a direct conversation whose peer has a previously learned Bluetooth address and accepted fingerprint. Unknown addresses still require the first manual Bluetooth scan/connection. Repeated outgoing attempts to the same address are suppressed; unfinished attempts have a 15-second timeout. No automatic pairing, protocol changes, or Internet relay integration. Physical reconnect and routing need Windows/Fedora validation.

## Validation
Locally passed: static checks (6), SQLite (5), relay vectors (1), standalone C++ PluginRuntime and RelayWire, relay Python tests (55). Qt is not available in the editing environment, so new ComposerSend CTest, full build and real cross-platform test remain pending. The new offscreen test exercises the shared composer guard, not a complete two-peer exchange. Keep candidate branch separate; no main merge before field confirmation.

Field checklist: send one uniquely labelled text and hold Enter; verify exactly one received copy. Then intentionally send two separately typed identical messages; verify both arrive. Repeat Light/Full/Stealth. Connect Bluetooth manually once, disconnect, select BluetoothOnly again, confirm route status and transmit with Wi-Fi/Ethernet disabled (or otherwise isolate LAN). Test a file and an image. Check no missing, reordered or duplicate text; check actual attachment hashes. If duplicates persist, record sender/receiver counts and exact transport.
