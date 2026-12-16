"""Exercise RLNet v2 pacing, sample continuity, controls, and WASAPI format rejection."""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import time

from project_test_temp import require_safe_output, short_test_directory
from test_mobile_rtanet import API, ADMIN, VIRTUAL, fnv64, free_port, reject_declared, request, wait_for

RLNET = API + "/rlnet/"
LEGACY = API + "/rtanet/"
HEADER = struct.Struct("<IHHIQIHHHHII")


@contextmanager
def receiver(exe, folder, backend):
    binary = folder / "rtaweb.exe"
    shutil.copyfile(exe, binary)
    physical = backend != "null"
    settings = f"backend={backend}\ndevice={VIRTUAL}" if physical else "backend=null"
    (folder / "rlplayer-settings.conf").write_text(
        f"{settings}\nvolume=-120\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\n", encoding="utf-8")
    desktop, mobile = free_port(), free_port()
    while desktop == mobile:
        mobile = free_port()
    env = dict(os.environ, RTA_NO_DEVICE="0" if physical else "1", RTA_NET_TESTS="0", RLPLAYER_GPU="off")
    for name in ("TEMP", "TMP", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "RLPLAYER_LIBRARY_DIR",
                 "RLPLAYER_UPDATE_DIR"):
        env[name] = str(folder)
    with (folder / "console.log").open("wb") as log:
        proc = subprocess.Popen([str(binary), "--port", str(desktop)], cwd=folder, env=env,
                                stdout=log, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda: request(desktop, ADMIN))
            if physical:
                endpoints = request(desktop, "/api/devices")["devices"]
                actual = next(d for d in endpoints if d["id"].casefold() == VIRTUAL.casefold())
                assert "VBMatrix In 2" in actual["name"] and not actual["default"], actual
            assert not request(desktop, ADMIN)["enabled"]
            request(desktop, ADMIN, {"action": "enable", "address": "127.0.0.1", "port": mobile})
            def pair():
                code = request(desktop, ADMIN, {"action": "code"})["code"]
                return request(mobile, API + "/pair", {"code": code, "name": "RLNet v2 test"})["token"]
            yield desktop, mobile, pair(), pair()
        finally:
            try:
                request(desktop, "/api/quit", {})
            except (OSError, ValueError):
                pass
            proc.wait(timeout=20)


def make_packet(rate, channels, bits, format_id, stream, flag, seq=0, pos=0, payload=b""):
    count = len(payload) // (channels * bits // 8)
    return HEADER.pack(0x4e415452, 1, flag, seq, pos, rate, channels, bits, count, len(payload),
                       stream, format_id) + payload


