# Changelog

## 0.12.0-beta.1

- Promote cumulative DEV4.7 as the public beta maintenance baseline.
- Update public README, release metadata and installation guidance.
- Preserve the tested runtime, protocol v6, database schema, Qt versions and all historical releases.
- Linux QUIC remains experimental; Linux notifications and remaining field scenarios are not fully qualified.

## 0.12.0-dev4.7 (unreleased)

- Includes all DEV4.6 changes.
- Add periodic EChat-service discovery and paired-device auto-connect; signed LAN Bluetooth hints distinct from authenticated RFCOMM routes.
- Add persistent authenticated text-read receipts with explicit foreground/bottom gating and privacy opt-out.
- Add Linux D-Bus desktop notifications with logged tray fallback.
- Build Linux MsQuic explicitly; TCP remains default pending hardware qualification.
- Add ReadReceipt CTest and SQL regression checks; Qt CI and hardware testing pending.

## 0.12.0-dev4.6 (unreleased)

- Wake queued encrypted messages on newly reachable permitted direct routes, preserving policy, attempts and expiry.
- Reconcile conversation rows in place to avoid idle flicker.
- Extend GUI and backlog tests; keep the verified 360-second Windows GUI timeout.

## 0.12.0-dev4.5 (unreleased)

- Defer history rendering outside signal stacks and skip identical HTML.
- Follow the latest message after layout changes; preserve manual scroll position.
- Defer composer and peer-driven GUI refreshes.
- Add real Light/Full widget delivery regression test.
- Windows QtWidgets access violation still requires field validation. No transport changes.

## 0.12.0-dev4.4 (unreleased)

- Auto retries alternate to known Bluetooth when ACK is missing; dial known Bluetooth on demand, while preserving strict LAN/Internet policies.
- Snapshot route scores, reject TCP links whose local IP is no longer active.
- Coalesce UI refreshes (35 ms) and desktop notifications (500 ms) during backlog delivery.
- Add 100-message offline delivery regression test and TCP-only diagnostic switch.
- Linux Qt 6.12.1 and SQLite-only packaging retained from validated build #15.
- Windows burst crash root cause not yet established; field regression required.

## 0.12.0-dev4.3 (unreleased)

- Restore exact DEV4.1 Bluetooth adapter and manual connection behavior for regression isolation.
- Retain DEV4.2 composer duplicate prevention and regression test. Hardware root cause not yet confirmed.

## 0.12.0-dev4.2 (unreleased)

- Shared composer submit guard for Light, Full and Stealth; ignore Enter auto-repeat and reentrant send signals.
- Block list-selection signals on refresh and clear the persisted draft explicitly after successful send.
- Reconnect known Bluetooth peers when Bluetooth-only/preferred is selected; bound pending attempts. First connection remains manual.
- Add offscreen Qt composer regression test; cross-platform runtime validation pending.

## 0.12.0-dev4.1 (unreleased)

- Shared Devices and connections dialog for Light and Full.
- Manual LAN discovery announcement, live reachable peer list and open-chat action.
- Separate Bluetooth scan tab, with generic device warning.
- Internet relay selection deferred until real client integration.

## 0.12.0-dev4 (unreleased)

- Centralized built-in transport registration for GUI and CLI.
- Reject duplicate, invalid and late registrations; guard non-owning adapter pointers and start/stop lifecycle.
- Added C++ ECR1 codec and authentication transcript with Python interoperability vectors.
- Internet relay remains disabled in the client. Qt validation required.

## 0.12.0-dev3 (unreleased)

- Bind event-counter consent to the exact manifest SHA-256, with fresh approval required after an update. Legacy boolean grants are not accepted.
- Add immediate global counter revocation, settings failure handling and bounded directory discovery.
- Preserve DEV2-hotfix2, externally validated on Fedora (4/4 CTest).

## 0.12.0-dev2-hotfix2 (unreleased)

- Fixed silent loss of messages with null optional text fields in SQLite; duplicate ID remains idempotent.
- Normalized nullable drafts and optional file transfer fields. Added regression checks.
- Includes hotfix1 Light activation/linking repair, externally build-tested.

