#!/usr/bin/env python3
"""Shows the game running on your PS5 (AniketosHEN) as Discord Rich Presence.

usage: aniketos_presence.py [--host IP[:PORT]] [--pin PIN] [--app-id ID]
                            [--idle-text TEXT] [--scan] [--config FILE] [-v]

Finds the console on the network by itself (mDNS, _aniketos._tcp), follows
the running game through the console's web API (GET /api/v1/presence and the
`presence` event; the title-id lines on TCP port 8000 when the API has no
presence) and sets the activity through the Discord desktop app's local IPC
socket. No Discord login or token: only the Discord app running on this PC and
an Application ID (public, not a secret). Standard library only, Python 3.9+.

--host       console address (skips discovery); remembered for next time
--pin        the console's Connect PIN, when one is set
--app-id     Discord Application ID (saved in the config file)
--idle-text  text shown while no game runs (default: no activity)
--scan       list the consoles found on the network and exit
--config     config file (default: AniketosPresence/config.json in the
             user's config folder)
"""
import argparse
import http.client
import json
import logging
import os
import re
import socket
import struct
import sys
import threading
import time
import uuid
from pathlib import Path

# TODO(owner): put the Application ID of the Discord application here
# (https://discord.com/developers/applications -> New Application ->
# General Information -> Application ID; see README.md). It is public, not a
# secret. Until then every user has to pass --app-id once.
DEFAULT_APP_ID = "1569318792855552081"

API_PORT = 5055  # Toolbox -> Connect from PC & Phone default
LINES_PORT = 8000  # one title id (or "No game running") per line
MDNS_ADDR = ("224.0.0.251", 5353)
SERVICE = "_aniketos._tcp.local"
SILENCE = 45  # the event stream pings every 15 s; this long without bytes = dead
TICK = 5  # socket read timeout: how often the loop looks at stop/Discord
RESCAN = 60  # idle with several consoles: look again which one plays
DISCORD_RETRY = 15
OFF = False  # presence state: switched off on the console (clear, no idle text)
TITLE_ID = re.compile(r"^[A-Z]{4}\d{5}$")

log = logging.getLogger("aniketos_presence")


class ConsoleError(Exception):
    pass


class PinError(ConsoleError):
    """Missing or wrong PIN: retrying would only lock the console's login."""


# ---------------------------------------------------------------- config

def default_config_path():
    if os.name == "nt":
        base = Path(os.environ.get("APPDATA") or Path.home())
    elif sys.platform == "darwin":
        base = Path.home() / "Library" / "Application Support"
    else:
        base = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
    return base / "AniketosPresence" / "config.json"


