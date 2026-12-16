"""Mixed queue playback using real Null PCM and a double-guarded WinMM fixture."""
import http.client
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.parse
import wave
from test_cd_selected_queue import run as run_selected_queue
from test_mobile_remote import port


def run(exe):
    root = Path(tempfile.mkdtemp(prefix="rlplayer-cd-natural-"))
    binary = root / "rtaweb.exe"
    shutil.copyfile(exe, binary)
    (root / "rlplayer-settings.conf").write_text(
        "backend=null\nvolume=-120\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\n", encoding="utf8")
    first, last = root / "First.wav", root / "Last.wav"
    for path, seconds in ((first, 1), (last, 6)):
        with wave.open(str(path), "wb") as samples:
            samples.setparams((2, 2, 44100, 0, "NONE", ""))
            samples.writeframes(bytes(44100 * seconds * 4))
    cd = r"X:\Track01.cda"
    (root / "rlplayer-playlist.txt").write_text(
        f"# RLPlayer playlist v1\nindex=0\nrepeat=0\nshuffle=0\nitem={first}\nitem={cd}\nitem={last}\n",
        encoding="utf8")
    endpoint = port()
    assert endpoint != 8899

    def request(path, form=None):
        c = http.client.HTTPConnection("127.0.0.1", endpoint, timeout=4)
        try:
            c.request("GET" if form is None else "POST", path,
                      None if form is None else urllib.parse.urlencode(form).encode(),
                      headers={"Content-Type":"application/x-www-form-urlencoded", "Connection":"close"})
            response = c.getresponse()
            reply = json.loads(response.read())
            assert response.status == 200 and reply["ok"], (path, response.status, reply.get("error"))
            return reply
        finally:
            c.close()

    def wait_for(condition):
        until = time.monotonic() + 9
        state = {}
        while time.monotonic() < until:
            try:
                state = request("/api/status")
                if condition(state):
                    return state
            except OSError:
                pass
            time.sleep(.07)
        raise AssertionError(state)

    def start(path, index):
        return request("/api/play", dict(file=str(path), queueIndex=str(index), backend="null", volume="-120",
                                         rate="src", crossfeed="1", dacbits="24"))
    def advance(state, name, cd_mode=False):
        return state["playing"] and state["cd"] == cd_mode and state["current"].endswith(name) and state["pos"] > .12
    def no_restart():
        until = time.monotonic() + 1.35
        while time.monotonic() < until:
            state = request("/api/status")
            assert not state["cd"] and not state["playing"], state
            time.sleep(.07)

    with (root / "console.log").open("wb") as log:
        child = subprocess.Popen([str(binary), "--port", str(endpoint)], cwd=root, stdout=log, stderr=subprocess.STDOUT,
                                 creationflags=subprocess.CREATE_NO_WINDOW,
                                 env=dict(os.environ, RTA_NO_DEVICE="1", RLPLAYER_CD_TEST_MCI="1",
                                          RLPLAYER_CD_TEST_TRACK_MS="1600", RTA_NET_TESTS="0", RLPLAYER_GPU="off"))
        try:
            wait_for(lambda s: "playing" in s)
            start(cd, 1)
            wait_for(lambda s: advance(s, "Track01.cda", True))
            wait_for(lambda s: advance(s, "Last.wav"))
            assert request("/api/queue")["index"] == 2
            request("/api/stop", {})

            start(cd, 1)
            wait_for(lambda s: advance(s, "Track01.cda", True))
            request("/api/skip?dir=1", {})
            wait_for(lambda s: advance(s, "Last.wav") and s["pos"] > 1.8)
            assert request("/api/queue")["index"] == 2
            request("/api/stop", {})

            start(first, 0)
            wait_for(lambda s: advance(s, "First.wav"))
            disc = wait_for(lambda s: advance(s, "Track01.cda", True))
            resumed = wait_for(lambda s: advance(s, "Last.wav"))
            assert disc["dur"] >= 1.55 and resumed["dur"] >= 5.9
            assert request("/api/queue")["index"] == 2
            request("/api/stop", {})
            start(first, 0)
            wait_for(lambda s: advance(s, "First.wav"))
            request("/api/stop", {})
            no_restart()

            start(first, 0)
            wait_for(lambda s: advance(s, "Track01.cda", True))
            start(last, 2)
            wait_for(lambda s: advance(s, "Last.wav"))
            limit = time.monotonic() + 1.8
            while time.monotonic() < limit:
                state = request("/api/status")
                assert state["playing"] and not state["cd"] and state["current"].endswith("Last.wav"), state
                time.sleep(.07)
            request("/api/stop", {})
            no_restart()
            print(json.dumps(dict(result="PC_CD_NATURAL_PASS", pcmBefore=True, cdMechanicalFixture=True,
                                  pcmAfter=True, directCdToPcm=True, manualCdToPcm=True, stopNoRestart=True, manuallyStartedPlaybackRetained=True,
                                  workspace=str(root))))
        finally:
            try: request("/api/quit", {})
            except (OSError, AssertionError): pass
            try: child.wait(timeout=6)
            except subprocess.TimeoutExpired:
                child.terminate()
                child.wait(timeout=5)


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve()
    run(executable)
    run_selected_queue(executable)
