from __future__ import annotations

import argparse
import json
import secrets
import sys
import time
from .auth import AuthBackend, KID_RE


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate/derive an EChat relay credential")
    parser.add_argument("--kid", default=None, help="credential key id (default: generated)")
    parser.add_argument("--expires-in-days", type=int, default=None, help="optional credential lifetime")
    parser.add_argument(
        "--token-stdin", action="store_true",
        help="derive verifier from an existing token read from stdin; raw token is not printed",
    )
    args = parser.parse_args()

    kid = args.kid or ("k-" + secrets.token_hex(6))
    if not KID_RE.fullmatch(kid):
        parser.error("--kid must match [A-Za-z0-9._-]{1,64}")
    if args.expires_in_days is not None and args.expires_in_days <= 0:
        parser.error("--expires-in-days must be positive")

    if args.token_stdin:
        token = sys.stdin.readline().rstrip("\r\n")
        if not token:
            parser.error("--token-stdin received an empty token")
    else:
        token = secrets.token_urlsafe(32)

    entry: dict[str, object] = {"kid": kid, "public_key": AuthBackend.public_key_from_token(token)}
    if args.expires_in_days is not None:
        entry["expires_at"] = int(time.time()) + args.expires_in_days * 86400

    if not args.token_stdin:
        print(f"token={token}")
    print("credential=" + json.dumps(entry, separators=(",", ":")))


if __name__ == "__main__":
    main()
