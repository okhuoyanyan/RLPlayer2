"""Exercise selected cloud music through the production library and queue."""

import base64
from contextlib import ExitStack, contextmanager
import json
import os
from pathlib import Path
import secrets
import shutil
import struct
import sys
import threading
from urllib.parse import quote
import wave

from test_cloud_range_playback import (
    TRACK, FLAC_TRACK, SOURCE, Dav, ThreadingHTTPServer, backend,
    short_test_directory, wait_for,
)


@contextmanager
def dav_fixture():
    password = secrets.token_urlsafe(18)
    with ThreadingHTTPServer(("127.0.0.1", 0), Dav) as server:
        server.auth = "Basic " + base64.b64encode(f"tester:{password}".encode()).decode()
        server.flac = (SOURCE / "tests/fixtures/waveform336.flac").read_bytes()
        server.reads, server.full_gets = [], []
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            yield server, password
        finally:
            server.shutdown()
            worker.join()


def register(api, fixture, label):
    server, password = fixture
    result = api("/api/cloudcore/config", {
        "provider": "webdav", "label": label, "root": "/",
        "field.address": f"http://127.0.0.1:{server.server_port}",
        "field.username": "tester", "field.password": password,
    })
    assert result["ok"], result
    return result["activeId"]


def select(api, account, path, kind="file", selected=True):
    result = api("/api/cloudcore/library/selection", {
        "accountId": account, "path": path, "kind": kind, "selected": str(int(selected)),
    })
    assert result["ok"], result


def scan(api, account):
    result = api("/api/cloudcore/library/scan", {"accountId": account})
    assert result["ok"], result
    result = wait_for(lambda: api("/api/cloudcore/library"), lambda j: not j["busy"], limit=20)
    return next(row["trackCount"] for row in result["accounts"] if row["id"] == account)


def views(api):
    return api("/api/lib/search?source=cloud")["tracks"]


def local_index(private):
    music = private / "本地曲库"
    music.mkdir()
    rows = ["#libIndexV\t6", "#sourceDepthV\t1"]
    for i in range(301):
        path = music / f"Local-{i:03d}.wav"
        with wave.open(str(path), "wb") as wav:
            wav.setparams((1, 2, 8_000, 0, "NONE", "not compressed"))
            wav.writeframes(bytes(160))
        row = [str(path), "0", str(path.stat().st_size), "第二张 & Live", "藏品", "藏品",
               path.stem, "0", "0", "0", "8000", "16", "1", "0.01", "0", "",
               "", "0", "0", "0", "tagged", "pcm_s16le", "1"]
        rows.append("\t".join(row))
    (private / "rlplayer-index.tsv").write_text("\n".join(rows) + "\n", encoding="utf-8")


def official_import(private):
    folder = private / "data" / "cloud-import" / "quark"
    folder.mkdir(parents=True, exist_ok=True)
    file = folder / "ce4d40f6-c6ed-4bc8-bd15-7d51e153ad4c-官网下载.wav"
    with wave.open(str(file), "wb") as wav:
        wav.setparams((1, 2, 8_000, 0, "NONE", "not compressed"))
        wav.writeframes(bytes(160))
    base = file.read_bytes()
    info = b"INFO"
    for key, value in ((b"IART", "Fixture Artist"), (b"IPRD", "Fixture Release"), (b"INAM", "Fixture Title")):
        data = value.encode("ascii") + b"\x00"
        info += key + struct.pack("<I", len(data)) + data + (b"\x00" if len(data) % 2 else b"")
    body = base[8:] + b"LIST" + struct.pack("<I", len(info)) + info
    file.write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)
    return file


def play_from_album(api, album, index):
    assert api("/api/settings")["kv"]["backend"] == "null"
    print("=== Null 输出，单次观测少于 8 秒，输出峰值 ≤ -80 dBFS，不打开声卡 ===", flush=True)
    result = api("/api/lib/play", {"k": album, "i": index, "backend": "null",
                                  "volume": "-80", "rate": "src", "isp": "0"})
    assert result["ok"], result


