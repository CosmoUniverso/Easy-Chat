from __future__ import annotations

from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import threading
import time

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat


KID_RE = re.compile(r"^[A-Za-z0-9._-]{1,64}$")
AUTH_CONTEXT = b"ECHAT-RELAY-AUTH-1\x00"
TOKEN_KDF_CONTEXT = b"ECHAT-RELAY-CREDENTIAL-SEED-1\x00"


class AuthError(RuntimeError):
    pass


@dataclass(frozen=True, slots=True)
class Credential:
    peer_id: str
    kid: str
    public_key: bytes
    not_before: int | None = None
    expires_at: int | None = None

    def usable_at(self, now: int) -> bool:
        if self.not_before is not None and now < self.not_before:
            return False
        if self.expires_at is not None and now >= self.expires_at:
            return False
        return True


class AuthBackend:
    """Reloadable peer-bound Ed25519 challenge-response credential store.

    A client retains a high-entropy token. The token deterministically derives an
    Ed25519 private key; the relay stores only the corresponding public key. This
    preserves token-style provisioning while ensuring theft of the server-side
    credential file does not yield an authentication secret.

    Token-file format v2 supports overlapping credential key IDs (`kid`) and
    validity windows for zero-downtime rotation.
    """

    def __init__(self, token_file: str | Path) -> None:
        self.token_file = Path(token_file)
        self._lock = threading.RLock()
        self._credentials: dict[tuple[str, str], Credential] = {}
        self._fingerprint: tuple[int, int, int] | None = None
        self.reload(force=True)

    @staticmethod
    def _seed_from_token(token: str) -> bytes:
        if not isinstance(token, str) or not token:
            raise AuthError("token must be a non-empty string")
        return hashlib.sha256(TOKEN_KDF_CONTEXT + token.encode("utf-8")).digest()

    @classmethod
    def private_key_from_token(cls, token: str) -> Ed25519PrivateKey:
        return Ed25519PrivateKey.from_private_bytes(cls._seed_from_token(token))

    @classmethod
    def public_key_from_token(cls, token: str) -> str:
        public = cls.private_key_from_token(token).public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
        return public.hex()

    @staticmethod
    def _parse_public_key(value: object, *, peer: str, kid: str) -> bytes:
        if not isinstance(value, str) or len(value) != 64:
            raise AuthError(f"invalid Ed25519 public key for peer {peer!r} credential {kid!r}")
        try:
            public_key = bytes.fromhex(value)
        except ValueError as exc:
            raise AuthError(f"invalid Ed25519 public key hex for peer {peer!r} credential {kid!r}") from exc
        if len(public_key) != 32:
            raise AuthError(f"invalid Ed25519 public key for peer {peer!r} credential {kid!r}")
        try:
            Ed25519PublicKey.from_public_bytes(public_key)
        except ValueError as exc:
            raise AuthError(f"invalid Ed25519 public key for peer {peer!r} credential {kid!r}") from exc
        return public_key

    @staticmethod
    def _validate_peer(peer: object) -> str:
        if not isinstance(peer, str) or not peer or len(peer.encode("utf-8")) > 128:
            raise AuthError("invalid peer id in credential file")
        return peer

    @classmethod
    def _parse(cls, raw: object) -> dict[tuple[str, str], Credential]:
        if not isinstance(raw, dict) or raw.get("version") != 2:
            raise AuthError("credential file must use version 2")
        peers = raw.get("peers")
        if not isinstance(peers, dict) or not peers:
            raise AuthError("credential file peers must be a non-empty object")
        result: dict[tuple[str, str], Credential] = {}
        for peer_obj, entries in peers.items():
            peer = cls._validate_peer(peer_obj)
            if not isinstance(entries, list) or not entries:
                raise AuthError(f"credentials for peer {peer!r} must be a non-empty list")
            for entry in entries:
                if not isinstance(entry, dict):
                    raise AuthError(f"credential for peer {peer!r} must be an object")
                kid = entry.get("kid")
                if not isinstance(kid, str) or not KID_RE.fullmatch(kid):
                    raise AuthError(f"invalid credential kid for peer {peer!r}")
                public_key = cls._parse_public_key(entry.get("public_key"), peer=peer, kid=kid)
                not_before = entry.get("not_before")
                expires_at = entry.get("expires_at")
                if not_before is not None and (not isinstance(not_before, int) or isinstance(not_before, bool) or not_before < 0):
                    raise AuthError(f"invalid not_before for peer {peer!r} credential {kid!r}")
                if expires_at is not None and (not isinstance(expires_at, int) or isinstance(expires_at, bool) or expires_at <= 0):
                    raise AuthError(f"invalid expires_at for peer {peer!r} credential {kid!r}")
                if not_before is not None and expires_at is not None and expires_at <= not_before:
                    raise AuthError(f"expires_at must be after not_before for peer {peer!r} credential {kid!r}")
                key = (peer, kid)
                if key in result:
                    raise AuthError(f"duplicate credential kid {kid!r} for peer {peer!r}")
                result[key] = Credential(peer, kid, public_key, not_before, expires_at)
        return result

    def _stat_fingerprint(self) -> tuple[int, int, int]:
        st = self.token_file.stat()
        return (int(st.st_mtime_ns), int(st.st_size), int(getattr(st, "st_ino", 0)))

    def reload(self, *, force: bool = False) -> bool:
        """Atomically replace the active verifier set after a complete valid read."""
        with self._lock:
            try:
                fingerprint = self._stat_fingerprint()
            except OSError as exc:
                raise AuthError(f"cannot stat credential file: {exc}") from exc
            if not force and fingerprint == self._fingerprint:
                return False
            try:
                raw = json.loads(self.token_file.read_text(encoding="utf-8"))
            except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
                raise AuthError(f"cannot load credential file: {exc}") from exc
            parsed = self._parse(raw)
            try:
                after = self._stat_fingerprint()
            except OSError as exc:
                raise AuthError(f"cannot stat credential file after read: {exc}") from exc
            if after != fingerprint:
                raise AuthError("credential file changed while being read; use atomic replacement")
            self._credentials = parsed
            self._fingerprint = after
            return True

    def reload_if_changed(self) -> bool:
        return self.reload(force=False)

    def get_credential(self, peer_id: str, kid: str, *, now: int | None = None) -> Credential | None:
        self.reload_if_changed()
        now_i = int(time.time()) if now is None else int(now)
        with self._lock:
            cred = self._credentials.get((peer_id, kid))
        if cred is None or not cred.usable_at(now_i):
            return None
        return cred

    @staticmethod
    def _proof_message(peer_id: str, kid: str, server_nonce: bytes, client_nonce: bytes) -> bytes:
        peer = peer_id.encode("utf-8")
        kid_b = kid.encode("ascii")
        if len(peer) > 0xFFFF or len(kid_b) > 0xFF:
            raise AuthError("authentication identifier too long")
        if len(server_nonce) != 32 or len(client_nonce) != 32:
            raise AuthError("authentication nonces must be 32 bytes")
        return (
            AUTH_CONTEXT
            + len(peer).to_bytes(2, "big") + peer
            + len(kid_b).to_bytes(1, "big") + kid_b
            + server_nonce
            + client_nonce
        )

    @classmethod
    def client_signature(
        cls,
        peer_id: str,
        kid: str,
        token: str,
        server_nonce: bytes,
        client_nonce: bytes,
    ) -> str:
        msg = cls._proof_message(peer_id, kid, server_nonce, client_nonce)
        return cls.private_key_from_token(token).sign(msg).hex()

    @classmethod
    def verify_signature(
        cls,
        credential: Credential,
        *,
        server_nonce: bytes,
        client_nonce: bytes,
        signature_hex: str,
    ) -> bool:
        if not isinstance(signature_hex, str) or len(signature_hex) != 128:
            return False
        try:
            signature = bytes.fromhex(signature_hex)
        except ValueError:
            return False
        msg = cls._proof_message(credential.peer_id, credential.kid, server_nonce, client_nonce)
        try:
            Ed25519PublicKey.from_public_bytes(credential.public_key).verify(signature, msg)
        except (InvalidSignature, ValueError):
            return False
        return True

    def snapshot(self) -> tuple[Credential, ...]:
        with self._lock:
            return tuple(self._credentials.values())
