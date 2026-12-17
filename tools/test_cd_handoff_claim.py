"""Test actual HTTP controls with a double-guarded late WinMM PLAY and silent Null."""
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
import uuid
import wave

from test_mobile_remote import port

API = "/api/mobile/v1"
# Play waits up to 6 s. Its cleanup must leave an observable interval before acknowledgement.
# The fixture does not acknowledge PLAY until 11 s after entering the driver.
LATE_PLAY_RESPONSE_TIMEOUT = 14
LATE_PLAY_MIN_SECONDS = 5.5
LATE_PLAY_MAX_SECONDS = 10.5

def run(exe):
    workspace = Path(tempfile.mkdtemp(prefix="rlplayer-handoff351-"))
    binary = workspace / "rtaweb.exe"
    shutil.copyfile(exe, binary)
    (workspace / "rlplayer-settings.conf").write_text(
        "backend=null\nvolume=-120\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\n", encoding="utf8")
    music = workspace / "library"
    music.mkdir()
    for name in ("Other.wav", "Handoff.wav", "Album.wav"):
        with wave.open(str(music / name), "wb") as samples:
            samples.setparams((2, 2, 44100, 0, "NONE", ""))
            samples.writeframes(bytes(44100 * 30 * 4))
    (music / "Album.cue").write_text(
        'FILE "Album.wav" WAVE\n  TRACK 01 AUDIO\n    TITLE "Initial part"\n    INDEX 01 00:00:00\n'
        '  TRACK 02 AUDIO\n    TITLE "Middle cue"\n    INDEX 01 00:10:00\n', encoding="utf8")
    desktop, remote = port(), port()
    assert desktop != remote and 8899 not in (desktop, remote)
    token = None

    def send(server, path, form=None, expected=200, authorized=False, timeout=8):
        connection = http.client.HTTPConnection("127.0.0.1", server, timeout=timeout)
        headers = {"Connection": "close"}
        if authorized:
            headers["Authorization"] = "Bearer " + token
        if form is not None:
            headers["Content-Type"] = "application/x-www-form-urlencoded"
        try:
            connection.request("GET" if form is None else "POST", path,
                         None if form is None else urllib.parse.urlencode(form).encode(), headers)
            response = connection.getresponse()
            value = json.loads(response.read())
            assert response.status == expected, (path, response.status, expected, value.get("error"))
            return value
        finally:
            connection.close()

    def get(path, **kwargs):
        return send(remote, API + path, authorized=True, **kwargs)

    def wait(call, condition):
        until = time.monotonic() + 10
        while time.monotonic() < until:
            try:
                value = call()
                if condition(value):
                    return value
            except OSError:
                pass
            time.sleep(.09)
        raise AssertionError("requested PC transition did not occur")

    def status():
        return get("/status")

    def command(action, **extra):
        reply = get("/command", form=dict(action=action, **extra))
        assert reply["ok"], reply.get("error")

    def handoff_form(track, seconds, revision):
        return dict(id=track["id"], seconds=str(seconds), paused="0",
                    ifRevision=revision, requestId=str(uuid.uuid4()))

    with (workspace / "console.log").open("wb") as log:
        child = subprocess.Popen([str(binary), "--port", str(desktop)], cwd=workspace, stdout=log,
                                 stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW,
                                 env=dict(os.environ, RTA_NO_DEVICE="1", RTA_NET_TESTS="0", RLPLAYER_GPU="off",
                                          RLPLAYER_CD_TEST_MCI="1", RLPLAYER_CD_TEST_LATE_PLAY="1"))
        try:
            wait(lambda: send(desktop, "/api/status"), lambda response: "playing" in response)
            send(desktop, "/api/lib/roots", {"add": str(music)})
            send(desktop, "/api/lib/scan", {})
            assert send(desktop, "/api/mobile-admin", {"action":"enable", "address":"127.0.0.1", "port":remote})["enabled"]
            code = send(desktop, "/api/mobile-admin", {"action": "code"})["code"]
            token = send(remote, API + "/pair", {"code": code, "name": "handoff integration QA"})["token"]
            listing = wait(lambda: get("/library"), lambda rows: bool(rows["items"]))
            by_title = {item["title"]: item for item in listing["items"]}
            handoff = next(item for item in listing["items"] if item["sourceName"] == "Handoff.wav")
            other = next(item for item in listing["items"] if item["sourceName"] == "Other.wav")
            cue = by_title["Middle cue"]
            assert abs(cue["duration"] - 20) < .1 and cue["cueStart"] == 10, cue
            command("play", id=other["id"])
            digital = wait(status,lambda current: current["playing"] and current["id"] == other["id"])
            stale_offer = handoff_form(handoff, 7.25, digital["handoffRevision"])
            started = time.monotonic()
            result = send(desktop,"/api/play",{"file":r"X:\Track03.cda","backend":"null","volume":"-120"},
                          timeout=LATE_PLAY_RESPONSE_TIMEOUT)
            elapsed = time.monotonic() - started
            assert result["cd"] and not result["ok"] and "响应超时" in result["error"],result
            assert LATE_PLAY_MIN_SECONDS <= elapsed <= LATE_PLAY_MAX_SECONDS, ("CD timeout response seconds", elapsed)
            suspended = status()
            red = os.environ.get("RLPLAYER_EXPECT_LATE_CD_RED") == "1"
            assert suspended["handoffAvailable"] == red, suspended
            attempt = handoff_form(handoff, 7.25, suspended["handoffRevision"])
            reply = get("/handoff", form=attempt, expected=200 if red else 409)
            if red:
                wait(status, lambda current: current["handoffReady"] and current["handoffId"] == attempt["requestId"])
                print("PC_LATE_CD_RED_REPRODUCED: released handoff accepted digital playback before WinMM acknowledged close")
                return
            assert not reply["ok"] and not status()["playing"]
            for _ in range(2):
                assert send(desktop,"/api/stop",{},expected=409)["cd"]
            send(desktop,"/api/play",{"file":str(music/"Other.wav"),"backend":"null","volume":"-120"},expected=409)
            blocked_at = time.monotonic() - started
            recovered = wait(status,lambda current: current["handoffAvailable"])
            acknowledged_at = time.monotonic() - started
            assert recovered["handoffRevision"] != stale_offer["ifRevision"]
            stale_reply = get("/handoff", form=stale_offer, expected=409)
            assert not stale_reply["ok"] and "状态已改变" in stale_reply["error"]
            assert not status()["handoffReady"]
            attempt = handoff_form(handoff, 7.25, recovered["handoffRevision"])
            reply = get("/handoff", form=attempt)
            assert reply["ok"]
            wait(status, lambda current: current["handoffReady"] and current["handoffId"] == attempt["requestId"]
                 and current["id"] == handoff["id"] and current["playing"] and current["pos"] >= 7.2)
            print(f"PC_LATE_CD_PASS: response {elapsed:.3f} s; paired handoff and desktop play/two stops "
                  f"blocked by {blocked_at:.3f} s; ownership cleared by {acknowledged_at:.3f} s; "
                  "stale offer rejected, fresh offer resumed")
        finally:
            try: send(desktop,"/api/quit",{})
            except OSError: pass
            child.wait(timeout=12)

if __name__ == "__main__":
    run(Path(sys.argv[1]).resolve())

