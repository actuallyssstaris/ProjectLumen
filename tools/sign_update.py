#!/usr/bin/env python3
"""Signs an AniketosHEN.elf build for the automatic update (docs/update.md).

usage: tools/sign_update.py [--expect-pubkey HEX] [--ready DIR] <AniketosHEN.elf> <version> <private key .pem>

Checks the ELF (magic, at most 64 MiB, built as <version>: it must contain
"AniketosHEN version=<version>;"), signs "AniketosHEN|<version>|<size>|<sha256>"
with Ed25519 and prints {"version", "size", "sha256", "sig"} as JSON.

--expect-pubkey  refuse unless the key's public half is HEX (64 hex characters)
--ready DIR      also write DIR/AniketosHEN.elf and DIR/ready.json, the files
                 util stages in /data/AniketosHEN/update/ (for test consoles)

Uses the cryptography package when installed, else the openssl command
(OPENSSL overrides which one). The key never goes into the repository."""
import argparse
import base64
import hashlib
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time

MAX_SIZE = 64 << 20


def openssl():
    return os.environ.get("OPENSSL", "openssl")


def sign(key_path, message):
    try:
        from cryptography.hazmat.primitives.serialization import load_pem_private_key
        return load_pem_private_key(key_path.read_bytes(), None).sign(message)
    except ImportError:
        # Ed25519 signs the whole message: OpenSSL 4 maps -in, so a real file, not a pipe.
        with tempfile.NamedTemporaryFile() as f:
            f.write(message)
            f.flush()
            return subprocess.run([openssl(), "pkeyutl", "-sign", "-rawin", "-inkey", str(key_path),
                                   "-in", f.name], check=True, capture_output=True).stdout


def public_key(key_path):
    try:
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.serialization import load_pem_private_key
        key = load_pem_private_key(key_path.read_bytes(), None).public_key()
        return key.public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    except ImportError:
        der = subprocess.run([openssl(), "pkey", "-in", str(key_path), "-pubout", "-outform", "DER"],
                             check=True, capture_output=True).stdout
        return der[-32:]


def main():
    parser = argparse.ArgumentParser(usage=__doc__)
    parser.add_argument("--expect-pubkey")
    parser.add_argument("--ready", type=pathlib.Path)
    parser.add_argument("elf", type=pathlib.Path)
    parser.add_argument("version")
    parser.add_argument("key", type=pathlib.Path)
    args = parser.parse_args()

    version = args.version
    if not re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._+-]{0,31}", version) or version[0] in "vV" \
            or not re.search(r"[0-9]", version):
        sys.exit(f"invalid version: {version} (no leading v, at most 32 characters)")
    if args.expect_pubkey and public_key(args.key).hex() != args.expect_pubkey.lower():
        sys.exit(f"{args.key} is not the key consoles trust ({args.expect_pubkey})")
    elf = args.elf.read_bytes()
    if elf[:4] != b"\x7fELF":
        sys.exit(f"{args.elf} is not an ELF")
    if len(elf) > MAX_SIZE:
        sys.exit(f"{args.elf} is larger than 64 MiB")
    # The unpacker starts a staged build only when it carries this tag.
    if f"AniketosHEN version={version};".encode() not in elf:
        sys.exit(f"{args.elf} was not built as {version} (ANIKETOSHEN_VERSION)")
    sha = hashlib.sha256(elf).hexdigest()
    sig = sign(args.key, f"AniketosHEN|{version}|{len(elf)}|{sha}".encode())
    if len(sig) != 64:
        sys.exit("signing failed")
    signed = {"version": version, "size": len(elf), "sha256": sha,
              "sig": base64.b64encode(sig).decode()}
    if args.ready:
        args.ready.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(args.elf, args.ready / "AniketosHEN.elf")
        ready = {"format": 1, **signed, "summary": f"AniketosHEN {version}",
                 "downloaded_at": int(time.time())}
        (args.ready / "ready.json").write_text(json.dumps(ready, indent=2) + "\n")
        print(f"{args.ready}: AniketosHEN.elf + ready.json for /data/AniketosHEN/update/",
              file=sys.stderr)
    print(json.dumps(signed))


if __name__ == "__main__":
    main()
