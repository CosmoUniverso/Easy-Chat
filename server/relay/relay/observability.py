"""Bounded, aggregate-only operational telemetry (no peer or packet labels)."""
from __future__ import annotations

from collections import Counter
from ipaddress import ip_address
import logging
import sqlite3
import time
from typing import TYPE_CHECKING

from aiohttp import web
from .auth import AuthError

if TYPE_CHECKING:
    from .server import RelayService

LOG = logging.getLogger("echat-relay.operations")
COUNTERS = frozenset({"auth_accepted", "auth_rejected", "auth_error", "auth_closed",
                      "rate_limited", "packets_enqueued", "packets_duplicate",
                      "packets_rejected", "spool_full", "custody_acked",
                      "delivery_offers", "maintenance_errors"})


class Operations:
    def __init__(self, service: RelayService) -> None:
        self.service = service
        self.started = time.monotonic()
        self.counters = Counter(dict.fromkeys(COUNTERS, 0))
        self.maintenance_ok = True

    def increment(self, name: str, amount: int = 1) -> None:
        if name not in COUNTERS:
            raise ValueError("unknown counter")
        self.counters[name] += amount

    @staticmethod
    def require_local(request: web.Request) -> None:
        # Never trust X-Forwarded-For. Reverse proxies must not expose these routes.
        try:
            address = ip_address(request.remote or "")
        except ValueError:
            raise web.HTTPForbidden() from None
        if not address.is_loopback and not (getattr(address, "ipv4_mapped", None) and address.ipv4_mapped.is_loopback):
            raise web.HTTPForbidden()

    async def ready(self, request: web.Request) -> web.Response:
        self.require_local(request)
        service = self.service
        checks = {"database": False, "credentials": False,
                  "maintenance": self.maintenance_ok and service._purger is not None and not service._purger.done()}
        try:
            service.store.check_readable()
            checks["database"] = True
        except sqlite3.Error:
            pass
        try:
            service.auth.reload_if_changed()
            checks["credentials"] = True
        except AuthError:
            pass
        ok = all(checks.values())
        return web.json_response({"ready": ok, "checks": checks}, status=200 if ok else 503,
                                 headers={"Cache-Control": "no-store"})

    async def metrics(self, request: web.Request) -> web.Response:
        self.require_local(request)
        service = self.service
        try:
            gauges = service.store.operational_snapshot()
        except sqlite3.Error:
            return web.Response(status=503, text="metrics unavailable\n", headers={"Cache-Control": "no-store"})
        gauges.update({"uptime_seconds": max(0, int(time.monotonic() - self.started)),
                       "sessions": sum(not ws.closed for sockets in service.sessions.values() for ws in sockets),
                       "negotiated_sessions": sum(not ws.closed for ws in service.session_caps),
                       "pending_auth": service._pending_auth_total,
                       "maintenance_ok": int(self.maintenance_ok and service._purger is not None and not service._purger.done())})
        lines = []
        for name, value in sorted(gauges.items()):
            lines.extend((f"# TYPE echat_relay_{name} gauge", f"echat_relay_{name} {value}"))
        counters = dict(self.counters)
        counters["packets_expired"] = service.store.expired_since_start
        for name, value in sorted(counters.items()):
            lines.extend((f"# TYPE echat_relay_{name}_total counter", f"echat_relay_{name}_total {value}"))
        return web.Response(text="\n".join(lines) + "\n", content_type="text/plain", headers={"Cache-Control": "no-store"})
