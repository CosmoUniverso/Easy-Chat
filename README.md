# EChat — Easy Chat

EChat 0.12.0-dev4.7 is an offline-first desktop messenger prototype for **Windows 10/11 and Linux/Fedora**. It combines Bluetooth Classic/RFCOMM, LAN QUIC/TCP, recipient-specific E2EE, multi-hop relay and persistent retry/store-and-forward for intermittent networks.

## 0.12.0-dev4.7 — cumulative beta candidate

Includes DEV4.6 queue/list stability, EChat-specific automatic Bluetooth discovery for paired devices, signed direct-LAN Bluetooth hints, encrypted read receipts, Linux D-Bus notifications and explicit Linux MsQuic packaging (opt-in runtime). See [scope, limitations and tests](docs/FIELD_DEV4_7.md). Not yet cross-platform qualified.

## 0.12.0-dev4.6 — reconnect wake and stable chat list

Retry persisted messages when a permitted direct route returns, without another user send. Retain unchanged chat-list rows. No new read receipts or discovery protocol.

## 0.12.0-dev4.5 — GUI crash isolation and scrolling

Coalesced history rendering and deferred GUI updates; keep the latest message in view after layout. Real Light/Full widget regression test. Windows access violation remains to be reproduced after this change. See [field notes](docs/FIELD_DEV4_5.md).

## 0.12.0-dev4.4 — routing and backlog resilience

Known Bluetooth peers reconnect on demand; Auto retries alternate to Bluetooth when delivery is not acknowledged. UI refreshes and desktop notifications are coalesced. The Windows backlog crash is not yet diagnosed; see [field notes](docs/FIELD_DEV4_4.md). Linux build keeps Qt 6.12.1.

## 0.12.0-dev4.3 — Bluetooth rollback candidate

Restore DEV4.1 Bluetooth adapter and manual connection behavior after field regression report; retain DEV4.2 composer fix. Hardware validation pending.

## 0.12.0-dev4.2 — composer and Bluetooth reconnect

Suppress held Enter and reentrant submission; keep conversation selection stable during list refresh. Selecting Bluetooth-only/preferred reconnects a previously known Bluetooth address. First Bluetooth pairing remains manual. See [field test notes](docs/FIELD_DEV4_2.md).

## 0.12.0-dev4.1 — device discovery

Shared LAN/Wi-Fi and Bluetooth device dialog in Light and Full. See [discovery notes](docs/DISCOVERY_DEV4_1.md).

## 0.12.0-dev4 — transport modules (beta candidate)

Shared built-in transport composition, guarded registration and lifecycle, Python/C++ relay wire compatibility tests. Internet client remains disabled pending durable receive/ACK integration. See [DEV4](docs/MODULAR_DEV4.md). Not yet released.

## 0.12.0-dev3 — permission lifecycle

Counter approvals are bound to exact manifest SHA-256 snapshots. Global revocation and bounded discovery added. See [DEV3](docs/MODULAR_DEV3.md).

## 0.12.0-dev2 — functional plugin foundation

Local declarative event counters are now supported. See [DEV2 plugin API](docs/MODULAR_DEV2.md). Native executable plugins are not enabled.

## 0.12.0-dev1 — modular development

Cumulative source checkpoint based on the recovered 0.11.0 client. Shared language/theme plugin layer for Light and Full; English, Spanish, Italian and Simplified Chinese. Select via Settings and restart. See [modular documentation](docs/MODULAR_DEV1.md). The separately versioned Internet relay DEV9 source is in `server/relay`; the client Internet transport is still a stub. This is not a tested release. The manual GitHub workflow builds artifacts without publishing a release.

## 0.11.0: notifiche, drag & drop e transfer center

La 0.11 continua a far crescere soprattutto **EChat Full**, mantenendo Light essenziale.

- Notifiche desktop per nuovi messaggi e allegati quando la conversazione non è già in primo piano.
- Icona/tray di EChat con apertura rapida Light/Full, toggle persistente delle notifiche ed uscita.
- Click sulla notifica: riapre direttamente la conversazione interessata.
- In Full puoi **trascinare file direttamente nella finestra** per accodarli al trasferimento E2EE; massimo 16 file per singolo drop e limite invariato di 64 MiB per file.
- Le immagini locali o completamente ricevute hanno una **preview inline** nella chat Full; click sulla preview apre il file originale.
- Nuovo pannello **Trasferimenti** nella colonna destra di Full con upload/download recenti, percentuale, stato e apertura con doppio click.
- Light conserva il rendering compatto degli allegati e non riceve il pannello pesante.

La 0.11 non cambia il formato di rete: resta su **wire protocol v6** / `echat-v6` ed è compatibile a livello protocollo con la 0.10.

## 0.10.0: allegati E2EE, chunk e resume

