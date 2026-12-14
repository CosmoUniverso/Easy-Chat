# DEV4.5 — GUI crash isolation and scrolling

Field observation: DEV4.4 Windows crash on single send/receive, Linux reported operational; scroll jumps above latest message on Windows. Windows Event 1000/1001 records Qt6Widgets.dll 6.8.3, exception 0xc0000005, offsets 0x3f02a0 and 0x30e824. These do not identify the call stack or prove a Qt library bug. Outcome of QUIC/notification diagnostic switches was not explicitly recorded separately.

Scope: no changes to transport, retry, SQLite, protocol, crypto, plugins, Qt versions or deployment workflow. Defer GUI history updates to the event loop; avoid identical HTML replacements, keep manual scrolling and follow bottom after layout settles. Defer selection and composer-triggered refreshes. Existing core burst test did not instantiate widgets; new GuiDelivery test uses actual Light/Full windows, an in-memory transport, SQLite and real crypto. Offscreen tests cannot reproduce every native Windows paint/notification issue; field test remains mandatory.

If crash persists, record Windows exception and local call stack/minidump (private; can contain sensitive data). Do not merge. No claim that root cause is fixed until reproduction succeeds.

Local checks passed: static 6, SQLite 5, relay vectors 1, standalone C++ PluginRuntime and RelayWire, relay Python 55. Qt SDK unavailable in editing container; full Qt compile and GuiDelivery not run here.
