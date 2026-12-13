# DEV4.3 Bluetooth regression isolation

After DEV4.2 deployment user reports Bluetooth no longer works. Exact failure and route not captured. Restore both BluetoothTransport files byte-for-byte from DEV4.1; remove policy-triggered reconnection and helper. Keep composer fix and test unchanged. No protocol, database, translation, relay or crypto changes. This is a rollback candidate, not a proven hardware fix.

Test: close both applications fully, start same version on both, pair in OS if necessary, manually connect from one side only, select BluetoothOnly and disable LAN if practical. Verify unique messages in both directions. Capture Qt Bluetooth diagnostics if failure persists.
