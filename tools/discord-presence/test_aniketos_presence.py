"""Tests for aniketos_presence.py: run `python3 -I -m unittest` in this folder.

Pure parts (mDNS, IPC frames, SSE, activity) plus end to end runs against a
fake console (HTTP API + events + port-8000 lines), a fake mDNS responder and
a fake Discord IPC socket, so nothing here needs a PS5 or Discord."""
import json
import logging
import os
import queue
import shutil
import socket
import struct
import tempfile
import threading
import time
import types
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from unittest import mock

import aniketos_presence as ap
ap.ICON_LOOKUP.clear()  # no network in tests: public covers are looked up live only

ap.log.addHandler(logging.NullHandler())
ap.log.propagate = False  # quiet test output

GAME = {"enabled": True, "state": "playing", "name": "Astro's Playroom", "title_id": "PPSA01234",
        "platform": "ps5", "since": 1762690000, "icon_url": "https://example.com/astro.png",
        "icon": "/api/v1/apps/PPSA01234/icon"}
# What a console with trophies, privacy and hover texts sends (GAME: an older console).
ASTRO = dict(GAME, privacy="full", version="01.000.002", content_id="UP9000-PPSA01234_00-ASTROSPLAYROOM00",
             store_url="https://store.playstation.com/product/UP9000-PPSA01234_00-ASTROSPLAYROOM00",
             elapsed=125, hen_version="0.04t", model="PS5 Slim",
             trophies={"earned": 34, "total": 78, "percent": 45, "platinum": False,
                       "last": {"name": "Bot Bash", "at": 1762690100, "ago": 4000}})
HIDDEN = {"enabled": True, "state": "playing", "privacy": "minimal", "title_id": None, "name": None,
          "platform": None, "version": None, "content_id": None, "store_url": None, "since": 1762690000,
          "elapsed": 60, "icon_url": None, "icon": None, "trophies": None, "hen_version": "0.04t",
          "model": "PS5 Slim"}
GET = {"label": "Get AniketosHEN", "url": ap.ANIKETOS_PAGE}
IDLE = {"enabled": True, "state": "idle", "title_id": None, "name": None, "platform": None,
        "since": None, "icon_url": None, "icon": None}


# ---------------------------------------------------------------- helpers

def enc_name(name, buf, table):
    """DNS name with suffix compression against names already in buf."""
    out = b""
    labels = name.split(".")
    for i in range(len(labels)):
        suffix = ".".join(labels[i:]).lower()
        if suffix in table:
            return out + struct.pack(">H", 0xC000 | table[suffix])
        table[suffix] = len(buf) + len(out)
        out += bytes([len(labels[i])]) + labels[i].encode()
    return out + b"\0"


def mdns_response(records):
    """records: (name, type, ttl, data) with data like parse_mdns returns."""
    buf = bytearray(struct.pack(">6H", 0, 0x8400, 0, 1, 0, len(records) - 1))
    table = {}
    for name, rtype, ttl, data in records:
        buf += enc_name(name, buf, table)
        buf += struct.pack(">HHI", rtype, 0x8001, ttl)
        start = len(buf) + 2
        if rtype == 1:
            rd = socket.inet_aton(data)
        elif rtype == 12:
            rd = enc_name(data, bytearray(start), table)
        elif rtype == 33:
            rd = struct.pack(">3H", 0, 0, data[0])
            rd += enc_name(data[1], bytearray(start + 6), table)
        else:
            rd = b"".join(bytes([len(s)]) + s.encode() for s in data)
        buf += struct.pack(">H", len(rd)) + rd
    return bytes(buf)


def console_records(host, ip, port, txt, ttl=120):
    inst = host + "." + ap.SERVICE
    return [(ap.SERVICE, 12, ttl, inst), (inst, 33, ttl, (port, host + ".local")),
            (inst, 16, ttl, txt), (host + ".local", 1, ttl, ip)]


