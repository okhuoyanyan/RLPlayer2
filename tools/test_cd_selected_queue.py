"""Direct CD queue seeks, natural adjacency, stale revision, repeat and cancellation."""
from contextlib import closing
import http.client
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
from urllib.parse import urlencode

from test_mobile_remote import port


def run(binary):
    root = Path(tempfile.mkdtemp(prefix="rlp-cd-adjacent-"))
    exe = root / "rtaweb.exe"
    shutil.copyfile(binary, exe)
    tracks = [fr"X:\Track{number:02d}.cda" for number in (1, 2, 3)]
    (root / "rlplayer-settings.conf").write_text(
        "backend=null\nvolume=-120\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\n", encoding="utf8")
    (root / "rlplayer-playlist.txt").write_text(
        "# RLPlayer playlist v1\nindex=0\nrepeat=0\nshuffle=0\n" +
        "".join(f"item={track}\n" for track in tracks), encoding="utf8")
    endpoint = port()

    def request(path, form=None, code=200):
        with closing(http.client.HTTPConnection("127.0.0.1", endpoint, timeout=8)) as connection:
            connection.request("GET" if form is None else "POST", path,
                               None if form is None else urlencode(form),
                               {"Content-Type": "application/x-www-form-urlencoded", "Connection": "close"})
            with connection.getresponse() as response:
                data = json.loads(response.read())
                assert response.status == code and data["ok"] == (code == 200), (path, response.status, data)
                return data

    def wait_for(test, timeout=8):
        limit = time.monotonic() + timeout
        state = {}
        while time.monotonic() < limit:
            try:
                state = request("/api/status")
                if test(state):
                    return state
            except OSError:
                pass
            time.sleep(.035)
        raise AssertionError(state)

    def track(number, minimum=.15):
        return wait_for(lambda s: s["playing"] and s["cdTrack"] == number and s["pos"] >= minimum)

    def play_first(mode=0):
        request("/api/repeat", {"rate":mode})
        request("/api/play", {"file":tracks[0], "queueIndex":0, "backend":"wasapi-shared",
                              "device":"fixture-selected", "volume":-72, "rate":"src"})
        return track(1)

    def seek(s, offset_from_end):
        return request("/api/seek", {"pos":(s["dur"]-offset_from_end)/s["dur"], "ifRevision":s["cdRevision"]})

    def stable(test, seconds):
        limit = time.monotonic() + seconds
        while time.monotonic() < limit:
            current = request("/api/status")
            assert test(current), current
            time.sleep(.055)

    environment = dict(os.environ, RTA_NO_DEVICE="1", RLPLAYER_CD_TEST_PCM="1",
                       RLPLAYER_CD_TEST_TRACK_MS="4500", RTA_NET_TESTS="0", RLPLAYER_GPU="off")
    with (root / "console.log").open("wb") as log:
        player = subprocess.Popen([str(exe), "--port", str(endpoint)], cwd=root,
                                  stdout=log, stderr=subprocess.STDOUT, env=environment,
                                  creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda s: "playing" in s)
            first = play_first()
            request("/api/pause?on=1", {})
            parked = seek(first, .62)
            assert parked["paused"] and abs(parked["pos"]-(first["dur"]-.62))<.035, parked
            stable(lambda s: s["cdTrack"] == 1 and s["paused"] and abs(s["pos"]-parked["pos"])<.01, .9)
            request("/api/pause?on=0", {})
            second = track(2)
            assert request("/api/queue")["index"] == 1
            assert second["cdRevision"] != first["cdRevision"] and second["cdOutputEndpoint"] == first["cdOutputEndpoint"]
            request("/api/seek", {"pos":.91, "ifRevision":first["cdRevision"]}, 409)
            request("/api/volume", {"db":-43,"ifRevision":first["cdRevision"]}, 409)
            request("/api/pause?on=1", {})
            parked = seek(second, .65)
            assert parked["paused"] and abs(parked["pos"]-(second["dur"]-.65))<.035, parked
            request("/api/volume", {"db":-76, "ifRevision":second["cdRevision"]})
            request("/api/pause?on=0", {})
            third = track(3)
            assert third["volumeDbObserved"] == -76 and request("/api/queue")["index"] == 2, third

            first = play_first()
            request("/api/pause?on=1", {})
            seek(first, .002)
            request("/api/pause?on=0", {})
            track(2)

            first = play_first(2)
            seek(first, .45)
            looped = wait_for(lambda s: s["cdRevision"] != first["cdRevision"] and s["playing"])
            assert looped["cdTrack"] == 1 and looped["pos"] < 1 and request("/api/queue")["index"] == 0, looped
            request("/api/skip?dir=1", {})
            manual = track(2)
            stable(lambda s: s["cdTrack"] == 2 and s["cdRevision"] == manual["cdRevision"], .8)

            first = play_first()
            seek(first, .7)
            request("/api/stop", {})
            stable(lambda s: not s["cd"] and not s["playing"], .95)
            print(json.dumps({"result":"DIRECT_CD_QUEUE_PASS","sameEndpoint":True,"pausedSeek":True,
                              "staleSeekAndVolumeRejected":True,"continuedToThirdWithLiveGain":True,
                              "repeatOneAndManualSkip":True,"stopCancelledSuccessor":True,
                              "fixture":True,"workspace":str(root)}))
        finally:
            try:
                request("/api/quit", {})
            except (OSError, AssertionError):
                pass
            try:
                player.wait(timeout=6)
            except subprocess.TimeoutExpired:
                player.terminate()
                player.wait(timeout=5)


if __name__ == "__main__":
    run(Path(sys.argv[1]).resolve())
