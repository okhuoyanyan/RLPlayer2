"""Exercise a real WebView2 download against a loopback server and the real player queue."""
from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
import shutil
import struct
import subprocess
import sys
import threading
import time

from test_cloud_range_playback import backend, short_test_directory

WAV = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + 2048, b"WAVE", b"fmt ", 16,
                  1, 1, 44100, 88200, 2, 16, b"data", 2048) + bytes(2048)


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_GET(self):
        if self.path == "/":
            self.server.page_hits += 1
            data = b"""<!doctype html><meta charset=utf-8><a download href="/download"
                       style="position:absolute;left:12px;top:12px;width:220px;height:100px;
                       display:flex;align-items:center;justify-content:center">Download</a>"""
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
        elif self.path == "/download":
            self.server.download_hits += 1
            data = self.server.payload
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Disposition", f'attachment; filename="{self.server.filename}"')
        else:
            self.send_error(404)
            return
        if self.path != "/download" or self.server.length != "unknown":
            length = len(data) + (100 if self.path == "/download" and self.server.length == "truncated" else 0)
            self.send_header("Content-Length", str(length))
        self.end_headers()
        self.wfile.write(data)


def test_download(exe, fixture, private):
    shutil.copy2(exe, private / "rtaweb.exe")
    (private / "rlplayer-settings.conf").write_text("backend=null\nmetaon=0\nanlmaster=0\ngpuvendor=off\n")
    (private / "rlplayer-playlist.txt").touch()
    env = {**os.environ, "RTA_NO_DEVICE": "1", "RTA_NET_TESTS": "0", "RLPLAYER_GPU": "off",
           "RLPLAYER_LIBRARY_DIR": str(private), "RLPLAYER_UPDATE_DIR": str(private / "update")}
    subprocess.run([fixture, "--pure"], env=env, check=True, timeout=10)
    with ThreadingHTTPServer(("127.0.0.1", 0), Fixture) as server:
        server.page_hits = server.download_hits = 0
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            with backend(private, env) as api:
                root = private / "data" / "cloud-import" / "xunlei"
                for filename, payload, length, expected in (
                    ("track.wav", WAV, "known", "已加入播放队列"),
                    ("unknown.wav", WAV, "unknown", "已加入播放队列"),
                    ("package.zip", b"not an audio file", "known", "仅可导入官网提供的音频文件"),
                    ("invalid.wav", b"<html>not an audio file</html>", "known", "下载未完成或文件不是受支持的音频"),
                    ("truncated.wav", WAV, "truncated", "下载未完成或文件不是受支持的音频"),
                ):
                    server.filename, server.payload, server.length = filename, payload, length
                    before = (server.page_hits, server.download_hits)
                    args = [fixture, str(server.server_port), str(api.port), private, expected]
                    if filename == "track.wav":
                        args.append("--click-link")
                    try:
                        subprocess.run(args, cwd=private, env=env, check=True, timeout=50)
                    except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
                        print(f"Fixture HTTP observed pages={server.page_hits - before[0]}, "
                              f"downloads={server.download_hits - before[1]}", file=sys.stderr)
                        print(f"Fixture queue count={len(api('/api/queue')['items'])}, "
                              f"published WAV count={len(list(root.glob('*.wav')))}", file=sys.stderr)
                        raise
                    assert server.page_hits > before[0] and server.download_hits > before[1]
                saved = list(root.glob("*.wav"))
                assert len(saved) == 2 and all(path.read_bytes() == WAV for path in saved)
                assert not list((root / "incoming").iterdir())
                queue = api("/api/queue")
                assert len(queue["items"]) == 2 and set(queue["items"]) == {str(path) for path in saved}, queue
                assert not api("/api/status")["playing"]
        finally:
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    scratch = short_test_directory("cloud-official-")
    print(f"Fixture scratch: {scratch.name}", flush=True)
    try:
        test_download(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(scratch.name))
    finally:
        primary_error = sys.exc_info()[0]
        deadline = time.monotonic() + 25
        while True:
            try:
                scratch.cleanup()
                break
            except PermissionError:
                if time.monotonic() >= deadline:
                    print(f"Fixture WebView2 files are still busy: {scratch.name}", file=sys.stderr)
                    if primary_error is None:
                        raise
                    break
                time.sleep(.5)
