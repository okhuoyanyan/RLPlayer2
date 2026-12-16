"""Isolated gate for PC playback of original files delivered over UPnP."""
import argparse
from contextlib import ExitStack
import hashlib
from http.client import HTTPConnection
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import ipaddress
import json
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
import threading
import time
from types import SimpleNamespace

import rlplayer_cast_receiver as cast


ANDROID = (
    (".mp3", "eba16aaddf5130d500b71d0701d3a0c16b1891ab4cd417d0828f2c6c9aaf1ff9", 4.0),
    (".aac", "a6343002fc5c928a8a0edce7698c928e1e28a02d965c69622a4e1906bcfc1a2c", 2.9917),
    (".m4a", "520d6bacb462787f86b6e06c295c839c34cf1631f6610d6742c1888f2294684f", 4.0),
    (".m4a", "c1af7dccd9e0c3609435471c6e1b58ce65ccedeef92fbf0fe0d933707bd22a89", 3.0),
)


def wait(probe, seconds, reason):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        result = probe()
        if result:
            return result
        time.sleep(.04)
    raise AssertionError(reason)


def sha(file):
    with file.open("rb") as reader:
        return hashlib.file_digest(reader, "sha256").hexdigest()


def port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def background(server, stack):
    threading.Thread(target=server.serve_forever, daemon=True).start()
    stack.callback(server.shutdown)


def stop(child):
    if child.poll() is None:
        child.terminate()
        child.wait(timeout=10)


def monitor(status, cache, extension, expected_sha, expected_length, timeout=25):
    peak = 0.0
    duration = 0.0
    file = None

    def active():
        nonlocal peak, duration, file
        state = status()
        reported = state.get("current", "")
        if not reported:
            return False
        current = Path(reported).resolve()
        if current.parent != cache or current.suffix.lower() != extension or not current.is_file():
            return False
        if file is None and sha(current) == expected_sha:
            file = current
        if current != file:
            return False
        if state.get("error"):
            raise AssertionError(f"PC playback error: {state['error']}")
        if state.get("playing"):
            peak = max(peak, float(state.get("pos") or 0))
            duration = max(duration, float(state.get("dur") or 0))
        return not state.get("playing") and not state.get("paused") and peak > 0

    wait(active, timeout, f"File {extension} never completed with target SHA {expected_sha}")
    assert file is not None and file.is_file() and sha(file) == expected_sha
    assert abs(duration - expected_length) <= .3 and peak >= expected_length * .82, (extension, peak, duration)
    print(f"CAST_FORMAT_PASS {extension} SHA256={expected_sha} bytes={file.stat().st_size} "
          f"head={peak:.3f}s duration={duration:.3f}s naturallyStopped=true", flush=True)


def fixtures(encoder, root):
    options = ["-hide_banner", "-loglevel", "error", "-y"]
    tone = ["-f", "lavfi", "-i", "sine=f=523.25:r=44100:d=3"]
    paths = []
    for filename, args, mime in (
        ("music.mp3", ["-c:a", "libmp3lame"], "audio/mpeg"),
        ("music.aac", ["-c:a", "aac", "-f", "adts"], "audio/aac"),
        ("aac.m4a", ["-c:a", "aac"], "audio/mp4"),
        ("alac.m4a", ["-c:a", "alac"], "audio/mp4"),
        ("music.wav", ["-c:a", "pcm_s16le"], "audio/wav"),
        ("music.flac", ["-c:a", "flac"], "audio/flac"),
    ):
        path = root / filename
        subprocess.run([str(encoder), *options, *tone, *args, str(path)], check=True, timeout=25)
        paths.append((path, mime))
    video = root / "video.mp4"
    subprocess.run([str(encoder), *options, "-f", "lavfi", "-i", "color=c=blue:s=64x64:r=24:d=3",
                    *tone, "-c:v", "mpeg4", "-c:a", "aac", str(video)], check=True, timeout=25)
    corrupt = root / "corrupt.mp3"
    corrupt.write_bytes(b"ID3\x03\0\0\0\0\0\0" + bytes(240))
    return paths, [(video, "audio/mp4"), (corrupt, "audio/mpeg"), (paths[0][0], "audio/aac")]