## 0.12.0-dev2 (unreleased)

- Added a bounded, Qt-independent event-counter runtime and manifest extension.
- Added explicit opt-in, event-specific persisted approval, immediate revocation and session counter reset in both interfaces.
- Added five translated UI labels per locale, sample plugin and runtime/registry tests.
- Kept the transport, crypto, protocol, storage and relay unchanged.

## 0.12.0-dev1 (unreleased)

- Integrated modular app layer on top of the original 0.11.0 source.
- Added local language and theme plugins, safe mode, shared settings, and diagnostic menu.
- Preserved the 165 Simplified Chinese translation entries from PR #1; added English and Spanish and translated additional v0.11 UI strings.
- Retained wire v6 and existing client features.
- Included separately versioned relay DEV9; Internet adapter integration remains pending.
- Registered all C++ self-tests with CTest; desktop build not validated in the packaging environment.

## 0.11.0

- Kept wire protocol **v6** / QUIC ALPN `echat-v6`; this release is a desktop UX/local-state update.
- Added **desktop notifications** for incoming text messages and file offers when the active conversation is not already focused.
- Added a system-tray menu with quick open actions for Light/Full, a persistent notifications toggle, and Exit.
- Clicking a desktop notification reopens the relevant conversation in the preferred UI.
- Added **drag & drop attachments** to EChat Full, with up to 16 local files accepted per drop and the existing 64 MiB per-file safety limit.
- Added inline **image previews** in Full for completed/local image attachments; clicking the preview opens the original file.
- Added a Full-UI **Transfers** panel showing recent uploads/downloads, direction, progress and transfer state; completed/local entries open on double-click.
- Added database/core enumeration of recent file transfers per conversation, used by the transfer panel and covered by the reliability self-test.
- Light stays deliberately minimal and retains the compact attachment card rather than the richer Full transfer UI.

## 0.10.0

- Bumped wire protocol to **v6** and QUIC ALPN to `echat-v6`; HELLO now advertises file capability.
- Added E2EE **file offers and chunked attachments** to Light and Full.
- Added a 64 MiB prototype file-size limit and 256 KiB chunks.
- Added SHA-256 whole-file verification before finalizing received files.
- Added persistent sender-side chunk outbox with end-to-end ACK progress and restart-safe retry.
- Added persistent receiver-side transfer/chunk state and `.part` files for resumable reception.
- Added duplicate-safe/out-of-order chunk handling and support for chunks arriving before their visible file offer.
- Added automatic file-route preference: `Auto` prefers reachable LAN, then Bluetooth, while explicit `Only`/`Prefer` policies remain respected.
- Added transfer progress/status cards, file picker and open-completed-file action in Light and Full; `Ctrl+Shift+F` opens the file picker.
- Experimental CLI now understands `file <percorso>` and renders received file entries.
- Added sanitized filenames and collision-safe output under `Downloads/EChat`.
- Delete-for-everyone now cancels in-flight local file queues; tombstoned/cancelled incoming transfers ACK and discard delayed file packets instead of resurrecting them.
- Added late-known group-recipient materialization for queued file chunks when that peer identity becomes available.
- Extended crypto/reliability self-tests for encrypted binary chunks, file metadata, delivery accounting, resume state and cancellation.
- Retains the 0.8 conversation-state work and 0.9 reply/edit behavior.

## 0.9.0

- Bumped wire protocol to **v5** and QUIC ALPN to `echat-v5` for reply/edit semantics.
- Added **reply-to-message** metadata inside the existing recipient-specific E2EE payload.
- Added reply previews in both Light and Full, with click-to-jump to the quoted message when it is still available locally.
- Added a compact reply composer bar with cancel action; replies keep working through the same persistent outbox/mesh path.
- Added **edit own message** using a new encrypted `edit` control message.
- Edit controls are author-validated, ACKed end-to-end and retried persistently like delete/group controls.
- Added persistent `message_edits` records so an edit that arrives before the original message is still applied when the delayed original ciphertext arrives later.
- Deleted-message tombstones take precedence over delayed edits, preventing a deleted message from being resurrected by reordering.
- Message history persists reply targets and edit timestamps; edited messages show a `modificato` marker.
- Extended crypto/reliability self-tests for reply metadata, encrypted edit controls and out-of-order edits.
- Light remains compact; Full exposes richer per-message actions (`Rispondi`, `Modifica`, `Elimina`).