def load_config(path):
    try:
        with open(path, encoding="utf-8") as f:
            data = json.load(f)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def save_config(path, **values):
    data = load_config(path)
    if all(data.get(k) == v for k, v in values.items()):
        return
    data.update(values)
    try:
        Path(path).parent.mkdir(parents=True, exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            json.dump(data, f, indent=2)
    except OSError as e:
        log.warning("Could not save %s: %s", path, e)


def split_host(text, default_port=API_PORT):
    host, sep, port = text.strip().rpartition(":")
    return (host, int(port)) if sep and port.isdigit() else (text.strip(), default_port)


# ---------------------------------------------------------------- mDNS

def mdns_query(name=SERVICE, qtype=12):
    """One question, plain QM; sent from a random port so the console answers
    us directly (legacy unicast, RFC 6762 6.7) and port 5353 stays free."""
    q = b"".join(bytes([len(p)]) + p.encode() for p in name.split(".")) + b"\0"
    return struct.pack(">6H", 0, 0, 1, 0, 0, 0) + q + struct.pack(">2H", qtype, 1)


def _read_name(buf, pos):
    labels, jumps, end = [], 0, None
    while True:
        if pos >= len(buf):
            raise ValueError("name runs past the packet")
        n = buf[pos]
        if n & 0xC0 == 0xC0:
            if pos + 1 >= len(buf) or jumps > 20:
                raise ValueError("bad name pointer")
            if end is None:
                end = pos + 2
            pos = ((n & 0x3F) << 8) | buf[pos + 1]
            jumps += 1
        elif n == 0:
            return ".".join(labels), (end if end is not None else pos + 1)
        else:
            labels.append(buf[pos + 1:pos + 1 + n].decode("utf-8", "replace"))
            pos += 1 + n


def parse_mdns(buf):
    """Answer, authority and additional records of one packet:
    [{"name", "type", "ttl", "data"}]; data = IP str (A), name (PTR),
    (port, target) (SRV), {key: value} (TXT), else raw bytes."""
    if len(buf) < 12:
        raise ValueError("short packet")
    _, _, qd, an, ns, ar = struct.unpack(">6H", buf[:12])
    pos = 12
    for _ in range(qd):
        _, pos = _read_name(buf, pos)
        pos += 4
    out = []
    for _ in range(an + ns + ar):
        name, pos = _read_name(buf, pos)
        if pos + 10 > len(buf):
            raise ValueError("record runs past the packet")
        rtype, _, ttl, rdlen = struct.unpack(">HHIH", buf[pos:pos + 10])
        pos += 10
        rd = buf[pos:pos + rdlen]
        if len(rd) != rdlen:
            raise ValueError("record data runs past the packet")
        if rtype == 1 and rdlen == 4:
            data = socket.inet_ntoa(rd)
        elif rtype == 12:
            data = _read_name(buf, pos)[0]
        elif rtype == 33 and rdlen >= 7:
            data = (struct.unpack(">H", rd[4:6])[0], _read_name(buf, pos + 6)[0])
        elif rtype == 16:
            data, i = {}, 0
            while i < rdlen:
                s = rd[i + 1:i + 1 + rd[i]].decode("utf-8", "replace")
                i += 1 + rd[i]
                if s:
                    key, _, value = s.partition("=")
                    data.setdefault(key.lower(), value)
        else:
            data = rd
        out.append({"name": name, "type": rtype, "ttl": ttl, "data": data})
        pos += rdlen
    return out


def consoles_from_records(records):
    """Every _aniketos._tcp instance the records describe (goodbyes dropped):
    [{"instance", "host", "ip", "port", "txt"}]."""
    def find(name, rtype):
        for r in records:
            if r["type"] == rtype and r["ttl"] and r["name"].lower() == name.lower():
                return r["data"]
        return None

    out = []
    for r in records:
        if r["type"] != 33 or not r["ttl"] or not r["name"].lower().endswith("." + SERVICE):
            continue
        port, target = r["data"]
        ip = find(target, 1)
        if ip is None:
            try:  # the console sends A as an additional record; this is a fallback
                ip = socket.gethostbyname(target)
            except OSError:
                continue
        out.append({"instance": r["name"][:-len(SERVICE) - 1], "host": target, "ip": ip,
                    "port": port, "txt": find(r["name"], 16) or {}})
    return out


def discover(timeout=1.5, addr=MDNS_ADDR):
    """Consoles answering on the LAN, one entry per ip:port."""
    found = {}
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 255)
        # shortcut: the query leaves through the default interface only; add
        # per-interface sends if PCs with several LANs miss consoles.
        sock.sendto(mdns_query(), addr)
        end = time.monotonic() + timeout
        while True:
            left = end - time.monotonic()
            if left <= 0:
                break
            sock.settimeout(left)
            try:
                buf, _ = sock.recvfrom(9000)
            except socket.timeout:
                break
            try:
                for c in consoles_from_records(parse_mdns(buf)):
                    found["%s:%d" % (c["ip"], c["port"])] = c
            except ValueError as e:
                log.debug("Bad mDNS packet: %s", e)
    except OSError as e:
        log.debug("mDNS browse failed: %s", e)
    finally:
        sock.close()
    return list(found.values())


# ---------------------------------------------------------------- console API