def verify_clip(mobile, token, rate, bits, format_id, stream, frames, *, silent=False, pause=False,
                prefix=RLNET):
    def send(flags, seq=0, pos=0, payload=b""):
        return make_packet(rate, 2, bits, format_id, stream, flags, seq, pos, payload)

    def result():
        result = request(mobile, prefix + "status", token=token)
        if result["state"] in ("failed", "stopped"):
            raise AssertionError(result)
        return result

    frame_bytes = bits // 4
    if silent:
        raw = bytes(frames * frame_bytes)
    else:
        raw = random.Random(stream).randbytes(frames * frame_bytes)
    digest = fnv64(raw)
    begin = time.monotonic()
    started = request(mobile, prefix + "start", send(1), token)
    assert started["state"] == "starting", started
    assert started["format"] == ("sdm" if format_id else "pcm"), started
    assert started["dsdBitRate"] == (rate * 32 if format_id else 0), started
    batches = []
    cursor, seq = 0, 0
    packets_per_batch = min(65_536 // (HEADER.size + 128 * frame_bytes), rate // (2 * 128))
    while cursor < frames:
        packets = []
        while cursor < frames and len(packets) < packets_per_batch:
            take = min(128, frames - cursor)
            payload = raw[cursor * frame_bytes:(cursor + take) * frame_bytes]
            packets.append(send(0, seq, cursor, payload))
            seq, cursor = seq + 1, cursor + take
        batches.append(b"".join(packets))
    if format_id:
        bad = bytearray(batches[0])
        bad[36] = 0
        request(mobile, prefix + "frames", bytes(bad), token, expected=400)

    paused_seconds = 0
    for index, batch in enumerate(batches):
        while not request(mobile, prefix + "frames", batch, token, expected=(200, 429))["ok"]:
            assert time.monotonic() - begin < 8, result()
            time.sleep(.005)
        if pause and index == 2:
            def streaming():
                state = result()
                return state if state["state"] == "streaming" else None
            wait_for(streaming)
            request(mobile, prefix + "pause", struct.pack("<I", stream + 1), token, expected=409)
            request(mobile, prefix + "pause", struct.pack("<I", stream), token)
            def paused():
                state = result()
                return state if state["paused"] else None
            frozen = wait_for(paused)
            pause_start = time.monotonic()
            time.sleep(.27)
            assert result()["renderedFrames"] == frozen["renderedFrames"]
            request(mobile, prefix + "resume", struct.pack("<I", stream), token)
            wait_for(lambda: not result()["paused"])
            paused_seconds = time.monotonic() - pause_start
    request(mobile, prefix + "frames", send(2, seq, cursor), token)
    def finished():
        value = result()
        return value if value["state"] == "finished" else None
    final = wait_for(finished)
    elapsed = time.monotonic() - begin
    assert final["receivedFrames"] == final["renderedFrames"] == frames, final
    assert final["transportFnv64"] == final["transportPcmFnv64"] == digest, final
    assert final["sourceWaitEvents"] == 0 and final["sharedEmptyPaddingEvents"] == 0, final
    expected = frames / rate + paused_seconds
    assert expected - .075 <= elapsed <= expected + .85, (expected, elapsed, final)
    final.update(elapsedMs=round(elapsed * 1000), nominalMs=round(frames * 1000 / rate),
                 bytesChecked=len(raw), httpBatches=len(batches))
    return final


def verify(exe, folder, backend):
    with receiver(exe, folder, backend) as (desktop, mobile, token, other):
        assert request(mobile, API + "/hello")["rlnetAudio"] == 2
        assert request(mobile, API + "/status", token=token)["rlnetAudio"] == 2
        request(mobile, RLNET + "capabilities", expected=401)
        request(mobile, LEGACY + "capabilities", token=token, expected=404)
        request(mobile, RLNET + "capabilities?rate=1536001", token=token, expected=400)
        caps = request(mobile, RLNET + "capabilities?rate=22101", token=token)
        assert caps["protocol"] == 2 and caps["maxBatchBytes"] == 65_536, caps
        assert caps["physicalOutput"] == (backend != "null"), caps
        reject_declared(mobile, RLNET + "frames", 20_000)
        reject_declared(mobile, RLNET + "frames", 65_537, token)
        reject_declared(mobile, RLNET + "start", 20_000, token)
        request(mobile, RLNET + "pause", b"1234", other, expected=404)
        if backend == "wasapi-shared":
            assert caps["sharedRate"] == 48_000 and caps["sdm"] == [], caps
            assert {f["rate"] for f in caps["pcm"]} == {48_000}, caps
            for rate, bits, format_id in ((44_100, 24, 0), (48_000, 32, 0), (88_200, 32, 1)):
                start = make_packet(rate, 2, bits, format_id, 124, 1)
                request(mobile, RLNET + "start", start, token, expected=409)
            result = verify_clip(mobile, token, 48_000, 24, 0, 970, 114_973, silent=True)
            assert result["outputChannels"] == 6 and result["outputChannelMask"] == 0x3f, result
            assert result["outputRate"] == 48_000 and not result["exactOutput"], result
            return {"sink": "non-default virtual WASAPI shared", "pcm": result, "rejectedFormats": 3}
        if backend == "wasapi-exclusive":
            available = {f["bits"] for f in caps["pcm"] if f["rate"] == 48_000 and f["channels"] == 2}
            start = make_packet(88_200, 2, 32, 1, 124, 1)
            request(mobile, RLNET + "start", start, token, expected=409)
            assert not caps["sdm"] and available, caps
            if not any(f == {"rate": 1_536_000, "channels": 1, "bits": 32} for f in caps["pcm"]):
                request(mobile, RLNET + "start", make_packet(1_536_000, 1, 32, 0, 124, 1), token, expected=409)
            result = verify_clip(mobile, token, 48_000, max(available), 0, 975, 114_973, silent=True)
            assert result["outputChannels"] == 2 and result["outputChannelMask"] == 3, result
            assert result["outputRate"] == 48_000 and result["outputBits"] >= max(available), result
            return {"sink": "non-default virtual WASAPI exclusive", "pcm": result, "available48kBits": sorted(available)}

        assert {16, 24, 32} <= {f["bits"] for f in caps["pcm"] if f["rate"] == 1_536_000}, caps
        assert any(f["rate"] == 22_101 for f in caps["pcm"]), caps
        assert any(f["bitRate"] == 49_152_000 for f in caps["sdm"]), caps
        for reserved in (0, 1):
            start = make_packet(1_536_000, 2, 32, reserved, 124, 1)
            request(mobile, LEGACY + "start", start, token, expected=400)
        pcm = verify_clip(mobile, token, 1_536_000, 32, 0, 970, 3_686_144)
        sdm = verify_clip(mobile, token, 1_536_000, 32, 1, 971, 3_686_144)
        for result in (pcm, sdm):
            assert result["output"] == "Null" and not result["exactOutput"], result
            assert result["largestAcceptedBatchBytes"] == 64_904, result
        legacy = verify_clip(mobile, token, 48_000, 16, 0, 972, 57_660, prefix=LEGACY)
        paused = verify_clip(mobile, token, 48_000, 16, 0, 973, 67_650, pause=True)
        return {"sink": "Null, no physical output", "pcm": pcm, "sdm": sdm,
                "legacy": legacy, "pauseResume": paused}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--shared-virtual", action="store_true")
    mode.add_argument("--exclusive-virtual", action="store_true")
    args = parser.parse_args()
    evidence = require_safe_output(args.evidence, "--evidence")
    backend = "wasapi-shared" if args.shared_virtual else "wasapi-exclusive" if args.exclusive_virtual else "null"
    with short_test_directory("rlnet-v2-") as folder:
        result = verify(args.exe.resolve(), Path(folder), backend)
    with evidence.open("x", encoding="utf-8") as report:
        json.dump(result, report, indent=2, ensure_ascii=False)
        report.write("\n")
    print(f"RLNET_V2_PASS {result['sink']} {evidence}")
