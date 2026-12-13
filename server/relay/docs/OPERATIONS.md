# DEV9 operations

The existing `/healthz` response is unchanged for backward compatibility. Query the relay directly over loopback, not the public WSS proxy:

```sh
curl -fsS http://127.0.0.1:8765/healthz
curl -fsS http://127.0.0.1:8765/readyz
curl -fsS http://127.0.0.1:8765/metrics
```

`/readyz` returns 200 only when the SQLite spool table is readable, the credentials file reload/check succeeds and the maintenance task is alive with no outstanding observed SQLite error. Otherwise it returns 503 with boolean checks. This is a lightweight read probe, not a database integrity, disk capacity, writeability or end-to-end delivery guarantee. `/metrics` returns aggregate Prometheus-style text without peer, credential, packet or payload labels; if the database snapshot fails it returns 503. All new endpoints enforce loopback at the direct transport layer and ignore forwarded headers. A reverse proxy on loopback bypasses that distinction; never expose these routes via a public proxy. The original `/healthz` has no new access restriction; keep the relay bound to loopback (default) and the existing proxy access control intact. Operators on the host can read the metrics; there is no authentication layer on these endpoints.

## Gauges and counters

- `spool_items`, `spool_bytes`, `oldest_spool_age_seconds`: stored custody rows, including expired rows not yet purged. Empty spool age is zero.
- `spool_destinations`, `max_destination_items`, `max_destination_bytes`: anonymous aggregate destination pressure; the maxima can refer to different recipients. No per-peer labelled metrics in this release to avoid publishing metadata and unbounded time series.
- `sessions`, `negotiated_sessions`, `pending_auth`, `maintenance_ok`, `uptime_seconds`: runtime state.
- `_total` counters: authentication audit outcomes, rate-limit closures, newly queued packets, valid duplicate retries, SEND rejection responses, quota rejections, custody ACK transitions, individual socket delivery offers, purged expired packets, maintenance SQLite errors. They are process-local and reset at restart; they are not a persistent accounting ledger. Expiry is counted when purged, not exactly at the TTL boundary. Delivery offers do not prove receipt. Custody ACKs do not prove final E2E delivery.
- Maintenance retries on SQLite errors every 60 seconds; readiness remains false after a maintenance failure until a successful pass. Database snapshots scan bounded spool data; start with a 30–60 second scrape interval. Benchmark on production-sized stores before increasing frequency.

## Boundaries

No changes to wire/auth protocol versions, cryptographic algorithms, database schema or relay/client delivery semantics. No external monitoring dependency. The next step is client adapter interoperability and real Fedora deployment tests. No production Nginx/systemd or hardware deployment was executed in the development sandbox.