class Console:
    def __init__(self, ip, port=API_PORT, pin="", label=""):
        self.ip, self.port, self.pin = ip, port, pin
        self.label = label or "%s:%d" % (ip, port)
        self.lines_port = LINES_PORT
        self.cookie = ""

    def _headers(self, method):
        h = {"Accept": "application/json", "User-Agent": "AniketosPresence/1"}
        if self.cookie:
            h["Cookie"] = self.cookie
        if method != "GET":
            h.update({"X-AK": "1", "Origin": "http://%s:%d" % (self.ip, self.port),
                      "Content-Type": "application/json"})
        return h

    def request(self, method, path, body=None, timeout=5):
        """(status, decoded JSON or {}); OSError when the console is unreachable."""
        conn = http.client.HTTPConnection(self.ip, self.port, timeout=timeout)
        try:
            conn.request(method, path, None if body is None else json.dumps(body),
                         self._headers(method))
            res = conn.getresponse()
            raw = res.read(1 << 20)
            m = re.search(r"\baks=([^;]*)", res.getheader("Set-Cookie") or "")
            if m:
                self.cookie = "aks=" + m.group(1)
        except http.client.HTTPException as e:
            raise OSError(str(e)) from e
        finally:
            conn.close()
        try:
            data = json.loads(raw.decode("utf-8")) if raw else {}
        except ValueError:
            data = {}
        return res.status, data if isinstance(data, dict) else {}

    def login(self):
        if not self.pin:
            raise PinError("%s has a PIN: start with --pin <PIN>" % self.label)
        status, body = self.request("POST", "/api/v1/session", {"pin": self.pin})
        if status == 200:
            log.info("Signed in to %s", self.label)
            return
        if status == 429:
            raise ConsoleError("%s: too many PIN attempts, try again later" % self.label)
        raise PinError("%s refused the PIN (%s)" % (
            self.label, (body.get("error") or {}).get("code", status)))

    def get(self, path):
        status, body = self.request("GET", path)
        if status == 401:
            self.login()
            status, body = self.request("GET", path)
        return status, body

    def icon(self, title_id):
        """The title's icon as the PS5 has it (PNG bytes), None if it has none."""
        if not TITLE_ID.match(title_id or ""):
            return None
        conn = http.client.HTTPConnection(self.ip, self.port, timeout=8)
        try:
            conn.request("GET", "/api/v1/apps/%s/icon" % title_id, None, self._headers("GET"))
            res = conn.getresponse()
            data = res.read(ICON_MAX + 1)
        except (OSError, http.client.HTTPException):
            return None
        finally:
            conn.close()
        ok = res.status == 200 and (res.getheader("Content-Type") or "").startswith("image/")
        return data if ok and 0 < len(data) <= ICON_MAX else None

    def presence(self):
        """(status, normalized presence or None)."""
        status, body = self.get("/api/v1/presence")
        return status, normalize_presence(body.get("data")) if status == 200 else None

    def open_events(self):
        """Socket of GET /api/v1/events after the headers, plus the body bytes
        already read. The stream has no Content-Length and ends with the
        connection."""
        for attempt in (0, 1):
            sock = socket.create_connection((self.ip, self.port), timeout=TICK)
            head = ["GET /api/v1/events HTTP/1.1", "Host: %s:%d" % (self.ip, self.port),
                    "Accept: text/event-stream", "Connection: close",
                    "User-Agent: AniketosPresence/1"]
            if self.cookie:
                head.append("Cookie: " + self.cookie)
            sock.sendall(("\r\n".join(head) + "\r\n\r\n").encode())
            buf = b""
            try:
                while b"\r\n\r\n" not in buf and len(buf) < 16384:
                    chunk = sock.recv(4096)
                    if not chunk:
                        break
                    buf += chunk
                status_line, _, rest = buf.partition(b"\r\n")
                rest = rest.partition(b"\r\n\r\n")[2]
                parts = status_line.split()
                status = int(parts[1]) if len(parts) > 1 and parts[1].isdigit() else 0
            except OSError:
                sock.close()
                raise
            if status == 200:
                return sock, rest
            sock.close()
            if status == 401 and attempt == 0:
                self.login()
                continue
            raise ConsoleError("%s: event stream answered %d" % (self.label, status))

    def app_name(self, title_id):
        """(name, platform, category) from GET /api/v1/apps/{id}, else None."""
        try:
            status, body = self.get("/api/v1/apps/" + title_id)
        except (OSError, ConsoleError):
            return None
        data = body.get("data") if status == 200 else None
        if not isinstance(data, dict) or not data.get("title"):
            return None
        return data["title"], data.get("platform", ""), data.get("category", "")


def _since(data):
    since = data.get("since")
    since = since / 1000 if isinstance(since, (int, float)) and since > 1e11 else since
    elapsed = data.get("elapsed")
    if isinstance(elapsed, (int, float)) and elapsed >= 0:
        # the console's clock may be off: count from our clock, by how long it has played
        since = time.time() - elapsed
    return int(since) if isinstance(since, (int, float)) and since > 0 else None


def _text(value, limit=128):
    return str(value).strip()[:limit] if isinstance(value, (str, int, float)) and str(value).strip() else ""


def _trophies(data):
    """The console's trophies object -> {earned, total, percent, platinum,
    last: {name, at, ago} or None}, None when absent or malformed."""
    t = data.get("trophies")
    if not isinstance(t, dict):
        return None
    nums = [t.get(k) for k in ("earned", "total", "percent")]
    if not all(isinstance(n, int) and not isinstance(n, bool) and n >= 0 for n in nums) or not nums[1]:
        return None
    last = t.get("last")
    if isinstance(last, dict) and _text(last.get("name")):
        ago = last.get("ago")
        last = {"name": _text(last["name"], 100), "at": last.get("at"),
                "ago": ago if isinstance(ago, (int, float)) and ago >= 0 else None}
    else:
        last = None
    return {"earned": nums[0], "total": nums[1], "percent": min(nums[2], 100),
            "platinum": t.get("platinum") is True, "last": last}


