#!/usr/bin/env python3
"""Firmware-Updates für OWUI Ink signieren (Ed25519).

Das Gerät installiert nur Images, deren Manifest mit dem passenden privaten Schlüssel signiert ist.
Der öffentliche Schlüssel steht in firmware/ota_signing_key.pub und wird in die Firmware gebaut.

  # einmalig: Schlüsselpaar erzeugen (privaten Schlüssel NIE ins Repo legen)
  python3 tools/ota/ota_sign.py keygen --out ~/.owui-ink/ota_signing_key
  # Image signieren und für den Hub ablegen (<hub-daten>/firmware/<version>/)
  python3 tools/ota/ota_sign.py sign firmware/build/owui-ink.bin --version 0.11.0 \\
      --key ~/.owui-ink/ota_signing_key --publish /pfad/zu/hub-daten/firmware

Der private Schlüssel kann auch über die Umgebungsvariable OTA_SIGNING_KEY (64 Hex-Zeichen) kommen,
z. B. als GitHub-Secret in der CI.
Benötigt: pip install cryptography
"""
import argparse
import base64
import hashlib
import json
import os
import pathlib
import shutil
import sys

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey


def signed_message(version: str, size: int, sha256_hex: str) -> bytes:
    """Muss Zeichen für Zeichen OtaSignedMessage() in core/src/firmware_update.cc entsprechen."""
    return f"owui-ink-firmware\nversion={version}\nsize={size}\nsha256={sha256_hex}\n".encode()


def load_key(path: str | None) -> Ed25519PrivateKey:
    hexkey = os.environ.get("OTA_SIGNING_KEY", "").strip()
    if path:
        hexkey = pathlib.Path(path).expanduser().read_text().strip()
    if len(hexkey) != 64:
        sys.exit("Privater Schlüssel fehlt (--key oder OTA_SIGNING_KEY, 64 Hex-Zeichen).")
    return Ed25519PrivateKey.from_private_bytes(bytes.fromhex(hexkey))


def public_hex(key: Ed25519PrivateKey) -> str:
    return key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw).hex()


def cmd_keygen(a):
    out = pathlib.Path(a.out).expanduser()
    if out.exists():
        sys.exit(f"{out} existiert schon – nicht überschrieben.")
    key = Ed25519PrivateKey.generate()
    seed = key.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw,
                             serialization.NoEncryption()).hex()
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(seed + "\n")
    out.chmod(0o600)
    print(f"Privater Schlüssel: {out} (geheim halten, nicht ins Repo)")
    print("Öffentlicher Schlüssel (in firmware/ota_signing_key.pub eintragen):")
    print(public_hex(key))


def cmd_sign(a):
    image = pathlib.Path(a.image)
    data = image.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    key = load_key(a.key)
    sig = base64.b64encode(key.sign(signed_message(a.version, len(data), sha))).decode()
    sig_file = image.with_name(image.name + ".sig")
    sig_file.write_text(sig + "\n")
    print(f"{image.name}: {len(data)} Bytes, sha256 {sha}")
    print(f"Signatur: {sig_file}  (öffentlicher Schlüssel {public_hex(key)})")
    if a.publish:
        dest = pathlib.Path(a.publish).expanduser() / a.version
        dest.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(image, dest / "owui-ink.bin")
        shutil.copyfile(sig_file, dest / "owui-ink.bin.sig")
        if a.notes:
            (dest / "meta.json").write_text(json.dumps({"notes": a.notes}, ensure_ascii=False))
        print(f"Für den Hub abgelegt: {dest}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    k = sub.add_parser("keygen", help="Schlüsselpaar erzeugen")
    k.add_argument("--out", required=True)
    k.set_defaults(fn=cmd_keygen)
    s = sub.add_parser("sign", help="Image signieren")
    s.add_argument("image")
    s.add_argument("--version", required=True)
    s.add_argument("--key")
    s.add_argument("--publish", help="Firmware-Ordner des Hubs")
    s.add_argument("--notes", default="")
    s.set_defaults(fn=cmd_sign)
    a = ap.parse_args()
    a.fn(a)


if __name__ == "__main__":
    main()
