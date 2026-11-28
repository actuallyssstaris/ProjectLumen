#!/usr/bin/env python3
"""Fake PS5 for working on the web UI without a console.

Serves the Connect site and answers /api/v1 with made-up data, including a
live telemetry stream. Shapes follow docs/remote-api.md.

    python tools/mock-ps5/mock_ps5.py [port]
"""
import json
import math
import random
import sys
import time
from http.server import ThreadingHTTPServer, SimpleHTTPRequestHandler
from pathlib import Path

SITE = Path(__file__).resolve().parents[2] / "source/util/assets/connect_site"
START = time.time()

GAMES = [
    ("PPSA01341", "Astro's Playroom", "01.003.000"),
    ("PPSA03016", "Ratchet & Clank: Rift Apart", "01.004.000"),
    ("CUSA00419", "Bloodborne", "01.09"),
]
running = {"title_id": GAMES[0][0], "app_id": 101}

payloads = [
    {"id": "p3f2a9c0d1b2e4f56", "name": "ftpsrv.elf", "location": "internal",
     "size": 81234, "running": True, "starting": False, "autostart": True,
     "priority": 999, "delay": 0, "removable": True,
     "catalog": {"name": "ftpsrv", "version": "1.2", "source": "Lumen Payloads"}},
    {"id": "p11aa22bb33cc44dd", "name": "ps5debug.elf", "location": "usb0",
     "size": 402112, "running": False, "starting": False, "autostart": False,
     "priority": 500, "delay": 0, "removable": False, "catalog": None},
]
plugins = [
    {"id": "dev.lumen.ftp", "name": "FTP", "version": "1.0.0", "running": True, "autostart": False},
    {"id": "dev.lumen.link", "name": "Lumen Link", "version": "0.1.0", "running": False, "autostart": False},
]


def live():
    t = time.time() - START
    used = 5200 + int(400 * math.sin(t / 20))
    return {
        "cpu_temperature_c": 50 + int(4 * math.sin(t / 15)) + random.randint(0, 1),
        "soc_temperature_c": 57 + int(3 * math.sin(t / 18)),
        "fan_percent": 30 + int(5 * math.sin(t / 25)),
        "memory_total_mb": 16384, "memory_used_mb": used, "memory_free_mb": 16384 - used,
        "storage_total_bytes": 825 * 10**9, "storage_used_bytes": 412 * 10**9,
        "storage_free_bytes": 413 * 10**9, "uptime_seconds": int(t) + 3600,
        "local_ip": "192.168.1.40", "shell_fps": 60, "sampled_at_ms": int(time.time() * 1000),
    }


def app(tid, name, ver):
    return {"title_id": tid, "name": name, "version": ver,
            "platform": "ps4" if tid.startswith("CUSA") else "ps5",
            "icon": f"/api/v1/apps/{tid}/icon", "hidden": False,
            "running": tid == running["title_id"], "size": 48 * 10**9}


def route(path):
    p = path.split("?")[0].removeprefix("/api/v1")
    if p == "/health":
        return {"name": "Lumen", "version": "0.1.0-dev", "api": 1, "pin": False,
                "trust_all": True, "shellui": True, "lang": "en-US"}
    if p == "/session":
        return {"authed": True, "pin": False, "session": True, "approved": True,
                "approval_expires_in": 0, "trust_all": True, "device": False,
                "device_expires_in": 0, "device_label": ""}
    if p == "/console":
        g = next(g for g in GAMES if g[0] == running["title_id"]) if running["title_id"] else None
        return {"model": "CFI-1216A", "firmware": "13.60", "cpu_threads": 16,
                "cpu_frequency_hz": 3500000000, "disc_drive": True,
                "hen_version": "0.1.0-dev", "ip": "192.168.1.40",
                "game": {"title_id": g[0], "version": g[2], "platform": "ps5", "fps": 60} if g else None,
                "live": live(), "services": {"daemon": True, "kstuff": True, "toolbox": True},
                "update": {"installed": "0.1.0-dev", "available": "", "newer": False,
                           "downloaded": False, "running": False},
                "shellui": True}
    if p == "/apps":
        return {"items": [app(*g) for g in GAMES], "running": running if running["title_id"] else None,
                "scanned_at": int(START)}
    if p == "/payloads":
        return {"autostart_enabled": True, "items": payloads}
    if p == "/plugins":
        return plugins
    if p == "/cheats":
        return {"items": [{"title_id": g[0], "name": g[1], "platform": "ps5", "icon": f"/api/v1/apps/{g[0]}/icon",
                           "version": g[2], "versions": [g[2]], "match": True, "files": 2,
                           "running": g[0] == running["title_id"]} for g in GAMES[:2]],
                "running": running["title_id"], "collection": {"titles": 2841, "files": 6120}}
    if p == "/catalog":
        return {"sources": [{"id": "1a2b3c4d", "name": "Lumen Payloads", "url": "https://example/payloads.json",
                             "builtin": True, "fetched_at": int(START)}],
                "items": [{"source": "1a2b3c4d", "id": "ftpsrv", "name": "ftpsrv", "version": "1.2",
                           "category": "Tools", "description": "FTP server", "updated": "2026-10-01",
                           "insecure": False, "unsupported": False, "installed": True,
                           "identity": "p3f2a9c0d1b2e4f56", "installed_version": "1.2",
                           "autostart": True, "update": False}], "task": None}
    if p == "/console/look":
        return {"background": {"kind": "none", "url": None, "type": None},
                "particles": {"enabled": False}}
    if p.startswith("/files/list"):
        return {"path": "/data", "items": [
            {"name": "lumen", "dir": True, "size": 0, "mtime": int(START)},
            {"name": "homebrew", "dir": True, "size": 0, "mtime": int(START)}]}
    if p in ("/sprx", "/devices", "/consoles", "/trophies", "/saves"):
        return {"items": []}
    return {}


class Handler(SimpleHTTPRequestHandler):
    def __init__(self, *a, **k):
        super().__init__(*a, directory=str(SITE), **k)

    def log_message(self, *a):
        pass

    def send_json(self, obj, code=200):
        body = json.dumps({"data": obj}).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def events(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        try:
            self.wfile.write(b"event: ready\ndata: {}\n\n")
            while True:
                self.wfile.write(f"event: telemetry\ndata: {json.dumps(live())}\n\n".encode())
                self.wfile.flush()
                time.sleep(1)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def do_GET(self):
        if self.path.startswith("/api/v1/events"):
            return self.events()
        if self.path.startswith("/api/v1/apps/") and self.path.endswith("/icon"):
            self.send_response(404)
            self.end_headers()
            return
        if self.path.startswith("/api/"):
            return self.send_json(route(self.path))
        if self.path.split("?")[0].split("#")[0] == "/tv":
            body = (Path(__file__).parent / "tv.html").read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.end_headers()
            self.wfile.write(body)
            return
        return super().do_GET()

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        self.rfile.read(n)
        if self.path.endswith("/close"):
            running["title_id"] = None
        elif self.path.endswith("/launch"):
            running["title_id"] = self.path.split("/")[-2]
        self.send_json(route(self.path) if self.path.endswith("/session") else {"ok": True})

    do_PATCH = do_PUT = do_DELETE = do_POST


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 5055
    print(f"mock PS5 on http://127.0.0.1:{port}")
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