def normalize_presence(data):
    """The console's presence object -> {name, title_id, kind, since,
    icon_url, store_url, privacy, version, trophies, hen_version, model};
    None when nothing runs, OFF when the player turned Discord Rich Presence
    off on the console. Fields an older console lacks are empty."""
    if isinstance(data, dict) and data.get("enabled") is False:
        return OFF
    if not isinstance(data, dict) or data.get("state") == "idle" or data.get("running") is False:
        return None
    console = {"hen_version": _text(data.get("hen_version"), 32), "model": _text(data.get("model"), 32)}
    if data.get("privacy") == "minimal":
        # the console names nothing; nor does the activity
        return dict(console, name=PS5_NAME, title_id="", kind="PS5", since=_since(data),
                    icon_url=None, store_url=None, privacy="minimal", version="", trophies=None)
    title_id = str(data.get("title_id") or "")
    name = str(data.get("name") or data.get("title") or title_id).strip()
    if not name:
        return None
    platform = str(data.get("platform") or "").lower()
    category = str(data.get("category") or "").lower()
    if "homebrew" in (platform, category):
        kind = "Homebrew"
    elif platform == "ps4":
        kind = "PS4 game"
    else:
        kind = "PS5"
    privacy = "game" if data.get("privacy") == "game" else "full"
    store = _public_url(data.get("store_url"))
    return dict(console, name=name[:128], title_id=title_id, kind=kind, since=_since(data),
                icon_url=_public_url(data.get("icon_url")),
                store_url=store if store and store.startswith(STORE_PREFIX) else None,
                privacy=privacy, version=_text(data.get("version"), 32),
                trophies=_trophies(data) if privacy == "full" else None)


def _public_url(url):
    # Discord fetches images and opens buttons itself: a console URL is useless there
    return url if isinstance(url, str) and url.startswith("https://") and len(url) <= 512 else None


# Public cover art by title id (the console's own icon is only on the LAN).
ICON_LOOKUP = {"PPSA": "https://prosperopatches.com/api/lookup?titleid=%s",
               "CUSA": "https://orbispatches.com/api/lookup?titleid=%s"}
_icons = {}


def public_icon(title_id):
    """An https cover for a retail title id, None for homebrew or when the
    lookup fails; remembered per run."""
    if title_id in _icons:
        return _icons[title_id]
    url = ICON_LOOKUP.get(title_id[:4]) if TITLE_ID.match(title_id or "") else None
    icon = None
    if url:
        import urllib.request
        try:
            req = urllib.request.Request(url % title_id, headers={"User-Agent": "AniketosHEN-presence"})
            with urllib.request.urlopen(req, timeout=8) as res:
                icon = _public_url(json.loads(res.read(256 * 1024)).get("metadata", {}).get("icon"))
        except (OSError, ValueError):
            icon = None
    _icons[title_id] = icon
    return icon


# Discord's servers fetch the large image from the internet and cannot reach
# the PS5, so the PS5's own icon is put on a public image host, once per picture.
ICON_MAX = 2 * 1024 * 1024
ICON_HOST = "catbox.moe"


def upload_icon(data, name="icon.png"):
    """Upload @data to catbox.moe; its https URL or None."""
    boundary = uuid.uuid4().hex
    parts = [b"--" + boundary.encode(), b'Content-Disposition: form-data; name="reqtype"', b"",
             b"fileupload", b"--" + boundary.encode(),
             ('Content-Disposition: form-data; name="fileToUpload"; filename="%s"' % name).encode(),
             b"Content-Type: image/png", b"", data, b"--" + boundary.encode() + b"--", b""]
    body = b"\r\n".join(parts)
    conn = http.client.HTTPSConnection(ICON_HOST, timeout=20)
    try:
        conn.request("POST", "/user/api.php", body, {
            "Content-Type": "multipart/form-data; boundary=" + boundary,
            "User-Agent": "AniketosPresence/1"})
        res = conn.getresponse()
        text = res.read(1024).decode("utf-8", "replace").strip()
    except (OSError, http.client.HTTPException) as e:
        log.warning("Icon upload failed: %s", e)
        return None
    finally:
        conn.close()
    return _public_url(text) if res.status == 200 else None


def console_icon(console, title_id, config_path):
    """A public URL of the icon the PS5 shows for @title_id (uploaded once,
    remembered by the picture's hash in the config), None when unavailable."""
    data = console.icon(title_id)
    if not data:
        return None
    import hashlib
    digest = hashlib.sha256(data).hexdigest()
    known = load_config(config_path).get("icons") or {}
    if _public_url(known.get(digest)):
        return known[digest]
    url = upload_icon(data, "%s.png" % title_id)
    if url:
        known[digest] = url
        save_config(config_path, icons=known)
        log.info("Icon of %s uploaded: %s", title_id, url)
    return url


