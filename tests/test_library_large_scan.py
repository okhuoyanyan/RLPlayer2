"""Scan a private 30k-track library through the production HTTP entry points."""
import argparse
import ctypes
import concurrent.futures
import json
import os
from pathlib import Path
import shutil
import statistics
import struct
import threading
import time
from urllib.parse import quote

from test_cloud_range_playback import backend, short_test_directory, wait_for
from project_test_temp import project_temp_root, require_safe_output


ROOT_NAMES = ("默认音乐", *(f"ROON #{n}" for n in range(1, 10)), "steam")
TRACKS_PER_ROOT = 2800
EXPECTED = len(ROOT_NAMES) * TRACKS_PER_ROOT


def riff_chunk(tag, body):
    return tag + struct.pack("<I", len(body)) + body + (b"\0" if len(body) % 2 else b"")


def media_tree(location, albums_per_root):
    roots = [location / name for name in ROOT_NAMES]
    marker = location / f"fixture-complete-{albums_per_root}"
    if marker.is_file() or (albums_per_root == 7 and (location / "fixture-complete").is_file()):
        return roots
    tracks_per_album = TRACKS_PER_ROOT // albums_per_root
    for root_number, root in enumerate(roots):
        for album_number in range(albums_per_root):
            album = f"AuditAlbum-{root_number:02}-{album_number:03}"
            folder = root / album
            folder.mkdir(parents=True)
            info = b"INFO" + b"".join(riff_chunk(key, text.encode() + b"\0") for key, text in (
                (b"IART", f"AuditArtist-{root_number:02}"), (b"IPRD", album), (b"INAM", f"AuditSong-{album}"),
            ))
            content = b"WAVE" + riff_chunk(b"fmt ", struct.pack("<HHIIHH", 1, 1, 8000, 16000, 2, 16))
            content += riff_chunk(b"LIST", info) + riff_chunk(b"data", b"\0" * 1600)
            first = folder / "track-000.wav"
            first.write_bytes(riff_chunk(b"RIFF", content))
            for number in range(1, tracks_per_album):
                os.link(first, folder / f"track-{number:03}.wav")
    marker.touch()
    return roots


