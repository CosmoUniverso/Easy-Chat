# EChat Internet Relay — dev9

Standalone Internet relay companion for **EChat — Easy Chat**. It transports opaque EChat E2EE frames over WebSocket/WSS and provides bounded SQLite store-and-forward custody.

DEV9 adds local readiness and aggregate operational metrics in a separate module. See [operations](docs/OPERATIONS.md). DEV8 hardens relay authentication. The old reusable HTTP bearer credential is replaced by a replay-resistant Ed25519 challenge-response protocol. Each client retains a high-entropy relay token, deterministically derives its Ed25519 private key, and signs a fresh per-WebSocket challenge. The relay stores only public verification keys. Multiple credential key IDs can overlap for zero-downtime rotation, credentials can have activation/expiry times, the credential file reloads atomically, active sessions are revalidated, and authentication audit records omit secrets/nonces/signatures.

This component remains separate from the desktop source because the latest integrated EChat desktop source was not materializable in the checkpoint used for this branch. It therefore does **not** claim to be an integrated desktop release.

## What is implemented

- aiohttp WebSocket relay endpoint (`/ws`) intended to sit behind TLS on 443.
- Authentication protocol v1: Ed25519 challenge-response bound to peer ID, credential `kid`, fresh server nonce and fresh client nonce.
- Server credential storage contains only Ed25519 public keys, never raw client tokens or private keys.
- Versioned credential file with multiple active `kid` values per peer, optional `not_before`/`expires_at`, atomic reload and active-session revocation/revalidation.
- Bounded unauthenticated handshake slots plus authentication timeout.
- Minimal structured authentication audit log excluding raw token, public-key material, nonce and signature contents.
- Mandatory per-WebSocket capability negotiation after authentication and before send/probe/ACK/delivery/replay.
- Capability registry with last-seen TTL; a destination must have advertised `internet-relay` before the server accepts custody.
- Binary wrapper carrying the existing EChat frame as **opaque bytes**.
- SQLite store-and-forward for offline recipients.
- Duplicate-safe immutable 16-byte custody `packet_id` values.
- Persistent lifecycle states: `queued`, `offered`, `custody_acked`, `delivered_e2e`, `expired`, `dead_letter`.
- Transition timestamps plus `first_offered_at`, `last_offered_at` and `offer_count`.
- Atomic custody ACK transition and bounded lifecycle tombstones/history.
- Sender-side `report_e2e_delivered` remains distinct from relay custody ACK.
- 24 h default relay custody, 7 d default lifecycle retention, payload/byte/item/history quotas and peer-scoped rate/session limits.
- Online immediate forwarding plus offline replay on reconnect.
- Bounded replay window/backpressure with custody ACK refill and no same-session duplicate resend.
- Health endpoint, hardened systemd example and nginx WSS reverse-proxy example.
- Test coverage for framing, authentication/replay resistance, rotation, expiry/revocation, audit secrecy, quotas, lifecycle transitions, restart persistence, migration and replay behavior.

## Local test

```bash
python -m unittest discover -s tests -v
```

## Generate relay credentials

Generate a new client token and server-side public verifier:

```bash
python -m relay.token --kid 2026-10-a --expires-in-days 90
```

The command prints the raw `token=` once for the client and a `credential=` JSON object for the relay. Keep the raw token only on the client.

Credential file example:

```json
{
  "version": 2,
  "peers": {
    "peer-A": [
      {
        "kid": "2026-10-a",
        "public_key": "<64 hex characters>",
        "expires_at": 1800000000
      }
    ],
    "peer-B": [
      {
        "kid": "2026-10-b",
        "public_key": "<64 hex characters>"
      }
    ]
  }
}
```

`not_before` and `expires_at` are optional Unix timestamps in seconds.

### Migrate an existing DEV7 raw token

DEV7 digest-only credential files are deliberately rejected by DEV8 because a digest is not sufficient for the new public-key challenge protocol. The existing client token itself can be retained. Derive its DEV8 public verifier without printing the token:

```bash
python -m relay.token --token-stdin --kid current
```

Provide the existing raw token on stdin. The command prints only the new public credential entry. Build the version-2 credential file before switching the relay to DEV8.

## Zero-downtime rotation

1. Add a second credential with a new `kid` for the same peer while keeping the old credential present.
2. Atomically replace `credentials.json`; the relay notices the change without restart.
3. Move the client to the new token/`kid` and reconnect.
4. Remove the old credential (or let `expires_at` pass). Active sessions are revalidated every `ECHAT_RELAY_AUTH_RECHECK` seconds and are closed when their credential is removed, replaced, or expired.

Always update the file by write-to-temporary + rename/replace. A malformed credential update is never partially installed; new handshakes fail closed until the file is corrected.

## Run

```bash
python -m venv .venv
. .venv/bin/activate
pip install -r requirements.txt
export ECHAT_RELAY_CREDENTIALS="$PWD/credentials.json"
export ECHAT_RELAY_DB="$PWD/relay.sqlite3"
python -m relay.server
```

`ECHAT_RELAY_PEER_TOKENS` remains accepted only as a deprecated environment-variable alias for the credential-file path. Its DEV7 digest-only file format is not accepted.

For Internet exposure, keep the process on `127.0.0.1:8765` and terminate TLS with the reverse proxy example in `deploy/nginx.conf.example`.

See `docs/INTEGRATION.md` for the client-side auth transcript and transport adapter contract, and `SECURITY.md` for the trust boundary.