def presence_from_line(line, console, names):
    """A port-8000 line -> presence (no since; the caller stamps it)."""
    title_id = line.strip().upper()
    if not TITLE_ID.match(title_id):
        return None  # "No game running" and anything else
    if title_id not in names:
        names[title_id] = console.app_name(title_id)
    found = names[title_id]
    if found:
        name, platform, category = found
    else:
        name, category = title_id, ""
        platform = "ps4" if title_id.startswith("CUSA") else (
            "ps5" if title_id.startswith("PPSA") else "homebrew")
    return normalize_presence({"title_id": title_id, "name": name, "platform": platform,
                               "category": category})


class SseParser:
    """Bytes in, (event, data) out; comments (pings) and unknown fields dropped."""

    def __init__(self):
        self.buf, self.event, self.data = b"", "", []

    def feed(self, chunk):
        self.buf += chunk
        out = []
        while True:
            i = self.buf.find(b"\n")
            if i < 0:
                return out
            line = self.buf[:i].rstrip(b"\r").decode("utf-8", "replace")
            self.buf = self.buf[i + 1:]
            if not line:
                if self.data:
                    out.append((self.event or "message", "\n".join(self.data)))
                self.event, self.data = "", []
            elif not line.startswith(":"):
                field, _, value = line.partition(":")
                value = value[1:] if value.startswith(" ") else value
                if field == "event":
                    self.event = value
                elif field == "data":
                    self.data.append(value)


def _recv_chunks(sock, stop):
    """Bytes as they come, b"" every TICK s of quiet; ConnectionError on EOF
    or SILENCE s without a byte (a console switched off sends no FIN)."""
    sock.settimeout(TICK)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
    last = time.monotonic()
    while not stop.is_set():
        try:
            chunk = sock.recv(4096)
        except socket.timeout:
            if time.monotonic() - last > SILENCE:
                raise ConnectionError("no data for %d s" % SILENCE)
            yield b""
            continue
        if not chunk:
            raise ConnectionError("connection closed")
        last = time.monotonic()
        yield chunk


def follow(console, stop):
    """Presence states (dict or None) of one console: on every change and at
    least every TICK s. Returns when stop is set; raises OSError /
    ConsoleError when the console goes away."""
    try:
        status, state = console.presence()
    except OSError:
        status, state = None, None
    if status == 200:
        yield from _follow_events(console, stop, state)
    elif status in (None, 404):
        yield from _follow_lines(console, stop)
    else:
        raise ConsoleError("%s: presence answered %d" % (console.label, status))


def _follow_events(console, stop, state):
    log.info("Following %s (presence events)", console.label)
    yield state
    sock, rest = console.open_events()
    parser = SseParser()
    try:
        for chunk in _prepend(rest, _recv_chunks(sock, stop)):
            for event, data in parser.feed(chunk):
                if event == "presence":
                    try:
                        obj = json.loads(data)
                    except ValueError:
                        continue
                    state = normalize_presence(obj.get("data", obj) if isinstance(obj, dict) else obj)
                elif event in ("ready", "resync", "app"):
                    state = console.presence()[1]
            yield state
    finally:
        sock.close()


def _prepend(first, rest):
    yield first
    yield from rest


def _follow_lines(console, stop):
    log.info("No presence API on %s; reading title ids from port %d",
             console.label, console.lines_port)
    sock = socket.create_connection((console.ip, console.lines_port), timeout=TICK)
    names, buf, state = {}, b"", None
    try:
        for chunk in _recv_chunks(sock, stop):
            buf += chunk
            *lines, buf = buf.split(b"\n")
            for line in lines:
                text = line.decode("utf-8", "replace").strip()
                if text:
                    state = presence_from_line(text, console, names)
            yield state
    finally:
        sock.close()


# ---------------------------------------------------------------- Discord IPC

OP_HANDSHAKE, OP_FRAME, OP_CLOSE, OP_PING, OP_PONG = 0, 1, 2, 3, 4


def encode_frame(op, obj):
    body = json.dumps(obj, separators=(",", ":")).encode("utf-8")
    return struct.pack("<II", op, len(body)) + body


def decode_frame(buf):
    """(op, obj, rest) or None while buf holds less than one frame."""
    if len(buf) < 8:
        return None
    op, size = struct.unpack("<II", buf[:8])
    if len(buf) < 8 + size:
        return None
    return op, json.loads(buf[8:8 + size].decode("utf-8")), buf[8 + size:]


