# DEV4.4 — routing fallback and burst resilience

Base: `31c77726953c2050918a541945b106e07712995a` (GitHub build #15). User confirmed native Bluetooth-only Windows/Fedora communication with Wi-Fi and Ethernet disconnected, file transfer, and no duplicates when spamming Enter. New field reports: Auto fails to use Bluetooth after LAN loss even though BluetoothOnly succeeds; Windows application closes when receiving queued messages after connecting. Exact crash module/transport and message count are unknown.

## Routing

- Route candidates snapshot the availability/cost once per sort. The send path rechecks reachability before writing. TCP connections with a no-longer-active local interface address are not candidates.
- If a send cannot use a direct route and policy allows Bluetooth, a known, fingerprint-bearing peer's previously learned Bluetooth address can be used to request an RFCOMM connection. BluetoothOnly/PreferBluetooth request it before selecting routes. Explicit LanOnly and InternetOnly never dial Bluetooth. Unknown addresses require the original manual scan/pairing. One pending connection per address, automatic attempts throttled to 15 seconds, a stalled attempt limited to 30 seconds. No wire protocol or identity changes.
- Odd-numbered retries of persisted Auto messages for peers with a known Bluetooth address prefer Bluetooth; other retries use normal Auto scoring. This addresses a socket write accepted on a stale LAN without end-to-end ACK. It does not declare delivery based on a socket write and does not change the stored policy. Fallback on stale QUIC may still take one or more retry intervals.

## Burst reception

- Light/Full coalesce network-driven UI list/history/route/transfer refreshes in a 35 ms window; persistence and ACK handling remain synchronous per message. Desktop notifications retain the newest preview per 500 ms interval instead of emitting a popup for every queued message.
- New BurstDelivery CTest uses two real ConversationManagers, temporary SQLite databases, real signed HELLO/E2EE/ACKs and an in-memory transport. Queue 100 offline messages, reconnect, deliver fragmented batches, verify all stored exactly once and all sender outbox entries removed, replay and verify idempotence. It is not a hardware or GUI crash reproducer.
- Windows closure is not yet diagnosed. The QUIC implementation also contains a potential connection lifetime race (raw connection context used outside the mutex); this change does not attempt a speculative rewrite of MsQuic callbacks. If the crash persists, obtain Windows Application Error/WER records. To isolate, launch EChat from PowerShell after full exit with `$env:ECHAT_DISABLE_QUIC='1'` and `& "$env:LOCALAPPDATA\Programs\EChat\EChat.exe" --full`; unset the variable for normal QUIC. Optional `--no-notifications` isolates tray notifications. Test one variable at a time.

## Validation and release gate

- Keep Linux Qt 6.12.1 / SQLite-only packaging, Windows Qt 6.8.3, translations and relay as on build #15. Linux MsQuic packaging remains a separate known issue.
- Local environment lacks Qt 6, so new and existing Qt CTests and full build must be run by GitHub Actions (8 CTests expected). Standalone C++ and static/SQLite checks are not substitutes.
- Real tests: Auto with Wi-Fi/cable off and a known Bluetooth peer; reconnect after LAN loss, confirm delivery and ACK (allow retry interval). Strict BluetoothOnly and LanOnly remain functional. With receiver disconnected, send 30 distinct texts, reconnect and verify 30 messages, no crash, no duplicates, ACKs and empty sender queue. Repeat with Windows receiver and Fedora receiver. Do not merge until both defects are resolved.
