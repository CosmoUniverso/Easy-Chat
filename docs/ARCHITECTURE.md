# EChat 0.11.0 architecture

## Dual UI architecture

EChat 0.11 continues to **not** split Light and Full into separate products. Both windows are presentation layers over one live application core:

```text
                  +-------------------+
                  |   EChat process   |
                  +---------+---------+
                            |
                 +----------+----------+
                 |                     |
          EChat Light              EChat Full
       minimal + Stealth      rich desktop workspace
                 |                     |
                 +----------+----------+
                            |
                  ConversationManager
                            |
          +-----------------+-----------------+
          |                 |                 |
       Database          CryptoEngine    TransportManager
       SQLite             E2EE v2       BT / QUIC / TCP / relay
```

Only one UI is visible at a time. The inactive window stays attached to the same managers so it can be shown immediately without reinitializing networking or opening a second database. The selected mode is stored in `QSettings`. `--light` / `--full` can override it for a launch.

This keeps feature logic out of the UI split: message delivery, deletion, group metadata, routing, ACKs and retry semantics stay in the shared core. Light should remain conservative and compact; Full can evolve faster without duplicating protocol code.

### Full desktop integration in 0.11

Full owns richer desktop-only presentation features: drag-and-drop attachment intake, inline previews and a recent transfer center. Transfer data itself still lives in the shared `ConversationManager`/SQLite layer, so switching to Light cannot interrupt a transfer. Desktop notifications are attached once at application level, not once per window; incoming message/file events are suppressed when that exact conversation is already focused. Notification enable/disable state is local `QSettings` metadata and never enters the wire protocol.

### Shared local conversation state

Pins, unread counters, read markers and drafts live in the SQLite `conversation_state` table. They are local-only metadata and are never sent over the network. Both Light and Full read the same state, so switching UI does not lose drafts or unread status. Incoming authenticated text messages increment unread state once, while opening the active conversation clears it.


## Queued-policy rebinding

The sender outbox stores the policy used at enqueue time, but that value is no longer immutable. When the user changes the active conversation policy, EChat scans queued encrypted `message` envelopes for that conversation, rewrites their routing policy, resets retry backoff and makes them immediately due. Sending a new message performs the same rebind first, so older queued messages cannot remain stranded on a stale `BluetoothOnly`, `LanOnly` or `InternetOnly` choice while newer messages use another route. ACK outbox entries remain `Auto`.

```text
                              EChat Core
                                  |
       +--------------------------+--------------------------+
       |                          |                          |
    Identity                Conversations                Storage
 Ed25519/X25519             Direct + Group               SQLite
       |                          |                    /      |      \
       +-------------------- CryptoEngine          history  outbox  relay spool
                                  |
                         E2EE recipient envelope
                                  |
                         ConversationManager
                    direct / retry / store-forward
                                  |
                         TransportManager
                     adaptive local scoring
                       /          |           \
               Bluetooth          LAN         Internet
                RFCOMM       QUIC -> TCP        future
                              fallback        QUIC/WSS
```

## End-to-end delivery

A local socket write is not considered final delivery.

```text
message plaintext
      |
      v
recipient-specific E2EE envelope
      |
      +----> SQLite sender outbox ------------------+
      |                                             |
      +----> direct / relay attempt                 |
                                                    |
final recipient decrypts + sends signed ACK         |
      |                                             |
      +---------------------- ACK ------------------+
                                                    v
                                            delete outbox entry
```

The outbox persists across application restart. Retries use exponential backoff and can create a fresh relay wrapper around the same final-recipient ciphertext.

## Relay store-and-forward

```text
A ----> B ----X----> C
        |
        +-- verify origin relay signature
        +-- store opaque relay object in SQLite
        |
        +-- retry later ----> C
```

B never needs to decrypt the message body. Relay spool custody is bounded: entries expire after 24 hours and the local spool is capped at 256 packets. The origin's persistent outbox remains the end-to-end reliability source, so an intermediate relay can remove its local spool entry after it successfully forwards the packet to another hop.

## Routing

EChat still separates capability, reachability and user policy. The direct transport order is computed dynamically.

```text
score(Bluetooth) = fixed RFCOMM cost
score(LAN/QUIC)  = base + measured RTT
score(LAN/TCP)   = fixed fallback cost
score(Internet)  = higher reserved cost
```

`Prefer*` policies apply a strong preference bias so the requested reachable transport wins; `Only*` policies restrict the candidate set. The lowest-cost reachable direct transport is tried first.

Mesh path discovery is still bounded flooding with packet IDs, TTL and duplicate suppression. This release does not yet exchange a global topology or run Dijkstra. Therefore the route score is **per direct hop**, not an end-to-end path metric.

## Direct and relayed paths

