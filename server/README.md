# Internet relay companion

`relay/` is the separately versioned EChat Relay 0.1.0.dev9 source. Start with its README and OPERATIONS documentation. The desktop `RelayTransport` intentionally reports unavailable; bundling the server does not establish client/server interoperability. No change to custody ACK vs end-to-end ACK semantics. DEV10 must implement an authenticated WSS adapter and run integration tests.
