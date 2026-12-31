#!/usr/bin/env python3
"""
Push local paid flagship ZIPs (or an unpacked GitHub Actions artifact folder)
to Aethel Vault and trigger All-Platforms repacking.
Usage:
  python3 tools/aethel_vault/push_to_vault.py --version plugin-v1.3.6 <zip_or_dir> [...]
"""

import argparse
import json
import os
import sys
import tempfile
import urllib.parse
import urllib.request
import zipfile
from pathlib import Path

SLUGS = ("Aethel-KOERPER", "Aethel-ODE-COMP", "Aethel-ZERFALL")
PLATS = ("Windows-x64", "macOS-Universal", "Linux-x64")
VAULT_BASE = os.environ.get("AETHEL_VAULT_URL", "https://feed.aethelburg.network/vault")
DEFAULT_CFG = Path.home() / ".config/aethel-audio/vault_config.json"


def load_upload_token() -> str:
    tok = os.environ.get("AETHEL_VAULT_UPLOAD_KEY", "").strip()
    if tok:
        return tok
    if DEFAULT_CFG.is_file():
        return json.loads(DEFAULT_CFG.read_text()).get("upload_token", "").strip()
    raise SystemExit("Missing AETHEL_VAULT_UPLOAD_KEY or ~/.config/aethel-audio/vault_config.json")


def api_call(method: str, path: str, token: str, data: bytes | None = None) -> dict:
    req = urllib.request.Request(
        VAULT_BASE + path,
        data=data,
        method=method,
        headers={"Authorization": f"Bearer {token}", "User-Agent": "aethel-vault-cli"},
    )
    with urllib.request.urlopen(req, timeout=120) as r:
        return json.loads(r.read().decode("utf-8"))


def collect_zips(inputs: list[str], tmp_dir: Path) -> list[Path]:
    found: list[Path] = []
    for raw in inputs:
        p = Path(raw).expanduser()
        if p.is_dir():
            for z in sorted(p.rglob("*.zip")):
                found.append(z)
        elif p.is_file() and p.suffix.lower() == ".zip":
            # If it's a wrapper artifact zip containing platform zips, unpack it
            if any(p.name == f"{s}-{pl}.zip" for s in SLUGS for pl in PLATS):
                found.append(p)
            else:
                with zipfile.ZipFile(p, "r") as zf:
                    zf.extractall(tmp_dir / p.stem)
                for z in sorted((tmp_dir / p.stem).rglob("*.zip")):
                    found.append(z)
    return found


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", required=True, help="Release tag, e.g. plugin-v1.3.6")
    ap.add_argument("inputs", nargs="+", help="ZIP files or directories containing platform ZIPs")
    args = ap.parse_args()
    token = load_upload_token()

    with tempfile.TemporaryDirectory(prefix="aethel-vault-push-") as td:
        zips = collect_zips(args.inputs, Path(td))
        touched = set()
        for z in zips:
            for slug in SLUGS:
                for plat in PLATS:
                    target_name = f"{slug}-{plat}.zip"
                    if z.name == target_name:
                        print(f"[UPLOAD] {target_name} ({z.stat().st_size} B) ...")
                        res = api_call(
                            "PUT",
                            f"/api/upload/{slug}/{target_name}?version={urllib.parse.quote(args.version)}",
                            token,
                            data=z.read_bytes(),
                        )
                        print("  ->", res)
                        touched.add(slug)
        for slug in sorted(touched):
            print(f"[REPACK] {slug} ...")
            res = api_call("POST", f"/api/repack/{slug}?version={urllib.parse.quote(args.version)}", token, data=b"")
            print("  ->", res)
        if not touched:
            print("No matching paid flagship platform ZIPs found!", file=sys.stderr)
            sys.exit(1)


if __name__ == "__main__":
    main()