```text
PC2                              PC1                              PC3
Bluetooth only             Bluetooth + LAN                    LAN only
     |                            |                                |
     +------ RFCOMM ------------>+--------- QUIC/TCP ------------>+

     [E2EE envelope encrypted for PC3 remains opaque to PC1]
```

If PC3 disappears, PC1 may persist the signed relay object and continue later. PC2 also retains its own encrypted message object until PC3's signed ACK returns.


## Encrypted control messages

EChat 0.5 reuses the recipient-specific E2EE message envelope for control operations. The encrypted body carries a `kind` field. Normal chat messages use `text`; controls include `delete`, `group-update` and `edit`; file transfer uses encrypted `file` offers and `file-chunk` payloads.

- `delete` carries the target message ID. A recipient accepts it only from the original sender. A persistent tombstone prevents an older queued copy of the deleted message from reappearing later.
- `edit` carries a target message ID, replacement text and edit timestamp. The receiver accepts it only from the original author. Edits are persisted independently so an edit may arrive before its original message and still be applied later. Deletion tombstones override delayed edits.
- `group-update` carries the current group name and membership. Membership changes are additive in 0.5; concurrent additions merge by set union. Group names use the latest update timestamp.
  - 0.5 intentionally has no group-admin/role model yet: any current member may issue a valid additive group update. Removing/expelling members is deferred because it needs explicit authorization and key/session semantics.
- Control messages use the same persistent outbox, relay mesh and signed ACK flow as normal messages. Relay nodes still see only the outer routing metadata and final-recipient ciphertext.

Changing the local username is not a key rotation: the same User ID and Ed25519/X25519 keys are retained, and a new signed HELLO/mesh announcement propagates the display-name change.


## Reply and edit ordering

Replies reference the quoted message by stable message ID inside the encrypted body; the quoted plaintext is not duplicated into routing metadata. The UI resolves the preview from local history. If the target is missing/deleted, the reply remains valid and shows an unavailable-target placeholder.

Edits are separate E2EE control messages rather than in-place network mutations:

```text
original text -------> recipient
      |
      +---- edit control(target id, new text, timestamp) ----> recipient

possible reordering:
edit arrives first -> message_edits SQLite record
original arrives   -> save original -> apply stored edit -> render edited text
```

This keeps retry/store-and-forward behavior deterministic even when Bluetooth/LAN paths reorder delivery.

## File transfer

File transfer deliberately reuses the existing recipient-specific E2EE/reliability pipeline rather than creating an unauthenticated side channel. A visible `file` message carries the sanitized metadata and whole-file SHA-256. Binary data is split into 256 KiB `file-chunk` messages. Each recipient gets its own encrypted envelope and delivery row.

Sender state is persisted in `file_transfers`, `file_chunks`, `deliveries` and the normal `outbox`. Receiver state is persisted in the same transfer/chunk tables and a `.part` file. Chunks may arrive out of order or before the visible offer; duplicate chunks are acknowledged idempotently. Completion requires both the expected byte length and SHA-256 match before the partial file is renamed into `Downloads/EChat`.

`Auto` uses a file-oriented local policy that prefers a reachable LAN path, then Bluetooth, while still allowing mesh fallback. Explicit user transport restrictions remain strict. Deleting an in-flight locally-authored file cancels its pending chunk outbox entries. A completed file already stored on a recipient's filesystem is not remotely erased by delete-for-everyone.

## LAN stack

```text
UDP/45455       local discovery
QUIC/UDP 45454  preferred reliable data channel (MsQuic)
TCP/45456       compatibility fallback
```

QUIC RTT feeds the direct-route cost. QUIC and TCP keep separate receive-buffer keys so simultaneous channels from one IP cannot corrupt application framing.

## Identity and trust

Each identity has independent Ed25519 signing and X25519 key-exchange keys. Signed HELLO objects can propagate through the mesh, but indirect discovery does not mark a peer directly reachable. Unexpected Ed25519 identity-key changes are rejected under TOFU.

## Relay privacy

Intermediate nodes can inspect protocol/routing metadata needed for forwarding, including origin, target, timing, size, TTL and policy. The message body remains final-recipient ciphertext.

## Cryptography

Crypto v2 remains:

```text
sender ephemeral X25519 + recipient static X25519
                    |
                shared secret
                    |
              BLAKE2b KDF
                    |
          XChaCha20-Poly1305
                    |
                ciphertext
                    |
          Ed25519 envelope signature
```

This is not a Double Ratchet and does not yet provide Signal-style forward secrecy/post-compromise security.

## Next layers

- Full topology/path-cost routing with hop cost, RTT, loss/stability and bandwidth.
- BLE/GATT low-power discovery/presence.
- Internet relay with QUIC primary and WSS/TCP 443 fallback.
- Ratcheting E2EE sessions and OS-protected private-key storage.
