#!/usr/bin/env python3
"""
Aethel Vault — Zero-Dependency Auto-Updating Paid Plugin Delivery Server
Serves always-up-to-date paid plugin ZIPs (Windows x64, macOS Universal, Linux x64,
and auto-repacked All-Platforms bundle) behind 192-bit capability URLs for Gumroad buyers.
CI pushes new releases atomically via Bearer-authenticated PUT /vault/api/upload/<slug>/<file>.
"""

import hashlib
import hmac
import html
import json
import os
import re
import sys
import tempfile
import time
import urllib.parse
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

CONFIG_PATH = Path(os.environ.get("AETHEL_VAULT_CONFIG", "/etc/aethel-vault/config.json"))
DATA_DIR = Path(os.environ.get("AETHEL_VAULT_DATA", "/var/lib/aethel-vault"))
BIND_HOST = os.environ.get("AETHEL_VAULT_HOST", "127.0.0.1")
BIND_PORT = int(os.environ.get("AETHEL_VAULT_PORT", "8096"))
MAX_UPLOAD_BYTES = 250 * 1024 * 1024  # 250 MB safety cap

FILENAME_RE = re.compile(r"^[A-Za-z0-9._-]+\.zip$")
PLATFORM_ORDER = ("All-Platforms", "macOS-Universal", "Windows-x64", "Linux-x64")
PLATFORM_LABELS = {
    "All-Platforms": ("ALL PLATFORMS BUNDLE", "Windows x64 + macOS Universal + Linux x64"),
    "macOS-Universal": ("macOS UNIVERSAL", "Apple Silicon arm64 + Intel x86_64 · AUv2 / VST3 / CLAP / LV2"),
    "Windows-x64": ("WINDOWS x64", "Windows 10 / 11 · VST3 / CLAP / LV2"),
    "Linux-x64": ("LINUX x64", "x86_64 · VST3 / CLAP / LV2 (Zero OpenGL/WebView)"),
}


def load_config() -> dict:
    with CONFIG_PATH.open("r", encoding="utf-8") as f:
        return json.load(f)


def fmt_size(n: int) -> str:
    if n >= 1024 * 1024:
        return f"{n / (1024 * 1024):.2f} MB"
    if n >= 1024:
        return f"{n / 1024:.0f} KB"
    return f"{n} B"


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def manifest_path(slug: str) -> Path:
    return DATA_DIR / slug / "manifest.json"


def load_manifest(slug: str) -> dict:
    mp = manifest_path(slug)
    if mp.exists():
        try:
            with mp.open("r", encoding="utf-8") as f:
                return json.load(f)
        except Exception:
            pass
    return {"slug": slug, "version": "uninitialized", "updated_at": "", "files": {}}


def save_manifest(slug: str, data: dict) -> None:
    pdir = DATA_DIR / slug
    pdir.mkdir(parents=True, exist_ok=True)
    mp = pdir / "manifest.json"
    fd, tmp = tempfile.mkstemp(prefix=".manifest-", suffix=".tmp", dir=str(pdir))
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=2, ensure_ascii=False)
        os.chmod(tmp, 0o644)
        os.replace(tmp, mp)
    except Exception:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise


def platform_key(slug: str, filename: str) -> str:
    stem = filename[:-4] if filename.endswith(".zip") else filename
    prefix = slug + "-"
    if stem.startswith(prefix):
        return stem[len(prefix):]
    return stem


def sort_files(slug: str, files_dict: dict) -> list:
    items = []
    for fname, meta in files_dict.items():
        pk = platform_key(slug, fname)
        try:
            rank = PLATFORM_ORDER.index(pk)
        except ValueError:
            rank = 99
        items.append((rank, fname, pk, meta))
    items.sort(key=lambda x: (x[0], x[1]))
    return items


