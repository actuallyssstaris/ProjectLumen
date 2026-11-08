#!/usr/bin/env python3
"""Makes an Ed25519 key pair for signing AniketosHEN updates (docs/update.md).

usage: tools/gen_update_key.py <private key .pem>

Writes the private key (mode 600; it refuses to overwrite a file) and prints
the raw public key as 64 hex characters: ONION_UPDATE_PRODUCTION_PUBKEY_HEX in
source/include/onion/update_key.h for the release key, or
ANIKETOSHEN_UPDATE_PUBKEY for a test build. Keep private keys out of the
repository. Uses the cryptography package when installed, else the openssl
command (OPENSSL overrides which one)."""
import os
import pathlib
import subprocess
import sys


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = pathlib.Path(sys.argv[1])
    if path.exists():
        sys.exit(f"{path} exists: not overwritten")
    path.parent.mkdir(parents=True, exist_ok=True)
    try:
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
        key = Ed25519PrivateKey.generate()
        pem = key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                serialization.NoEncryption())
        raw = key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    except ImportError:
        openssl = os.environ.get("OPENSSL", "openssl")
        pem = subprocess.run([openssl, "genpkey", "-algorithm", "ed25519"], check=True,
                             capture_output=True).stdout
        der = subprocess.run([openssl, "pkey", "-pubout", "-outform", "DER"], input=pem, check=True,
                             capture_output=True).stdout
        raw = der[-32:]  # SubjectPublicKeyInfo ends with the 32 raw key bytes
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(pem)
    print(f"private key: {path} (keep it out of the repository)", file=sys.stderr)
    print(raw.hex())


if __name__ == "__main__":
    main()