def wait_for(q, pred, timeout=8):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        try:
            item = q.get(timeout=end - time.monotonic())
        except queue.Empty:
            break
        if pred(item):
            return item
    raise AssertionError("condition not met in %d s" % timeout)


class FakeDiscord:
    """discord-ipc-0 unix socket in a temp dir; records every activity set."""

    def __init__(self, folder):
        self.path = os.path.join(folder, "discord-ipc-0")
        self.activities, self.pongs, self.client_ids = queue.Queue(), 0, []
        self.srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.srv.bind(self.path)
        self.srv.listen(4)
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while True:
            try:
                conn, _ = self.srv.accept()
            except OSError:
                return
            threading.Thread(target=self._serve, args=(conn,), daemon=True).start()

    @staticmethod
    def _read(conn):
        head = b""
        while len(head) < 8:
            chunk = conn.recv(8 - len(head))
            if not chunk:
                raise ConnectionError
            head += chunk
        op, size = struct.unpack("<II", head)
        body = b""
        while len(body) < size:
            body += conn.recv(size - len(body))
        return op, json.loads(body)

    def _serve(self, conn):
        try:
            op, hello = self._read(conn)
            assert op == 0 and hello["v"] == 1
            self.client_ids.append(hello["client_id"])
            conn.sendall(ap.encode_frame(1, {"cmd": "DISPATCH", "evt": "READY",
                                             "data": {"v": 1, "user": {"username": "tester"}}}))
            first = True
            while True:
                op, msg = self._read(conn)
                if op == 4:
                    self.pongs += 1
                    continue
                assert op == 1 and msg["cmd"] == "SET_ACTIVITY" and msg["args"]["pid"]
                if first:  # Discord may ping at any time: the client must answer
                    conn.sendall(ap.encode_frame(3, {"n": 1}))
                    first = False
                conn.sendall(ap.encode_frame(1, {"cmd": "SET_ACTIVITY", "evt": None,
                                                 "data": msg["args"].get("activity"),
                                                 "nonce": msg["nonce"]}))
                self.activities.put(msg["args"].get("activity"))
        except (OSError, ConnectionError, ValueError):
            pass
        finally:
            conn.close()

    def close(self):
        self.srv.close()


class FakeConsole:
    """The parts of the console's web API the companion uses."""

    def __init__(self, pin="", presence=True):
        self.pin, self.has_presence = pin, presence
        self.presence = None
        self.streams, self.logins = [], 0
        self.closing = threading.Event()
        owner = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def _json(self, status, obj, headers=()):
                body = json.dumps(obj).encode()
                self.send_response(status)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                for k, v in headers:
                    self.send_header(k, v)
                self.end_headers()
                self.wfile.write(body)

            def _authed(self):
                return not owner.pin or self.headers.get("Cookie") == "aks=tok"

            def do_POST(self):
                body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                assert self.headers["X-AK"] == "1"
                assert self.headers["Origin"] == "http://" + self.headers["Host"]
                owner.logins += 1
                if self.path == "/api/v1/session" and body.get("pin") == owner.pin:
                    self._json(200, {"data": {"authed": True}},
                               [("Set-Cookie", "aks=tok; Path=/; HttpOnly")])
                else:
                    self._json(401, {"error": {"code": "wrong_pin"}})

            def do_GET(self):
                if not self._authed():
                    return self._json(401, {"error": {"code": "unauthorized"}})
                if self.path == "/api/v1/presence" and owner.has_presence:
                    return self._json(200, {"data": owner.presence})
                if self.path == "/api/v1/apps/PPSA01234":
                    return self._json(200, {"data": {"title": "Astro's Playroom",
                                                     "platform": "ps5", "category": "game"}})
                if self.path == "/api/v1/events":
                    q = queue.Queue()
                    owner.streams.append(q)
                    self.send_response(200)
                    self.send_header("Content-Type", "text/event-stream")
                    self.end_headers()
                    self.wfile.write(b"retry: 2000\n\nevent: ready\ndata: {}\n\n")
                    self.wfile.flush()
                    try:
                        while not owner.closing.is_set():
                            try:
                                frame = q.get(timeout=0.2)
                            except queue.Empty:
                                frame = b": ping\n\n"
                            self.wfile.write(frame)
                            self.wfile.flush()
                    except OSError:
                        return
                return self._json(404, {"error": {"code": "not_found"}})

        self.http = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.http.daemon_threads = True
        self.http.handle_error = lambda *args: None  # clients hanging up mid-stream
        self.port = self.http.server_address[1]
        threading.Thread(target=self.http.serve_forever, daemon=True).start()

    def push(self, presence):
        self.presence = presence
        frame = ("event: presence\r\ndata: %s\r\n\r\n" % json.dumps(presence)).encode()
        for q in self.streams:
            q.put(frame)

    def close(self):
        self.closing.set()
        self.http.shutdown()
        self.http.server_close()