def repack_all_platforms(slug: str, version: str = "") -> dict:
    pdir = DATA_DIR / slug
    pdir.mkdir(parents=True, exist_ok=True)
    man = load_manifest(slug)
    if version:
        man["version"] = version
    platform_zips = []
    for plat in ("Windows-x64", "macOS-Universal", "Linux-x64"):
        candidate = pdir / f"{slug}-{plat}.zip"
        if candidate.is_file():
            platform_zips.append(candidate)
    if not platform_zips:
        return {"ok": False, "error": "no platform zips present"}

    out_name = f"{slug}-All-Platforms.zip"
    out_path = pdir / out_name
    fd, tmp = tempfile.mkstemp(prefix=".repack-", suffix=".zip", dir=str(pdir))
    os.close(fd)
    try:
        with zipfile.ZipFile(tmp, "w", compression=zipfile.ZIP_STORED) as zf:
            for pz in platform_zips:
                zf.write(pz, arcname=pz.name)
        os.chmod(tmp, 0o644)
        os.replace(tmp, out_path)
    except Exception:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise

    now_iso = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    man["updated_at"] = now_iso
    man.setdefault("files", {})[out_name] = {
        "size_bytes": out_path.stat().st_size,
        "sha256": sha256_file(out_path),
        "updated_at": now_iso,
        "contains": [pz.name for pz in platform_zips],
    }
    save_manifest(slug, man)
    return {
        "ok": True,
        "filename": out_name,
        "contains": [pz.name for pz in platform_zips],
        "size_bytes": man["files"][out_name]["size_bytes"],
        "sha256": man["files"][out_name]["sha256"],
        "version": man["version"],
    }


def render_download_page(slug: str, prod: dict, token: str, man: dict) -> bytes:
    title = html.escape(prod.get("title", slug))
    subtitle = html.escape(prod.get("subtitle", "Aethel Audio (Berlin) · Zero-DRM Native Plugin"))
    version = html.escape(man.get("version", "latest"))
    updated = html.escape(man.get("updated_at", ""))
    sorted_files = sort_files(slug, man.get("files", {}))

    rows_html = []
    for idx, (_rank, fname, pk, meta) in enumerate(sorted_files):
        fp = DATA_DIR / slug / fname
        if not fp.is_file():
            continue
        label, desc = PLATFORM_LABELS.get(pk, (pk.upper(), "Native plugin archive"))
        size_s = fmt_size(int(meta.get("size_bytes", fp.stat().st_size)))
        sha_short = html.escape(str(meta.get("sha256", ""))[:16])
        href = f"/vault/d/{urllib.parse.quote(token)}/{urllib.parse.quote(fname)}"
        primary_cls = " primary" if idx == 0 else ""
        rows_html.append(f"""
        <div class="dl-row{primary_cls}">
          <div class="dl-info">
            <div class="dl-label">{html.escape(label)}</div>
            <div class="dl-desc">{html.escape(desc)}</div>
            <div class="dl-meta">{html.escape(fname)} &middot; {size_s} &middot; SHA256 {sha_short}&hellip;</div>
          </div>
          <a class="dl-btn{primary_cls}" href="{href}">DOWNLOAD ZIP</a>
        </div>""")

    if not rows_html:
        rows_html.append("""
        <div class="empty">Build artifacts are currently syncing. Please refresh in a minute.</div>""")

    page = f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1" />
