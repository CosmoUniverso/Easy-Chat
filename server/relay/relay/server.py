from __future__ import annotations

import asyncio
from collections import defaultdict, deque
from dataclasses import dataclass
import json
import logging
import os
from pathlib import Path
import re
import secrets
import sqlite3
import time
from typing import DefaultDict

from aiohttp import WSMsgType, web

from .auth import AuthBackend, AuthError, Credential, KID_RE
from .protocol import OP_ACK, OP_DELIVER, OP_SEND, ProtocolError, RelayFrame, decode_frame, encode_frame
from .store import QueueFull, RelayStore
from .observability import Operations

LOG = logging.getLogger("echat-relay")
AUDIT_LOG = logging.getLogger("echat-relay.audit")
PEER_RE = re.compile(r"^[A-Za-z0-9._:@+-]{1,128}$")
CAP_RE = re.compile(r"^[a-z0-9._-]{1,32}$")


@dataclass(frozen=True, slots=True)
class Config:
    host: str
    port: int
    db_path: str
    token_file: str
    max_payload: int = 2 * 1024 * 1024
    ttl_seconds: int = 24 * 3600
    lifecycle_retention_seconds: int = 7 * 24 * 3600
    max_global_bytes: int = 512 * 1024 * 1024
    max_peer_bytes: int = 128 * 1024 * 1024
    max_global_items: int = 100_000
    max_peer_items: int = 25_000
    max_lifecycle_items: int = 250_000
    cap_ttl_seconds: int = 30 * 24 * 3600
    rate_per_minute: int = 600
    pending_batch: int = 128
    max_sessions_per_peer: int = 4
    auth_timeout_seconds: int = 10
    auth_recheck_seconds: int = 60
    max_pending_auth_per_peer: int = 2
    max_pending_auth_total: int = 128

    def __post_init__(self) -> None:
        if not (0 <= self.port <= 65535):
            raise ValueError("port must be between 0 and 65535")
        positive = {
            "max_payload": self.max_payload,
            "ttl_seconds": self.ttl_seconds,
            "lifecycle_retention_seconds": self.lifecycle_retention_seconds,
            "max_global_bytes": self.max_global_bytes,
            "max_peer_bytes": self.max_peer_bytes,
            "max_global_items": self.max_global_items,
            "max_peer_items": self.max_peer_items,
            "max_lifecycle_items": self.max_lifecycle_items,
            "cap_ttl_seconds": self.cap_ttl_seconds,
            "rate_per_minute": self.rate_per_minute,
            "pending_batch": self.pending_batch,
            "max_sessions_per_peer": self.max_sessions_per_peer,
            "auth_timeout_seconds": self.auth_timeout_seconds,
            "auth_recheck_seconds": self.auth_recheck_seconds,
            "max_pending_auth_per_peer": self.max_pending_auth_per_peer,
            "max_pending_auth_total": self.max_pending_auth_total,
        }
        bad = [name for name, value in positive.items() if int(value) <= 0]
        if bad:
            raise ValueError("relay limits must be positive: " + ", ".join(bad))
        if self.max_peer_bytes > self.max_global_bytes:
            raise ValueError("max_peer_bytes cannot exceed max_global_bytes")
        if self.max_peer_items > self.max_global_items:
            raise ValueError("max_peer_items cannot exceed max_global_items")
        if self.max_lifecycle_items < self.max_global_items:
            raise ValueError("max_lifecycle_items cannot be smaller than max_global_items")
        if self.max_pending_auth_per_peer > self.max_pending_auth_total:
            raise ValueError("max_pending_auth_per_peer cannot exceed max_pending_auth_total")

    @classmethod
    def from_env(cls) -> "Config":
        token_file = (
            os.environ.get("ECHAT_RELAY_CREDENTIALS", "").strip()
            or os.environ.get("ECHAT_RELAY_PEER_TOKENS", "").strip()
        )
        if not token_file:
            raise RuntimeError("ECHAT_RELAY_CREDENTIALS is required")
        return cls(
            host=os.environ.get("ECHAT_RELAY_HOST", "127.0.0.1"),
            port=int(os.environ.get("ECHAT_RELAY_PORT", "8765")),
            db_path=os.environ.get("ECHAT_RELAY_DB", "/var/lib/echat-relay/relay.sqlite3"),
            token_file=token_file,
            max_payload=int(os.environ.get("ECHAT_RELAY_MAX_PAYLOAD", str(2 * 1024 * 1024))),
            ttl_seconds=int(os.environ.get("ECHAT_RELAY_TTL", str(24 * 3600))),
            lifecycle_retention_seconds=int(os.environ.get("ECHAT_RELAY_LIFECYCLE_RETENTION", str(7 * 24 * 3600))),
            max_global_bytes=int(os.environ.get("ECHAT_RELAY_MAX_GLOBAL_BYTES", str(512 * 1024 * 1024))),
            max_peer_bytes=int(os.environ.get("ECHAT_RELAY_MAX_PEER_BYTES", str(128 * 1024 * 1024))),
            max_global_items=int(os.environ.get("ECHAT_RELAY_MAX_GLOBAL_ITEMS", "100000")),
            max_peer_items=int(os.environ.get("ECHAT_RELAY_MAX_PEER_ITEMS", "25000")),
            max_lifecycle_items=int(os.environ.get("ECHAT_RELAY_MAX_LIFECYCLE_ITEMS", "250000")),
            cap_ttl_seconds=int(os.environ.get("ECHAT_RELAY_CAP_TTL", str(30 * 24 * 3600))),
            rate_per_minute=int(os.environ.get("ECHAT_RELAY_RATE_PER_MINUTE", "600")),
            pending_batch=int(os.environ.get("ECHAT_RELAY_PENDING_BATCH", "128")),
            max_sessions_per_peer=int(os.environ.get("ECHAT_RELAY_MAX_SESSIONS_PER_PEER", "4")),
            auth_timeout_seconds=int(os.environ.get("ECHAT_RELAY_AUTH_TIMEOUT", "10")),
            auth_recheck_seconds=int(os.environ.get("ECHAT_RELAY_AUTH_RECHECK", "60")),
            max_pending_auth_per_peer=int(os.environ.get("ECHAT_RELAY_MAX_PENDING_AUTH_PER_PEER", "2")),
            max_pending_auth_total=int(os.environ.get("ECHAT_RELAY_MAX_PENDING_AUTH_TOTAL", "128")),
        )


