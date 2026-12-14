from __future__ import annotations

from dataclasses import dataclass
import hashlib
import json
import sqlite3
import threading
import time
from pathlib import Path


class QueueFull(RuntimeError):
    pass


ACTIVE_STATES = ("queued", "offered")
TERMINAL_STATES = ("custody_acked", "delivered_e2e", "expired", "dead_letter")


@dataclass(frozen=True, slots=True)
class SpoolItem:
    packet_id: bytes
    src: str
    dst: str
    payload: bytes
    created_at: int
    expires_at: int


@dataclass(frozen=True, slots=True)
class LifecycleItem:
    packet_id: bytes
    src: str
    dst: str
    payload_sha256: bytes
    state: str
    queued_at: int
    first_offered_at: int | None
    last_offered_at: int | None
    offer_count: int
    custody_acked_at: int | None
    delivered_e2e_at: int | None
    expired_at: int | None
    dead_lettered_at: int | None
    state_changed_at: int


@dataclass(frozen=True, slots=True)
class PeerInfo:
    peer_id: str
    wire_version: int
    capabilities: tuple[str, ...]
    last_seen: int


class RelayStore:
    def __init__(
        self,
        path: str | Path,
        *,
        ttl_seconds: int = 24 * 3600,
        lifecycle_retention_seconds: int = 7 * 24 * 3600,
        max_global_bytes: int = 512 * 1024 * 1024,
        max_peer_bytes: int = 128 * 1024 * 1024,
        max_global_items: int = 100_000,
        max_peer_items: int = 25_000,
        max_lifecycle_items: int = 250_000,
    ) -> None:
        self.path = str(path)
        self.ttl_seconds = int(ttl_seconds)
        self.lifecycle_retention_seconds = int(lifecycle_retention_seconds)
        self.max_global_bytes = int(max_global_bytes)
        self.max_peer_bytes = int(max_peer_bytes)
        self.max_global_items = int(max_global_items)
        self.max_peer_items = int(max_peer_items)
        self.max_lifecycle_items = int(max_lifecycle_items)
        if min(
            self.ttl_seconds,
            self.lifecycle_retention_seconds,
            self.max_global_bytes,
            self.max_peer_bytes,
            self.max_global_items,
            self.max_peer_items,
            self.max_lifecycle_items,
        ) <= 0:
            raise ValueError("relay limits must be positive")
        if self.max_lifecycle_items < self.max_global_items:
            raise ValueError("max_lifecycle_items cannot be smaller than max_global_items")
        self._lock = threading.RLock()
        self.expired_since_start = 0
        self._db = sqlite3.connect(self.path, check_same_thread=False)
        self._db.execute("PRAGMA journal_mode=WAL")
        self._db.execute("PRAGMA synchronous=NORMAL")
        self._init_schema()

    @staticmethod
    def _digest(payload: bytes) -> bytes:
        return hashlib.sha256(payload).digest()

    def _init_schema(self) -> None:
        with self._db:
            self._db.executescript(
                """
                CREATE TABLE IF NOT EXISTS spool(
                    packet_id BLOB PRIMARY KEY,
                    src TEXT NOT NULL,
                    dst TEXT NOT NULL,
                    payload BLOB NOT NULL,
                    size INTEGER NOT NULL,
                    created_at INTEGER NOT NULL,
                    expires_at INTEGER NOT NULL
                );
                CREATE INDEX IF NOT EXISTS idx_spool_dst_created ON spool(dst, created_at);
                CREATE INDEX IF NOT EXISTS idx_spool_expires ON spool(expires_at);

                CREATE TABLE IF NOT EXISTS packet_lifecycle(
                    packet_id BLOB PRIMARY KEY,
                    src TEXT NOT NULL,
                    dst TEXT NOT NULL,
                    payload_sha256 BLOB NOT NULL,
                    state TEXT NOT NULL,
                    queued_at INTEGER NOT NULL,
                    first_offered_at INTEGER,
                    last_offered_at INTEGER,
                    offer_count INTEGER NOT NULL DEFAULT 0,
                    custody_acked_at INTEGER,
                    delivered_e2e_at INTEGER,
                    expired_at INTEGER,
                    dead_lettered_at INTEGER,
                    state_changed_at INTEGER NOT NULL
                );
                CREATE INDEX IF NOT EXISTS idx_lifecycle_state_changed
                    ON packet_lifecycle(state, state_changed_at);
                CREATE INDEX IF NOT EXISTS idx_lifecycle_src_state
                    ON packet_lifecycle(src, state);

                CREATE TABLE IF NOT EXISTS peer_caps(
                    peer_id TEXT PRIMARY KEY,
                    wire_version INTEGER NOT NULL,
                    capabilities_json TEXT NOT NULL,
                    last_seen INTEGER NOT NULL
                );
                """
            )
            # DEV6 -> DEV7 migration: preserve existing queued custody objects.
            rows = self._db.execute(
                """
                SELECT s.packet_id,s.src,s.dst,s.payload,s.created_at
                FROM spool AS s
                LEFT JOIN packet_lifecycle AS l ON l.packet_id=s.packet_id
                WHERE l.packet_id IS NULL
                """
            ).fetchall()
            for packet_id, src, dst, payload, created_at in rows:
                self._db.execute(
                    """
                    INSERT INTO packet_lifecycle(
                        packet_id,src,dst,payload_sha256,state,queued_at,state_changed_at
                    ) VALUES(?,?,?,?,?,?,?)
                    """,
                    (packet_id, src, dst, self._digest(bytes(payload)), "queued", int(created_at), int(created_at)),
                )

    def close(self) -> None:
        with self._lock:
            self._db.close()

    def _prune_lifecycle_locked(self, now: int) -> int:
        cutoff = now - self.lifecycle_retention_seconds
        placeholders = ",".join("?" for _ in TERMINAL_STATES)
        cur = self._db.execute(
            f"DELETE FROM packet_lifecycle WHERE state IN ({placeholders}) AND state_changed_at <= ?",
            (*TERMINAL_STATES, cutoff),
        )
        removed = int(cur.rowcount)
        row = self._db.execute("SELECT COUNT(*) FROM packet_lifecycle").fetchone()
        excess = max(0, int(row[0]) - self.max_lifecycle_items)
        if excess:
            # Never evict active custody state. Under extreme churn only the
            # oldest terminal tombstones/history entries are discarded.
            ids = self._db.execute(
                f"""
                SELECT packet_id FROM packet_lifecycle
                WHERE state IN ({placeholders})
                ORDER BY state_changed_at, rowid LIMIT ?
                """,
                (*TERMINAL_STATES, excess),
            ).fetchall()
            if ids:
                self._db.executemany("DELETE FROM packet_lifecycle WHERE packet_id=?", ids)
                removed += len(ids)
        return removed

    def purge_expired(self, *, now: int | None = None) -> int:
        now = int(time.time()) if now is None else int(now)
        with self._lock, self._db:
            expired_ids = [
                bytes(row[0])
                for row in self._db.execute("SELECT packet_id FROM spool WHERE expires_at <= ?", (now,)).fetchall()
            ]
            if expired_ids:
                self._db.executemany(
                    """
                    UPDATE packet_lifecycle
                    SET state='expired', expired_at=COALESCE(expired_at, ?), state_changed_at=?
                    WHERE packet_id=? AND state IN ('queued','offered')
                    """,
                    [(now, now, packet_id) for packet_id in expired_ids],
                )
                self._db.executemany("DELETE FROM spool WHERE packet_id=?", [(packet_id,) for packet_id in expired_ids])
            self._prune_lifecycle_locked(now)
            self.expired_since_start += len(expired_ids)
            return len(expired_ids)

    def _count(self, dst: str | None = None) -> int:
        if dst is None:
            row = self._db.execute("SELECT COUNT(*) FROM spool").fetchone()
        else:
            row = self._db.execute("SELECT COUNT(*) FROM spool WHERE dst = ?", (dst,)).fetchone()
        return int(row[0])

    def _usage(self, dst: str | None = None) -> int:
        if dst is None:
            row = self._db.execute("SELECT COALESCE(SUM(size), 0) FROM spool").fetchone()
        else:
            row = self._db.execute("SELECT COALESCE(SUM(size), 0) FROM spool WHERE dst = ?", (dst,)).fetchone()
        return int(row[0])

    def enqueue(self, packet_id: bytes, src: str, dst: str, payload: bytes, *, now: int | None = None) -> bool:
        if len(packet_id) != 16:
            raise ValueError("packet_id must be 16 bytes")
        now = int(time.time()) if now is None else int(now)
        payload = bytes(payload)
        expires = now + self.ttl_seconds
        digest = self._digest(payload)
        with self._lock, self._db:
            self.purge_expired(now=now)
            lifecycle = self._db.execute(
                "SELECT src,dst,payload_sha256 FROM packet_lifecycle WHERE packet_id=?", (packet_id,)
            ).fetchone()
            if lifecycle is not None:
                # The lifecycle row is a bounded persistent idempotency tombstone.
                # It intentionally survives removal from the active spool.
                return False
            size = len(payload)
            if self._count() + 1 > self.max_global_items:
                raise QueueFull("global relay spool item quota exceeded")
            if self._count(dst) + 1 > self.max_peer_items:
                raise QueueFull("destination relay spool item quota exceeded")
            if self._usage() + size > self.max_global_bytes:
                raise QueueFull("global relay spool quota exceeded")
            if self._usage(dst) + size > self.max_peer_bytes:
                raise QueueFull("destination relay spool quota exceeded")
            self._db.execute(
                "INSERT INTO spool(packet_id,src,dst,payload,size,created_at,expires_at) VALUES(?,?,?,?,?,?,?)",
                (packet_id, src, dst, payload, size, now, expires),
            )
            self._db.execute(
                """
                INSERT INTO packet_lifecycle(
                    packet_id,src,dst,payload_sha256,state,queued_at,state_changed_at
                ) VALUES(?,?,?,?,?,?,?)
                """,
                (packet_id, src, dst, digest, "queued", now, now),
            )
            return True

    def lifecycle_matches(self, packet_id: bytes, src: str, dst: str, payload: bytes) -> bool:
        digest = self._digest(bytes(payload))
        with self._lock:
            row = self._db.execute(
                "SELECT src,dst,payload_sha256 FROM packet_lifecycle WHERE packet_id=?", (packet_id,)
            ).fetchone()
        return bool(row and row[0] == src and row[1] == dst and bytes(row[2]) == digest)

    def get_item(self, packet_id: bytes, *, now: int | None = None) -> SpoolItem | None:
        now = int(time.time()) if now is None else int(now)
        with self._lock, self._db:
            self.purge_expired(now=now)
            row = self._db.execute(
                "SELECT packet_id,src,dst,payload,created_at,expires_at FROM spool WHERE packet_id=?",
                (packet_id,),
            ).fetchone()
        if row is None:
            return None
        return SpoolItem(bytes(row[0]), row[1], row[2], bytes(row[3]), int(row[4]), int(row[5]))

    def get_lifecycle(self, packet_id: bytes) -> LifecycleItem | None:
        with self._lock:
            row = self._db.execute(
                """
                SELECT packet_id,src,dst,payload_sha256,state,queued_at,
                       first_offered_at,last_offered_at,offer_count,custody_acked_at,
                       delivered_e2e_at,expired_at,dead_lettered_at,state_changed_at
                FROM packet_lifecycle WHERE packet_id=?
                """,
                (packet_id,),
            ).fetchone()
        if row is None:
            return None
        return LifecycleItem(
            packet_id=bytes(row[0]), src=row[1], dst=row[2], payload_sha256=bytes(row[3]), state=row[4],
            queued_at=int(row[5]), first_offered_at=None if row[6] is None else int(row[6]),
            last_offered_at=None if row[7] is None else int(row[7]), offer_count=int(row[8]),
            custody_acked_at=None if row[9] is None else int(row[9]),
            delivered_e2e_at=None if row[10] is None else int(row[10]),
            expired_at=None if row[11] is None else int(row[11]),
            dead_lettered_at=None if row[12] is None else int(row[12]), state_changed_at=int(row[13]),
        )

    def pending_for(self, dst: str, *, limit: int = 128, now: int | None = None) -> list[SpoolItem]:
        now = int(time.time()) if now is None else int(now)
        with self._lock, self._db:
            self.purge_expired(now=now)
            rows = self._db.execute(
                "SELECT packet_id,src,dst,payload,created_at,expires_at FROM spool WHERE dst=? ORDER BY created_at, rowid LIMIT ?",
                (dst, int(limit)),
            ).fetchall()
        return [SpoolItem(bytes(r[0]), r[1], r[2], bytes(r[3]), int(r[4]), int(r[5])) for r in rows]

    def mark_offered(self, packet_id: bytes, recipient: str, *, now: int | None = None) -> bool:
        now = int(time.time()) if now is None else int(now)
        with self._lock, self._db:
            cur = self._db.execute(
                """
                UPDATE packet_lifecycle
                SET state='offered',
                    first_offered_at=COALESCE(first_offered_at, ?),
                    last_offered_at=?,
                    offer_count=offer_count+1,
                    state_changed_at=?
                WHERE packet_id=? AND dst=? AND state IN ('queued','offered')
                """,
                (now, now, now, packet_id, recipient),
            )
            return bool(cur.rowcount)

    def ack(self, packet_id: bytes, recipient: str, *, now: int | None = None) -> bool:
        now = int(time.time()) if now is None else int(now)
        with self._lock, self._db:
            row = self._db.execute(
                "SELECT state,dst FROM packet_lifecycle WHERE packet_id=?", (packet_id,)
            ).fetchone()
            if row is None or row[1] != recipient:
                return False
            state = row[0]
            if state in ("queued", "offered"):
                self._db.execute(
                    """
                    UPDATE packet_lifecycle
                    SET state='custody_acked', custody_acked_at=COALESCE(custody_acked_at, ?), state_changed_at=?
                    WHERE packet_id=? AND dst=? AND state IN ('queued','offered')
                    """,
                    (now, now, packet_id, recipient),
                )
                self._db.execute("DELETE FROM spool WHERE packet_id=? AND dst=?", (packet_id, recipient))
                self._prune_lifecycle_locked(now)
                return True
            # Repeated ACKs are idempotent: no state regression and no error.
            return False

    def report_e2e_delivered(self, packet_id: bytes, source: str, *, now: int | None = None) -> bool:
        now = int(time.time()) if now is None else int(now)
        with self._lock, self._db:
            row = self._db.execute(
                "SELECT state,src FROM packet_lifecycle WHERE packet_id=?", (packet_id,)
            ).fetchone()
            if row is None or row[1] != source:
                return False
            if row[0] == "delivered_e2e":
                return True
            if row[0] not in ("queued", "offered", "custody_acked"):
                return False
            self._db.execute(
                """
                UPDATE packet_lifecycle
                SET state='delivered_e2e', delivered_e2e_at=COALESCE(delivered_e2e_at, ?), state_changed_at=?
                WHERE packet_id=? AND src=? AND state IN ('queued','offered','custody_acked')
                """,
                (now, now, packet_id, source),
            )
            # A verified final-recipient ACK reported by the source supersedes
            # relay custody; retaining the opaque payload is unnecessary.
            self._db.execute("DELETE FROM spool WHERE packet_id=?", (packet_id,))
            self._prune_lifecycle_locked(now)
            return True

    def dead_letter(self, packet_id: bytes, *, now: int | None = None) -> bool:
        """Move an active custody object to a terminal quarantine state.

        This is intentionally a store/admin primitive only in DEV7. No remote peer
        can dead-letter arbitrary traffic through the WebSocket protocol.
        """
        now = int(time.time()) if now is None else int(now)
        with self._lock, self._db:
            cur = self._db.execute(
                """
                UPDATE packet_lifecycle
                SET state='dead_letter', dead_lettered_at=COALESCE(dead_lettered_at, ?), state_changed_at=?
                WHERE packet_id=? AND state IN ('queued','offered')
                """,
                (now, now, packet_id),
            )
            if cur.rowcount:
                self._db.execute("DELETE FROM spool WHERE packet_id=?", (packet_id,))
                self._prune_lifecycle_locked(now)
                return True
            return False

    def spool_stats(self) -> tuple[int, int]:
        with self._lock:
            row = self._db.execute("SELECT COUNT(*), COALESCE(SUM(size),0) FROM spool").fetchone()
            return int(row[0]), int(row[1])

    def check_readable(self) -> None:
        """Lightweight read probe, not an integrity check or write guarantee."""
        with self._lock:
            self._db.execute("SELECT 1 FROM spool LIMIT 1").fetchone()

    def operational_snapshot(self, *, now: int | None = None) -> dict[str, int]:
        """Aggregate stored custody rows, including rows not yet purged."""
        now = int(time.time()) if now is None else int(now)
        with self._lock:
            count, size, oldest = self._db.execute(
                "SELECT COUNT(*), COALESCE(SUM(size),0), MIN(created_at) FROM spool"
            ).fetchone()
            peers, max_items, max_bytes = self._db.execute(
                "SELECT COUNT(*), COALESCE(MAX(items),0), COALESCE(MAX(bytes),0) "
                "FROM (SELECT COUNT(*) AS items, SUM(size) AS bytes FROM spool GROUP BY dst)"
            ).fetchone()
            return {"spool_items": int(count), "spool_bytes": int(size),
                    "oldest_spool_age_seconds": max(0, now - int(oldest)) if oldest is not None else 0,
                    "spool_destinations": int(peers), "max_destination_items": int(max_items),
                    "max_destination_bytes": int(max_bytes)}

    def update_peer(self, peer_id: str, wire_version: int, capabilities: list[str] | tuple[str, ...], *, now: int | None = None) -> None:
        now = int(time.time()) if now is None else int(now)
        caps = sorted(set(str(c) for c in capabilities))
        encoded = json.dumps(caps, separators=(",", ":"))
        with self._lock, self._db:
            self._db.execute(
                """
                INSERT INTO peer_caps(peer_id,wire_version,capabilities_json,last_seen)
                VALUES(?,?,?,?)
                ON CONFLICT(peer_id) DO UPDATE SET
                  wire_version=excluded.wire_version,
                  capabilities_json=excluded.capabilities_json,
                  last_seen=excluded.last_seen
                """,
                (peer_id, int(wire_version), encoded, now),
            )

    def get_peer(self, peer_id: str, *, max_age_seconds: int, now: int | None = None) -> PeerInfo | None:
        now = int(time.time()) if now is None else int(now)
        with self._lock:
            row = self._db.execute(
                "SELECT wire_version,capabilities_json,last_seen FROM peer_caps WHERE peer_id=?",
                (peer_id,),
            ).fetchone()
        if not row:
            return None
        last_seen = int(row[2])
        if last_seen < now - int(max_age_seconds):
            return None
        caps = tuple(json.loads(row[1]))
        return PeerInfo(peer_id, int(row[0]), caps, last_seen)
