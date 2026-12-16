"""Verify recursive previews and authoritative fallback through the real Windows player."""

import json
import os
from pathlib import Path
import shutil
import sys
from urllib.parse import urlencode

from test_cloud_library_views import select
from test_cloud_range_playback import backend, short_test_directory, wait_for


def configure(api):
    saved = api("/api/cloudcore/config", {
        "provider": "webdav", "label": "recursive fixture", "root": "/",
        "field.address": "http://127.0.0.1:1", "field.username": "fixture", "field.password": "fixture",
    })
    assert saved["ok"], saved
    account = saved["activeId"]
    select(api, account, "library", "directory")
    return account


def verify_scan(api, app):
    account = configure(api)

    def start():
        assert api("/api/cloudcore/library/scan", {"accountId": account})["ok"]

    def state():
        response = api("/api/cloudcore/library")
        return response["busy"], next(row for row in response["accounts"] if row["id"] == account)

    def search(query):
        return api("/api/lib/search?" + urlencode({"source": "cloud", "q": query}))["tracks"]

    start()
    try:
        wait_for((app / "second-entered").exists, bool, limit=6)
        busy, first = state()
        assert busy and first["progress"]["scanMode"] == "recursive", first
        assert first["progress"]["recursivePages"] == 1 and first["publishedTrackCount"] == 1, first
        assert first["trackCount"] == 0
        assert wait_for(lambda: search("witness"), lambda rows: len(rows) == 1, limit=3)
        assert not search("after")
    finally:
        (app / "release-second").touch()
    ready = wait_for(state, lambda result: not result[0])[1]
    assert ready["status"] == "ready" and ready["trackCount"] == 2, ready
    assert ready["progress"]["recursivePages"] == 2 and ready["progress"]["recursiveFallbacks"] == 0, ready
    assert not (app / "ordinary-entered").exists()

    (app / "release-second").unlink()
    (app / "second-entered").unlink()
    (app / "invalid-second").touch()
    start()
    try:
        wait_for((app / "second-entered").exists, bool, limit=6)
        assert wait_for(lambda: search("fast-only"), lambda rows: len(rows) == 1, limit=3)
        assert len(search("witness")) == 1
        (app / "release-second").touch()
        wait_for((app / "ordinary-entered").exists, bool, limit=6)
        busy, fallback = state()
        assert busy and fallback["progress"]["scanMode"] == "directory", fallback
        assert fallback["progress"]["recursiveFallbacks"] == 1, fallback
        wait_for(lambda: not search("fast-only"), bool, limit=3)
        assert not search("leak") and len(search("witness")) == 1
        assert not list((app / "data").glob("*.tree.jsonl"))
    finally:
        (app / "release-second").touch()
        (app / "release-ordinary").touch()
    ready = wait_for(state, lambda result: not result[0])[1]
    assert ready["status"] == "ready" and ready["trackCount"] == 3, ready
    assert {row["title"] for row in search("")} == {"witness", "after", "ordinary"}
    return {"firstPageSearchable": True, "cursorExact": True, "existingIndexPreserved": True,
            "badPageFallback": True, "provisionalTracksWithdrawn": True, "finalTracks": ready["trackCount"]}


def verify_restart(app, env):
    route = "/api/cloudcore/library"
    with backend(app, env) as api:
        account = configure(api)
        assert api(route + "/scan", {"accountId": account})["ok"]
        wait_for((app / "second-entered").exists, bool, limit=6)
        wait_for(lambda: api("/api/lib/search?source=cloud&q=witness")["tracks"], bool, limit=3)
        assert api(route)["busy"]
        checkpoint, = (app / "data").glob("*.tree.jsonl")
        assert checkpoint.stat().st_size > 0
        # Keep the second page blocked while the owned backend exits normally.
    (app / "second-entered").unlink()
    with backend(app, env) as api:
        def progress():
            reply = api(route)
            row = next(row for row in reply["accounts"] if row["id"] == account)
            return reply["busy"], row
        busy, restored = progress()
        assert not busy and restored["progress"]["phase"] == "recovered", restored
        assert restored["trackCount"] == 0 and restored["publishedTrackCount"] == 1, restored
        assert wait_for(lambda: api("/api/lib/search?source=cloud&q=witness")["tracks"], bool, limit=3)
        assert not api("/api/lib/search?source=cloud&q=after")["tracks"]
        (app / "release-second").touch()
        assert api(route + "/scan", {"accountId": account})["ok"]
        final = wait_for(progress, lambda result: not result[0], limit=8)[1]
        assert final["trackCount"] == 2 and final["status"] == "ready", final
        rows = api("/api/lib/search?source=cloud")["tracks"]
        assert {row["title"] for row in rows} == {"witness", "after"}
        assert not list((app / "data").glob("*.tree.jsonl"))


def fixture_app(app):
    app.mkdir()
    shutil.copy2(sys.argv[1], app / "rtaweb.exe")
    shutil.copy2(sys.argv[2], app / "rlcloud.dll")
    (app / "rlplayer-settings.conf").write_text(
        "backend=null\nvolume=-80\nmetaon=0\nmetallm=0\nanlmaster=0\nisp=0\ngpuvendor=off\n")
    env = {**os.environ, "RLPLAYER_GPU": "off", "RLPLAYER_LIBRARY_DIR": str(app),
           "RLPLAYER_CLOUDCORE_DLL": str(app / "rlcloud.dll"), "RLPLAYER_UPDATE_DIR": str(app / "update")}
    env.pop("RLPLAYER_CLOUDCORE_CONF", None)
    return env


def main():
    if os.environ.get("RTA_NO_DEVICE") != "1" or os.environ.get("RTA_NET_TESTS") != "0":
        raise RuntimeError("Use the project's isolated test runner")
    with short_test_directory("cloud-tree-") as directory:
        app = Path(directory) / "rollback"
        env = fixture_app(app)
        with backend(app, env) as api:
            result = verify_scan(api, app)
        restart = Path(directory) / "restart"
        verify_restart(restart, fixture_app(restart))
        print(json.dumps({**result, "restartDuringSecondPage": True, "restartReconciled": True}))


if __name__ == "__main__":
    main()
