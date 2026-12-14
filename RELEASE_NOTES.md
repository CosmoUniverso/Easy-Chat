## EChat v0.12.0-beta.1

A cumulative public beta for Windows and Linux, based on the DEV4.7 candidate. This is the new maintenance baseline, not a stable release.

### What's new since v0.7.0

- Automatic Bluetooth service discovery for paired devices, signed Bluetooth connection hints over LAN, adaptive routing and reconnect support.
- Replies, message editing, pinned chats, persistent drafts and unread counters.
- Encrypted file and image sharing up to 64 MiB, resumable chunks, integrity checks, previews and transfer management.
- Desktop notifications, tray controls and shared Light / Full / Stealth interfaces.
- Optional encrypted read receipts, distinct from delivery ACKs.
- Persistent queue recovery on reconnect, composer repeat protection, stable chat lists and improved GUI scrolling.
- Italian, English, Spanish and Simplified Chinese; theme and language packages and controlled event-counter extensions.
- Qt 6.12.1 on Linux fixes the Bluetooth profile collision observed with older Qt; Windows remains on Qt 6.8.3.

### Downloads

- Windows: `EChat-Windows-x64-Setup.exe`
- Linux: `EChat-Linux-x86_64.AppImage`
- `SHA256SUMS.txt`: checksums of the published binaries.

Close the previous application and back up your profile before updating. Initial OS Bluetooth pairing may still be necessary.

### Qualification and known limitations

The DEV4.7 candidate passed 10/10 CTests on each platform in [CI #19](https://github.com/CosmoUniverso/Easy-Chat/actions/runs/49172347666). The maintainer confirmed automatic Bluetooth discovery in field testing. The release packaging is gated on a successful new CI run. Full field validation of every new feature remains incomplete.

Linux QUIC is included as an experimental opt-in (TCP remains the default); Linux native notifications have not been field-verified for this candidate. Internet relay integration and automatic updates are not available. This beta is not independently security-audited and does not provide full forward secrecy; identity keys remain stored locally in SQLite.

See [README](https://github.com/CosmoUniverso/Easy-Chat/blob/v0.12.0-beta.1/README.md) and [CHANGELOG](https://github.com/CosmoUniverso/Easy-Chat/blob/v0.12.0-beta.1/CHANGELOG.md).

Thanks to [@daaixx114514](https://github.com/daaixx114514) for the original Simplified Chinese localization ([PR #1](https://github.com/CosmoUniverso/Easy-Chat/pull/1)), and to everyone who tests or contributes to EChat.
