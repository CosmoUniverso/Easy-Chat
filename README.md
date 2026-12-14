# EChat — Easy Chat

**Connect without the Internet.**

EChat is an offline-first, peer-to-peer desktop messenger for Windows and Linux. Chat, share files and stay connected over Bluetooth or a local network without a central messaging server.

[![Windows x64](https://img.shields.io/badge/Download-Windows-0078D4?style=for-the-badge)](https://github.com/CosmoUniverso/Easy-Chat/releases/download/v0.12.0-beta.1/EChat-Windows-x64-Setup.exe)
[![Linux x86_64](https://img.shields.io/badge/Download-Linux-FCC624?style=for-the-badge&logo=linux&logoColor=black)](https://github.com/CosmoUniverso/Easy-Chat/releases/download/v0.12.0-beta.1/EChat-Linux-x86_64.AppImage)

[All releases](https://github.com/CosmoUniverso/Easy-Chat/releases) · [Report a bug](https://github.com/CosmoUniverso/Easy-Chat/issues) · [Changelog](CHANGELOG.md)

> **v0.12.0-beta.1 — Public beta.** Under active maintenance. Back up your local profile before updating. This is a prerelease, not a production security guarantee.

## Features

| Category | Features |
| --- | --- |
| Connectivity | Bluetooth Classic/RFCOMM, LAN/Wi-Fi, TCP, automatic discovery and routing, paired Bluetooth peer reconnection |
| Messaging | Private chats, groups, replies, editing, delete for everyone, pinned chats, persistent drafts, unread counters |
| Delivery | Persistent encrypted outbox, automatic retry on reconnection, signed delivery ACKs, optional read receipts |
| Files | Encrypted attachments up to 64 MiB, resumable 256 KiB chunks, SHA-256 verification, progress indicators |
| Desktop | Light, Full and Stealth interfaces; desktop notifications; system tray; Full drag and drop and image previews |
| Customization | Italian, English, Spanish and Simplified Chinese; language and theme packages; permission-controlled declarative event counters |
| Privacy | Recipient-specific end-to-end encryption; local identity and history; optional read receipts; no central server required for local communication |

## Install

### Windows (x64)

Download and run the installer. To update an existing installation, close EChat including its tray process, then run the new installer using the same installation folder. Back up your profile first. No separate installation is required for Light and Full.

### Linux (x86_64)

Download and extract the AppImage if necessary, then run:

```bash
chmod +x EChat-Linux-x86_64.AppImage
./EChat-Linux-x86_64.AppImage
```

If FUSE is unavailable, try `./EChat-Linux-x86_64.AppImage --appimage-extract-and-run`.

## Getting started

1. Start EChat on both computers and choose your local usernames.
2. Use the same LAN/Wi-Fi network, or enable Bluetooth and pair the computers in their operating systems if needed.
3. Open **Devices and connections** to find a peer, then open a chat.
4. Use **Auto** for adaptive routing, or select an explicit Bluetooth/LAN policy.

Automatic Bluetooth discovery searches for EChat services on paired devices. Initial pairing or discoverability may still require manual action. LAN connectivity does not require Internet access.

| Interface | Purpose |
| --- | --- |
| **Light** | Compact everyday messaging |
| **Full** | Richer chat workspace with image previews and transfer management |
| **Stealth** | Small always-on-top chat preview and composer |

Light and Full share the same identity, database and transport manager. Switch from the UI or launch with `--light` / `--full`.

### Delivery indicators

- `…` — queued
- `✓` — sent, awaiting delivery confirmation
- `✓✓` — delivered
- Blue double check — read receipt received (for text messages; optional)

Read receipts require the selected conversation to be in the foreground and rendered at the bottom. In groups, all recipients must confirm before the indicator turns blue.

## Network and security

EChat supports direct peer connections and bounded multi-hop local relaying. Intermediate peers can store and forward encrypted envelopes without decrypting their contents. Pending messages remain in the persistent outbox until a valid final ACK or expiry.

```text
Bluetooth-only peer <── RFCOMM ──> Bridge peer <── LAN ──> LAN-only peer
```

| Transport | Port / protocol |
| --- | --- |
| Bluetooth | RFCOMM |
| LAN discovery | UDP 45455 |
| LAN data | TCP 45456 |
| QUIC | UDP 45454 |

Identity signatures use Ed25519; recipient encryption uses X25519, BLAKE2b and XChaCha20-Poly1305. The client uses trust on first use (TOFU); verify fingerprints independently when authenticity matters.

**Security limitations:** this beta has not undergone an independent security audit. It does not implement a Double Ratchet or provide full forward secrecy; local private keys are stored in SQLite. End-to-end encryption does not protect a compromised endpoint.

## Beta status and limitations

- Windows and Linux builds passed all 10 CTest checks on [DEV4.7 CI #19](https://github.com/CosmoUniverso/Easy-Chat/actions/runs/49172347666). The maintainer confirmed automatic Bluetooth discovery and local communication in field testing.
- Linux QUIC is included but opt-in and not yet field-qualified. TCP is the Linux default. Windows retains its existing QUIC default. Disable QUIC if instability occurs.
- Linux D-Bus notifications are implemented but not yet field-verified for this candidate; native click-to-open is not implemented.
- Read receipts, queue recovery and UI changes have automated coverage; full hardware validation remains incomplete.
- Internet messaging is not yet available in the desktop client. The separate relay server is development infrastructure, not an active client feature.
- Executable third-party plugins and automatic application updates are not supported yet.

## Build from source

See [architecture](docs/ARCHITECTURE.md), [beta technical notes](docs/FIELD_DEV4_7.md), and the [CI build workflow](.github/workflows/release.yml).

On Fedora, a native TCP/Bluetooth build can be created with:

```bash
sudo dnf install gcc-c++ cmake qt6-qtbase-devel qt6-qtconnectivity-devel libsodium-devel pkgconf-pkg-config openssl
cmake -S . -B build -DECHAT_BUILD_TESTS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/EChat
```

For Windows, use Qt for MSVC, CMake and Visual Studio Build Tools; the workflow documents MsQuic and libsodium dependencies.

## Roadmap

- Configurable Internet relay and authenticated client integration.
- Automatic update checks.
- SQLite performance and reliability improvements.
- Additional controlled extensions, security hardening and broader platform testing.

See [CHANGELOG.md](CHANGELOG.md) for the complete development history.

## Contributing

Bug reports, translations, test results and suggestions are welcome through [Issues](https://github.com/CosmoUniverso/Easy-Chat/issues) and pull requests.

Special thanks to [@daaixx114514](https://github.com/daaixx114514) for the original Simplified Chinese localization ([PR #1](https://github.com/CosmoUniverso/Easy-Chat/pull/1)).
