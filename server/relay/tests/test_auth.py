import json
from pathlib import Path
import tempfile
import unittest

from relay.auth import AuthBackend, AuthError


class AuthTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "credentials.json"
        self.token = "high-entropy-test-token-A"
        self.kid = "k1"
        self._write({
            "version": 2,
            "peers": {
                "A": [{"kid": self.kid, "public_key": AuthBackend.public_key_from_token(self.token)}]
            },
        })
        self.auth = AuthBackend(self.path)

    def tearDown(self):
        self.tmp.cleanup()

    def _write(self, obj):
        tmp = self.path.with_suffix(".tmp")
        tmp.write_text(json.dumps(obj), encoding="utf-8")
        tmp.replace(self.path)

    def test_signature_roundtrip_and_transcript_binding(self):
        credential = self.auth.get_credential("A", self.kid, now=100)
        self.assertIsNotNone(credential)
        server_nonce = bytes(range(32))
        client_nonce = bytes(range(32, 64))
        signature = AuthBackend.client_signature("A", self.kid, self.token, server_nonce, client_nonce)
        self.assertTrue(AuthBackend.verify_signature(
            credential, server_nonce=server_nonce, client_nonce=client_nonce, signature_hex=signature
        ))
        self.assertFalse(AuthBackend.verify_signature(
            credential, server_nonce=b"x" * 32, client_nonce=client_nonce, signature_hex=signature
        ))

    def test_wrong_token_cannot_authenticate(self):
        credential = self.auth.get_credential("A", self.kid, now=100)
        server_nonce = b"s" * 32
        client_nonce = b"c" * 32
        signature = AuthBackend.client_signature("A", self.kid, "different-token", server_nonce, client_nonce)
        self.assertFalse(AuthBackend.verify_signature(
            credential, server_nonce=server_nonce, client_nonce=client_nonce, signature_hex=signature
        ))

    def test_validity_window(self):
        self._write({
            "version": 2,
            "peers": {
                "A": [{
                    "kid": self.kid,
                    "public_key": AuthBackend.public_key_from_token(self.token),
                    "not_before": 100,
                    "expires_at": 200,
                }]
            },
        })
        self.assertIsNone(self.auth.get_credential("A", self.kid, now=99))
        self.assertIsNotNone(self.auth.get_credential("A", self.kid, now=100))
        self.assertIsNotNone(self.auth.get_credential("A", self.kid, now=199))
        self.assertIsNone(self.auth.get_credential("A", self.kid, now=200))

    def test_atomic_reload_adds_rotation_key_without_restart(self):
        next_token = "high-entropy-test-token-B"
        self._write({
            "version": 2,
            "peers": {
                "A": [
                    {"kid": self.kid, "public_key": AuthBackend.public_key_from_token(self.token)},
                    {"kid": "k2", "public_key": AuthBackend.public_key_from_token(next_token)},
                ]
            },
        })
        self.assertIsNotNone(self.auth.get_credential("A", "k2", now=100))
        self.assertEqual({c.kid for c in self.auth.snapshot()}, {"k1", "k2"})

    def test_invalid_reload_never_partially_replaces_last_good_set(self):
        before = self.auth.snapshot()
        self._write({"version": 2, "peers": {"A": [{"kid": "bad", "public_key": "not-a-key"}]}})
        with self.assertRaises(AuthError):
            self.auth.reload_if_changed()
        self.assertEqual(self.auth.snapshot(), before)

    def test_dev7_digest_only_format_is_rejected(self):
        self._write({"A": "00" * 32})
        with self.assertRaises(AuthError):
            AuthBackend(self.path)


if __name__ == "__main__":
    unittest.main()
