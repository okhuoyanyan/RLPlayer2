"""Run the production cloud scan against a paginated loopback OpenList catalog."""

from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import sys
import threading
import time
from urllib.parse import urlencode

from test_cloud_library_views import select
from test_cloud_range_playback import (
    BaseHTTPRequestHandler, ThreadingHTTPServer, backend, short_test_directory, wait_for,
)


class Catalog(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_POST(self):
        request = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        path = request["path"]
        assert self.headers.get("Authorization") == "fixture-session"
        if self.path == "/api/fs/get" and path in ("/music/songs", "/music/others"):
            body = json.dumps({"code": 200, "data": {"name": path.rsplit("/", 1)[1], "is_dir": True}}).encode()
            self.send_json(body)
            return
        if self.path != "/api/fs/list" or path not in ("/music", "/music/songs", "/music/others"):
            self.send_error(404)
            return
        page, size = request["page"], request["per_page"]
        if path == "/music":
            total = 2
            entries = [{"name": name, "is_dir": True} for name in ("songs", "others")][(page - 1) * size:page * size]
        elif path == "/music/others":
            total = 1
            entries = [{"name": "other-album.flac", "size": 4096}]
        else:
            self.server.pages.append(page)
            if page == 2 and self.server.hold:
                self.server.entered.set()
                self.server.unblock.wait(20)
            if page == self.server.failed_page:
                self.send_error(503)
                return
            total = self.server.total
            start = (page - 1) * size
            entries = [{"name": f"piece-{i:05}.flac", "size": 4096 + i}
                       for i in range(start, min(start + size, total))]
            if self.server.total == 2 and entries:
                entries[-1]["name"] = "obsolete.flac"
            if self.server.recover and page == 1:
                entries[0]["name"] = "recovered-after-restart.flac"
        body = json.dumps({"code": 200, "data": {"total": total, "content": entries}}).encode()
        self.send_json(body)

    def send_json(self, body):
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass


def test_scan(private, env, catalog):
    def state(api, account):
        reply = api("/api/cloudcore/library")
        row = next(row for row in reply["accounts"] if row["id"] == account)
        return reply["busy"], row

    def wait_done(api, account):
        return wait_for(lambda: state(api, account), lambda value: not value[0], limit=40)[1]

    def search(api, query):
        return api("/api/lib/search?" + urlencode({"source": "cloud", "q": query}))["tracks"]

    catalog.total = 2
    catalog.failed_page = None
    catalog.hold = False
    catalog.recover = False
    catalog.pages = []
    catalog.entered = threading.Event()
    catalog.unblock = threading.Event()
    with backend(private, env) as api:
        saved = api("/api/cloudcore/connect/openlist", {
            "mode": "instance", "provider": "baidu", "url": f"http://127.0.0.1:{catalog.server_port}",
            "root": "/music", "token": "fixture-session",
        })
        assert saved["ok"], saved
        account = saved["accountId"]
        scan_path = "/api/cloudcore/library/scan"
        selection_path = "/api/cloudcore/library/selection"
        select(api, account, "songs", "directory")
        assert api(scan_path, {"accountId": account})["ok"]
        assert wait_done(api, account)["trackCount"] == 2
        assert len(search(api, "obsolete")) == 1

        catalog.total = 32001
        first = api("/api/cloudcore/list?" + urlencode({"accountId": account, "path": "songs", "offset": 0}))
        assert len(first["items"]) == 200 and first["nextOffset"] == 200 and first["total"] == 32001, first
        last = api("/api/cloudcore/list?" + urlencode({"accountId": account, "path": "songs", "offset": 32000}))
        assert len(last["items"]) == 1 and "nextOffset" not in last and last["items"][0]["name"] == "piece-32000.flac", last
        catalog.pages.clear()
        catalog.hold = True
        started = time.perf_counter()
        assert api(scan_path, {"accountId": account})["ok"]
        try:
            assert catalog.entered.wait(5), "missing second HTTP page"
            with ThreadPoolExecutor(max_workers=4) as pool:
                probe = time.perf_counter()
                ping = pool.submit(api, "/api/ping")
                status = pool.submit(state, api, account)
                query = pool.submit(wait_for, lambda: search(api, "piece-00199"), bool, 3)
                browsing = pool.submit(api, "/api/cloudcore/list?" + urlencode({
                    "accountId": account, "path": "others", "offset": 0,
                }))
                busy, running = status.result(timeout=3)
                assert ping.result(timeout=3)["ok"] and time.perf_counter() - probe < 3
                assert busy and running["status"] == "running", running
                assert running.get("progress", {}).get("pagesRead", 0) == 1, running
                assert running["progress"]["tracksFound"] == 200, running
                assert running["progress"]["checkpointSaved"] and running["publishedTrackCount"] == 201, running
                assert len(query.result(timeout=3)) == 1, "validated first-page music was unavailable"
                assert browsing.result(timeout=3)["items"][0]["name"] == "other-album.flac"
                assert len(search(api, "obsolete")) == 1, "previous catalog was replaced mid-scan"
                assert not api(scan_path, {"accountId": account})["ok"], "duplicate pending scan was accepted"
                first_page_ms = round((time.perf_counter() - started) * 1000)
        finally:
            catalog.hold = False
            catalog.unblock.set()
        ready = wait_done(api, account)
        assert ready["status"] == "ready" and ready["trackCount"] == 32001, ready
        assert ready["progress"]["tracksAdded"] == 32000 and ready["progress"]["tracksRemoved"] == 1, ready
        assert len(search(api, "piece-32000")) == 1 and not search(api, "obsolete")
        assert catalog.pages == list(range(1, 162)), catalog.pages
        scan_ms = round((time.perf_counter() - started) * 1000)

        catalog.total = 32200
        catalog.failed_page = 2
        select(api, account, "others", "directory")
        assert api(scan_path, {"accountId": account})["ok"]
        failed = wait_done(api, account)
        assert failed["status"] == "error" and failed["trackCount"] == 32002, failed
        assert failed["progress"]["directoriesScanned"] == 1 and failed["progress"]["directoriesFailed"] == 1, failed
        assert len(search(api, "other-album")) == 1
        assert len(search(api, "piece-32000")) == 1 and not search(api, "piece-32199")
        with ThreadPoolExecutor(max_workers=2) as pool:
            removal = pool.submit(select, api, account, "others", "directory", False)
            background = pool.submit(search, api, "piece-32000")
            assert len(background.result(timeout=3)) == 1, "other tracks became unavailable during an index change"
            removal.result(timeout=7)
        assert not search(api, "other-album"), "a successful removal response left the removed track visible"

        catalog.total = 32001
        catalog.failed_page = None
        catalog.entered.clear()
        catalog.unblock.clear()
        catalog.hold = True
        assert api(scan_path, {"accountId": account})["ok"]
        try:
            assert catalog.entered.wait(5)
            assert api("/api/cloudcore/library/cancel", {"accountId": account})["ok"]
            cancelled = state(api, account)[1]
            assert cancelled["status"] == "cancelled" and cancelled["trackCount"] == 32001, cancelled
            assert wait_for(lambda: state(api, account), lambda value: not value[0], limit=3)[1]["status"] == "cancelled"
        finally:
            catalog.hold = False
            catalog.unblock.set()
        assert wait_done(api, account)["status"] == "cancelled"

        changes = [{"path": f"songs/piece-{i:05}.flac", "kind": "file", "selected": True}
                   for i in range(1200)]
        invalid = [{"path": "unexpected.flac", "kind": "file", "selected": True},
                   {"path": "../invalid.flac", "kind": "file", "selected": True}]
        assert not api(selection_path, {"accountId": account, "paths": json.dumps(invalid)})["ok"]
        assert state(api, account)[1]["selectedFileCount"] == 0
        assert api(selection_path, {"accountId": account, "paths": json.dumps(changes)})["ok"]
        assert state(api, account)[1]["selectedFileCount"] == 1200
        catalog.pages.clear()
        assert api(scan_path, {"accountId": account})["ok"]
        unchanged = wait_done(api, account)
        assert unchanged["trackCount"] == 32001 and unchanged["progress"]["tracksUnchanged"] == 32001, unchanged
        assert unchanged["progress"]["tracksAdded"] == unchanged["progress"]["tracksRemoved"] == 0
        assert catalog.pages == list(range(1, 162)), catalog.pages
        catalog.entered.clear()
        catalog.unblock.clear()
        catalog.hold = True
        catalog.recover = True
        assert api(scan_path, {"accountId": account})["ok"]
        assert catalog.entered.wait(5)
        assert state(api, account)[1]["progress"]["checkpointSaved"]
        assert len(wait_for(lambda: search(api, "recovered-after-restart"), bool, limit=3)) == 1

    catalog.hold = False
    catalog.unblock.set()
    checkpoint, = (private / "data").glob("cloud-library-*.jsonl")
    with checkpoint.open("ab") as stream:
        stream.write(b'{"incomplete":')
    with backend(private, env) as api:
        restored = state(api, account)[1]
        assert restored["trackCount"] == 32002 and restored["progress"]["phase"] == "recovered", restored
        assert len(search(api, "recovered-after-restart")) == 1 and len(search(api, "piece-32000")) == 1
        assert not list((private / "data").glob("cloud-library-*.jsonl"))
        catalog.recover = False
        assert api(scan_path, {"accountId": account})["ok"]
        final = wait_done(api, account)
        assert final["trackCount"] == 32001 and final["progress"]["tracksRemoved"] == 1, final
        assert not search(api, "recovered-after-restart")
    with backend(private, env) as api:
        assert state(api, account)[1]["trackCount"] == 32001 and not search(api, "recovered-after-restart")
    print(json.dumps({"tracks": 32001, "firstVisibleMs": first_page_ms, "scanMs": scan_ms,
                      "pages": 161, "oldLibraryDuringScan": True, "failedPagePreservedTracks": True,
                      "cancelPreservedTracks": True, "batchSelection": 1200, "stableAfterRestart": True,
                      "concurrentBrowse": True, "partialSuccessPreserved": True, "restartDuringScan": True}))


def main():
    if os.environ.get("RTA_NO_DEVICE") != "1" or os.environ.get("RTA_NET_TESTS") != "0":
        raise RuntimeError("Use the project's isolated test runner")
    source = Path(sys.argv[1]).resolve().parent
    with short_test_directory("cloud-large-") as directory, ThreadingHTTPServer(("127.0.0.1", 0), Catalog) as catalog:
        private = Path(directory)
        for name in ("rtaweb.exe", "rlcloud.dll"):
            shutil.copy2(source / name, private / name)
        (private / "rlplayer-settings.conf").write_text(
            "backend=null\nvolume=-80\nmetaon=0\nmetallm=0\nanlmaster=0\nisp=0\ngpuvendor=off\n")
        env = {**os.environ, "RLPLAYER_GPU": "off", "RLPLAYER_LIBRARY_DIR": str(private),
               "RLPLAYER_CLOUDCORE_DLL": str(private / "rlcloud.dll"), "RLPLAYER_UPDATE_DIR": str(private / "update")}
        env.pop("RLPLAYER_CLOUDCORE_CONF", None)
        with ThreadPoolExecutor(max_workers=1) as pool:
            worker = pool.submit(catalog.serve_forever)
            try:
                test_scan(private, env, catalog)
            finally:
                catalog.shutdown()
                worker.result()


if __name__ == "__main__":
    main()
