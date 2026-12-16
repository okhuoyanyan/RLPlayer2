"""Exercise pending, cancelled and cached cloud playback through paired HTTP."""
import base64
from collections import Counter
from contextlib import contextmanager
import json
import os
from pathlib import Path
import secrets
import select as socket_select
import shutil
import socket
import struct
import sys
import threading
import time
from urllib.parse import unquote, urlsplit

from test_cloud_artwork import ArtworkDav, ThreadingHTTPServer
from test_cloud_library_views import register, scan, select
from test_cloud_range_playback import backend, free_port, short_test_directory, wait_for
from test_mobile_library_audio import call, paired


DFF = "ReadyDff.dff"
DSF = "ReadyDsf.dsf"
SLOW = "CloudSlow.dff"
SLOW_SIZE = 64 << 20
DSD_RATE = 2822400


def dff_header(audio_bytes):
    def chunk(kind, body):
        return kind + struct.pack(">Q", len(body)) + body + (b"\0" if len(body) % 2 else b"")
    properties = b"SND " + chunk(b"FS  ", struct.pack(">I", DSD_RATE))
    properties += chunk(b"CHNL", b"\0\2SLFTSRGT")
    properties += chunk(b"CMPR", b"DSD not compressed\0")
    body = b"DSD " + chunk(b"FVER", b"\x01\x05\0\0") + chunk(b"PROP", properties)
    return b"FRM8" + struct.pack(">Q", len(body) + 12 + audio_bytes) + body + b"DSD " + struct.pack(">Q", audio_bytes)