@unittest.skipUnless(hasattr(socket, "AF_UNIX") and os.name != "nt", "fake Discord is a unix socket")
class FlowCase(unittest.TestCase):
    """Runs run() in a thread against the fakes, with short timeouts."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="akp")
        env = {"TMPDIR": self.dir}
        patches = [mock.patch.dict(os.environ, env), mock.patch.object(ap, "TICK", 0.2),
                   mock.patch.object(ap, "DISCORD_RETRY", 0.2)]
        for p in patches:
            p.start()
            self.addCleanup(p.stop)
        os.environ.pop("XDG_RUNTIME_DIR", None)
        self.addCleanup(shutil.rmtree, self.dir, True)
        self.discord = FakeDiscord(self.dir)
        self.addCleanup(self.discord.close)

    def start(self, host, pin="", idle_text=""):
        opts = types.SimpleNamespace(host=host, pin=pin, app_id="123456789012345678",
                                     idle_text=idle_text,
                                     config=os.path.join(self.dir, "config.json"))
        self.stop = threading.Event()
        self.result = []
        self.thread = threading.Thread(target=lambda: self.result.append(ap.run(opts, self.stop)))
        self.thread.start()
        self.addCleanup(self.finish)

    def finish(self):
        self.stop.set()
        self.thread.join(10)
        self.assertFalse(self.thread.is_alive())


# ---------------------------------------------------------------- pure parts

class MdnsTest(unittest.TestCase):
    def test_query(self):
        q = ap.mdns_query()
        self.assertEqual(q[:12], struct.pack(">6H", 0, 0, 1, 0, 0, 0))
        self.assertEqual(q[12:], b"\x09_aniketos\x04_tcp\x05local\x00\x00\x0c\x00\x01")

    def test_parse_with_compression(self):
        pkt = mdns_response(console_records("ps5-alex", "192.168.0.104", 5055,
                                            ["id=3fa2c91b0d7e", "name=Alex's PS5", "rp=1", "pin=0"]))
        self.assertIn(b"\xc0", pkt)  # names really are compressed
        recs = ap.parse_mdns(pkt)
        self.assertEqual([r["type"] for r in recs], [12, 33, 16, 1])
        self.assertEqual(recs[0]["data"], "ps5-alex._aniketos._tcp.local")
        self.assertEqual(recs[1]["data"], (5055, "ps5-alex.local"))
        self.assertEqual(ap.consoles_from_records(recs), [{
            "instance": "ps5-alex", "host": "ps5-alex.local", "ip": "192.168.0.104", "port": 5055,
            "txt": {"id": "3fa2c91b0d7e", "name": "Alex's PS5", "rp": "1", "pin": "0"}}])

    def test_goodbye_and_other_services_ignored(self):
        recs = ap.parse_mdns(mdns_response(console_records("ps5-a", "10.0.0.2", 5055, ["x"], ttl=0)))
        self.assertEqual(ap.consoles_from_records(recs), [])
        other = [("tv._http._tcp.local", 33, 120, (80, "tv.local")), ("tv.local", 1, 120, "10.0.0.9")]
        self.assertEqual(ap.consoles_from_records(ap.parse_mdns(mdns_response(other))), [])

    def test_broken_packets(self):
        good = mdns_response(console_records("ps5-a", "10.0.0.2", 5055, ["rp=1"]))
        for bad in (b"", good[:11], good[:-3], good[:12] + b"\xc0\x0c" + good[14:]):
            with self.assertRaises(ValueError):
                ap.parse_mdns(bad)

    def test_discover_against_fake_responder(self):
        resp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        resp.bind(("127.0.0.1", 0))
        resp.settimeout(5)
        self.addCleanup(resp.close)

        def answer():
            query, peer = resp.recvfrom(1500)
            self.assertEqual(query, ap.mdns_query())
            resp.sendto(mdns_response(console_records("ps5-den", "10.0.0.7", 5056, ["rp=1"])), peer)
            resp.sendto(b"junk", peer)
            resp.sendto(mdns_response(console_records("ps5-alex", "10.0.0.8", 5055, [])), peer)
        threading.Thread(target=answer, daemon=True).start()
        found = ap.discover(1.0, resp.getsockname())
        self.assertEqual(sorted(c["ip"] for c in found), ["10.0.0.7", "10.0.0.8"])


class FrameTest(unittest.TestCase):
    def test_round_trip(self):
        frame = ap.encode_frame(1, {"cmd": "SET_ACTIVITY", "nonce": "n"})
        op, size = struct.unpack("<II", frame[:8])
        self.assertEqual((op, size), (1, len(frame) - 8))
        self.assertEqual(ap.decode_frame(frame + b"rest"),
                         (1, {"cmd": "SET_ACTIVITY", "nonce": "n"}, b"rest"))

    def test_partial(self):
        frame = ap.encode_frame(0, {"v": 1, "client_id": "1"})
        self.assertIsNone(ap.decode_frame(frame[:7]))
        self.assertIsNone(ap.decode_frame(frame[:-1]))

    def test_utf8(self):
        self.assertEqual(ap.decode_frame(ap.encode_frame(1, {"d": "Pokémon ✓"}))[1], {"d": "Pokémon ✓"})


class SseTest(unittest.TestCase):
    def test_split_chunks_comments_crlf(self):
        p = ap.SseParser()
        self.assertEqual(p.feed(b"retry: 2000\n\nevent: rea"), [])
        self.assertEqual(p.feed(b"dy\r\ndata: {}\r\n\r\n: ping\n\nevent: presence\ndata:{\"a\":"),
                         [("ready", "{}")])
        self.assertEqual(p.feed(b"1}\n\ndata: x\ndata: y\n\n"),
                         [("presence", '{"a":1}'), ("message", "x\ny")])


class ActivityTest(unittest.TestCase):
    def test_game(self):
        act = ap.build_activity(ap.normalize_presence(GAME))
        self.assertEqual(act, {
            "name": "Astro's Playroom", "type": 0, "status_display_type": 0,
            "details": "PlayStation\u00ae5", "timestamps": {"start": 1762690000},
            "assets": {"large_image": "https://example.com/astro.png", "large_text": "Astro's Playroom",
                       "small_image": ap.ANIKETOS_LOGO, "small_text": "AniketosHEN"},
            "buttons": [GET]})  # an older console: no trophies, version or store link

    def test_kinds_icons_buttons(self):
        ps4 = ap.normalize_presence({"title_id": "CUSA00001", "name": "Bloodborne", "platform": "ps4",
                                     "since": 1762690000123, "icon_url": "http://192.168.0.4/i.png",
                                     "store_url": "https://store.playstation.com/x"})
        act = ap.build_activity(ps4)
        self.assertEqual(act["details"], "PlayStation\u00ae4")
        self.assertEqual(act["timestamps"]["start"], 1762690000)  # milliseconds accepted
        self.assertEqual(act["assets"]["large_image"], "ps5")  # a LAN URL is no use to Discord
        self.assertEqual(act["buttons"], [{"label": "View on PlayStation Store",
                                           "url": "https://store.playstation.com/x"}, GET])
        hb = ap.normalize_presence({"title_id": "LAPY10010", "name": "Lapy", "category": "homebrew"})
        act = ap.build_activity(hb)
        self.assertEqual(act["details"], "Homebrew \u00b7 PlayStation\u00ae5")
        self.assertEqual(act["buttons"], [GET])  # never a store link for homebrew
        self.assertNotIn("timestamps", act)

    def test_trophies_hover_texts_store(self):
        act = ap.build_activity(ap.normalize_presence(ASTRO))
        self.assertEqual(act["state"], "\U0001f3c6 34/78 \u00b7 45%")
        self.assertEqual(act["assets"]["large_text"], "Astro's Playroom \u00b7 v01.000.002")
        self.assertEqual(act["assets"]["small_text"], "AniketosHEN 0.04t \u00b7 PS5 Slim")
        self.assertEqual(act["buttons"], [{"label": "View on PlayStation Store",
                                           "url": ASTRO["store_url"]}, GET])
        plat = dict(ASTRO, trophies=dict(ASTRO["trophies"], earned=78, percent=100, platinum=True))
        self.assertEqual(ap.build_activity(ap.normalize_presence(plat))["state"],
                         "\U0001f3c6 78/78 \u00b7 100% \u00b7 Platinum")
        act = ap.build_activity(ap.normalize_presence(ASTRO), unlocked="Bot Bash")
        self.assertEqual(act["state"], "\U0001f3c6 Unlocked: Bot Bash")
        # a store link to anywhere else is dropped; game only: no trophy line
        act = ap.build_activity(ap.normalize_presence(dict(ASTRO, privacy="game",
                                                           store_url="https://evil.example/x")))
        self.assertNotIn("state", act)
        self.assertEqual(act["buttons"], [GET])
        self.assertIsNone(ap.normalize_presence(dict(ASTRO, trophies={"earned": "x"}))["trophies"])

    def test_minimal(self):
        p = ap.normalize_presence(HIDDEN)
        act = ap.build_activity(p, unlocked="ignored")
        self.assertEqual(act["name"], "PlayStation\u00ae5")
        self.assertEqual(act["details"], "Playing")
        self.assertEqual(act["assets"]["large_image"], "ps5")
        self.assertNotIn("buttons", act)
        self.assertNotIn("state", act)
        self.assertAlmostEqual(act["timestamps"]["start"], time.time() - 60, delta=2)
        self.assertNotIn("Astro", json.dumps(act))

    def test_unlock_banner(self):
        seen = {}
        fresh = ap.normalize_presence(dict(ASTRO, trophies=dict(
            ASTRO["trophies"], last={"name": "Bot Bash", "at": 1762690100, "ago": 12})))
        self.assertEqual(ap.unlock_banner(fresh, seen, 1000), "Bot Bash")
        self.assertEqual(ap.unlock_banner(fresh, seen, 1000 + ap.UNLOCK_SHOW - 1), "Bot Bash")
        self.assertIsNone(ap.unlock_banner(fresh, seen, 1000 + ap.UNLOCK_SHOW))  # shown once
        seen = {}
        self.assertIsNone(ap.unlock_banner(ap.normalize_presence(ASTRO), seen, 1000))  # old news
        self.assertIsNone(ap.unlock_banner(ap.normalize_presence(GAME), {}, 1000))
        self.assertIsNone(ap.unlock_banner(None, {}, 1000))

    def test_idle(self):
        for idle in (None, {}, IDLE, {"name": "X", "running": False}):
            self.assertIsNone(ap.normalize_presence(idle))
        self.assertIsNone(ap.build_activity(None))
        self.assertEqual(ap.build_activity(None, "In the menu")["details"], "In the menu")

    def test_switched_off_on_console(self):
        off = ap.normalize_presence(dict(GAME, enabled=False))
        self.assertIs(off, ap.OFF)
        self.assertIsNone(ap.build_activity(off, "In the menu"))  # no idle text either

    def test_port_8000_lines(self):
        fake = types.SimpleNamespace(app_name=lambda tid: None)
        names = {}
        self.assertIsNone(ap.presence_from_line("No game running", fake, names))
        self.assertEqual(ap.presence_from_line("cusa00001\n", fake, names)["kind"], "PS4 game")
        self.assertEqual(ap.presence_from_line("ITEM00001", fake, names)["kind"], "Homebrew")
        self.assertEqual(ap.presence_from_line("PPSA01234", fake, names)["name"], "PPSA01234")

    def test_split_host(self):
        self.assertEqual(ap.split_host("192.168.0.104"), ("192.168.0.104", 5055))
        self.assertEqual(ap.split_host("ps5-alex.local:5056"), ("ps5-alex.local", 5056))

    def test_config_round_trip(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "sub", "config.json")
            self.assertEqual(ap.load_config(path), {})
            ap.save_config(path, host="1.2.3.4:5055")
            ap.save_config(path, app_id="42")
            self.assertEqual(ap.load_config(path), {"host": "1.2.3.4:5055", "app_id": "42"})

    def test_no_app_id_prints_setup(self):
        with tempfile.TemporaryDirectory() as d, mock.patch("builtins.print") as out, \
                mock.patch("logging.basicConfig"), mock.patch.object(ap, "DEFAULT_APP_ID", ""):
            self.assertEqual(ap.main(["--config", os.path.join(d, "c.json")]), 2)
        self.assertIn("Application ID", out.call_args[0][0])

    def test_discord_not_running(self):
        with tempfile.TemporaryDirectory() as d, \
                mock.patch.dict(os.environ, {"TMPDIR": d, "XDG_RUNTIME_DIR": d}), \
                mock.patch.object(ap, "ipc_paths", lambda: [os.path.join(d, "discord-ipc-0")]):
            discord = ap.Discord("1")
            discord.update({"details": "x"})
            discord.update({"details": "x"})  # within the retry interval: no new attempt
            self.assertIsNone(discord.pipe)
            discord.close()


# ---------------------------------------------------------------- end to end

class EndToEndTest(FlowCase):
    def test_events_flow(self):
        console = FakeConsole()
        self.addCleanup(console.close)
        console.presence = IDLE
        self.start("127.0.0.1:%d" % console.port)
        self.assertIsNone(wait_for(self.discord.activities, lambda a: True))  # idle = cleared
        end = time.monotonic() + 5
        while not console.streams and time.monotonic() < end:
            time.sleep(0.05)
        console.push(GAME)
        act = wait_for(self.discord.activities, lambda a: a is not None)
        self.assertEqual((act["name"], act["details"], act["timestamps"]["start"]),
                         ("Astro's Playroom", "PlayStation\u00ae5", 1762690000))
        self.assertEqual(self.discord.client_ids, ["123456789012345678"])
        self.assertGreaterEqual(self.discord.pongs, 1)
        console.push(IDLE)
        wait_for(self.discord.activities, lambda a: a is None)
        console.push(GAME)
        wait_for(self.discord.activities, lambda a: a is not None)
        console.push(dict(GAME, enabled=False))
        wait_for(self.discord.activities, lambda a: a is None)
        self.finish()
        self.assertEqual(self.result, [0])

    def test_console_off_clears_and_reconnects(self):
        console = FakeConsole()
        console.presence = GAME
        self.start("127.0.0.1:%d" % console.port, idle_text="In the menu")
        wait_for(self.discord.activities, lambda a: a and a["name"] == "Astro's Playroom")
        console.close()  # also ends the open event stream
        wait_for(self.discord.activities, lambda a: a is None)

    def test_trophy_unlock_and_privacy_flow(self):
        console = FakeConsole()
        self.addCleanup(console.close)
        console.presence = ASTRO
        icons = []
        with mock.patch.object(ap, "console_icon", lambda c, tid, cfg: icons.append(tid)):
            self.start("127.0.0.1:%d" % console.port)
            act = wait_for(self.discord.activities, lambda a: a and a.get("state", "").endswith("45%"))
            self.assertEqual(len(act["buttons"]), 2)
            end = time.monotonic() + 5
            while not console.streams and time.monotonic() < end:
                time.sleep(0.05)
            console.push(dict(ASTRO, trophies=dict(ASTRO["trophies"], earned=35, percent=46, last={
                "name": "Gold Rush", "at": 1762690300, "ago": 2})))
            wait_for(self.discord.activities, lambda a: a and a.get("state") == "\U0001f3c6 Unlocked: Gold Rush")
            console.push(HIDDEN)
            act = wait_for(self.discord.activities, lambda a: a and a["name"] == "PlayStation\u00ae5")
            self.assertNotIn("buttons", act)
        self.assertEqual(icons, [])  # ASTRO has a public icon; a hidden game is never uploaded

    def test_pin(self):
        console = FakeConsole(pin="1234")
        self.addCleanup(console.close)
        console.presence = GAME
        self.start("127.0.0.1:%d" % console.port, pin="1234")
        wait_for(self.discord.activities, lambda a: a and a["name"] == "Astro's Playroom")
        self.assertEqual(console.logins, 1)

    def test_wrong_pin_stops(self):
        console = FakeConsole(pin="1234")
        self.addCleanup(console.close)
        self.start("127.0.0.1:%d" % console.port, pin="9999")
        self.thread.join(10)
        self.assertEqual(self.result, [2])
        self.assertEqual(console.logins, 1)  # never hammers the PIN lockout

    def test_port_8000_fallback(self):
        console = FakeConsole(presence=False)
        self.addCleanup(console.close)
        lines = socket.socket()
        lines.bind(("127.0.0.1", 0))
        lines.listen(1)
        self.addCleanup(lines.close)

        def serve():
            conn, _ = lines.accept()
            conn.sendall(b"PPSA01234\n")
            time.sleep(0.5)
            conn.sendall(b"No game running\n")
            time.sleep(3)
            conn.close()
        threading.Thread(target=serve, daemon=True).start()
        with mock.patch.object(ap, "LINES_PORT", lines.getsockname()[1]):
            self.start("127.0.0.1:%d" % console.port)
            act = wait_for(self.discord.activities, lambda a: a is not None)
            self.assertEqual((act["name"], act["details"]), ("Astro's Playroom", "PlayStation\u00ae5"))
            self.assertTrue(act["timestamps"]["start"] > 1700000000)
            wait_for(self.discord.activities, lambda a: a is None)


if __name__ == "__main__":
    unittest.main()


class ConsoleIconTest(unittest.TestCase):
    def test_uploaded_once_per_picture(self):
        class FakeConsole:
            def icon(self, title_id):
                return b"\x89PNG fake"
        uploads = []

        def fake_upload(data, name="icon.png"):
            uploads.append(name)
            return "https://files.catbox.moe/abc123.png"
        with tempfile.TemporaryDirectory() as d, mock.patch.object(ap, "upload_icon", fake_upload):
            cfg = os.path.join(d, "c.json")
            first = ap.console_icon(FakeConsole(), "ITEM00001", cfg)
            second = ap.console_icon(FakeConsole(), "ITEM00001", cfg)
        self.assertEqual(first, "https://files.catbox.moe/abc123.png")
        self.assertEqual(second, first)
        self.assertEqual(uploads, ["ITEM00001.png"])

    def test_no_icon_no_upload(self):
        class NoIcon:
            def icon(self, title_id):
                return None
        with mock.patch.object(ap, "upload_icon", side_effect=AssertionError("no upload")):
            self.assertIsNone(ap.console_icon(NoIcon(), "ITEM00001", "/nonexistent/c.json"))


class ElapsedTest(unittest.TestCase):
    def test_elapsed_beats_a_wrong_console_clock(self):
        p = ap.normalize_presence({"state": "playing", "title_id": "PPSA01234", "name": "X",
                                   "since": 9999999999, "elapsed": 120})
        self.assertAlmostEqual(p["since"], int(time.time()) - 120, delta=2)