## 0.8.0

- Added shared **local conversation state** for Light and Full without changing the wire protocol.
- Added persistent **unread counters**; newly received text messages increment the counter and opening the chat marks it read.
- Added **pinned conversations** stored in SQLite and shared by both desktop UIs.
- Added **persistent per-conversation drafts**, including synchronization with Light Stealth mode.
- EChat Full now sorts pinned chats first and all remaining chats by most recent activity.
- EChat Full conversation rows now show recent-message previews, draft previews, timestamps and unread counts.
- Added a Full-UI right-click menu to pin/unpin and mark chats read/unread.
- Added Full keyboard shortcuts: `Ctrl+K` search, `Ctrl+N` new chat, `Ctrl+Shift+N` new group, `Ctrl+Shift+L` Light mode.
- EChat Light stays visually minimal while sharing unread state, pin ordering and drafts.
- Extended the reliability self-test for pin, unread/read and draft persistence.
- Protocol remains v4; 0.8 is wire-compatible with 0.5/0.6/0.7.

## 0.7.0

- Added a **dual desktop UI architecture** without forking the project: Light and Full share the same core, database, identity, crypto, transport manager and reliability queues.
- Preserved the existing interface as **EChat Light**, including Stealth mode.
- Added **EChat Full**, a denser modern messenger layout with:
  - compact action rail;
  - searchable and filterable chat/group list;
  - larger conversation workspace;
  - right-side details panel for members, security, route state and persistent queue status;
  - direct access to account, group management and Bluetooth discovery.
- Added instant Light/Full switching while keeping the active conversation when possible.
- Persisted the selected UI mode with `QSettings`.
- Added command-line overrides `--light`, `--full`, `--ui=light` and `--ui=full`.
- Kept protocol v4 and all 0.6 networking/crypto behavior unchanged.

## 0.6.0

- Added **Stealth/compact desktop mode**: a small always-on-top popup that shows only the current chat, a short recent-message preview, and the composer.
- Added `Ctrl+Shift+S` to enter/leave Stealth mode; `Esc` also expands back to the full window.
- Stealth mode uses the currently selected transport policy and keeps delivery/retry behavior identical to the full UI.
- Recent-message preview updates live for incoming, outgoing, deleted and delivery-state changes.
- Kept the v0.5.1 queued-message policy rebinding fix and wire protocol v4.

## 0.5.1

- Fixed queued messages remaining permanently tied to the transport policy that was active when they were first created.
- Changing a conversation policy now rebinds its pending encrypted message/control envelopes to the new policy and wakes the retry queue immediately.
- Sending a new message also reapplies the selected policy to older queued messages in the same conversation, preventing a stale `BluetoothOnly`/`LanOnly` route from stranding them.
- Policy changes reset retry backoff for affected queued items so a newly available route is attempted immediately.
- ACK packets remain transport-agnostic and continue to use `Auto`.
- Added reliability self-test coverage for outbox policy rebinding/enumeration.

## 0.5.0

- Bumped wire protocol to **v4** and QUIC ALPN to `echat-v4`.
- Added encrypted **delete-for-everyone** control messages for messages authored by the local identity.
- Added persistent deletion tombstones so a delayed/retried old ciphertext cannot resurrect a deleted message.
- Deleting a local message also cancels its pending sender outbox/delivery rows before propagating the deletion.
- Added **group management** for existing groups: add known peers and rename the group.
- Group metadata updates are recipient-specific E2EE control messages and use the same retry/ACK/mesh path as chat messages.
- Group membership updates are additive/mergeable; group names use the latest update timestamp.
- New groups now send their metadata immediately instead of waiting for the first chat message.
- Added **Account** settings to change username while retaining User ID, Ed25519/X25519 keys and fingerprint.
- Username changes are persisted and propagated via signed identity announcements; direct-chat display names refresh when a peer renames itself.
- Added UI delete links on locally authored messages and a `Gestisci gruppo` dialog.
- Extended self-tests for encrypted control payloads, deletion tombstones and persisted group metadata.