def ipc_paths():
    if os.name == "nt":
        return [r"\\?\pipe\discord-ipc-%d" % i for i in range(10)]
    bases = [os.environ.get(k) for k in ("XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP")] + ["/tmp"]
    dirs = []
    for base in filter(None, bases):
        for sub in ("", "app/com.discordapp.Discord", "snap.discord"):  # plain, Flatpak, Snap
            d = os.path.join(base, sub)
            if d not in dirs:
                dirs.append(d)
    return [os.path.join(d, "discord-ipc-%d" % i) for i in range(10) for d in dirs]


class _Pipe:
    """The same read/write surface over a Windows named pipe or a unix socket."""

    def __init__(self, path):
        if os.name == "nt":
            self.f, self.sock = open(path, "r+b", buffering=0), None
        else:
            self.f, self.sock = None, socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            self.sock.settimeout(5)
            try:
                self.sock.connect(path)
            except OSError:
                self.sock.close()
                raise

    def write(self, data):
        if self.sock:
            self.sock.sendall(data)
        else:
            self.f.write(data)

    def read_exact(self, n):
        out = b""
        while len(out) < n:
            chunk = self.sock.recv(n - len(out)) if self.sock else self.f.read(n - len(out))
            if not chunk:
                raise ConnectionError("Discord closed the connection")
            out += chunk
        return out

    def close(self):
        (self.sock or self.f).close()


class Discord:
    """Keeps one IPC connection; update() is cheap to call often."""

    def __init__(self, app_id):
        self.app_id = app_id
        self.pipe = None
        self.sent = "unset"  # what Discord shows now (None = nothing)
        self.next_try = 0.0
        self.said_missing = False

    def _send(self, op, obj):
        self.pipe.write(encode_frame(op, obj))

    def _recv(self):
        head = self.pipe.read_exact(8)
        op, obj, _ = decode_frame(head + self.pipe.read_exact(struct.unpack("<II", head)[1]))
        return op, obj

    def _connect(self):
        for path in ipc_paths():
            try:
                self.pipe = _Pipe(path)
            except OSError:
                continue
            try:
                self._send(OP_HANDSHAKE, {"v": 1, "client_id": self.app_id})
                op, data = self._recv()
            except (OSError, ValueError) as e:
                self._drop()
                log.debug("Discord handshake on %s failed: %s", path, e)
                continue
            if op == OP_FRAME and data.get("evt") == "READY":
                user = (data.get("data") or {}).get("user") or {}
                log.info("Connected to Discord%s", " as " + user["username"] if user.get("username") else "")
                self.said_missing = False
                return True
            self._drop()
            log.error("Discord refused the Application ID %s: %s", self.app_id,
                      data.get("message") or data)
            return False
        if not self.said_missing:
            log.warning("Discord desktop app not found (is it running?); retrying every %d s",
                        DISCORD_RETRY)
            self.said_missing = True
        return False

    def _drop(self):
        if self.pipe:
            try:
                self.pipe.close()
            except OSError:
                pass
        self.pipe, self.sent = None, "unset"

    def _set_activity(self, activity):
        nonce = str(uuid.uuid4())
        args = {"pid": os.getpid()}
        if activity:
            args["activity"] = activity
        self._send(OP_FRAME, {"cmd": "SET_ACTIVITY", "args": args, "nonce": nonce})
        for _ in range(8):
            op, data = self._recv()
            if op == OP_PING:
                self._send(OP_PONG, data)
            elif op == OP_CLOSE:
                raise ConnectionError(data.get("message") or "Discord closed the connection")
            elif data.get("nonce") == nonce:
                if data.get("evt") == "ERROR":
                    log.warning("Discord rejected the activity: %s",
                                (data.get("data") or {}).get("message"))
                return

    def update(self, activity):
        if self.pipe and self.sent == activity:
            return
        if not self.pipe:
            if time.monotonic() < self.next_try:
                return
            self.next_try = time.monotonic() + DISCORD_RETRY
            if not self._connect():
                return
        try:
            self._set_activity(activity)
            self.sent = activity
        except (OSError, ValueError) as e:
            log.warning("Lost the Discord connection: %s", e)
            self._drop()

    def close(self):
        if self.pipe:
            try:
                self._set_activity(None)
            except (OSError, ValueError):
                pass
            self._drop()


# The corner badge: source/bootstrapper/assets/aniketoshen_sicon.png on the
# image host (git.etawen.dev answers Discord's image fetcher with 429).
ANIKETOS_LOGO = "https://files.catbox.moe/5731mc.png"
# The "Get AniketosHEN" button: the project page the README links.
ANIKETOS_PAGE = "https://git.etawen.dev/Alex0/AniketosHEN"
STORE_PREFIX = "https://store.playstation.com/"
PS5_NAME = "PlayStation\u00ae5"
UNLOCK_SHOW = 20  # seconds the status names the trophy just unlocked
UNLOCK_FRESH = 60  # an unlock older than this when first seen is old news