def loopback(args, root, pc_port, cache, status, stack):
    assert args.fixture_ffmpeg is not None, "Supply an encoder-capable FFmpeg with --fixture-ffmpeg"
    generated, rejected = fixtures(args.fixture_ffmpeg.resolve(), root)
    good = [(path, mime, 3.0) for path, mime in generated]
    if args.dsf_fixture:
        good.append((args.dsf_fixture.resolve(), "audio/x-dsf", 10.0))
    items = good + [(path, mime, 0) for path, mime in rejected]
    responses = {f"/fixture/{i}": (path.read_bytes(), mime) for i, (path, mime, _) in enumerate(items)}

    class Music(BaseHTTPRequestHandler):
        def log_message(self, *_): pass

        def do_GET(self):
            value = responses.get(self.path)
            if value is None:
                self.send_error(404)
                return
            data, mime = value
            self.send_response(200)
            self.send_header("Content-Type", mime)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

    source = stack.enter_context(ThreadingHTTPServer(("127.0.0.1", 0), Music))
    background(source, stack)
    # Only in this test process. The shipped executable still accepts solely RFC1918 LAN addresses.
    original_private = cast.PRIVATE
    cast.PRIVATE = (ipaddress.IPv4Network("127.0.0.0/8"),)
    stack.callback(setattr, cast, "PRIVATE", original_private)
    renderer = cast.Renderer(SimpleNamespace(network=ipaddress.IPv4Interface("127.0.0.1/8"), listen_port=0,
        player_port=pc_port, cache=cache, cache_mib=32, max_mib=8, backend="null", name="Local QA",
        ffprobe=args.release / "ffprobe.exe"))
    listener = stack.enter_context(cast.HttpServer(renderer))
    background(listener, stack)
    stack.callback(renderer.shutdown)

    def soap(action, fields=""):
        body = (f'<s:Envelope xmlns:s="{cast.SOAP}"><s:Body><u:{action} xmlns:u="{cast.SERVICE}">'
                f"<InstanceID>0</InstanceID>{fields}</u:{action}></s:Body></s:Envelope>")
        conn = HTTPConnection("127.0.0.1", listener.server_port, timeout=4)
        try:
            conn.request("POST", "/avtransport", body, {"SOAPACTION": cast.SERVICE + "#" + action})
            response = conn.getresponse()
            return response.status, response.read()
        finally:
            conn.close()

    for number, (file, _, length) in enumerate(items):
        signed = f"http://127.0.0.1:{source.server_port}/fixture/{number}"
        assert soap("SetAVTransportURI", f"<CurrentURI>{signed}</CurrentURI>")[0] == 200
        assert soap("Play", "<Speed>1</Speed>")[0] == 200
        if number < len(good):
            monitor(status, cache, file.suffix, sha(file), length)
        else:
            wait(lambda: b"ERROR_OCCURRED" in soap("GetTransportInfo")[1], 10, f"Invalid input allowed: {file.name}")
            assert not status()["playing"] and len(list(cache.glob("rlp-cast-*"))) == len(good)
            print("CAST_FORMAT_REJECT_PASS", file.name, flush=True)


def run(args):
    args.release = args.release.resolve()
    with tempfile.TemporaryDirectory(prefix="rlplayer-cast-release-gate-") as name, ExitStack() as stack:
        root = Path(name).resolve()
        cache = root / "cache"
        cache.mkdir()
        pc_port = port()
        for file in ("rtaweb.exe", "ffprobe.exe", "ffmpeg.exe"):
            shutil.copy2(args.release / file, root / file)
        (root / "rlplayer-settings.conf").write_text("backend=null\nrate=src\nvolume=-120\nmetaon=0\nanlmaster=0\n",
                                                     encoding="utf-8")
        log = stack.enter_context((root / "player.log").open("w+b"))
        player = subprocess.Popen([str(root / "rtaweb.exe"), "--port", str(pc_port)], cwd=root,
                                  stdout=log, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
        stack.callback(stop, player)

        def status():
            if player.poll() is not None:
                log.seek(0)
                raise AssertionError(log.read().decode("utf-8", "replace")[-3000:])
            return cast.pc_connection(pc_port, "/api/status")

        def started():
            try:
                return status().get("ok")
            except OSError:
                return False
        wait(started, 15, "Isolated PC did not start")
        if not args.network:
            loopback(args, root, pc_port, cache, status, stack)
            return
        receiver = (args.receiver or args.release / "CastReceiver" / "RLPlayerCastReceiver.exe").resolve()
        listener = subprocess.Popen([str(receiver), "--network", args.network, "--player-port", str(pc_port),
                                     "--listen-port", str(args.listen_port), "--backend", "null",
                                     "--cache", str(cache), "--ffprobe", str(args.release / "ffprobe.exe")],
                                    cwd=root, creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
        def end_listener():
            if listener.poll() is None:
                import signal
                try:
                    listener.send_signal(signal.CTRL_BREAK_EVENT)
                    listener.wait(timeout=8)
                except (subprocess.TimeoutExpired, OSError):
                    stop(listener)
        stack.callback(end_listener)
        device = ipaddress.IPv4Interface(args.network).ip
        url = f"http://{device}:{args.listen_port}/device.xml"
        def receiver_ready():
            if listener.poll() is not None:
                raise AssertionError(f"Portable receiver exited before listening, code {listener.returncode}")
            connection = HTTPConnection(str(device), args.listen_port, timeout=1)
            try:
                connection.request("GET", "/device.xml")
                result = connection.getresponse()
                return result.status == 200 and b"MediaRenderer" in result.read(65536)
            except OSError:
                return False
            finally:
                connection.close()
        wait(receiver_ready, 20, "Portable receiver did not start listening in the isolated instance")
        print(f"CAST_ANDROID_READY renderer={url} nullPcPort={pc_port} cache={cache}", flush=True)
        for index, (extension, expected, seconds) in enumerate(ANDROID):
            monitor(status, cache, extension, expected, seconds, timeout=args.startup_timeout if index == 0 else 25)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--release", required=True, type=Path)
    parser.add_argument("--fixture-ffmpeg", type=Path)
    parser.add_argument("--dsf-fixture", type=Path, help="Optional ten-second original DSD64 fixture")
    parser.add_argument("--network", help="Only use for explicit LAN/Thor tests; supply the local IPv4/prefix")
    parser.add_argument("--listen-port", type=int, default=28756)
    parser.add_argument("--startup-timeout", type=int, default=120, help="Seconds to wait for Thor's first transfer")
    parser.add_argument("--receiver", type=Path)
    run(parser.parse_args())