def main():
    if os.environ.get("RTA_NO_DEVICE") != "1" or os.environ.get("RTA_NET_TESTS") != "0":
        raise RuntimeError("Use the project's isolated test runner with RTA_NO_DEVICE=1 and RTA_NET_TESTS=0")
    exe = Path(sys.argv[1]).resolve()
    with ExitStack() as context:
        private = Path(context.enter_context(short_test_directory("cloud-lib-")))
        for name in ("rtaweb.exe", "rlcloud.dll"):
            shutil.copy2(exe.with_name(name), private / name)
        (private / "rlplayer-settings.conf").write_text(
            "backend=null\nvolume=-80\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\nisp=0\ngpuvendor=off\n")
        (private / "rlplayer-playlist.txt").touch()
        local_index(private)
        env = {**os.environ, "RLPLAYER_CLOUDCORE_DLL": str(private / "rlcloud.dll"),
               "RLPLAYER_GPU": "off", "RLPLAYER_LIBRARY_DIR": str(private),
               "RLPLAYER_UPDATE_DIR": str(private / "update")}
        env.pop("RLPLAYER_CLOUDCORE_CONF", None)
        first = context.enter_context(dav_fixture())
        second = context.enter_context(dav_fixture())
        with backend(private, env) as api:
            a = register(api, first, "回环甲")
            b = register(api, second, "回环乙")
            select(api, a, TRACK)
            select(api, a, FLAC_TRACK)
            assert scan(api, a) == 2
            select(api, b, TRACK)
            assert scan(api, b) == 1
            rows = views(api)
            assert len(rows) == 3, rows
            assert {row["artist"] for row in rows} == {"藏品"}, rows
            assert {row["album"] for row in rows} == {"第二张 & Live"}, rows
            tracks = {row["path"]: row["trackId"] for row in rows}
            assert len(set(tracks.values())) == 3
            assert sum(row["title"] == "同名" for row in rows) == 2
            assert {row["sourceId"] for row in rows} == {a, b}
            page_one = api("/api/lib/search")
            assert len(page_one["tracks"]) == 300 and page_one["hasMore"] and page_one["nextOffset"] == 300
            page_two = api("/api/lib/search?offset=300")
            assert len(page_two["tracks"]) == 4 and not page_two["hasMore"] and page_two["nextOffset"] is None
            assert {row["path"] for row in page_two["tracks"] if row["source"] == "cloud"} == set(tracks)
            same = "/api/lib/search?source=cloud&limit=1&q=" + quote("同名")
            first_hit, second_hit = api(same), api(same + "&offset=1")
            assert first_hit["nextOffset"] == 1 and first_hit["hasMore"] and not second_hit["hasMore"]
            assert {r["sourceId"] for page in (first_hit, second_hit) for r in page["tracks"]} == {a, b}
            album, = api("/api/lib/albums")["albums"]
            assert set(album["sourceTypes"]) == {"local", "cloud"}, album
            assert {origin["sourceId"] for origin in album["origins"] if origin["source"] == "cloud"} == {a, b}, album
            assert api("/api/lib/enqueue?k=" + quote(album["k"]), {})["ok"]
            assert all(path.startswith("rlcloud://") for path in tracks)
            queue = api("/api/queue")
            assert set(tracks) <= set(queue["items"]), queue
            assert all(not fixture[0].reads and not fixture[0].full_gets for fixture in (first, second))
            detail = api("/api/lib/album?k=" + quote(album["k"]))["tracks"]
            wav = next(row for row in detail if row["sourceId"] == a and row["path"].endswith(".wav"))
            flac = next(row for row in detail if row["sourceId"] == a and row["path"].endswith(".flac"))
            assert api("/api/meta?file=" + quote(wav["path"]))["source"] == "cloud"
            first_dav, second_dav = first[0], second[0]
            try:
                play_from_album(api, album["k"], wav["i"])
                status = wait_for(lambda: api("/api/status"), lambda s: s.get("pos", 0) > 0 and s["playing"])
                assert not status["error"] and first_dav.reads and not second_dav.reads
                assert not first_dav.full_gets
                api("/api/stop", {})
                play_from_album(api, album["k"], flac["i"])
                wait_for(lambda: first_dav.full_gets[:], lambda names: names == [FLAC_TRACK])
                cache = private / "data" / "cloudcache"
                wait_for(lambda: any(f.is_file() and f.read_bytes() == first_dav.flac
                                     for f in cache.rglob("*.flac")), bool)
                assert not second_dav.full_gets
            finally:
                api("/api/stop", {})
        with backend(private, env) as api:
            assert {row["path"]: row["trackId"] for row in views(api)} == tracks
            select(api, b, TRACK, selected=False)
            assert len(views(api)) == 2
            select(api, b, TRACK)
            assert scan(api, b) == 1
            assert {row["path"]: row["trackId"] for row in views(api)} == tracks
            downloaded = official_import(private)
            assert api("/api/add", {"file": str(downloaded)})["ok"]
            imported = next(row for row in views(api) if row["sourceId"] == "official:quark")
            assert (imported["title"], imported["artist"], imported["album"]) == (
                "Fixture Title", "Fixture Artist", "Fixture Release"), imported
            assert api("/api/meta?file=" + quote(imported["path"]))["source"] == "cloud"
            old_download = downloaded.with_name("ce4d40f6-c6ed-4bc8-bd15-7d51e153ad4d.wav")
            with wave.open(str(old_download), "wb") as wav:
                wav.setparams((1, 2, 8_000, 0, "NONE", "not compressed"))
                wav.writeframes(bytes(160))
            assert api("/api/add", {"file": str(old_download)})["ok"]
            untagged = next(row for row in views(api) if row["path"] == str(old_download))
            assert (untagged["title"], untagged["artist"], untagged["album"]) == (
                "未知曲目", "未知艺人", "未知专辑"), untagged
            now_playing = api("/api/meta?file=" + quote(untagged["path"]))
            assert (now_playing["title"], now_playing["artist"], now_playing["album"]) == (
                "未知曲目", "未知艺人", "未知专辑"), now_playing
        print(json.dumps({"libraryTracks": 3, "distinctAccounts": 2, "stableAfterRestart": True,
                          "deselectAndRescan": True, "enqueueFromAlbum": True,
                          "mixedAlbum": True, "paginationTracks": 304, "filteredPagination": True,
                          "wavRangedLibraryPlayback": True, "flacLibraryCacheBytes": True,
                          "officialImportNativeTags": True, "legacyInternalNamesHidden": True}))


if __name__ == "__main__":
    main()
