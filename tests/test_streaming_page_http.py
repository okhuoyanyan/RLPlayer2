"""Exercise production HTTP routes used by the streaming sidebar."""

from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shutil
import sys
import threading
from urllib.parse import parse_qs, quote, urlsplit

from test_cloud_range_playback import backend, short_test_directory


class SubsonicFixture(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_GET(self):
        url = urlsplit(self.path)
        query = parse_qs(url.query)
        account = query.get("u", [""])[0]
        self.server.calls[(url.path, account)] += 1
        answer = {"status": "ok", "version": "1.16.1"}
        if account not in ("primary", "secondary"):
            answer = {"status": "failed", "error": {"code": 40, "message": "unknown synthetic account"}}
        elif url.path == "/rest/getIndexes.view":
            answer["indexes"] = {"index": [{"name":"F", "artist":[{"id":"opaque-artist-77", "name":"Fixture artist", "isDir":True}]}]}
        elif url.path == "/rest/getMusicDirectory.view" and query.get("id") == ["opaque-artist-77"]:
            answer["directory"] = {"child":[{"id":"wave-fixture", "title":"Fixture song", "isDir":False}]}
        elif url.path != "/rest/ping.view":
            answer = {"status":"failed", "error":{"code":70, "message":"unexpected path"}}
        payload = json.dumps({"subsonic-response": answer}).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)


def main():
    if os.environ.get("RTA_NO_DEVICE") != "1" or os.environ.get("RTA_NET_TESTS") != "0":
        raise RuntimeError("Use the project safe-test runner")
    exe = Path(sys.argv[1]).resolve()
    secret = "loopback-only-streaming-fixture"
    route = "/api/src/config"
    with short_test_directory("streaming-http-") as sandbox, ThreadingHTTPServer(("127.0.0.1", 0), SubsonicFixture) as server:
        private = Path(sandbox)
        shutil.copy2(exe, private / "rtaweb.exe")
        (private / "rlplayer-settings.conf").write_text(
            "backend=null\nvolume=-80\nmetaon=0\nmetallm=0\nanlmaster=0\ngpuvendor=off\n")
        (private / "rlplayer-playlist.txt").touch()
        env = {**os.environ, "RLPLAYER_LIBRARY_DIR": str(private),
               "RLPLAYER_UPDATE_DIR": str(private / "update"), "RLPLAYER_GPU": "off"}
        env.pop("RLPLAYER_CLOUDCORE_CONF", None)
        env.pop("RLPLAYER_CLOUDCORE_DLL", None)
        server.calls = Counter()
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            with backend(private, env) as api:
                assert api(route)["servers"] == [], "empty production GET must report the actual list"
                assert api("/api/settings")["kv"]["backend"] == "null"
                base = f"http://127.0.0.1:{server.server_port}"
                forms = []
                for user in ("primary", "secondary"):
                    result = api(route, {"action":"add", "name":f"Fixture {user}", "kind":"subsonic",
                                         "base":base, "user":user, "pass":secret})
                    assert result["ok"], result
                    forms.append(result["id"])
                    state = api(route)
                    assert result["id"] in [row["id"] for row in state["servers"]]
                    assert secret not in json.dumps(state)
                before = (private / "rlplayer-sources.conf").read_bytes()
                assert api(route, {}) == api(route)
                assert (private / "rlplayer-sources.conf").read_bytes() == before
                assert api("/api/src/ping", {"id":forms[1]})["ok"]
                assert api("/api/src/ping?id=" + quote(forms[1]), {})["ok"]
                assert server.calls[("/rest/ping.view", "secondary")] == 2, server.calls
                assert server.calls[("/rest/ping.view", "primary")] == 0
                assert api(route, {"action":"active","id":forms[1]})["ok"]
                index = api("/api/src/browse?id=")["items"]
                artist = next(item for item in index if item["t"] == "Fixture artist")
                assert artist["id"] == "opaque-artist-77" and artist["dir"], artist
                songs = api("/api/src/browse?id=" + quote(artist["id"]))["items"]
                assert len(songs) == 1 and songs[0]["t"] == "Fixture song"
                assert server.calls[("/rest/getMusicDirectory.view", "secondary")] == 1
                assert not api("/api/status")["playing"]
        finally:
            server.shutdown()
            thread.join()
    print(json.dumps({"productionGet":True, "emptyPostReadOnly":True, "createdServices":2,
                      "selectedAccountPing":True, "albumBrowse":True, "playbackStarted":False}))


if __name__ == "__main__":
    main()
