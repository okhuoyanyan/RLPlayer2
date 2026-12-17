"""Run paired handoff against a fresh, silent loopback PC 3.5.1 process."""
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

    def send(server, path, form=None, expected=200, authorized=False):
        connection = http.client.HTTPConnection("127.0.0.1", server, timeout=5)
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

    def request(track, seconds, paused, revision=None, expected=200):
        ticket = str(uuid.uuid4())
        form = dict(id=track["id"], seconds=str(seconds), paused="1" if paused else "0",
                    ifRevision=revision or status()["handoffRevision"], requestId=ticket)
        result = get("/handoff", form=form, expected=expected)
        return result, form

    with (workspace / "console.log").open("wb") as log:
        child = subprocess.Popen([str(binary), "--port", str(desktop)], cwd=workspace, stdout=log,
                                 stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW,
                                 env=dict(os.environ, RTA_NO_DEVICE="1", RTA_NET_TESTS="0", RLPLAYER_GPU="off"))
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
            wait(status, lambda s: s["playing"] and s["id"] == other["id"] and s["dur"] >= 29.9)
            fresh = status()["handoffRevision"]
            command("seek", seconds="4")
            request(handoff, 6, False, revision=fresh, expected=409)
            assert status()["id"] == other["id"]

            response, form = request(handoff, 7.25, False)
            assert response["id"] == handoff["id"] and response["handoffId"] == form["requestId"]
            a = wait(status, lambda s: s["handoffReady"] and s["handoffId"] == form["requestId"] and 7.2 <= s["pos"] < 8.9)
            b = wait(status, lambda s: s["handoffId"] == form["requestId"] and s["pos"] > a["pos"] + .12)
            assert b["playing"] and not b["paused"]
            assert get("/handoff", form=form) == response
            get("/handoff", form=dict(form, seconds="8.0"), expected=409)
            command("pause")
            assert not status()["handoffId"]

            response, form = request(cue, 5.2, True)
            a = wait(status, lambda s: s["handoffReady"] and s["handoffId"] == form["requestId"] and s["paused"])
            time.sleep(.3)
            b = status()
            assert a["id"] == b["id"] == cue["id"] and a["cueStart"] == 10
            assert abs(a["pos"] - 5.2) < .35 and abs(b["pos"] - a["pos"]) < .03, (a["pos"], b["pos"])
            assert abs(a["dur"] - 20) < .1 and b["paused"]
            command("play", id=cue["id"])
            assert not status()["handoffId"], "same-item replay must invalidate previous receipt"
            print(json.dumps({"result":"PC_HANDOFF_PASS", "progress": True, "pausedCueRelative": True,
                              "staleSeekConflict409": True, "idempotent": True, "sameItemInvalidated": True,
                              "workspace": str(workspace)}))
        finally:
            child.terminate()
            child.wait(timeout=8)

if __name__ == "__main__":
    run(Path(sys.argv[1]).resolve())

