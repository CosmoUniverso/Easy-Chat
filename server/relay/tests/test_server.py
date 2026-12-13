import asyncio
import json
import os
from pathlib import Path
import tempfile
import unittest

from aiohttp import ClientSession, WSServerHandshakeError, WSMsgType, web

from relay.auth import AuthBackend
from relay.protocol import OP_ACK, OP_DELIVER, OP_SEND, RelayFrame, decode_frame, encode_frame
from relay.server import SERVICE_KEY, Config, create_app


class ServerTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name)
        self.tokens = {"A": "token-A-very-long", "B": "token-B-very-long"}
        self.kids = {"A": "current-A", "B": "current-B"}
        self.token_file = root / "tokens.json"
        self._write_credentials({
            peer: [{"kid": self.kids[peer], "public_key": AuthBackend.public_key_from_token(token)}]
            for peer, token in self.tokens.items()
        })
        self.cfg = Config(host="127.0.0.1", port=0, db_path=str(root / "relay.db"), token_file=str(self.token_file), max_payload=1024 * 1024)
        self.app = create_app(self.cfg)
        self.runner = web.AppRunner(self.app)
        await self.runner.setup()
        self.site = web.TCPSite(self.runner, "127.0.0.1", 0)
        await self.site.start()
        sock = next(iter(self.site._server.sockets))
        self.port = sock.getsockname()[1]
        self.session = ClientSession()

    async def asyncTearDown(self):
        await self.session.close()
        await self.runner.cleanup()
        self.tmp.cleanup()

    def _write_credentials(self, peers):
        tmp = self.token_file.with_suffix(".tmp")
        tmp.write_text(json.dumps({"version": 2, "peers": peers}), encoding="utf-8")
        tmp.replace(self.token_file)

    async def raw_connect(self, peer, *, kid=None):
        return await self.session.ws_connect(
            f"http://127.0.0.1:{self.port}/ws",
            headers={"X-EChat-Peer": peer, "X-EChat-Credential": kid or self.kids[peer]},
        )

    async def authenticate_ws(self, ws, peer, *, kid=None, token=None):
        kid = kid or self.kids[peer]
        token = token or self.tokens[peer]
        challenge = await ws.receive_json()
        self.assertEqual(challenge["op"], "auth_challenge")
        self.assertEqual(challenge["kid"], kid)
        client_nonce = os.urandom(32)
        signature = AuthBackend.client_signature(
            peer, kid, token, bytes.fromhex(challenge["server_nonce"]), client_nonce
        )
        await ws.send_json({
            "op": "auth_response", "kid": kid,
            "client_nonce": client_nonce.hex(), "signature": signature,
        })
        return challenge

    async def connect(self, peer, *, kid=None, token=None):
        ws = await self.raw_connect(peer, kid=kid)
        await self.authenticate_ws(ws, peer, kid=kid, token=token)
        return ws

    async def register_caps(self, ws, wire=6):
        await ws.receive_json()  # connected
        await ws.send_json({"op": "register_caps", "wire_version": wire, "capabilities": ["file", "internet-relay"]})
        msg = await ws.receive_json()
        self.assertEqual(msg["op"], "caps_registered")

    async def test_invalid_config_rejected(self):
        with self.assertRaises(ValueError):
            Config(host="127.0.0.1", port=8765, db_path=self.cfg.db_path, token_file=self.cfg.token_file, pending_batch=0)
        with self.assertRaises(ValueError):
            Config(host="127.0.0.1", port=8765, db_path=self.cfg.db_path, token_file=self.cfg.token_file, max_global_items=10, max_peer_items=11)
        with self.assertRaises(ValueError):
            Config(host="127.0.0.1", port=8765, db_path=self.cfg.db_path, token_file=self.cfg.token_file, max_global_items=10, max_peer_items=5, max_lifecycle_items=9)
        with self.assertRaises(ValueError):
            Config(host="127.0.0.1", port=8765, db_path=self.cfg.db_path, token_file=self.cfg.token_file, max_pending_auth_per_peer=3, max_pending_auth_total=2)

    async def test_session_cap_rejects_excess_parallel_connections(self):
        service = self.app[SERVICE_KEY]
        service.config = Config(
            host=self.cfg.host, port=self.cfg.port, db_path=self.cfg.db_path, token_file=self.cfg.token_file,
            max_payload=self.cfg.max_payload, max_sessions_per_peer=1
        )
        a1 = await self.connect("A")
        await a1.receive_json()
        with self.assertRaises(WSServerHandshakeError) as cm:
            await self.connect("A")
        self.assertEqual(cm.exception.status, 429)
        await a1.close()

    async def test_reconnect_does_not_reset_peer_rate_limit(self):
        service = self.app[SERVICE_KEY]
        service.config = Config(
            host=self.cfg.host, port=self.cfg.port, db_path=self.cfg.db_path, token_file=self.cfg.token_file,
            max_payload=self.cfg.max_payload, rate_per_minute=3
        )
        a1 = await self.connect("A")
        await self.register_caps(a1)
        await a1.send_json({"op": "probe", "peer": "B"})
        self.assertEqual((await a1.receive_json())["op"], "peer_info")
        await a1.close()

        a2 = await self.connect("A")
        await self.register_caps(a2)
        await a2.send_json({"op": "probe", "peer": "B"})
        # The second application frame is over the same peer-scoped minute budget.
        msg = await a2.receive()
        self.assertIn(msg.type, (WSMsgType.CLOSE, WSMsgType.CLOSED, WSMsgType.CLOSING))
        await a2.close()

    async def test_current_session_must_register_before_control_or_binary_use(self):
        a = await self.connect("A")
        connected = await a.receive_json()
        self.assertTrue(connected["requires_register_caps"])

        await a.send_json({"op": "probe", "peer": "B"})
        self.assertEqual((await a.receive_json())["code"], "caps_required")

        pid = os.urandom(16)
        await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, b"blocked")))
        blocked = await a.receive_json()
        self.assertEqual(blocked["code"], "caps_required")
        self.assertIsNone(self.app[SERVICE_KEY].store.get_item(pid))
        await a.close()

    async def test_internet_relay_capability_is_not_invented_by_server(self):
        a = await self.connect("A")
        await a.receive_json()
        await a.send_json({"op": "register_caps", "wire_version": 6, "capabilities": ["file"]})
        rejected = await a.receive_json()
        self.assertEqual(rejected["op"], "error")
        self.assertEqual(rejected["code"], "internet_relay_cap_required")
        self.assertIsNone(self.app[SERVICE_KEY].store.get_peer("A", max_age_seconds=3600))
        await a.close()

    async def test_reconnect_does_not_receive_spool_before_current_capability_registration(self):
        # Establish persistent capability state, then queue one item while B is offline.
        b = await self.connect("B")
        await self.register_caps(b)
        await b.close()
        a = await self.connect("A")
        await self.register_caps(a)
        pid = os.urandom(16)
        await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, b"gated")))
        self.assertEqual((await a.receive_json())["op"], "accepted")

        b2 = await self.connect("B")
        connected = await b2.receive_json()
        self.assertEqual(connected["op"], "connected")
        # The old persisted capability must not trigger replay on the new socket.
        try:
            msg = await b2.receive(timeout=0.05)
        except asyncio.TimeoutError:
            msg = None
        self.assertIsNone(msg)

        await b2.send_json({"op": "register_caps", "wire_version": 6, "capabilities": ["file", "internet-relay"]})
        self.assertEqual((await b2.receive_json())["op"], "caps_registered")
        delivered = decode_frame(bytes((await b2.receive()).data))
        self.assertEqual(delivered.packet_id, pid)
        self.assertEqual(delivered.payload, b"gated")
        await a.close(); await b2.close()

    async def test_probe_online_ignores_unnegotiated_websocket(self):
        b = await self.connect("B")
        await self.register_caps(b)
        await b.close()
        b2 = await self.connect("B")
        await b2.receive_json()  # connected, deliberately do not register current caps

        a = await self.connect("A")
        await self.register_caps(a)
        await a.send_json({"op": "probe", "peer": "B"})
        info = await a.receive_json()
        self.assertTrue(info["known"])
        self.assertFalse(info["online"])

        await b2.send_json({"op": "register_caps", "wire_version": 6, "capabilities": ["internet-relay"]})
        self.assertEqual((await b2.receive_json())["op"], "caps_registered")
        await a.send_json({"op": "probe", "peer": "B"})
        self.assertTrue((await a.receive_json())["online"])
        await a.close(); await b2.close()

    async def test_unauthorized(self):
        with self.assertRaises(WSServerHandshakeError) as cm:
            await self.session.ws_connect(f"http://127.0.0.1:{self.port}/ws", headers={"X-EChat-Peer": "A"})
        self.assertEqual(cm.exception.status, 401)

    async def test_bad_signature_is_rejected_without_secret_audit_logging(self):
        ws = await self.raw_connect("A")
        challenge = await ws.receive_json()
        self.assertEqual(challenge["op"], "auth_challenge")
        bad_signature = "00" * 64
        with self.assertLogs("echat-relay.audit", level="INFO") as captured:
            await ws.send_json({
                "op": "auth_response", "kid": self.kids["A"],
                "client_nonce": os.urandom(32).hex(), "signature": bad_signature,
            })
            msg = await ws.receive()
        self.assertIn(msg.type, (WSMsgType.CLOSE, WSMsgType.CLOSED, WSMsgType.CLOSING))
        logs = "\n".join(captured.output)
        self.assertNotIn(self.tokens["A"], logs)
        self.assertNotIn(challenge["server_nonce"], logs)
        self.assertNotIn(bad_signature, logs)
        await ws.close()

    async def test_auth_signature_cannot_be_replayed_on_new_challenge(self):
        first = await self.raw_connect("A")
        challenge1 = await first.receive_json()
        client_nonce = os.urandom(32)
        signature = AuthBackend.client_signature(
            "A", self.kids["A"], self.tokens["A"],
            bytes.fromhex(challenge1["server_nonce"]), client_nonce,
        )
        response = {
            "op": "auth_response", "kid": self.kids["A"],
            "client_nonce": client_nonce.hex(), "signature": signature,
        }
        await first.send_json(response)
        self.assertEqual((await first.receive_json())["op"], "connected")
        await first.close()

        second = await self.raw_connect("A")
        challenge2 = await second.receive_json()
        self.assertNotEqual(challenge2["server_nonce"], challenge1["server_nonce"])
        await second.send_json(response)
        msg = await second.receive()
        self.assertIn(msg.type, (WSMsgType.CLOSE, WSMsgType.CLOSED, WSMsgType.CLOSING))
        await second.close()

    async def test_overlapping_credentials_rotate_without_server_restart(self):
        old_kid = self.kids["A"]
        new_kid = "next-A"
        new_token = "token-A-next-generation"
        self._write_credentials({
            "A": [
                {"kid": old_kid, "public_key": AuthBackend.public_key_from_token(self.tokens["A"])},
                {"kid": new_kid, "public_key": AuthBackend.public_key_from_token(new_token)},
            ],
            "B": [{"kid": self.kids["B"], "public_key": AuthBackend.public_key_from_token(self.tokens["B"])}],
        })

        old_ws = await self.connect("A", kid=old_kid, token=self.tokens["A"])
        self.assertEqual((await old_ws.receive_json())["credential_kid"], old_kid)
        new_ws = await self.connect("A", kid=new_kid, token=new_token)
        self.assertEqual((await new_ws.receive_json())["credential_kid"], new_kid)
        await old_ws.close(); await new_ws.close()

    async def test_expired_credential_is_rejected_before_upgrade(self):
        self._write_credentials({
            "A": [{
                "kid": self.kids["A"], "public_key": AuthBackend.public_key_from_token(self.tokens["A"]),
                "expires_at": 1,
            }],
            "B": [{"kid": self.kids["B"], "public_key": AuthBackend.public_key_from_token(self.tokens["B"])}],
        })
        with self.assertRaises(WSServerHandshakeError) as cm:
            await self.raw_connect("A")
        self.assertEqual(cm.exception.status, 401)


    async def test_active_session_closes_when_credential_expires(self):
        import time as _time
        expires_at = int(_time.time()) + 2
        self._write_credentials({
            "A": [{
                "kid": self.kids["A"],
                "public_key": AuthBackend.public_key_from_token(self.tokens["A"]),
                "expires_at": expires_at,
            }],
            "B": [{"kid": self.kids["B"], "public_key": AuthBackend.public_key_from_token(self.tokens["B"])}],
        })
        ws = await self.connect("A")
        connected = await ws.receive_json()
        self.assertEqual(connected["op"], "connected")
        msg = await ws.receive(timeout=3.0)
        self.assertIn(msg.type, (WSMsgType.CLOSE, WSMsgType.CLOSED, WSMsgType.CLOSING))
        await ws.close()

    async def test_active_session_is_closed_after_credential_revocation(self):
        service = self.app[SERVICE_KEY]
        service.config = Config(
            host=self.cfg.host, port=self.cfg.port, db_path=self.cfg.db_path, token_file=self.cfg.token_file,
            max_payload=self.cfg.max_payload, auth_recheck_seconds=1
        )
        ws = await self.connect("A")
        self.assertEqual((await ws.receive_json())["op"], "connected")
        self._write_credentials({
            "A": [{"kid": "replacement-A", "public_key": AuthBackend.public_key_from_token("replacement-token")}],
            "B": [{"kid": self.kids["B"], "public_key": AuthBackend.public_key_from_token(self.tokens["B"])}],
        })
        msg = await ws.receive(timeout=2.5)
        self.assertIn(msg.type, (WSMsgType.CLOSE, WSMsgType.CLOSED, WSMsgType.CLOSING))
        await ws.close()

    async def test_pending_auth_handshakes_are_bounded(self):
        service = self.app[SERVICE_KEY]
        service.config = Config(
            host=self.cfg.host, port=self.cfg.port, db_path=self.cfg.db_path, token_file=self.cfg.token_file,
            max_payload=self.cfg.max_payload, max_pending_auth_per_peer=1
        )
        pending = await self.raw_connect("A")
        self.assertEqual((await pending.receive_json())["op"], "auth_challenge")
        with self.assertRaises(WSServerHandshakeError) as cm:
            await self.raw_connect("A")
        self.assertEqual(cm.exception.status, 429)
        await pending.close()

    async def test_online_forward_and_custody_ack(self):
        a = await self.connect("A")
        b = await self.connect("B")
        await self.register_caps(a)
        await self.register_caps(b)
        pid = os.urandom(16)
        await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, b"ciphertext")))
        accepted = await a.receive_json()
        self.assertEqual(accepted["op"], "accepted")
        self.assertTrue(accepted["delivered_now"])
        incoming = await b.receive()
        frame = decode_frame(bytes(incoming.data))
        self.assertEqual(frame.op, OP_DELIVER)
        self.assertEqual(frame.peer_id, "A")
        self.assertEqual(frame.payload, b"ciphertext")
        await b.send_bytes(encode_frame(RelayFrame(OP_ACK, "", pid)))
        ack = await b.receive_json()
        self.assertEqual(ack["op"], "relay_ack")
        self.assertTrue(ack["removed"])
        self.assertEqual(self.app[SERVICE_KEY].store.pending_for("B"), [])
        await a.close(); await b.close()

    async def test_offline_store_and_forward(self):
        # B registers capability once, then goes offline.
        b = await self.connect("B")
        await self.register_caps(b)
        await b.close()
        a = await self.connect("A")
        await self.register_caps(a)
        pid = os.urandom(16)
        await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, b"later")))
        accepted = await a.receive_json()
        self.assertFalse(accepted["delivered_now"])
        b2 = await self.connect("B")
        await self.register_caps(b2)
        incoming = await b2.receive()
        frame = decode_frame(bytes(incoming.data))
        self.assertEqual(frame.packet_id, pid)
        self.assertEqual(frame.payload, b"later")
        await b2.send_bytes(encode_frame(RelayFrame(OP_ACK, "", pid)))
        ack = await b2.receive_json()
        self.assertTrue(ack["removed"])
        await a.close(); await b2.close()

    async def test_replay_window_refills_without_duplicate_resend(self):
        # Force a tiny replay window so the test covers queues larger than one batch.
        self.app[SERVICE_KEY].config = Config(
            host=self.cfg.host, port=self.cfg.port, db_path=self.cfg.db_path, token_file=self.cfg.token_file,
            max_payload=self.cfg.max_payload, pending_batch=2
        )
        service = self.app[SERVICE_KEY]
        service.config = self.app[SERVICE_KEY].config

        b = await self.connect("B")
        await self.register_caps(b)
        await b.close()
        a = await self.connect("A")
        await self.register_caps(a)
        packet_ids = [os.urandom(16) for _ in range(5)]
        for i, pid in enumerate(packet_ids):
            await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, f"p{i}".encode())))
            self.assertEqual((await a.receive_json())["op"], "accepted")

        b2 = await self.connect("B")
        await self.register_caps(b2)
        first = [decode_frame(bytes((await b2.receive()).data)) for _ in range(2)]
        self.assertEqual([f.packet_id for f in first], packet_ids[:2])

        await b2.send_bytes(encode_frame(RelayFrame(OP_ACK, "", packet_ids[0])))
        self.assertTrue((await b2.receive_json())["removed"])
        third = decode_frame(bytes((await b2.receive()).data))
        self.assertEqual(third.packet_id, packet_ids[2])

        # ACKing the second item must advance to packet 4, not resend packet 3.
        await b2.send_bytes(encode_frame(RelayFrame(OP_ACK, "", packet_ids[1])))
        self.assertTrue((await b2.receive_json())["removed"])
        fourth = decode_frame(bytes((await b2.receive()).data))
        self.assertEqual(fourth.packet_id, packet_ids[3])
        await a.close(); await b2.close()

    async def test_packet_id_collision_cannot_mutate_or_misroute_custody(self):
        b = await self.connect("B")
        await self.register_caps(b)
        await b.close()
        a = await self.connect("A")
        await self.register_caps(a)
        pid = os.urandom(16)
        await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, b"canonical")))
        self.assertEqual((await a.receive_json())["op"], "accepted")

        # Reusing a custody id with different bytes must be rejected, not forwarded.
        await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, b"tampered")))
        conflict = await a.receive_json()
        self.assertEqual(conflict["op"], "rejected")
        self.assertEqual(conflict["code"], "packet_id_conflict")
        item = self.app[SERVICE_KEY].store.get_item(pid)
        self.assertIsNotNone(item)
        self.assertEqual(item.payload, b"canonical")
        await a.close()

    async def test_live_delivery_obeys_backpressure_window(self):
        service = self.app[SERVICE_KEY]
        service.config = Config(
            host=self.cfg.host, port=self.cfg.port, db_path=self.cfg.db_path, token_file=self.cfg.token_file,
            max_payload=self.cfg.max_payload, pending_batch=2
        )
        a = await self.connect("A"); b = await self.connect("B")
        await self.register_caps(a); await self.register_caps(b)
        pids = [os.urandom(16) for _ in range(3)]
        for i, pid in enumerate(pids):
            await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, f"live{i}".encode())))
            accepted = await a.receive_json()
            self.assertEqual(accepted["op"], "accepted")
            self.assertEqual(accepted["delivered_now"], i < 2)
        first = [decode_frame(bytes((await b.receive()).data)) for _ in range(2)]
        self.assertEqual([x.packet_id for x in first], pids[:2])
        await b.send_bytes(encode_frame(RelayFrame(OP_ACK, "", pids[0])))
        self.assertTrue((await b.receive_json())["removed"] )
        third = decode_frame(bytes((await b.receive()).data))
        self.assertEqual(third.packet_id, pids[2])
        await a.close(); await b.close()

    async def test_target_must_be_known_relay_capable(self):
        a = await self.connect("A")
        await self.register_caps(a)
        pid = os.urandom(16)
        await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, b"nope")))
        rejected = await a.receive_json()
        self.assertEqual(rejected["op"], "rejected")
        self.assertEqual(rejected["code"], "target_not_relay_capable")
        await a.close()

    async def test_custody_tombstone_makes_post_ack_sender_retry_idempotent(self):
        a = await self.connect("A"); b = await self.connect("B")
        await self.register_caps(a); await self.register_caps(b)
        pid = os.urandom(16)
        frame = encode_frame(RelayFrame(OP_SEND, "B", pid, b"once"))
        await a.send_bytes(frame)
        accepted = await a.receive_json()
        self.assertEqual(accepted["state"], "offered")
        self.assertEqual(decode_frame(bytes((await b.receive()).data)).packet_id, pid)
        await b.send_bytes(encode_frame(RelayFrame(OP_ACK, "", pid)))
        ack = await b.receive_json()
        self.assertEqual(ack["state"], "custody_acked")

        await a.send_bytes(frame)
        retry = await a.receive_json()
        self.assertEqual(retry["op"], "accepted")
        self.assertFalse(retry["new"])
        self.assertFalse(retry["delivered_now"])
        self.assertEqual(retry["state"], "custody_acked")

        await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, b"changed")))
        conflict = await a.receive_json()
        self.assertEqual(conflict["code"], "packet_id_conflict")
        await a.close(); await b.close()

    async def test_source_can_record_verified_e2e_delivery_without_conflating_custody_ack(self):
        a = await self.connect("A"); b = await self.connect("B")
        await self.register_caps(a); await self.register_caps(b)
        pid = os.urandom(16)
        await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, b"opaque")))
        self.assertEqual((await a.receive_json())["state"], "offered")
        self.assertEqual(decode_frame(bytes((await b.receive()).data)).packet_id, pid)
        await b.send_bytes(encode_frame(RelayFrame(OP_ACK, "", pid)))
        custody = await b.receive_json()
        self.assertEqual(custody["state"], "custody_acked")

        # The recipient cannot assert the sender's E2E-delivery observation.
        await b.send_json({"op": "report_e2e_delivered", "packet_id": pid.hex()})
        denied = await b.receive_json()
        self.assertFalse(denied["recorded"])
        self.assertIsNone(denied["state"])

        await a.send_json({"op": "report_e2e_delivered", "packet_id": pid.hex()})
        final = await a.receive_json()
        self.assertTrue(final["recorded"])
        self.assertEqual(final["state"], "delivered_e2e")
        life = self.app[SERVICE_KEY].store.get_lifecycle(pid)
        self.assertEqual(life.state, "delivered_e2e")
        await a.close(); await b.close()

    async def test_disconnect_reconnect_during_replay_preserves_window_and_lifecycle(self):
        service = self.app[SERVICE_KEY]
        service.config = Config(
            host=self.cfg.host, port=self.cfg.port, db_path=self.cfg.db_path, token_file=self.cfg.token_file,
            max_payload=self.cfg.max_payload, pending_batch=2
        )
        b = await self.connect("B"); await self.register_caps(b); await b.close()
        a = await self.connect("A"); await self.register_caps(a)
        pids = [os.urandom(16) for _ in range(3)]
        for i, pid in enumerate(pids):
            await a.send_bytes(encode_frame(RelayFrame(OP_SEND, "B", pid, f"r{i}".encode())))
            self.assertEqual((await a.receive_json())["op"], "accepted")

        b2 = await self.connect("B"); await self.register_caps(b2)
        first_pass = [decode_frame(bytes((await b2.receive()).data)) for _ in range(2)]
        self.assertEqual([x.packet_id for x in first_pass], pids[:2])
        await b2.close()

        b3 = await self.connect("B"); await self.register_caps(b3)
        second_pass = [decode_frame(bytes((await b3.receive()).data)) for _ in range(2)]
        self.assertEqual([x.packet_id for x in second_pass], pids[:2])
        await b3.send_bytes(encode_frame(RelayFrame(OP_ACK, "", pids[0])))
        self.assertEqual((await b3.receive_json())["state"], "custody_acked")
        third = decode_frame(bytes((await b3.receive()).data))
        self.assertEqual(third.packet_id, pids[2])

        self.assertEqual(service.store.get_lifecycle(pids[0]).offer_count, 2)
        self.assertEqual(service.store.get_lifecycle(pids[1]).offer_count, 2)
        self.assertEqual(service.store.get_lifecycle(pids[2]).offer_count, 1)
        await a.close(); await b3.close()


if __name__ == "__main__":
    unittest.main()