PLATFORM_LINE = {"PS5": PS5_NAME, "PS4 game": "PlayStation\u00ae4",
                 "Homebrew": "Homebrew \u00b7 " + PS5_NAME}


def trophy_line(trophies, unlocked=None):
    """The status line under the platform: progress, or the trophy just won."""
    if unlocked:
        return ("\U0001f3c6 Unlocked: " + unlocked)[:128]
    if not trophies:
        return None
    line = "\U0001f3c6 %d/%d \u00b7 %d%%" % (trophies["earned"], trophies["total"], trophies["percent"])
    return line + " \u00b7 Platinum" if trophies["platinum"] else line


def unlock_banner(p, seen, now):
    """The name of a trophy unlocked moments ago, for UNLOCK_SHOW s after the
    companion first sees it; else None. @seen (a dict the caller keeps)
    remembers the last unlock seen and until when it shows."""
    last = (p or {}).get("trophies") and p["trophies"]["last"]
    if not last:
        return None
    key = (p["title_id"], last["name"], last["at"])
    if seen.get("key") != key:
        fresh = last["ago"] is not None and last["ago"] <= UNLOCK_FRESH
        seen.update(key=key, until=now + UNLOCK_SHOW if fresh else 0)
    return last["name"] if now < seen["until"] else None


def build_activity(presence, idle_text="", unlocked=None):
    """The SET_ACTIVITY activity for a presence (None = clear it); @unlocked:
    the name of a trophy just won, shown instead of the progress."""
    small = {"small_image": ANIKETOS_LOGO, "small_text": "AniketosHEN"}
    if presence is OFF:
        return None
    if presence is None:
        if not idle_text:
            return None
        return {"details": idle_text[:128], "state": "PS5",
                "assets": dict(large_image="ps5", large_text="PlayStation 5", **small)}
    about = " \u00b7 ".join(x for x in (" ".join(x for x in ("AniketosHEN", presence.get("hen_version"))
                                                 if x), presence.get("model")) if x)
    small["small_text"] = about[:128]
    if presence.get("privacy") == "minimal":
        act = {"name": PS5_NAME, "type": 0, "details": "Playing",
               "assets": dict(large_image="ps5", large_text=PS5_NAME, **small)}
        if presence.get("since"):
            act["timestamps"] = {"start": presence["since"]}
        return act
    # name: the game as the card's title and in the member list (status_display_type 0);
    # the line under it says the platform, the next one the trophies
    large = presence["name"]
    if presence.get("version"):
        large += " \u00b7 v" + presence["version"]
    act = {"name": presence["name"], "type": 0, "status_display_type": 0,
           "details": PLATFORM_LINE.get(presence["kind"], presence["kind"]),
           "assets": dict(large_image=presence["icon_url"] or "ps5",
                          large_text=large[:128], **small)}
    state = trophy_line(presence.get("trophies"), unlocked)
    if state:
        act["state"] = state
    if presence.get("since"):
        act["timestamps"] = {"start": presence["since"]}
    # Discord shows at most two buttons, and only to others
    act["buttons"] = ([{"label": "View on PlayStation Store", "url": presence["store_url"]}]
                      if presence.get("store_url") else []) + \
        [{"label": "Get AniketosHEN", "url": ANIKETOS_PAGE}]
    return act


# ---------------------------------------------------------------- main loop

def choose_console(found, pin):
    """The console with a game running, else one with presence on (rp=1),
    else the first one."""
    consoles = [Console(c["ip"], c["port"], pin, "%s (%s)" % (c["txt"].get("name") or c["instance"],
                                                               c["ip"])) for c in found]
    for console in consoles:
        try:
            if console.presence()[1]:
                return console
        except (OSError, ConsoleError):
            pass
    for console, c in zip(consoles, found):
        if c["txt"].get("rp") == "1":
            return console
    return consoles[0]


def pick_console(opts, stop):
    """(Console, several consoles found) or (None, False) once stop is set."""
    delay = 2
    while not stop.is_set():
        if opts.host:
            host, port = split_host(opts.host)
            return Console(host, port, opts.pin), False
        found = discover()
        if found:
            console = choose_console(found, opts.pin)
            save_config(opts.config, host="%s:%d" % (console.ip, console.port))
            return console, len(found) > 1
        remembered = load_config(opts.config).get("host")
        if remembered:
            log.debug("No console answered mDNS; trying the last one, %s", remembered)
            host, port = split_host(remembered)
            return Console(host, port, opts.pin), False
        log.warning("No AniketosHEN console found (is Toolbox -> Connect from PC & Phone on?); "
                    "retrying in %d s, or pass --host", delay)
        stop.wait(delay)
        delay = min(delay * 2, 60)
    return None, False


