# DEV9 (0.1.0.dev9) — operations

- Added separate `relay.observability` module and local `/readyz` and `/metrics`.
- Aggregate spool age, size, destination maxima, session and handshake gauges; bounded process counters.
- Expiry counter includes automatic purges on storage operations.
- Readiness checks database readability, credential reload and maintenance task.
- Maintenance retries after SQLite errors, reporting failure until next successful pass.
- Reject non-object JSON control messages; malformed UTF-8 credential files follow existing AuthError path.
- Authentication protocol, wire format, database schema and custody/E2E semantics unchanged.

# Changelog

## dev8

- Replaced reusable HTTP bearer authentication with replay-resistant Ed25519 challenge-response (`auth_protocol=1`).
- Client relay tokens now deterministically derive an Ed25519 private key; the relay stores only the corresponding public verifier, so theft of the credential file does not provide an authentication secret.
- Bound every auth signature to peer ID, credential `kid`, fresh server nonce and fresh client nonce. Captured auth signatures cannot be replayed on a new challenge.
- Added version-2 credential files with multiple overlapping `kid` entries per peer and optional `not_before` / `expires_at` Unix timestamps.
- Added atomic credential-file reload for zero-downtime rotation. Malformed replacements never partially replace the last-good credential map and new handshakes fail closed until corrected.
- Added active-session credential revalidation: removed, replaced or expired credentials close their WebSocket.
- Added auth timeout plus global/per-peer pending-handshake limits to bound unauthenticated resource use.
- Added minimal structured auth audit logging without raw token, key material, nonces or signatures.
- Added `echat-relay-token --token-stdin` so an existing DEV7 raw token can derive a DEV8 public verifier without printing the token. DEV7 digest-only credential files are intentionally rejected by DEV8.
- Added `ECHAT_RELAY_CREDENTIALS`; `ECHAT_RELAY_PEER_TOKENS` remains only as a deprecated path-variable alias.
- Added `cryptography` dependency for Ed25519.
- Added regression tests for transcript binding, wrong-token rejection, replay resistance, rotation reload, malformed reload, validity windows, expiry/revocation of live sessions, pending-auth limits and audit-log secrecy.
- Test suite: 47/47 passing.

## dev7

- Added persistent packet lifecycle tracking: `queued -> offered -> custody_acked -> delivered_e2e`, plus terminal `expired` and `dead_letter` branches.
- Added transition timestamps, first/last offer timestamps and offer counters.
- Custody ACK now updates lifecycle state and removes the active spool row atomically. Repeated ACKs are idempotent and cannot regress state.
- Added bounded SHA-256 lifecycle tombstones so a completed `packet_id` cannot be silently reused with different routing/content after ACK or relay restart.
- Duplicate retries of an already custody-ACKed/finally-delivered packet are acknowledged idempotently without redelivery; conflicting reuse is still rejected.
- Added sender-authenticated `report_e2e_delivered`. It records the source client's observation of the existing signed EChat end-to-end ACK; the relay does not parse, replace or independently validate that E2EE ACK.
- Expiry now becomes a persistent lifecycle transition before active ciphertext is deleted.
- Added local/admin `dead_letter()` quarantine primitive; it is deliberately not exposed as a remote peer operation.
- Added automatic DEV6 spool-to-lifecycle migration.
- Added bounded lifecycle retention/count controls: `ECHAT_RELAY_LIFECYCLE_RETENTION` and `ECHAT_RELAY_MAX_LIFECYCLE_ITEMS`.
- Added restart/crash-boundary regression coverage, post-ACK idempotency, lifecycle migration, multi-session replay disconnect/reconnect and E2E/custody separation tests.
- Test suite: 34/34 passing.

## dev6

- Added a **current-session capability negotiation gate**: a newly authenticated WebSocket cannot probe peers, send relay frames, ACK custody, receive live traffic or receive queued replay until it has successfully sent `register_caps`.
- Removed implicit `internet-relay` capability injection. The relay now requires the client to advertise `internet-relay` explicitly and rejects registration otherwise.
- Persisted capability records remain useful for offline reachability/probing, but no longer authorize delivery to a newly connected socket by themselves.
- `probe.online` now reports only fully negotiated, relay-capable live sessions rather than any authenticated WebSocket.
- Added `requires_register_caps: true` to the initial `connected` response so clients can fail fast on the control-plane requirement.
- Added regression coverage for pre-negotiation control/binary rejection, no early spool replay after reconnect, explicit relay capability advertisement, and negotiated online-state reporting.
- Test suite: 24/24 passing.

## dev5

- Made inbound rate limiting peer-scoped across parallel and reconnecting WebSockets; reconnecting no longer resets the allowance.
- Added `ECHAT_RELAY_MAX_SESSIONS_PER_PEER` (default 4) to bound concurrent WebSocket resource use per authenticated peer.
- Added fail-fast validation and integration tests for session caps and reconnect rate-limit bypass.

## dev4

- Added global and per-destination **item-count quotas** in addition to byte quotas, closing a SQLite row/index exhaustion path using empty or tiny opaque payloads.
- Added `ECHAT_RELAY_MAX_GLOBAL_ITEMS` (default 100000) and `ECHAT_RELAY_MAX_PEER_ITEMS` (default 25000).
- Wired `ECHAT_RELAY_PENDING_BATCH` into environment configuration; dev2/dev3 supported the field internally but `Config.from_env()` did not expose it.
- Added fail-fast configuration validation for ports, positive limits and peer/global quota relationships.
- Added regression tests for tiny-row exhaustion and invalid configuration.
- Test suite: 18/18 passing.


## dev3

- Hardened relay custody IDs: an existing `packet_id` is now immutable and a conflicting SEND is rejected with `packet_id_conflict`.
- Prevented a colliding/replayed custody ID from changing source, destination or opaque EChat payload at delivery time.
- Applied `pending_batch` backpressure to live online delivery as well as reconnect replay.
- Duplicate sender retries no longer create duplicate live deliveries while the packet is already in a WebSocket in-flight window.
- Added `RelayStore.get_item()` for canonical custody-object validation.
- Added integration coverage for packet-ID conflict rejection and live-delivery backpressure/refill.
- Test suite: 16/16 passing.

## dev2

- Added per-WebSocket in-flight packet tracking for relay replay.
- Added bounded replay backpressure using `pending_batch` as the unacknowledged delivery window.
- Custody ACK now refills the replay window, allowing offline queues larger than one batch to drain without reconnecting.
- Prevented refill from retransmitting packets already offered on the same live WebSocket.
- A custody ACK on any session clears that packet from all live sessions for the same peer.
- Added integration coverage for multi-batch replay and duplicate suppression during window refill.
- Test suite: 14/14 passing.

## dev1

- Initial standalone WSS Internet relay companion.