La 0.10 aggiunge un primo trasferimento file progettato per reti intermittenti invece di inserire l'intero file in un singolo messaggio.

- Allegati fino a **64 MiB** da Light e Full (`Ctrl+Shift+F`).
- Ogni file viene diviso in chunk da **256 KiB** e ogni chunk viaggia dentro un envelope E2EE destinato al singolo destinatario.
- SHA-256 dell'intero file verificato prima di rendere disponibile il download ricevuto.
- Outbox SQLite per ogni chunk: un riavvio del mittente non perde i chunk già accodati e i retry continuano finché arrivano gli ACK finali.
- Ricezione resumable: lo stato dei chunk ricevuti e il file `.part` sono persistenti; i duplicati sono idempotenti.
- In `Auto`, gli allegati preferiscono LAN/QUIC quando realmente raggiungibile, poi possono usare gli altri trasporti/mesh consentiti. Le policy `Solo ...` restano vincolanti.
- Progress e stato del trasferimento sono mostrati nelle due UI; i file completati possono essere aperti dal client e vengono salvati in `Downloads/EChat`. La CLI sperimentale supporta anche `file <percorso>`.
- Filename sanitizzato localmente e collisioni gestite senza sovrascrivere file esistenti.
- Delete-for-everyone annulla le code dei chunk ancora in volo; tombstone tardivi impediscono a offer/chunk ritardati di ricreare il messaggio. Un file già completato sul disco del destinatario non viene cancellato automaticamente.
- Anche un destinatario di gruppo la cui identità diventa nota solo dopo l'invio può ricevere in seguito offer e chunk, finché il file sorgente è ancora disponibile.

Questa release porta il wire protocol a **v6** e QUIC ALPN a **`echat-v6`**. Per trasferire file e usare tutte le semantiche 0.9/0.10, i peer coinvolti devono eseguire la 0.10.

## 0.9.0: risposte e modifica messaggi

La 0.9 porta le interazioni sui messaggi verso un client moderno senza duplicare il backend tra Light e Full.

- **Rispondi** a un messaggio: il nuovo messaggio contiene l'ID del messaggio citato dentro il payload E2EE.
- Light e Full mostrano una preview della citazione; cliccandola si torna al messaggio originale se è ancora presente nella cronologia locale.
- **Modifica** è consentito solo sui propri messaggi. La modifica viene propagata come controllo E2EE `edit`, con ACK, retry persistente e relay esattamente come gli altri messaggi.
- Gli edit sono persistiti separatamente: se la modifica arriva prima del messaggio originale, viene applicata quando l'originale arriva in seguito.
- I tombstone di eliminazione hanno precedenza sugli edit tardivi.
- I messaggi modificati mostrano `modificato`; reply ed edit funzionano anche nei gruppi.

Questa release porta il wire protocol a **v5** (`echat-v5` per QUIC), quindi i peer che devono scambiarsi messaggi con queste semantiche devono usare la 0.9.

## 0.8.0: conversation state e Full UI più matura

La 0.8 continua la separazione UX senza separare il prodotto. Light resta essenziale; Full riceve funzioni da messenger desktop moderno.

Nuovo stato locale condiviso:

- chat fissate in alto;
- contatori non letti;
- segna letto/non letto;
- bozze persistenti per conversazione;
- ordinamento per attività recente;
- anteprima ultimo messaggio/bozza nella Full.

Tutto questo è metadata locale: non modifica E2EE, rete o protocollo v4.

## 0.7.0: Light + Full nello stesso EChat

EChat ora mantiene **due interfacce sopra lo stesso core**, senza creare due codebase o due protocolli:

- **Light**: l'interfaccia minimale gia' esistente, con chat, gruppi, policy di rete e modalita' Stealth. E' pensata per occupare poco spazio e restare veloce.
- **Full**: una nuova interfaccia piu' ricca, ispirata ai moderni client desktop di messaggistica: rail di azioni, lista chat filtrabile, area messaggi centrale e pannello laterale con membri, sicurezza, route e coda.

Le due UI condividono esattamente **account, SQLite, cronologia, E2EE, peer, outbox, relay spool e trasporti**. Passare da Light a Full non duplica dati e non crea una seconda identita'. La modalita' scelta viene ricordata al riavvio.

Avvio forzato da riga di comando:

```bash
./EChat --light
./EChat --full
# equivalenti: --ui=light / --ui=full
```

La strategia di sviluppo da 0.7 in poi e': **Light stabile e minimale**, con bugfix e parita' delle funzioni essenziali; **Full** diventa il ramo UX principale per funzioni piu' ricche. Entrambe usano sempre lo stesso backend.


### 0.6.0 Stealth / compact desktop mode