def describe(p):
    if p is OFF:
        return "Discord Rich Presence is off on the console"
    if p and p.get("privacy") == "minimal":
        return "a game (hidden on the console: Playing on PS5)"
    return "%s (%s, %s)" % (p["name"], p["title_id"] or "?", p["kind"]) if p else "nothing running"


def run(opts, stop):
    discord = Discord(opts.app_id)
    delay, label = 2, None
    try:
        while not stop.is_set():
            console, several = pick_console(opts, stop)
            if console is None:
                break
            if console.label != label:
                log.info("Console: %s", console.label)
                label = console.label
            last, rescan_at, rescan = "unset", time.monotonic() + RESCAN, False
            seen_unlock = {}
            try:
                for p in follow(console, stop):
                    delay = 2
                    same = bool(p) and isinstance(last, dict) and last["title_id"] == p["title_id"]
                    if same:
                        p["since"] = last["since"]  # one start per title: no jitter
                    elif p and not p["since"]:
                        p["since"] = int(time.time())
                    if p and not p["icon_url"] and p.get("privacy") != "minimal":
                        same = isinstance(last, dict) and last["title_id"] == p["title_id"]
                        p["icon_url"] = (last["icon_url"] if same else None) or \
                            console_icon(console, p["title_id"], opts.config) or public_icon(p["title_id"])
                    if p != last:
                        log.info("Now: %s", describe(p))
                        last = p
                    discord.update(build_activity(p, opts.idle_text,
                                                  unlock_banner(p, seen_unlock, time.monotonic())))
                    if not p and several and time.monotonic() > rescan_at:
                        rescan = True
                        break
            except PinError as e:
                log.error("%s", e)
                return 2
            except (OSError, ConsoleError) as e:
                log.warning("%s: %s; retrying in %d s", console.label, e, delay)
            if not rescan and not stop.is_set():
                discord.update(None)  # console off or gone: not playing anything
                stop.wait(delay)
                delay = min(delay * 2, 60)
        return 0
    finally:
        discord.close()


SETUP_TEXT = """
AniketosHEN Discord presence needs a Discord Application ID (one time).

  1. Open https://discord.com/developers/applications and click New Application
     (name it "PlayStation 5": Discord shows "Playing PlayStation 5").
  2. Copy the Application ID from General Information.
  3. Run:  aniketos_presence.py --app-id <Application ID>

The ID is saved in %s, so later runs need no arguments.
No Discord login or token is needed: only the Discord desktop app running.
"""


def main(argv=None):
    ap = argparse.ArgumentParser(description="Discord Rich Presence for AniketosHEN on PS5.")
    ap.add_argument("--host", help="console address IP[:PORT] (skips discovery)")
    ap.add_argument("--pin", help="the console's Connect PIN, if set")
    ap.add_argument("--app-id", help="Discord Application ID")
    ap.add_argument("--idle-text", help='text while no game runs, e.g. "In the menu"')
    ap.add_argument("--scan", action="store_true", help="list consoles on the network and exit")
    ap.add_argument("--config", default=str(default_config_path()), help="config file")
    ap.add_argument("-v", "--verbose", action="store_true", help="debug logging")
    opts = ap.parse_args(argv)
    logging.basicConfig(level=logging.DEBUG if opts.verbose else logging.INFO,
                        format="%(asctime)s %(levelname)s %(message)s", datefmt="%H:%M:%S")

    if opts.scan:
        found = discover(3)
        for c in found:
            print("%-24s http://%s:%d/  %s %s" % (c["txt"].get("name") or c["instance"], c["ip"],
                                                 c["port"], c["host"],
                                                 "presence on" if c["txt"].get("rp") == "1" else ""))
        print("%d console(s) found" % len(found))
        return 0 if found else 1

    config = load_config(opts.config)
    if opts.app_id:
        if not opts.app_id.strip().isdigit():
            ap.error("--app-id is the numeric Application ID")
        save_config(opts.config, app_id=opts.app_id.strip())
    opts.app_id = (opts.app_id or config.get("app_id") or DEFAULT_APP_ID).strip()
    if not opts.app_id:
        print(SETUP_TEXT % opts.config)
        return 2
    if opts.host:
        save_config(opts.config, host=opts.host)
    opts.pin = opts.pin or str(config.get("pin") or "")
    opts.idle_text = opts.idle_text if opts.idle_text is not None else str(config.get("idle_text") or "")

    stop = threading.Event()
    try:
        return run(opts, stop)
    except KeyboardInterrupt:
        log.info("Stopped; Discord activity cleared")
        return 0


if __name__ == "__main__":
    sys.exit(main())
