import os
import sqlite3
from pathlib import Path
import tempfile
import unittest

from relay.store import QueueFull, RelayStore


class StoreTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.store = RelayStore(Path(self.tmp.name) / "relay.db", ttl_seconds=10, max_global_bytes=64, max_peer_bytes=48)

    def tearDown(self):
        self.store.close()
        self.tmp.cleanup()

    def test_enqueue_duplicate_ack(self):
        pid = os.urandom(16)
        self.assertTrue(self.store.enqueue(pid, "A", "B", b"abc", now=100))
        self.assertFalse(self.store.enqueue(pid, "A", "B", b"abc", now=101))
        rows = self.store.pending_for("B", now=102)
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0].payload, b"abc")
        self.assertFalse(self.store.ack(pid, "A"))
        self.assertTrue(self.store.ack(pid, "B"))
        self.assertEqual(self.store.pending_for("B", now=103), [])

    def test_expiry(self):
        pid = os.urandom(16)
        self.store.enqueue(pid, "A", "B", b"abc", now=100)
        self.assertEqual(self.store.pending_for("B", now=111), [])

    def test_quota(self):
        self.store.enqueue(os.urandom(16), "A", "B", b"x" * 40, now=100)
        with self.assertRaises(QueueFull):
            self.store.enqueue(os.urandom(16), "A", "B", b"x" * 16, now=101)

    def test_item_quota_blocks_tiny_row_exhaustion(self):
        self.store.close()
        self.store = RelayStore(
            Path(self.tmp.name) / "relay-items.db",
            ttl_seconds=10, max_global_bytes=1024, max_peer_bytes=1024,
            max_global_items=3, max_peer_items=2,
        )
        self.store.enqueue(os.urandom(16), "A", "B", b"", now=100)
        self.store.enqueue(os.urandom(16), "A", "B", b"", now=100)
        with self.assertRaises(QueueFull):
            self.store.enqueue(os.urandom(16), "A", "B", b"", now=100)
        # Another destination still has room until the global item cap is reached.
        self.store.enqueue(os.urandom(16), "A", "C", b"", now=100)
        with self.assertRaises(QueueFull):
            self.store.enqueue(os.urandom(16), "A", "C", b"", now=100)

    def test_capability_ttl(self):
        self.store.update_peer("B", 6, ["internet-relay", "file"], now=100)
        info = self.store.get_peer("B", max_age_seconds=50, now=149)
        self.assertIsNotNone(info)
        self.assertEqual(info.wire_version, 6)
        self.assertIn("internet-relay", info.capabilities)
        self.assertIsNone(self.store.get_peer("B", max_age_seconds=50, now=151))

    def test_lifecycle_transitions_are_persistent_and_idempotent(self):
        pid = os.urandom(16)
        self.assertTrue(self.store.enqueue(pid, "A", "B", b"cipher", now=100))
        life = self.store.get_lifecycle(pid)
        self.assertEqual(life.state, "queued")
        self.assertEqual(life.queued_at, 100)

        self.assertTrue(self.store.mark_offered(pid, "B", now=101))
        self.assertTrue(self.store.mark_offered(pid, "B", now=102))
        life = self.store.get_lifecycle(pid)
        self.assertEqual(life.state, "offered")
        self.assertEqual(life.first_offered_at, 101)
        self.assertEqual(life.last_offered_at, 102)
        self.assertEqual(life.offer_count, 2)

        self.assertTrue(self.store.ack(pid, "B", now=103))
        self.assertFalse(self.store.ack(pid, "B", now=104))
        life = self.store.get_lifecycle(pid)
        self.assertEqual(life.state, "custody_acked")
        self.assertEqual(life.custody_acked_at, 103)
        self.assertEqual(life.state_changed_at, 103)
        self.assertEqual(self.store.pending_for("B", now=104), [])

        self.assertFalse(self.store.report_e2e_delivered(pid, "B", now=105))
        self.assertTrue(self.store.report_e2e_delivered(pid, "A", now=106))
        self.assertTrue(self.store.report_e2e_delivered(pid, "A", now=107))
        life = self.store.get_lifecycle(pid)
        self.assertEqual(life.state, "delivered_e2e")
        self.assertEqual(life.delivered_e2e_at, 106)
        self.assertEqual(life.state_changed_at, 106)

    def test_crash_after_offer_before_ack_replays_after_restart(self):
        path = Path(self.tmp.name) / "offered-restart.db"
        pid = os.urandom(16)
        first = RelayStore(path, ttl_seconds=1000, max_global_bytes=64, max_peer_bytes=48)
        self.assertTrue(first.enqueue(pid, "A", "B", b"replay-me", now=100))
        self.assertTrue(first.mark_offered(pid, "B", now=101))
        first.close()

        second = RelayStore(path, ttl_seconds=1000, max_global_bytes=64, max_peer_bytes=48)
        try:
            pending = second.pending_for("B", now=102)
            self.assertEqual([item.packet_id for item in pending], [pid])
            self.assertEqual(second.get_lifecycle(pid).state, "offered")
            self.assertTrue(second.ack(pid, "B", now=103))
            self.assertEqual(second.get_lifecycle(pid).state, "custody_acked")
        finally:
            second.close()

    def test_terminal_tombstone_blocks_packet_id_reuse_after_restart(self):
        path = Path(self.tmp.name) / "restart.db"
        first = RelayStore(path, ttl_seconds=10, max_global_bytes=64, max_peer_bytes=48)
        pid = os.urandom(16)
        self.assertTrue(first.enqueue(pid, "A", "B", b"stable", now=100))
        self.assertTrue(first.ack(pid, "B", now=101))
        first.close()

        second = RelayStore(path, ttl_seconds=10, max_global_bytes=64, max_peer_bytes=48)
        try:
            life = second.get_lifecycle(pid)
            self.assertEqual(life.state, "custody_acked")
            self.assertFalse(second.enqueue(pid, "A", "B", b"stable", now=102))
            self.assertTrue(second.lifecycle_matches(pid, "A", "B", b"stable"))
            self.assertFalse(second.lifecycle_matches(pid, "A", "B", b"mutated"))
        finally:
            second.close()

    def test_expiry_is_a_terminal_lifecycle_transition(self):
        pid = os.urandom(16)
        self.store.enqueue(pid, "A", "B", b"abc", now=100)
        self.assertEqual(self.store.purge_expired(now=111), 1)
        life = self.store.get_lifecycle(pid)
        self.assertEqual(life.state, "expired")
        self.assertEqual(life.expired_at, 111)
        self.assertFalse(self.store.enqueue(pid, "A", "B", b"abc", now=112))

    def test_dead_letter_is_terminal_and_removes_active_spool(self):
        pid = os.urandom(16)
        self.store.enqueue(pid, "A", "B", b"abc", now=100)
        self.assertTrue(self.store.dead_letter(pid, now=101))
        self.assertFalse(self.store.dead_letter(pid, now=102))
        self.assertEqual(self.store.pending_for("B", now=102), [])
        life = self.store.get_lifecycle(pid)
        self.assertEqual(life.state, "dead_letter")
        self.assertEqual(life.dead_lettered_at, 101)

    def test_dev6_spool_is_migrated_into_lifecycle(self):
        path = Path(self.tmp.name) / "legacy.db"
        db = sqlite3.connect(path)
        pid = os.urandom(16)
        db.executescript(
            """
            CREATE TABLE spool(
                packet_id BLOB PRIMARY KEY, src TEXT NOT NULL, dst TEXT NOT NULL,
                payload BLOB NOT NULL, size INTEGER NOT NULL,
                created_at INTEGER NOT NULL, expires_at INTEGER NOT NULL
            );
            CREATE TABLE peer_caps(
                peer_id TEXT PRIMARY KEY, wire_version INTEGER NOT NULL,
                capabilities_json TEXT NOT NULL, last_seen INTEGER NOT NULL
            );
            """
        )
        db.execute(
            "INSERT INTO spool(packet_id,src,dst,payload,size,created_at,expires_at) VALUES(?,?,?,?,?,?,?)",
            (pid, "A", "B", b"legacy", 6, 100, 200),
        )
        db.commit(); db.close()

        migrated = RelayStore(path, ttl_seconds=1000, max_global_bytes=64, max_peer_bytes=48)
        try:
            life = migrated.get_lifecycle(pid)
            self.assertIsNotNone(life)
            self.assertEqual(life.state, "queued")
            self.assertEqual(life.queued_at, 100)
            self.assertTrue(migrated.lifecycle_matches(pid, "A", "B", b"legacy"))
        finally:
            migrated.close()

    def test_lifecycle_history_is_bounded_without_evicting_active_rows(self):
        self.store.close()
        self.store = RelayStore(
            Path(self.tmp.name) / "bounded-history.db", ttl_seconds=100,
            lifecycle_retention_seconds=1000, max_global_bytes=1024, max_peer_bytes=1024,
            max_global_items=2, max_peer_items=2, max_lifecycle_items=3,
        )
        pids = []
        for i in range(4):
            pid = os.urandom(16); pids.append(pid)
            self.assertTrue(self.store.enqueue(pid, "A", "B", str(i).encode(), now=100 + i * 2))
            self.assertTrue(self.store.ack(pid, "B", now=101 + i * 2))
        self.assertIsNone(self.store.get_lifecycle(pids[0]))
        self.assertEqual(self.store.get_lifecycle(pids[-1]).state, "custody_acked")


if __name__ == "__main__":
    unittest.main()