class WindowRateLimiter:
    def __init__(self, limit: int, window_seconds: float = 60.0) -> None:
        self.limit = int(limit)
        self.window = float(window_seconds)
        self.events: deque[float] = deque()

    def allow(self) -> bool:
        now = time.monotonic()
        cutoff = now - self.window
        while self.events and self.events[0] < cutoff:
            self.events.popleft()
        if len(self.events) >= self.limit:
            return False
        self.events.append(now)
        return True


class RelayService:
    def __init__(self, config: Config) -> None:
        self.config = config
        Path(config.db_path).parent.mkdir(parents=True, exist_ok=True)
        self.store = RelayStore(
            config.db_path,
            ttl_seconds=config.ttl_seconds,
            lifecycle_retention_seconds=config.lifecycle_retention_seconds,
            max_global_bytes=config.max_global_bytes,
            max_peer_bytes=config.max_peer_bytes,
            max_global_items=config.max_global_items,
            max_peer_items=config.max_peer_items,
            max_lifecycle_items=config.max_lifecycle_items,
        )
        self.auth = AuthBackend(config.token_file)
        self.sessions: DefaultDict[str, set[web.WebSocketResponse]] = defaultdict(set)
        # Packet IDs currently offered to each websocket. This bounds replay and
        # prevents a refill after one ACK from retransmitting every unacked item.
        self.inflight: dict[web.WebSocketResponse, set[bytes]] = {}
        # Current-connection negotiation state. Persisted peer capabilities are
        # useful for offline reachability, but must never authorize delivery to a
        # newly connected socket before that socket advertises its own current
        # wire/capability set.
        self.session_caps: dict[web.WebSocketResponse, tuple[int, frozenset[str]]] = {}
        # Rate limiting is peer-scoped rather than connection-scoped so reconnecting
        # or opening parallel WebSockets cannot reset/multiply the allowance.
        self.peer_limiters: dict[str, WindowRateLimiter] = {}
        self._purger: asyncio.Task[None] | None = None
        self._session_lock = asyncio.Lock()
        # Challenge-response auth handshakes are bounded separately from authenticated sessions.
        self._pending_auth: DefaultDict[str, int] = defaultdict(int)
        self._pending_auth_total = 0
        self._pending_sockets: set[web.WebSocketResponse] = set()
        self.operations = Operations(self)

    async def start(self, app: web.Application) -> None:
        self._purger = asyncio.create_task(self._purge_loop())

    async def stop(self, app: web.Application) -> None:
        if self._purger:
            self._purger.cancel()
            try:
                await self._purger
            except asyncio.CancelledError:
                pass
        for ws in list(self._pending_sockets):
            await ws.close(code=1001, message=b"server shutdown")
        for sessions in list(self.sessions.values()):
            for ws in list(sessions):
                await ws.close(code=1001, message=b"server shutdown")
        self.store.close()

    async def _purge_loop(self) -> None:
        while True:
            await asyncio.sleep(60)
            try:
                purged = self.store.purge_expired()
                self.operations.maintenance_ok = True
                if purged:
                    LOG.info("purged %d expired relay items", purged)
            except sqlite3.Error:
                self.operations.maintenance_ok = False
                self.operations.increment("maintenance_errors")
                LOG.error("relay maintenance database failure")
            cutoff = time.monotonic() - 60.0
            for peer, limiter in list(self.peer_limiters.items()):
                if not self.sessions.get(peer) and (not limiter.events or limiter.events[-1] < cutoff):
                    self.peer_limiters.pop(peer, None)

    async def health(self, request: web.Request) -> web.Response:
        items, bytes_ = self.store.spool_stats()
        return web.json_response({"ok": True, "relay_protocol": 1, "spool_items": items, "spool_bytes": bytes_})

    def _audit_auth(self, *, event: str, peer: str, kid: str, result: str, reason: str | None = None) -> None:
        self.operations.increment("auth_" + result)
        record = {"event": event, "peer": peer, "kid": kid, "result": result}
        if reason is not None:
            record["reason"] = reason
        # Deliberately exclude raw tokens, public-key material, nonces and signatures.
        AUDIT_LOG.info(json.dumps(record, separators=(",", ":"), sort_keys=True))

    def _request_credential(self, request: web.Request) -> tuple[str, str, Credential]:
        peer = request.headers.get("X-EChat-Peer", "")
        kid = request.headers.get("X-EChat-Credential", "")
        if not PEER_RE.fullmatch(peer) or not KID_RE.fullmatch(kid):
            self._audit_auth(event="auth_preflight", peer=peer if PEER_RE.fullmatch(peer) else "<invalid>",
                             kid=kid if KID_RE.fullmatch(kid) else "<invalid>", result="rejected",
                             reason="bad_identifier")
            raise web.HTTPUnauthorized(headers={"WWW-Authenticate": 'EChat-Signature realm="echat-relay"'})
        try:
            credential = self.auth.get_credential(peer, kid)
        except AuthError:
            LOG.exception("credential store reload failed")
            self._audit_auth(event="auth_preflight", peer=peer, kid=kid, result="error", reason="credential_store")
            raise web.HTTPServiceUnavailable(text="credential store unavailable")
        if credential is None:
            self._audit_auth(event="auth_preflight", peer=peer, kid=kid, result="rejected", reason="credential_unavailable")
            raise web.HTTPUnauthorized(headers={"WWW-Authenticate": 'EChat-Signature realm="echat-relay"'})
        return peer, kid, credential

    @staticmethod
    def _decode_hex_exact(value: object, size: int) -> bytes | None:
        if not isinstance(value, str) or len(value) != size * 2:
            return None
        try:
            raw = bytes.fromhex(value)
        except ValueError:
            return None
        return raw if len(raw) == size else None

    async def _credential_validity_watch(self, ws: web.WebSocketResponse, credential: Credential) -> None:
        """Close sessions when a credential expires, is removed, or its kid is replaced."""
        while not ws.closed:
            delay = float(self.config.auth_recheck_seconds)
            if credential.expires_at is not None:
                delay = min(delay, max(0.0, float(credential.expires_at) - time.time()))
            await asyncio.sleep(delay)
            if ws.closed:
                return
            try:
                current = self.auth.get_credential(credential.peer_id, credential.kid)
            except AuthError:
                LOG.exception("credential store reload failed during session revalidation")
                self._audit_auth(event="auth_session", peer=credential.peer_id, kid=credential.kid,
                                 result="closed", reason="credential_store")
                await ws.close(code=1008, message=b"credential store unavailable")
                return
            if current is None:
                reason = "credential_expired_or_revoked"
            elif current.public_key != credential.public_key:
                reason = "credential_replaced"
            else:
                continue
            self._audit_auth(event="auth_session", peer=credential.peer_id, kid=credential.kid,
                             result="closed", reason=reason)
            await ws.close(code=1008, message=b"credential no longer valid")
            return

    async def websocket(self, request: web.Request) -> web.StreamResponse:
        peer, kid, credential = self._request_credential(request)

        # Reject obvious capacity exhaustion before upgrading the connection.
        async with self._session_lock:
            if len(self.sessions.get(peer, ())) >= self.config.max_sessions_per_peer:
                self._audit_auth(event="auth_preflight", peer=peer, kid=kid, result="rejected", reason="session_limit")
                raise web.HTTPTooManyRequests(text="too many sessions for peer")
            if self._pending_auth[peer] >= self.config.max_pending_auth_per_peer:
                self._audit_auth(event="auth_preflight", peer=peer, kid=kid, result="rejected", reason="pending_peer_limit")
                raise web.HTTPTooManyRequests(text="too many pending auth handshakes for peer")
            if self._pending_auth_total >= self.config.max_pending_auth_total:
                self._audit_auth(event="auth_preflight", peer=peer, kid=kid, result="rejected", reason="pending_global_limit")
                raise web.HTTPServiceUnavailable(text="too many pending auth handshakes")
            self._pending_auth[peer] += 1
            self._pending_auth_total += 1

        ws = web.WebSocketResponse(max_msg_size=self.config.max_payload + 4096, heartbeat=30, autoping=True)
        server_nonce = secrets.token_bytes(32)
        authenticated = False
        pending_released = False
        try:
            await ws.prepare(request)
            self._pending_sockets.add(ws)
            await ws.send_json({
                "op": "auth_challenge",
                "auth_protocol": 1,
                "kid": kid,
                "server_nonce": server_nonce.hex(),
                "timeout_seconds": self.config.auth_timeout_seconds,
            })
            try:
                msg = await asyncio.wait_for(ws.receive(), timeout=self.config.auth_timeout_seconds)
            except asyncio.TimeoutError:
                self._audit_auth(event="auth_challenge", peer=peer, kid=kid, result="rejected", reason="timeout")
                await ws.close(code=1008, message=b"authentication timeout")
                return ws

            if msg.type != WSMsgType.TEXT:
                self._audit_auth(event="auth_challenge", peer=peer, kid=kid, result="rejected", reason="bad_response_type")
                await ws.close(code=1008, message=b"authentication required")
                return ws
            try:
                response = json.loads(msg.data)
            except json.JSONDecodeError:
                response = None
            if not isinstance(response, dict) or response.get("op") != "auth_response" or response.get("kid") != kid:
                self._audit_auth(event="auth_challenge", peer=peer, kid=kid, result="rejected", reason="bad_response")
                await ws.close(code=1008, message=b"authentication failed")
                return ws
            client_nonce = self._decode_hex_exact(response.get("client_nonce"), 32)
            signature = response.get("signature")
            # A credential may expire while the challenge is in flight.
            if client_nonce is None or not credential.usable_at(int(time.time())) or not self.auth.verify_signature(
                credential, server_nonce=server_nonce, client_nonce=client_nonce, signature_hex=signature
            ):
                self._audit_auth(event="auth_challenge", peer=peer, kid=kid, result="rejected", reason="bad_signature")
                await ws.close(code=1008, message=b"authentication failed")
                return ws

            session_race_limited = False
            async with self._session_lock:
                self._pending_auth[peer] -= 1
                self._pending_auth_total -= 1
                pending_released = True
                if self._pending_auth[peer] <= 0:
                    self._pending_auth.pop(peer, None)
                if len(self.sessions.get(peer, ())) >= self.config.max_sessions_per_peer:
                    session_race_limited = True
                else:
                    self.sessions[peer].add(ws)
                    self.inflight[ws] = set()
                    authenticated = True
            if session_race_limited:
                self._audit_auth(event="auth_challenge", peer=peer, kid=kid, result="rejected", reason="session_race_limit")
                await ws.send_json({"op": "error", "code": "too_many_sessions"})
                await ws.close(code=1008, message=b"too many sessions")
                return ws
            self._pending_sockets.discard(ws)
            self._audit_auth(event="auth_challenge", peer=peer, kid=kid, result="accepted")

            limiter = self.peer_limiters.setdefault(peer, WindowRateLimiter(self.config.rate_per_minute))
            await ws.send_json({
                "op": "connected",
                "relay_protocol": 1,
                "auth_protocol": 1,
                "credential_kid": kid,
                "requires_register_caps": True,
            })
            credential_watch = asyncio.create_task(self._credential_validity_watch(ws, credential))
            try:
                async for msg in ws:
                    if not limiter.allow():
                        self.operations.increment("rate_limited")
                        await ws.close(code=1008, message=b"rate limit")
                        break
                    if msg.type == WSMsgType.BINARY:
                        await self._handle_binary(peer, ws, bytes(msg.data))
                    elif msg.type == WSMsgType.TEXT:
                        await self._handle_text(peer, ws, msg.data)
                    elif msg.type == WSMsgType.ERROR:
                        break
            finally:
                credential_watch.cancel()
                try:
                    await credential_watch
                except asyncio.CancelledError:
                    pass
                self.inflight.pop(ws, None)
                self.session_caps.pop(ws, None)
                self.sessions[peer].discard(ws)
                if not self.sessions[peer]:
                    self.sessions.pop(peer, None)
                    # Keep a non-empty limiter window after disconnect so reconnecting
                    # cannot immediately reset the rate limit. Drop it once its window
                    # has naturally expired to avoid unbounded peer-id retention.
                    if not limiter.events or limiter.events[-1] < time.monotonic() - limiter.window:
                        self.peer_limiters.pop(peer, None)
            return ws
        finally:
            self._pending_sockets.discard(ws)
            if not pending_released:
                async with self._session_lock:
                    if self._pending_auth.get(peer, 0) > 0:
                        self._pending_auth[peer] -= 1
                        self._pending_auth_total -= 1
                        if self._pending_auth[peer] <= 0:
                            self._pending_auth.pop(peer, None)
            if not authenticated and not ws.closed:
                await ws.close()

    async def _handle_text(self, peer: str, ws: web.WebSocketResponse, raw: str) -> None:
        try:
            obj = json.loads(raw)
        except json.JSONDecodeError:
            await ws.send_json({"op": "error", "code": "bad_json"})
            return
        if not isinstance(obj, dict):
            await ws.send_json({"op": "error", "code": "bad_json"})
            return
        op = obj.get("op")
        if op == "register_caps":
            wire = obj.get("wire_version")
            caps = obj.get("capabilities")
            if not isinstance(wire, int) or wire < 1 or wire > 65535:
                await ws.send_json({"op": "error", "code": "bad_wire_version"})
                return
            if not isinstance(caps, list) or len(caps) > 16 or not all(isinstance(c, str) and CAP_RE.fullmatch(c) for c in caps):
                await ws.send_json({"op": "error", "code": "bad_capabilities"})
                return
            normalized = frozenset(caps)
            # Capability truth must come from the client. A socket connected to
            # the relay does not by itself prove that the running EC build can
            # consume relay deliveries correctly.
            if "internet-relay" not in normalized:
                await ws.send_json({"op": "error", "code": "internet_relay_cap_required"})
                return
            self.session_caps[ws] = (wire, normalized)
            self.store.update_peer(peer, wire, sorted(normalized))
            await ws.send_json({"op": "caps_registered", "wire_version": wire, "capabilities": sorted(normalized)})
            await self._flush_pending(peer, ws)
            return
        if ws not in self.session_caps:
            await ws.send_json({"op": "error", "code": "caps_required"})
            return
        if op == "probe":
            target = obj.get("peer")
            if not isinstance(target, str) or not PEER_RE.fullmatch(target):
                await ws.send_json({"op": "error", "code": "bad_peer"})
                return
            info = self.store.get_peer(target, max_age_seconds=self.config.cap_ttl_seconds)
            await ws.send_json({
                "op": "peer_info",
                "peer": target,
                "known": info is not None,
                "online": self._has_ready_session(target),
                "wire_version": info.wire_version if info else None,
                "capabilities": list(info.capabilities) if info else [],
            })
            return
        if op == "report_e2e_delivered":
            raw_packet_id = obj.get("packet_id")
            if not isinstance(raw_packet_id, str) or len(raw_packet_id) != 32:
                await ws.send_json({"op": "error", "code": "bad_packet_id"})
                return
            try:
                packet_id = bytes.fromhex(raw_packet_id)
            except ValueError:
                await ws.send_json({"op": "error", "code": "bad_packet_id"})
                return
            recorded = self.store.report_e2e_delivered(packet_id, peer)
            lifecycle = self.store.get_lifecycle(packet_id)
            await ws.send_json({
                "op": "e2e_delivery_recorded",
                "packet_id": raw_packet_id.lower(),
                "recorded": recorded,
                "state": lifecycle.state if lifecycle and lifecycle.src == peer else None,
            })
            return
        await ws.send_json({"op": "error", "code": "unknown_text_op"})

    async def _handle_binary(self, peer: str, ws: web.WebSocketResponse, raw: bytes) -> None:
        if ws not in self.session_caps:
            await ws.send_json({"op": "error", "code": "caps_required"})
            return
        try:
            frame = decode_frame(raw, max_payload=self.config.max_payload)
        except ProtocolError:
            await ws.send_json({"op": "error", "code": "bad_frame"})
            return
        if frame.op == OP_ACK:
            removed = self.store.ack(frame.packet_id, peer)
            if removed:
                self.operations.increment("custody_acked")
            # A peer can have more than one live EC session. Once any session
            # accepts the packet, release it from every session's replay window.
            for peer_ws in list(self.sessions.get(peer, ())):
                self.inflight.get(peer_ws, set()).discard(frame.packet_id)
            lifecycle = self.store.get_lifecycle(frame.packet_id)
            await ws.send_json({
                "op": "relay_ack",
                "packet_id": frame.packet_id.hex(),
                "removed": removed,
                "state": lifecycle.state if lifecycle and lifecycle.dst == peer else None,
            })
            # Refill only the acknowledging connection. This creates bounded
            # backpressure while eventually draining queues larger than one batch.
            await self._flush_pending(peer, ws)
            return
        if frame.op != OP_SEND:
            await ws.send_json({"op": "error", "code": "unexpected_binary_op"})
            return
        info = self.store.get_peer(frame.peer_id, max_age_seconds=self.config.cap_ttl_seconds)
        if info is None or "internet-relay" not in info.capabilities:
            self.operations.increment("packets_rejected")
            await ws.send_json({"op": "rejected", "packet_id": frame.packet_id.hex(), "code": "target_not_relay_capable"})
            return
        try:
            inserted = self.store.enqueue(frame.packet_id, peer, frame.peer_id, frame.payload)
        except QueueFull:
            self.operations.increment("spool_full")
            self.operations.increment("packets_rejected")
            await ws.send_json({"op": "rejected", "packet_id": frame.packet_id.hex(), "code": "spool_full"})
            return
        if inserted:
            self.operations.increment("packets_enqueued")
        if not inserted:
            # packet_id is the relay custody id and remains immutable even after
            # the active spool row is removed. DEV7 lifecycle history therefore
            # protects idempotency across custody ACKs and relay restarts.
            if not self.store.lifecycle_matches(frame.packet_id, peer, frame.peer_id, frame.payload):
                self.operations.increment("packets_rejected")
                await ws.send_json({"op": "rejected", "packet_id": frame.packet_id.hex(), "code": "packet_id_conflict"})
                return
            lifecycle = self.store.get_lifecycle(frame.packet_id)
            if lifecycle is not None and lifecycle.state in ("expired", "dead_letter"):
                self.operations.increment("packets_rejected")
                await ws.send_json({
                    "op": "rejected",
                    "packet_id": frame.packet_id.hex(),
                    "code": "packet_" + lifecycle.state,
                })
                return
            self.operations.increment("packets_duplicate")
            if lifecycle is not None and lifecycle.state in ("custody_acked", "delivered_e2e"):
                await ws.send_json({
                    "op": "accepted",
                    "packet_id": frame.packet_id.hex(),
                    "new": False,
                    "delivered_now": False,
                    "state": lifecycle.state,
                })
                return
        delivered_now = await self._deliver_item(frame.packet_id, peer, frame.peer_id, frame.payload)
        lifecycle = self.store.get_lifecycle(frame.packet_id)
        await ws.send_json({
            "op": "accepted",
            "packet_id": frame.packet_id.hex(),
            "new": inserted,
            "delivered_now": delivered_now,
            "state": lifecycle.state if lifecycle else None,
        })

    def _has_ready_session(self, peer: str) -> bool:
        for ws in self.sessions.get(peer, ()):
            caps = self.session_caps.get(ws)
            if not ws.closed and caps is not None and "internet-relay" in caps[1]:
                return True
        return False

    async def _deliver_item(self, packet_id: bytes, src: str, dst: str, payload: bytes) -> bool:
        sessions = list(self.sessions.get(dst, ()))
        if not sessions:
            return False
        frame = encode_frame(RelayFrame(OP_DELIVER, src, packet_id, payload))
        delivered = False
        for ws in sessions:
            caps = self.session_caps.get(ws)
            if ws.closed or caps is None or "internet-relay" not in caps[1]:
                continue
            inflight = self.inflight.setdefault(ws, set())
            # Apply the same bounded window to live traffic as reconnect replay.
            # A duplicate sender retry is idempotent while already in flight.
            if packet_id in inflight or len(inflight) >= self.config.pending_batch:
                continue
            try:
                await ws.send_bytes(frame)
                self.operations.increment("delivery_offers")
                self.store.mark_offered(packet_id, dst)
                inflight.add(packet_id)
                delivered = True
            except ConnectionError:
                pass
        return delivered

    async def _flush_pending(self, peer: str, ws: web.WebSocketResponse) -> None:
        current = self.session_caps.get(ws)
        if current is None or "internet-relay" not in current[1]:
            return
        info = self.store.get_peer(peer, max_age_seconds=self.config.cap_ttl_seconds)
        if info is None or "internet-relay" not in info.capabilities:
            return
        inflight = self.inflight.setdefault(ws, set())
        slots = self.config.pending_batch - len(inflight)
        if slots <= 0:
            return
        # Fetch beyond the window because the oldest rows can already be in flight.
        candidates = self.store.pending_for(peer, limit=self.config.pending_batch + len(inflight))
        for item in candidates:
            if slots <= 0 or ws.closed:
                return
            if item.packet_id in inflight:
                continue
            await ws.send_bytes(encode_frame(RelayFrame(OP_DELIVER, item.src, item.packet_id, item.payload)))
            self.operations.increment("delivery_offers")
            self.store.mark_offered(item.packet_id, peer)
            inflight.add(item.packet_id)
            slots -= 1


SERVICE_KEY = web.AppKey("relay_service", RelayService)

def create_app(config: Config) -> web.Application:
    service = RelayService(config)
    app = web.Application(client_max_size=config.max_payload + 4096)
    app[SERVICE_KEY] = service
    app.router.add_get("/healthz", service.health)
    app.router.add_get("/readyz", service.operations.ready)
    app.router.add_get("/metrics", service.operations.metrics)
    app.router.add_get("/ws", service.websocket)
    app.on_startup.append(service.start)
    app.on_cleanup.append(service.stop)
    return app


def main() -> None:
    logging.basicConfig(level=os.environ.get("ECHAT_RELAY_LOG_LEVEL", "INFO"), format="%(asctime)s %(levelname)s %(message)s")
    cfg = Config.from_env()
    web.run_app(create_app(cfg), host=cfg.host, port=cfg.port, access_log=None)


if __name__ == "__main__":
    main()