## 0.4.0

- Added a persistent encrypted sender outbox in SQLite.
- Messages are retained and retried until a valid signed end-to-end ACK arrives.
- Added exponential retry/backoff with seven-day sender-outbox expiry.
- Added persistent intermediate relay store-and-forward with a 24-hour custody window and 256-packet cap.
- Relay nodes retry opaque signed relay envelopes after temporary path loss without decrypting message text.
- Added automatic materialization/retry when a previously unknown peer identity becomes available through signed HELLO propagation.
- Replaced fixed Auto transport order with adaptive direct-link scoring.
- LAN/QUIC score incorporates live MsQuic RTT; TCP fallback and RFCOMM use fixed baseline costs.
- Prefer-* policies now bias scoring while Only-* policies remain strict.
- Added delivery indicators and queue/relay-spool diagnostics to the GUI.
- Added SQLite reliability self-test and CI execution on Linux.
- Wire protocol remains v3; 0.4 is intended to remain compatible with 0.3 at the protocol framing level.

## 0.3.1

- Fixed unreadable light popup/dialog backgrounds with light text on Linux/Fedora.
- Added a global Fusion dark palette before the first input dialog is shown.
- Added explicit dark styling for QDialog, QInputDialog, QMessageBox, dialog lists, inputs and standard buttons.
- Kept the existing EChat dark palette and accent colors consistent across the main window and modal dialogs.

## 0.3.0

- Bumped wire protocol to **v3**.
- Added LAN discovery over UDP broadcast.
- Added preferred LAN transport using **Microsoft MsQuic 2.6.1**.
- Added automatic **TCP LAN fallback** when QUIC is unavailable/not connected.
- Added per-link route descriptions, including QUIC RTT when available.
- Added signed P2P relay envelopes with packet ID, final destination, transport policy and bounded hop count.
- Added multi-hop relay for both direct chats and group fan-out.
- Added duplicate suppression to prevent relay loops.
- Added signed identity propagation through the mesh so peers can learn the public identity/key of a non-direct destination.
- Relay nodes forward the final recipient's encrypted message envelope without decrypting message text.
- Separated QUIC and TCP receive-buffer keys so simultaneous LAN channels cannot corrupt application framing.
- Added mesh relay signature/tamper checks to the self-test.
- Windows CI now packages the official MsQuic Schannel native DLL.
- Linux CI installs MsQuic 2.6.1 and includes it in AppImage dependency deployment.
- BLE/GATT discovery, Internet relay/WSS, persistent delay-tolerant store-and-forward, file transfer and full path-cost routing remain future work.

## 0.2.0

- Renamed product surface to **EChat — Easy Chat**.
- Replaced static `crypto_box_easy` identity encryption with crypto v2:
  - Ed25519 identity signatures
  - independent X25519 key-exchange keys
  - one-use ephemeral X25519 sender key for every recipient envelope
  - BLAKE2b keyed derivation
  - XChaCha20-Poly1305 authenticated encryption
  - signed HELLO, message envelopes and ACKs
  - identity fingerprints and TOFU key-change rejection
- Kept migration support for the 0.1 SQLite identity/database layout.
- Added modern dark desktop GUI inspired by contemporary chat clients.
- Added conversation search, direct-chat chooser and route/security header.
- Kept groups first-class and fan-out encrypted.
- Made route availability require peer capability + local availability + actual peer reachability.
- Added experimental `echat-cli` sharing the exact same core/database/crypto/transports as the GUI.
- Added optional crypto self-test target.
- Added GitHub Actions builds, NSIS Windows installer, Linux AppImage and automatic prerelease publication.
