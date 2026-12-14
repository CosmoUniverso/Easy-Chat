# DEV4.7 — cumulative candidate

Base: DEV4.6 (includes DEV4.5 GUI/scroll/crash fix and the Qt 6.12.1 Linux packaging fix). The last field-confirmed commit before this cumulative change is `9539ca8095f7e36721741fad5348ad33ad4aee9e`. DEV4.6 was prepared but not field-qualified.

## Bluetooth

- Background SDP search for the EChat RFCOMM UUID starts after startup and repeats every 60 s; automatic connection is limited to already paired devices advertising the service. Manual discovery remains. No OS discoverability or pairing settings are changed; initially unpaired or non-discoverable computers can still require system pairing/manual discovery.
- Optional independently Ed25519-signed HELLO extension carries the local Bluetooth address only in direct LAN HELLOs. The signed address is persisted separately as a connection hint, not proof of an authenticated Bluetooth connection. The actual RFCOMM address is learned from the subsequent authenticated HELLO. Legacy protocol-v6 HELLO signature stays unchanged. Existing explicit transport policies still apply to message sends. The auto-discovery switch disables background SDP and proactive paired connections, not on-demand connection for a requested Bluetooth-capable message.

## Read receipts

- Delivery ACK remains separate from reading. For newly received text, record exact unviewed message IDs in the existing message state; only the active, non-minimized Light/Full window with the selected conversation rendered at the bottom confirms viewing. No backfill for historical messages. Stealth only shows a short preview, so it does not mark the entire conversation viewed.
- E2EE read-receipt control with deterministic ID, recipient validation, authenticated capability negotiation, persistent outbox and ACK. Older v6 clients ignore the new frame type. Signed receipts can update only existing recipient delivery rows belonging to the original locally-authored text. Late delivery ACKs do not downgrade read state. In groups, the double check turns blue when all recipients have confirmed.
- Privacy switch disables creation of new receipts and cancels unsent queued read receipts. Already transmitted receipts cannot be revoked. File-read indicators are not changed.

## Other changes

- Retain DEV4.6 queue wake on route recovery and incremental chat list updates.
- Linux sends desktop notifications through the freedesktop D-Bus service; tray notification is fallback, errors logged. The Linux native notification does not implement click-to-open yet. Windows retains tray implementation.
- Linux CI explicitly supplies matching MsQuic 2.6.1 headers and the installed shared library and asserts `ECHAT_HAVE_MSQUIC=1`. Linux GUI/CLI retain TCP default until real QUIC tests, with a persistent QUIC switch requiring restart and `--enable-quic` GUI override. Windows keeps existing QUIC default. Existing QUIC connection pointer lifetime risk remains; do not treat this as QUIC runtime qualification.
- New Connections menu in both UIs controls automatic Bluetooth discovery, notifications, read receipts and QUIC.
- No Internet client relay integration or updater. No claim that these are ready.

## Validation / acceptance

Local: 6 static checks, 9 SQL checks (5 persistence, 1 outbox wake, 3 read receipts), 1 Python wire vector, standalone C++ PluginRuntime and RelayWire, 55 relay Python tests. Qt SDK not available in editing environment. GitHub must pass 10 CTests including ReadReceipt and the existing GUI/backlog tests. Actual Windows/Linux SDP behavior, notifications, receipts, queue recovery, and QUIC remain field gates. Check first connection with already paired devices, LAN->BT with no manual EChat connection, offline recovery without new send, foreground/background/other-chat receipt distinction, stable list, native notifications. For QUIC explicitly enable on Linux, restart, observe the actual LAN/QUIC route, transfer a file and reconnect; disable if unstable.
