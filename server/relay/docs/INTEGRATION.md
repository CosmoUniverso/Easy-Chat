# EChat core integration notes

This companion does **not** replace EChat protocol v6. It adds an Internet transport below it.

## Required client adapter

Add an `InternetRelayTransport` beside RFCOMM / LAN QUIC / LAN TCP.

1. Connect to `wss://<relay>/relay/ws` (or the deployment path configured by the reverse proxy) with headers:
   - `X-EChat-Peer: <local User ID>`
   - `X-EChat-Credential: <kid>`
2. Do **not** send the raw relay token in an HTTP header. The first WebSocket message is an authentication challenge:

```json
{
  "op": "auth_challenge",
  "auth_protocol": 1,
  "kid": "2026-10-a",
  "server_nonce": "<64 hex characters>",
  "timeout_seconds": 10
}
```

3. Generate a fresh random 32-byte `client_nonce` for this connection. Derive the credential signing key from the high-entropy relay token:

```text
seed = SHA256(
  ASCII("ECHAT-RELAY-CREDENTIAL-SEED-1") || 0x00 || UTF8(token)
)
private_key = Ed25519PrivateKey(seed)
```

4. Decode `server_nonce` from hex. Build the exact byte transcript below:

```text
ASCII("ECHAT-RELAY-AUTH-1") || 0x00
|| uint16_be(len(UTF8(peer_id))) || UTF8(peer_id)
|| uint8(len(ASCII(kid)))         || ASCII(kid)
|| server_nonce[32]
|| client_nonce[32]
```

`peer_id` is limited to 128 UTF-8 bytes and `kid` to 64 ASCII characters matching `[A-Za-z0-9._-]`.

5. Sign that transcript with Ed25519 and reply before the challenge timeout:

```json
{
  "op": "auth_response",
  "kid": "2026-10-a",
  "client_nonce": "<64 hex characters>",
  "signature": "<128 hex characters>"
}
```

6. A successful response produces:

```json
{
  "op": "connected",
  "relay_protocol": 1,
  "auth_protocol": 1,
  "credential_kid": "2026-10-a",
  "requires_register_caps": true
}
```

A signature is valid only for that peer/`kid`/server nonce/client nonce transcript. Never reuse `client_nonce` intentionally.

7. **Immediately after `connected`, send `register_caps`** with the current EChat wire version and capabilities, explicitly including `internet-relay`. Until it succeeds, the relay rejects probe/binary operations and does not deliver queued or live ciphertext.
8. Before routing to a peer, issue `probe`. Treat relay transport as available only when `known=true`, capability includes `internet-relay`, and the remote wire version is compatible. `online=false` is still deliverable because the relay has bounded store-and-forward custody.
9. Wrap the existing **opaque EChat protocol frame** in relay `OP_SEND`. Do not decrypt/re-encrypt at the relay layer.
10. On `OP_DELIVER`, remove only the relay wrapper and feed the inner bytes into the existing EChat frame/parser path.
11. Send relay `OP_ACK` after the inner frame has been accepted into the local EChat receive path. This transitions relay state to `custody_acked` and releases the central relay's active payload copy. It is **not** the EChat end-to-end delivery ACK.
12. Keep the existing signed final-recipient EChat ACK authoritative for user-visible final delivery. Once the sender client has verified that signed ACK, it may send:

```json
{"op":"report_e2e_delivered","packet_id":"00112233445566778899aabbccddeeff"}
```

The relay accepts this report only from the original authenticated source peer. It does not inspect or independently verify the E2EE ACK.

13. Give Internet relay a higher routing cost than direct LAN/Bluetooth. `Only Internet` stays strict; `Prefer Internet` is a bias; `Auto` should still prefer direct reachable links.

## Credential rotation

The client stores both its raw relay token and its current `kid`. During rotation, the relay may advertise/accept an old and new verifier simultaneously in its credential file. The client switches to the new token/`kid` and reconnects; removal or expiry of the old verifier causes old active sessions to be closed on the relay's periodic auth recheck.

The server credential file contains only public verifiers. A DEV7 `{peer: sha256(token)}` file cannot be used directly by DEV8; derive the public verifier from the existing raw token with `python -m relay.token --token-stdin`.

## Lifecycle semantics

The relay lifecycle remains separate from chat-message UI state:

```text
queued -> offered -> custody_acked -> delivered_e2e
   |         |
   |         +-------------> delivered_e2e
   +-----------------------> delivered_e2e
   +---------+-------------> expired
   +---------+-------------> dead_letter
```

- `queued`: relay durably owns the opaque custody object.
- `offered`: at least one negotiated destination WebSocket was written the delivery frame. Re-offers are allowed after reconnect until custody is ACKed.
- `custody_acked`: a destination EC receive path accepted the wrapped frame and the relay deleted the active spool payload.
- `delivered_e2e`: the authenticated source reported that its EC core verified the existing signed final-recipient ACK.
- `expired`: custody TTL elapsed before completion.
- `dead_letter`: local/admin quarantine state.

`offered` is not a delivery guarantee. A server/client crash after a socket write can cause the same `packet_id` to be offered again. The EC layer must remain duplicate-safe.

## Relay binary wrapper v1

Big-endian header:

```text
4 bytes  magic       "ECR1"
1 byte   op          1 SEND, 2 DELIVER, 3 ACK
1 byte   reserved    0
2 bytes  peer_len
16 bytes packet_id   relay-custody id
4 bytes  payload_len
N bytes  peer_id UTF-8
M bytes  opaque EChat frame
```

For SEND, `peer_id` is the final relay target. For DELIVER, it is the source peer. ACK has no peer/payload.

The relay binary wrapper remains v1 in dev8. Authentication protocol v1 is a separate WebSocket control-plane handshake; existing EC E2EE/mesh envelopes remain untouched.