def peak_memory(pid):
    kernel = ctypes.windll.kernel32
    kernel.OpenProcess.restype = ctypes.c_void_p
    kernel.CloseHandle.argtypes = [ctypes.c_void_p]
    psapi = ctypes.windll.psapi
    psapi.GetProcessMemoryInfo.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32]
    handle = kernel.OpenProcess(0x1400, False, pid)
    if not handle:
        raise OSError("could not read fixture player memory")
    try:
        values = (ctypes.c_size_t * 10)()
        values[0] = ctypes.sizeof(values)
        if not psapi.GetProcessMemoryInfo(handle, ctypes.byref(values), values[0]):
            raise OSError("could not query fixture player memory counters")
        return values[1]
    finally:
        kernel.CloseHandle(handle)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    parser.add_argument("--media-dir", type=Path)
    parser.add_argument("--compact-albums", action="store_true")
    args = parser.parse_args()
    if os.environ.get("RTA_NO_DEVICE") != "1" or os.environ.get("RTA_NET_TESTS") != "0":
        raise RuntimeError("Use the isolated offline runner")
    exe = args.exe.resolve()
    albums_per_root = 7 if args.compact_albums else 140
    with short_test_directory("library-30k-") as scratch:
        scratch = Path(scratch)
        media = require_safe_output(args.media_dir, "--media-dir") if args.media_dir else scratch / "media"
        if not media.is_relative_to(project_temp_root()) or media == project_temp_root():
            raise ValueError("Fixture media must stay inside the project build-temp directory")
        roots = media_tree(media, albums_per_root)
        private = scratch / "app"
        private.mkdir()
        shutil.copy2(exe, private / "rtaweb.exe")
        (private / "rlplayer-library.conf").write_text(str(roots[0]) + "\n", encoding="utf-8")
        (private / "rlplayer-playlist.txt").touch()
        (private / "rlplayer-settings.conf").write_text(
            "backend=null\nvolume=-80\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\nisp=0\ngpuvendor=off\n")
        env = {**os.environ, "RLPLAYER_GPU": "off", "RLPLAYER_LIBRARY_DIR": str(private),
               "RLPLAYER_UPDATE_DIR": str(private / "update")}
        env.pop("RLPLAYER_CLOUDCORE_CONF", None)
        env.pop("RLPLAYER_CLOUDCORE_DLL", None)
        print(f"Fixture scratch: {scratch}", flush=True)
        print(f"Fixture music: {media}; directory entries: {EXPECTED}", flush=True)
        with backend(private, env) as api:
            status = lambda: api("/api/lib/status")
            wait_for(status, lambda current: not current["scanning"], 90)
            assert status()["tracks"] == TRACKS_PER_ROOT
            assert api("/api/lib/scan", {"full": "1"})["ok"]
            assert status()["scanning"], "first scan finished before concurrent registration could be tested"
            timings = {name: [] for name in ("status", "albums", "artists-via-albums", "search", "queue")}
            errors = []
            stop = threading.Event()

            def observer():
                try:
                    while not stop.is_set():
                        for name, route in (
                            ("status", "/api/lib/status"), ("albums", "/api/lib/albums"),
                            ("artists-via-albums", "/api/lib/albums?q=AuditArtist"),
                            ("search", "/api/lib/search?q=AuditSong&limit=10"), ("queue", "/api/queue"),
                        ):
                            start = time.perf_counter()
                            reply = api(route)
                            timings[name].append((time.perf_counter() - start) * 1000)
                            assert reply["ok"], (name, reply)
                        stop.wait(.075)
                except BaseException as error:
                    errors.append(error)

            worker = threading.Thread(target=observer)
            worker.start()
            started = time.perf_counter()
            queued = 0
            try:
                for root in roots[1:]:
                    assert api("/api/lib/roots", {"add": str(root)})["ok"]
                    queued += api("/api/lib/scan", {}).get("queued", False)
                settled = wait_for(status, lambda current: not current["scanning"], 120)
            finally:
                stop.set()
                worker.join()
            print("After directory additions:", settled, "queued:", queued, flush=True)
            assert not errors, errors
            assert settled["tracks"] == EXPECTED, settled
            assert len(api("/api/lib/stats")["roots"]) == len(roots)
            albums = api("/api/lib/albums")["albums"]
            assert len(albums) == len(ROOT_NAMES) * albums_per_root, len(albums)
            assert {album["artist"] for album in albums} == {f"AuditArtist-{i:02}" for i in range(len(roots))}
            assert sum(album["n"] for album in albums) == EXPECTED
            index = (private / "rlplayer-index.tsv").read_text(encoding="utf-8")
            paths = [line.split("\t", 1)[0].casefold() for line in index.splitlines() if line and not line.startswith("#")]
            assert len(paths) == len(set(paths)) == EXPECTED
            for root_index in range(len(roots)):
                last_album = f"AuditAlbum-{root_index:02}-{albums_per_root - 1:03}"
                if args.compact_albums and (media / "fixture-complete").is_file():
                    last_album = f"AuditAlbum-{root_index:02}-{albums_per_root - 1:02}"
                hits = api("/api/lib/search?q=" + quote(last_album) + "&limit=2")["tracks"]
                assert len(hits) == 2 and all(f"AuditArtist-{root_index:02}" == hit["artist"] for hit in hits)
            invalid = private / "not-indexed"
            assert api("/api/lib/remove", {"path": str(invalid)})["removed"] == 0
            assert len(api("/api/lib/albums")["albums"]) == len(albums)
            barrier = threading.Barrier(2)

            def concurrent_scan():
                barrier.wait(timeout=5)
                return api("/api/lib/scan", {})

            with concurrent.futures.ThreadPoolExecutor(max_workers=2) as requests:
                submissions = [requests.submit(concurrent_scan) for _ in range(2)]
                replies = [result.result(timeout=10) for result in submissions]
            assert all(reply["ok"] for reply in replies) and sum(reply.get("queued", False) for reply in replies) == 1
            assert wait_for(status, lambda current: not current["scanning"], 90)["tracks"] == EXPECTED
            off = roots[5]
            stash = off.with_name(off.name + " offline-test")
            off.rename(stash)
            try:
                assert api("/api/lib/scan", {})["ok"]
                disconnected = wait_for(status, lambda current: not current["scanning"], 90)
                assert disconnected["tracks"] == EXPECTED and "无法访问" in disconnected["msg"], disconnected
                assert api("/api/lib/prune", {})["removed"] == 0
                assert len(api("/api/lib/albums")["albums"]) == len(albums)
            finally:
                stash.rename(off)
            assert api("/api/lib/scan", {})["ok"]
            repeated = wait_for(status, lambda current: not current["scanning"], 90)
            assert repeated["tracks"] == EXPECTED and repeated["cached"] == EXPECTED and repeated["probed"] == 0, repeated
            assert not api("/api/status")["playing"] and not api("/api/queue")["items"]
            measurements = {name: {"samples": len(values), "maxMs": round(max(values), 2),
                                   "medianMs": round(statistics.median(values), 2)}
                            for name, values in timings.items()}
            assert all(row["samples"] >= 2 and row["maxMs"] < 1500 for row in measurements.values()), measurements
            print(json.dumps(dict(wallSeconds=time.perf_counter() - started, peakBytes=peak_memory(api.pid),
                                  requests=measurements, repeated=repeated), ensure_ascii=False), flush=True)
        # External Windows editors can rewrite the persisted index as CRLF.
        disk_index = private / "rlplayer-index.tsv"
        original = disk_index.read_bytes()
        assert b"#roots-v1\t" in original and b"\r\n" not in original
        disk_index.write_bytes(original.replace(b"\n", b"\r\n"))
        restart_started = time.perf_counter()
        with backend(private, env) as api:
            listening_ms = (time.perf_counter() - restart_started) * 1000
            restarted = wait_for(lambda: api("/api/lib/status"), lambda current: not current["scanning"], 90)
            assert restarted["tracks"] == EXPECTED, restarted
            assert restarted["lastScanMs"] == 0, restarted
            first_album_started = time.perf_counter()
            assert len(api("/api/lib/albums")["albums"]) == len(ROOT_NAMES) * albums_per_root
            print(json.dumps({"restartPingMs": round(listening_ms, 2),
                              "firstAlbumReadMs": round((time.perf_counter() - first_album_started) * 1000, 2)}),
                  flush=True)
            assert not api("/api/status")["playing"] and not api("/api/queue")["items"]
            print("Restarted tracks:", restarted["tracks"], flush=True)
            for number, root in enumerate(roots, 1):
                removed = api("/api/lib/roots", {"remove": str(root)})
                assert removed["ok"], (number, removed)
                print(f"Removed configured root {number}/{len(roots)}", flush=True)
            cleared = wait_for(lambda: api("/api/lib/status"), lambda current: not current["scanning"], 90)
            assert cleared["tracks"] == 0 and not api("/api/lib/stats")["roots"], cleared
        with backend(private, env) as api:
            cleared = api("/api/lib/status")
            assert cleared["tracks"] == 0 and cleared["lastScanMs"] == 0 and not cleared["scanning"], cleared
            assert not api("/api/lib/stats")["roots"] and not api("/api/lib/albums")["albums"]
            print("Explicit empty library remained empty after restart.", flush=True)
            assert api("/api/lib/roots", {"add": str(roots[-1])})["ok"]
        with backend(private, env) as api:
            restored = wait_for(lambda: api("/api/lib/status"), lambda current: not current["scanning"], 90)
            assert restored["tracks"] == TRACKS_PER_ROOT, restored
            assert api("/api/lib/stats")["roots"] == [str(roots[-1])]
            print("A saved root was scanned after restart even without a pre-exit scan request.", flush=True)


if __name__ == "__main__":
    main()