def valid_dsf(seconds=6):
    per_channel = DSD_RATE // 8 * seconds
    block = 4096
    audio_size = 2 * block * ((per_channel + block - 1) // block)
    fmt = b"fmt " + struct.pack("<QIIIIIIQII", 52, 1, 0, 2, 2, DSD_RATE, 1, per_channel * 8, block, 0)
    data_header = b"data" + struct.pack("<Q", audio_size + 12)
    size = 28 + len(fmt) + len(data_header) + audio_size
    return b"DSD " + struct.pack("<QQQ", 28, size, 0) + fmt + data_header + b"\x69" * audio_size


class PlaybackDav(ArtworkDav):
    def do_GET(self):
        if not self.authorized():
            return
        name = unquote(urlsplit(self.path).path).strip("/")
        data = self.server.files.get(name)
        if data is None:
            self.send_error(404)
            return
        self.server.gets[name] += 1
        self.send_response(200)
        self.send_header("Content-Length", str(self.server.sizes[name]))
        self.end_headers()
        try:
            self.wfile.write(data)
            self.wfile.flush()
            if name != SLOW:
                return
            self.server.first_slow_byte.set()
            deadline = time.monotonic() + self.server.max_stall_seconds
            while time.monotonic() < deadline:
                ready, _, _ = socket_select.select([self.connection], [], [], .05)
                if ready and not self.connection.recv(1, socket.MSG_PEEK):
                    self.server.cancelled_slow.append(self.server.gets[name])
                    return
        except (BrokenPipeError, ConnectionResetError):
            if name == SLOW:
                self.server.cancelled_slow.append(self.server.gets[name])


@contextmanager
def playback_dav():
    password = secrets.token_urlsafe(18)
    with ThreadingHTTPServer(("127.0.0.1", 0), PlaybackDav) as server:
        server.auth = "Basic " + base64.b64encode(f"tester:{password}".encode()).decode()
        size = DSD_RATE * 2 // 8 * 6
        slow_header = dff_header(SLOW_SIZE)
        server.files = {DFF: dff_header(size) + b"\x69" * size, DSF: valid_dsf(),
                        SLOW: slow_header + b"\x69" * (192 * 1024 - len(slow_header))}
        server.sizes = {name: len(data) for name,data in server.files.items()}
        server.sizes[SLOW] = len(slow_header) + SLOW_SIZE
        server.folders = {"": list(server.files)}
        server.listings = []
        server.gets = Counter()
        server.first_slow_byte = threading.Event()
        server.cancelled_slow = []
        server.max_stall_seconds = 15
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            yield server, password
        finally:
            server.shutdown()
            worker.join()


def main(exe):
    if os.environ.get("RTA_NO_DEVICE") != "1" or os.environ.get("RTA_NET_TESTS") != "0":
        raise RuntimeError("Use the isolated desktop runner")
    with short_test_directory("cloud-desktop-") as folder, playback_dav() as fixture:
        private = Path(folder)
        dav = fixture[0]
        for leaf in ("rtaweb.exe", "rlcloud.dll"):
            shutil.copyfile(exe.with_name(leaf), private / leaf)
        (private / "rlplayer-settings.conf").write_text(
            "backend=null\nvolume=-120\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\nisp=0\ngpuvendor=off\n")
        (private / "rlplayer-playlist.txt").touch()
        env = {**os.environ, "RLPLAYER_CLOUDCORE_DLL": str(private / "rlcloud.dll"), "RLPLAYER_GPU": "off",
               "RLPLAYER_LIBRARY_DIR": str(private), "RLPLAYER_UPDATE_DIR": str(private / "update")}
        env.pop("RLPLAYER_CLOUDCORE_CONF", None)
        with backend(private, env) as api:
            account = register(api, fixture, "Desktop cloud QA")
            for filename in (DFF, DSF, SLOW):
                select(api, account, filename)
            assert scan(api, account) == 3
            assert api("/api/settings")["kv"]["backend"] == "null"
            assert api("/api/workbench/state")["volume"] == -120 and not api("/api/status")["playing"]
            port = free_port()
            token = paired(api,port)["token"]

            def mobile(route,form=None):
                status, _, raw = call(port,route,form=form,token=token)
                assert status == 200, (route,status)
                result = json.loads(raw)
                assert result["ok"], (route,result.get("error"))
                return result

            items = {x["sourceName"]: x["id"] for x in mobile("/library")["items"]}
            assert set(items) == {DFF,DSF,SLOW}
            cache = private / "data/cloudcache"
            print("=== Null output, digital silence fixture, no hardware, -120 dB, fewer than 7 s per session ===", flush=True)

            def play(name):
                mobile("/command", {"action":"play","id":items[name]})

            def prepared_slow():
                return wait_for(lambda: api("/api/status"),
                                lambda s: s["cloudPreparing"] and s["cloudBytes"] > 0, limit=4)

            def rendering(name):
                state = wait_for(lambda: api("/api/status"), lambda s: s["playing"] and s["pos"] > .04, limit=6)
                assert state["current"].endswith("/"+name) and not state["cloudPreparing"], state
                assert state["outBackend"] == "null" and not state["outShared"] and state["wr"] > 0
                assert mobile("/status")["id"] == items[name]
                return state

            play(SLOW)
            try:
                preparing = prepared_slow()
                public = mobile("/status")
                assert public["cloudPreparing"] and public["cloudBytes"] > 0 and not public["playing"]
                assert preparing["cloudBytes"] < preparing["cloudTotal"] == dav.sizes[SLOW]
                assert not preparing["playing"] and preparing["pos"] == 0 and not preparing["outBackend"]
            finally:
                measured = time.monotonic()
                mobile("/command", {"action":"stop"})
                stop_ms = round((time.monotonic()-measured)*1000)
            assert stop_ms < 1000 and not api("/api/status")["cloudPreparing"], stop_ms
            wait_for(lambda: len(dav.cancelled_slow), lambda n: n >= 1, limit=2)
            wait_for(lambda: list(cache.glob("*.part")), lambda files: not files, limit=2)
            assert not any(p.suffix == ".dff" for p in cache.iterdir())

            play(SLOW)
            try:
                prepared_slow()
                measured = time.monotonic()
                play(DFF)
                switch_ms = round((time.monotonic()-measured)*1000)
                first = rendering(DFF)
                assert not first["cloudCacheReused"] and first["cloudBytes"] == dav.sizes[DFF]
            finally:
                mobile("/command", {"action":"stop"})
            assert switch_ms < 1000, switch_ms
            wait_for(lambda: len(dav.cancelled_slow), lambda n: n >= 2, limit=2)
            cold_gets = dav.gets[DFF]
            assert cold_gets == 1
            play(DFF)
            try:
                reused = rendering(DFF)
                assert reused["cloudCacheReused"] and dav.gets[DFF] == cold_gets
            finally:
                mobile("/command", {"action":"stop"})
            play(DSF)
            try:
                dsf = rendering(DSF)
                assert dsf["cloudBytes"] == dav.sizes[DSF] and dav.gets[DSF] == 1
            finally:
                mobile("/command", {"action":"stop"})
            assert not api("/api/status")["playing"] and not api("/api/status")["cloudPreparing"]
            assert api("/api/settings")["kv"]["backend"] == "null"
            assert api("/api/mobile-admin", {"action":"disable"})["ok"]
            print(f"PASS pending streamed {preparing['cloudBytes']}/{preparing['cloudTotal']} bytes, "
                  f"stop {stop_ms} ms, switch {switch_ms} ms, 2 upstream cancellations, "
                  f"DFF and DSF rendered, DFF hot playback made no repeat GET")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