- `Stealth` button in the active chat header.
- `Ctrl+Shift+S` toggles the compact view; `Esc` returns to the full window.
- Small always-on-top popup with the current conversation name, the last three message previews and a compact composer.
- The full EChat window is hidden while compact mode is active, reducing desktop footprint without changing network visibility or protocol behavior.
- Uses the same selected transport policy, E2EE path, outbox, ACK and retry logic as the normal interface.

### 0.5.1 reliability fix

Pending messages no longer remain pinned forever to an obsolete `Solo Bluetooth` / `Solo LAN` / `Solo Internet` selection. Changing the route policy for the current conversation, or sending another message with a different policy, updates older queued message/control envelopes and retries them immediately on the newly allowed route.

## 0.5 implemented

- Desktop GUI plus experimental `echat-cli`.
- Direct chats and groups share the same conversation/message model.
- **Bluetooth Classic/RFCOMM** offline data channel.
- **LAN discovery over UDP broadcast**.
- **QUIC/UDP via MsQuic 2.6.1** as preferred LAN data channel.
- **TCP LAN fallback** when QUIC is unavailable.
- Signed multi-hop P2P relay capable of bridging Bluetooth and LAN peers.
- Per-recipient group fan-out with an independently encrypted E2EE envelope.
- **Persistent sender outbox** in SQLite. A message remains queued until the final recipient sends a valid signed ACK.
- **Persistent relay spool** in SQLite. An intermediate bridge can hold an opaque relay envelope while the next path is unavailable and forward it later.
- Exponential retry/backoff with bounded retry batches and expiry.
- Unknown-recipient delivery is materialized automatically after that peer's signed identity becomes known.
- **Adaptive direct transport scoring**: Auto mode uses current link cost instead of a fixed Bluetooth-first order. QUIC RTT participates in the LAN score.
- Delivery indicators (`…`, `✓`, `✓✓`) and queue/spool diagnostics in the GUI.
- **Delete for everyone** for messages sent by the local account. Deletions are E2EE control messages with persistent retry and tombstones to suppress late duplicates.
- **Live group management**: add already-known peers to an existing group and rename the group. Updates are sent as recipient-specific encrypted control messages.
  - In 0.5 there is not yet an admin/role model: every current group member may add known peers or rename the group. Member removal/expulsion is not implemented yet.
- **Account settings**: change the local username without rotating the User ID, identity keys or fingerprint; the signed identity announcement propagates the new display name.
- Signed HELLO and ACK frames, fingerprints and TOFU identity-key change protection.

## Intermittent bridge example

```text
PC2 (Bluetooth only)       PC1 (Bluetooth + LAN)         PC3 (LAN only)
        |                           |                           |
        +--------- RFCOMM -------->+                           |
                                    |   PC3 temporarily off    |
                                    |   [relay ciphertext]      |
                                    |   stored in SQLite        |
                                    |                           |
                                    +------ QUIC/TCP ---------->+
                                            when PC3 returns
```

PC2 encrypts the message **for PC3** before PC1 receives it. PC1 can store and forward the signed relay envelope, but it does not have PC3's private key and cannot decrypt the chat text.

The sender also keeps its encrypted recipient envelope in its own persistent outbox until a valid end-to-end ACK arrives. Therefore a successful local socket write is not treated as final delivery.

## LAN transport

| Purpose | Protocol | Port |
|---|---|---:|
| preferred data channel | QUIC / UDP | 45454 |
| local discovery | UDP broadcast | 45455 |
| compatibility fallback | TCP | 45456 |

QUIC supplies reliable streams, TLS 1.3 transport protection, congestion control and RTT statistics. Chat protocol frames currently use reliable QUIC streams. QUIC datagrams are reserved for later presence/typing features.

The TCP fallback is raw TCP carrying the same **application-level E2EE frames**. An Internet relay with QUIC plus WSS/TCP 443 fallback is still future work.

## Adaptive routing

EChat separates peer capability, live reachability and user policy. `Auto` now scores available direct transports rather than using a fixed order.

Current direct-link cost model:

- LAN/QUIC: low base cost plus measured MsQuic RTT.
- LAN/TCP fallback: medium fixed cost.
- Bluetooth/RFCOMM: medium fixed cost.
- Internet relay transport: reserved higher cost once implemented.

`Prefer Bluetooth/LAN/Internet` gives the preferred reachable transport priority while still allowing fallback. `Only ...` policies remain strict.

Multi-hop selection is still **bounded mesh flooding**, not a global link-state/Dijkstra protocol. Each hop does use the adaptive local transport choice. Full path-cost advertisements and loss/stability/bandwidth metrics remain later work.

## Persistent delivery semantics

For locally-originated messages:

1. Encrypt once for the final recipient.
2. Save the encrypted protocol object in SQLite outbox.
3. Attempt direct or mesh delivery immediately.
4. Keep retrying with exponential backoff until a signed end-to-end ACK is received or the entry expires.
5. Delete the outbox entry only after that ACK.

For intermediate relays:

1. Verify the origin-signed relay envelope.
2. Try the final peer directly, then reachable mesh neighbors.
3. If no next path exists, persist the opaque relay envelope in the relay spool.
4. Retry when connectivity changes / on the periodic retry loop.
5. Remove local custody after successful forwarding. The origin's end-to-end outbox remains the ultimate reliability mechanism.

Current defaults are seven days for sender outbox entries, 24 hours for relay-spool custody, a maximum of 256 stored relay packets, and retry delays capped at 60 seconds.

## Cryptography v2 + mesh protocol v6

Message encryption remains crypto v2:

- Ed25519 long-term identity signatures.
- X25519 key agreement.
- Fresh ephemeral X25519 sender key per recipient/message.
- BLAKE2b keyed derivation.
- XChaCha20-Poly1305-IETF authenticated encryption.

The same encrypted envelope may be retransmitted while waiting for its ACK; retries do not re-encrypt the message or expose plaintext to relay nodes.

Protocol v6 keeps the crypto-v2 recipient envelopes and origin-signed relay metadata, retaining reply/edit semantics and adding encrypted `file` offers plus `file-chunk` payloads. Delete, group-update, edit, file offers and chunks all use the same persistent outbox/relay/ACK machinery. EChat 0.10 peers should run protocol v6 together.

## File-transfer pipeline

```text
source file
   |
   +-- SHA-256 + metadata offer --------------------> recipient
   |
   +-- 256 KiB chunks
          |
          +-- recipient-specific E2EE envelope
          +-- SQLite sender outbox / ACK / retry
          +-- direct transport or mesh relay
                                                     |
                                             .part file + chunk bitmap
                                                     |
                                            all chunks received
                                                     |
                                               verify SHA-256
                                                     |
                                             Downloads/EChat/file
```

The sender stores encrypted chunk envelopes in the persistent outbox, so already-queued transfers continue after restart without rereading the source file. The receiver stores a per-transfer chunk bitmap plus a partial file. Duplicate chunks are safe. Files are never automatically opened. The current limit is 64 MiB and chunk size is 256 KiB; these are prototype bounds rather than protocol promises.

### Security boundary

This is **not Signal Double Ratchet**. Compromise of a recipient's long-term X25519 private key can expose previously captured crypto-v2 envelopes. A future ratcheting session layer is required for forward secrecy and post-compromise security.

Private identity keys are still stored in the local SQLite database in this development build. Production should move them to OS-protected credential storage or an encrypted local vault.

## Build on Fedora

Without MsQuic the project still builds and uses LAN TCP fallback only.

```bash
sudo dnf install -y gcc-c++ cmake qt6-qtbase-devel qt6-qtconnectivity-devel libsodium-devel pkgconf-pkg-config openssl
cmake -S . -B build
cmake --build build -j
./build/EChat
```

For QUIC:

```bash
cmake -S . -B build \
  -DMSQUIC_INCLUDE_DIR=/path/to/msquic/include \
  -DMSQUIC_LIBRARY=/path/to/libmsquic.so
cmake --build build -j
```

Self-tests:

```bash
cmake -S . -B build-test -DECHAT_BUILD_TESTS=ON
cmake --build build-test -j
./build-test/EChatCryptoSelfTest
./build-test/EChatReliabilitySelfTest
```

## Build on Windows

Use Qt 6 for MSVC, CMake and Visual Studio Build Tools. The release workflow downloads the official MsQuic 2.6.1 Schannel package and uses vcpkg for libsodium. MinGW is not supported by the current Windows Bluetooth backend.

## Status

| Transport / subsystem | Status |
|---|---|
| Bluetooth Classic/RFCOMM | implemented |
| LAN QUIC | implemented |
| LAN TCP fallback | implemented |
| signed multi-hop relay | implemented |
| persistent sender outbox | implemented |
| relay store-and-forward | implemented |
| adaptive direct-link scoring | implemented |
| delete own messages for everyone | implemented in 0.5 |
| add members / rename existing groups | implemented in 0.5 |
| change local username | implemented in 0.5 |
| reply to messages | implemented in 0.9 |
| edit own messages | implemented in 0.9 |
| Light + Full shared-core desktop UIs | implemented in 0.7 |
| full global path-cost routing | planned |
| BLE/GATT discovery | planned |
| Internet relay QUIC/WSS | planned |
| resumable file transfer | planned |
| Double Ratchet/session crypto | planned |

Every push to `main` builds the Windows installer and Linux AppImage and publishes the prerelease when both jobs succeed.