<meta name="robots" content="noindex,nofollow,noarchive" />
<meta name="referrer" content="no-referrer" />
<title>{title} — Aethel Vault ({version})</title>
<style>
  :root {{
    --bg: #0f1114; --panel: #171a1f; --border: #2a2f38;
    --ink: #eef1f5; --muted: #9aa3b2; --accent: #ff6b2b; --accent2: #22c55e;
  }}
  * {{ box-sizing: border-box; }}
  body {{
    margin: 0; padding: 28px 16px 48px; background: var(--bg); color: var(--ink);
    font-family: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace;
    line-height: 1.5;
  }}
  .wrap {{ max-width: 780px; margin: 0 auto; }}
  .head {{
    border: 1px solid var(--border); background: var(--panel); padding: 22px 24px;
    border-radius: 6px; margin-bottom: 18px;
  }}
  .kicker {{
    font-size: 11px; letter-spacing: 0.14em; color: var(--accent);
    text-transform: uppercase; margin-bottom: 6px;
  }}
  h1 {{ margin: 0 0 6px; font-size: 22px; font-weight: 700; letter-spacing: -0.01em; }}
  .sub {{ color: var(--muted); font-size: 13px; margin: 0 0 14px; }}
  .badges {{ display: flex; flex-wrap: wrap; gap: 8px; font-size: 11px; }}
  .badge {{
    border: 1px solid var(--border); background: #12151a; padding: 4px 9px;
    border-radius: 4px; color: var(--ink);
  }}
  .badge.live {{ border-color: rgba(34,197,94,.45); color: var(--accent2); }}
  .list {{ display: flex; flex-direction: column; gap: 10px; margin-bottom: 22px; }}
  .dl-row {{
    display: flex; align-items: center; justify-content: space-between; gap: 16px;
    border: 1px solid var(--border); background: var(--panel); padding: 15px 18px;
    border-radius: 6px;
  }}
  .dl-row.primary {{ border-color: rgba(255,107,43,.65); background: #1c1816; }}
  .dl-label {{ font-weight: 700; font-size: 13px; letter-spacing: 0.05em; }}
  .dl-desc {{ color: var(--muted); font-size: 12px; margin-top: 2px; }}
  .dl-meta {{ color: #717a89; font-size: 11px; margin-top: 4px; }}
  .dl-btn {{
    flex-shrink: 0; text-decoration: none; color: var(--ink);
    border: 1px solid var(--border); background: #222730;
    padding: 9px 14px; border-radius: 4px; font-size: 12px; font-weight: 700;
    letter-spacing: 0.06em;
  }}
  .dl-btn:hover {{ border-color: var(--ink); }}
  .dl-btn.primary {{ background: var(--accent); color: #111; border-color: var(--accent); }}
  .dl-btn.primary:hover {{ filter: brightness(1.08); }}
  .box {{
    border: 1px solid var(--border); background: var(--panel); padding: 16px 20px;
    border-radius: 6px; font-size: 12px; color: var(--muted);
  }}
  .box h2 {{ margin: 0 0 8px; font-size: 12px; color: var(--ink); letter-spacing: 0.1em; }}
  .box code {{ color: var(--ink); background: #111419; padding: 1px 5px; border-radius: 3px; }}
  .box ul {{ margin: 6px 0 0; padding-left: 18px; }}
  .box li {{ margin-bottom: 5px; }}
  .foot {{ margin-top: 18px; font-size: 11px; color: #6c7483; text-align: center; }}
  .foot a {{ color: var(--muted); }}
  .empty {{ padding: 20px; text-align: center; color: var(--muted); border: 1px dashed var(--border); border-radius: 6px; }}
  @media (max-width: 620px) {{
    .dl-row {{ flex-direction: column; align-items: stretch; }}
    .dl-btn {{ text-align: center; }}
  }}
</style>
</head>
<body>
<div class="wrap">
  <div class="head">
    <div class="kicker">AETHEL AUDIO (BERLIN) // BUYER VAULT · ALWAYS LATEST BUILD</div>
    <h1>{title}</h1>
    <p class="sub">{subtitle}</p>
    <div class="badges">
      <span class="badge live">LIVE RELEASE: {version}</span>
      <span class="badge">ZERO DRM · NO ACTIVATION</span>
      {"<span class='badge'>UPDATED: " + updated + "</span>" if updated else ""}
    </div>
  </div>

  <div class="list">
    {''.join(rows_html)}
  </div>

  <div class="box">
    <h2>INSTALL PATHS (COPY PLUGIN BUNDLE &amp; RESCAN DAW)</h2>
    <ul>
      <li><strong>Windows x64:</strong> <code>C:\\Program Files\\Common Files\\VST3\\</code> &middot; <code>C:\\Program Files\\Common Files\\CLAP\\</code> &middot; <code>C:\\Program Files\\Common Files\\LV2\\</code></li>
      <li><strong>macOS Universal (arm64 + x86_64):</strong> <code>~/Library/Audio/Plug-Ins/Components/</code> (AUv2) &middot; <code>.../VST3/</code> &middot; <code>.../CLAP/</code> &middot; <code>.../LV2/</code></li>
      <li><strong>Linux x64:</strong> <code>~/.vst3/</code> &middot; <code>~/.clap/</code> &middot; <code>~/.lv2/</code></li>
    </ul>
    <p style="margin:10px 0 0;">Bookmark this link or reopen it anytime from your Gumroad Library &mdash; every future update is automatically synced here.</p>
  </div>

  <div class="foot">
    Aethel Audio Berlin &middot; <a href="https://audio.aethelburg.network/" target="_blank" rel="noreferrer">audio.aethelburg.network</a>
  </div>
</div>
</body>
</html>"""
    return page.encode("utf-8")


class VaultHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt: str, *args) -> None:
        # Redact capability tokens in access logs!
        msg = fmt % args
        msg = re.sub(r"(/vault/d/)[^/\s]+", r"\1<REDACTED>", msg)
        sys.stderr.write(f"[aethel-vault] {self.address_string()} {msg}\n")

    def send_security_headers(self) -> None:
        self.send_header("X-Robots-Tag", "noindex, nofollow, noarchive")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("X-Content-Type-Options", "nosniff")

    def send_json(self, status: int, obj: dict) -> None:
        body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_security_headers()
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def send_text(self, status: int, msg: str) -> None:
        body = (msg + "\n").encode("utf-8")
        self.send_response(status)
        self.send_security_headers()
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def check_upload_auth(self, cfg: dict) -> bool:
        expected = cfg.get("upload_token", "")
        auth = self.headers.get("Authorization", "")
        if not expected or not auth.startswith("Bearer "):
            return False
        got = auth[7:].strip()
        return hmac.compare_digest(got, expected)

    def find_product_by_token(self, cfg: dict, token: str):
        if not token:
            return None, None
        for slug, prod in cfg.get("products", {}).items():
            tok = prod.get("token", "")
            if tok and hmac.compare_digest(token, tok):
                return slug, prod
        return None, None

    def do_GET(self) -> None:
        self._handle_get_or_head(head_only=False)

    def do_HEAD(self) -> None:
        self._handle_get_or_head(head_only=True)

    def _handle_get_or_head(self, head_only: bool) -> None:
        parsed = urllib.parse.urlsplit(self.path)
        path = parsed.path
        cfg = load_config()

        if path in ("/vault/health", "/vault/health/"):
            summary = {}
            for slug in cfg.get("products", {}):
                man = load_manifest(slug)
                summary[slug] = {
                    "version": man.get("version", ""),
                    "updated_at": man.get("updated_at", ""),
                    "files": sorted(man.get("files", {}).keys()),
                }
            self.send_json(200, {"ok": True, "service": "aethel-vault", "products": summary})
            return

        # Buyer portal: /vault/d/<token> or /vault/d/<token>/ or /vault/d/<token>/<filename>.zip
        if path.startswith("/vault/d/"):
            rest = path[len("/vault/d/"):]
            parts = [p for p in rest.split("/") if p]
            if not parts:
                self.send_text(404, "Not found")
                return
            token = urllib.parse.unquote(parts[0])
            slug, prod = self.find_product_by_token(cfg, token)
            if not slug:
                self.send_text(404, "Not found")
                return

            man = load_manifest(slug)
            if len(parts) == 1:
                body = render_download_page(slug, prod, token, man)
                self.send_response(200)
                self.send_security_headers()
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Cache-Control", "no-store")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                if not head_only:
                    self.wfile.write(body)
                return

            if len(parts) == 2:
                fname = urllib.parse.unquote(parts[1])
                if not FILENAME_RE.match(fname):
                    self.send_text(400, "Invalid filename")
                    return
                fp = (DATA_DIR / slug / fname).resolve()
                root = (DATA_DIR / slug).resolve()
                if fp.parent != root or not fp.is_file():
                    self.send_text(404, "File not found")
                    return
                st = fp.stat()
                ver = re.sub(r"[^A-Za-z0-9._-]", "", man.get("version", ""))
                dl_name = fname
                if ver and fname.startswith(slug + "-") and ver not in fname:
                    dl_name = f"{slug}-{ver}-{fname[len(slug) + 1:]}"
                self.send_response(200)
                self.send_security_headers()
                self.send_header("Content-Type", "application/zip")
                self.send_header("Content-Disposition", f'attachment; filename="{dl_name}"')
                self.send_header("Cache-Control", "private, max-age=60")
                self.send_header("Content-Length", str(st.st_size))
                sha = man.get("files", {}).get(fname, {}).get("sha256", "")
                if sha:
                    self.send_header("ETag", f'"{sha[:24]}"')
                self.end_headers()
                if not head_only:
                    with fp.open("rb") as f:
                        while True:
                            chunk = f.read(65536)
                            if not chunk:
                                break
                            self.wfile.write(chunk)
                return

        self.send_text(404, "Not found")

    def do_PUT(self) -> None:
        parsed = urllib.parse.urlsplit(self.path)
        path = parsed.path
        qs = urllib.parse.parse_qs(parsed.query)
        cfg = load_config()

        if not self.check_upload_auth(cfg):
            self.send_json(401, {"ok": False, "error": "unauthorized"})
            return

        # PUT /vault/api/upload/<slug>/<filename>.zip?version=plugin-v1.3.6
        prefix = "/vault/api/upload/"
        if not path.startswith(prefix):
            self.send_json(404, {"ok": False, "error": "unknown endpoint"})
            return
        parts = [p for p in path[len(prefix):].split("/") if p]
        if len(parts) != 2:
            self.send_json(400, {"ok": False, "error": "expected /vault/api/upload/<slug>/<filename>.zip"})
            return
        slug, fname = urllib.parse.unquote(parts[0]), urllib.parse.unquote(parts[1])
        if slug not in cfg.get("products", {}):
            self.send_json(400, {"ok": False, "error": f"unknown product slug: {slug}"})
            return
        if not FILENAME_RE.match(fname):
            self.send_json(400, {"ok": False, "error": f"invalid filename: {fname}"})
            return

        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            length = 0
        if length <= 0 or length > MAX_UPLOAD_BYTES:
            self.send_json(413, {"ok": False, "error": f"invalid content-length: {length}"})
            return

        pdir = DATA_DIR / slug
        pdir.mkdir(parents=True, exist_ok=True)
        fd, tmp = tempfile.mkstemp(prefix=".up-", suffix=".zip", dir=str(pdir))
        h = hashlib.sha256()
        remaining = length
        try:
            with os.fdopen(fd, "wb") as f:
                while remaining > 0:
                    chunk = self.rfile.read(min(65536, remaining))
                    if not chunk:
                        break
                    f.write(chunk)
                    h.update(chunk)
                    remaining -= len(chunk)
            if remaining != 0:
                os.unlink(tmp)
                self.send_json(400, {"ok": False, "error": "incomplete upload"})
                return
            if not zipfile.is_zipfile(tmp):
                os.unlink(tmp)
                self.send_json(400, {"ok": False, "error": "uploaded file is not a valid ZIP"})
                return
            os.chmod(tmp, 0o644)
            dst = pdir / fname
            os.replace(tmp, dst)
        except Exception as e:
            try:
                os.unlink(tmp)
            except OSError:
                pass
            self.send_json(500, {"ok": False, "error": str(e)})
            return

        version = (qs.get("version", [""])[0] or "").strip()
        now_iso = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
        man = load_manifest(slug)
        if version:
            man["version"] = version
        man["updated_at"] = now_iso
        man.setdefault("files", {})[fname] = {
            "size_bytes": length,
            "sha256": h.hexdigest(),
            "updated_at": now_iso,
        }
        save_manifest(slug, man)
        self.send_json(200, {
            "ok": True,
            "slug": slug,
            "filename": fname,
            "version": man["version"],
            "size_bytes": length,
            "sha256": h.hexdigest(),
        })

    def do_POST(self) -> None:
        parsed = urllib.parse.urlsplit(self.path)
        path = parsed.path
        qs = urllib.parse.parse_qs(parsed.query)
        cfg = load_config()

        if not self.check_upload_auth(cfg):
            self.send_json(401, {"ok": False, "error": "unauthorized"})
            return

        # Consume any request body cleanly
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if length > 0:
                self.rfile.read(min(length, 65536))
        except ValueError:
            pass

        prefix = "/vault/api/repack/"
        if path.startswith(prefix):
            slug = urllib.parse.unquote(path[len(prefix):].strip("/"))
            if slug not in cfg.get("products", {}):
                self.send_json(400, {"ok": False, "error": f"unknown product slug: {slug}"})
                return
            version = (qs.get("version", [""])[0] or "").strip()
            res = repack_all_platforms(slug, version=version)
            self.send_json(200 if res.get("ok") else 400, res)
            return

        self.send_json(404, {"ok": False, "error": "unknown endpoint"})


def main() -> None:
    DATA_DIR.mkdir(parents=True, exist_ok=True)
    srv = ThreadingHTTPServer((BIND_HOST, BIND_PORT), VaultHandler)
    sys.stderr.write(f"[aethel-vault] listening on http://{BIND_HOST}:{BIND_PORT} (data={DATA_DIR})\n")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        srv.server_close()


if __name__ == "__main__":
    main()
