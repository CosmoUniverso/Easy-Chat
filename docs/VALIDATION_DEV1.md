# Validation report — cumulative 0.12.0-dev1

- Original client archive ZIP CRC check: PASS (43 files).
- Static verification: 5/5 tests PASS (`python tests/verify_modular.py`), including SHA-256 comparison of 14 critical baseline files (protocol, crypto, storage, transport manager/Internet stub, original C++ test sources).
- Catalogs: 203 EChat entries + 8 settings strings per English, Spanish and Simplified Chinese catalog; Italian has 8 settings translations and original Italian source fallback. Placeholder parity and translated call-site coverage checked. The 165 original Chinese translation values were compared against the fetched upstream values (UTF-16 length and FNV-1a checksum matched). Not a native-speaker or GUI review.
- CMake configuration: BLOCKED, Qt 6.8 development package absent in the environment. No claim of successful C++ compilation or desktop runtime test.
- Relay DEV9: 55/55 Python tests PASS on extracted original relay archive. Relay source included unchanged. The Internet client adapter remains a stub: no network interoperability claim.
- Windows and Fedora hardware/GUI tests: NOT RUN.
- GitHub remote: not modified in this iteration. Workflow manual-only, no publication.
