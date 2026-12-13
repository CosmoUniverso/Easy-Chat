import json
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import patch

from aiohttp import web
from aiohttp.test_utils import TestClient, TestServer

from relay.auth import AuthBackend
from relay.observability import Operations
from relay.server import Config, SERVICE_KEY, create_app


class OperationsTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name)
        self.credentials = root / 'credentials.json'
        self.credentials.write_text(json.dumps({'version': 2, 'peers': {'private-peer-sentinel': [
            {'kid': 'private-kid-sentinel', 'public_key': AuthBackend.public_key_from_token('test-secret-sentinel')}]}}))
        self.app = create_app(Config('127.0.0.1', 0, str(root / 'relay.db'), str(self.credentials)))
        self.service = self.app[SERVICE_KEY]
        self.client = TestClient(TestServer(self.app))
        await self.client.start_server()

    async def asyncTearDown(self):
        await self.client.close()
        self.tmp.cleanup()

    async def test_health_compatible_and_ready(self):
        async with self.client.get('/healthz') as r:
            self.assertEqual(await r.json(), {'ok': True, 'relay_protocol': 1, 'spool_items': 0, 'spool_bytes': 0})
        async with self.client.get('/readyz') as r:
            self.assertEqual(r.status, 200)
            self.assertTrue((await r.json())['ready'])

    async def test_credentials_bad_then_recovered(self):
        good = self.credentials.read_bytes()
        self.credentials.write_text('broken')
        async with self.client.get('/readyz') as r:
            self.assertEqual(r.status, 503)
            self.assertFalse((await r.json())['checks']['credentials'])
        self.credentials.write_bytes(b'\xff')
        async with self.client.get('/readyz') as r:
            self.assertEqual(r.status, 503)
        self.credentials.write_bytes(good)
        async with self.client.get('/readyz') as r:
            self.assertEqual(r.status, 200)

    async def test_readiness_maintenance_and_database_failure(self):
        import sqlite3
        self.service.operations.maintenance_ok = False
        async with self.client.get('/readyz') as r:
            self.assertEqual(r.status, 503)
            self.assertFalse((await r.json())['checks']['maintenance'])
        self.service.operations.maintenance_ok = True
        with patch.object(self.service.store, 'check_readable', side_effect=sqlite3.OperationalError('private database path')):
            async with self.client.get('/readyz') as r:
                self.assertEqual(r.status, 503)
                self.assertFalse((await r.json())['checks']['database'])
        with patch.object(self.service.store, 'operational_snapshot', side_effect=sqlite3.OperationalError('private database path')):
            async with self.client.get('/metrics') as r:
                self.assertEqual(r.status, 503)
                self.assertNotIn('private database path', await r.text())

    async def test_aggregate_metrics_and_privacy(self):
        store = self.service.store
        now = int(time.time())
        store.enqueue(b'a'*16, 'private-peer-sentinel', 'private-dst', b'private-payload', now=now-20)
        store.enqueue(b'b'*16, 'private-peer-sentinel', 'private-dst', b'123', now=now-10)
        store.enqueue(b'c'*16, 'private-peer-sentinel', 'other-dst', b'x', now=now-5)
        self.assertEqual(store.operational_snapshot(now=now), {'spool_items': 3, 'spool_bytes': 19,
            'oldest_spool_age_seconds': 20, 'spool_destinations': 2, 'max_destination_items': 2, 'max_destination_bytes': 18})
        async with self.client.get('/metrics') as r:
            body = await r.text()
            self.assertEqual(r.status, 200)
            self.assertIn('echat_relay_spool_items 3\n', body)
            self.assertIn('echat_relay_max_destination_items 2\n', body)
            for private in ['private-peer-sentinel', 'private-dst', 'private-payload', 'private-kid-sentinel', 'test-secret-sentinel']:
                self.assertNotIn(private, body)
        store.purge_expired(now=now+store.ttl_seconds)
        async with self.client.get('/metrics') as r:
            self.assertIn('echat_relay_packets_expired_total 3\n', await r.text())

    async def test_rejected_auth_counter(self):
        async with self.client.get('/ws') as r:
            self.assertEqual(r.status, 401)
        async with self.client.get('/metrics') as r:
            self.assertIn('echat_relay_auth_rejected_total 1\n', await r.text())

    async def test_non_loopback_and_forwarded_header(self):
        from unittest.mock import Mock
        remote = Mock(remote='192.0.2.10', headers={'X-Forwarded-For':'127.0.0.1'})
        with self.assertRaises(web.HTTPForbidden):
            Operations.require_local(remote)
        Operations.require_local(Mock(remote='::1'))
        Operations.require_local(Mock(remote='::ffff:127.0.0.1'))
        with self.assertRaises(web.HTTPForbidden):
            Operations.require_local(Mock(remote=None))

    async def test_counter_names_bounded(self):
        with self.assertRaises(ValueError):
            self.service.operations.increment('private-peer-sentinel')

    async def test_expiry_counter_in_enqueue(self):
        store = self.service.store
        now = int(time.time())
        store.enqueue(b'x'*16, 'A', 'B', b'x', now=now-store.ttl_seconds-1)
        store.enqueue(b'y'*16, 'A', 'B', b'y', now=now)
        self.assertEqual(store.expired_since_start, 1)
