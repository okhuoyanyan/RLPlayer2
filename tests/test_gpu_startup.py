"""Run via the guarded safe test gate. Only a private, silent Null player is used."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import time
import urllib.parse
import urllib.request
import wave


DLL_NAMES = ("rtagpu.dll", "rtagpu_cuda.dll")


def exercise(root, executable, fixture, preference, environment_off, fixture_outcome):
    root.mkdir()
    # Isolate the Unicode installation and update override from unrelated path overrides.
    runtime = root.parent / ("runtime-" + ("saved-off" if preference == "off" else root.name))
    runtime.mkdir()
    update_dir = (root if preference == "off" else runtime) / "update"
    server = root / "rtaweb.exe"
    shutil.copy2(executable, server)
    for name in DLL_NAMES:
        shutil.copy2(fixture, root / name)
    for name in ("library", "temp", "profile", "music"):
        (runtime / name).mkdir()
    (runtime / "library" / "rlplayer-library.conf").write_text(str(runtime / "music") + "\n", encoding="utf-8")
    opra_item = ["fixture:headphones", "Fixture", "测试耳机"]
    if preference == "off":
        (root / "data").mkdir()
        (root / "data" / "opra_index.json").write_text(json.dumps([opra_item]), encoding="utf-8")
    (root / "rlplayer-playlist.txt").write_text("# RLPlayer playlist v1\nindex=0\nrepeat=0\nshuffle=0\n", encoding="utf-8")
    settings = root / "rlplayer-settings.conf"
    settings.write_text(
        f"gpuvendor={preference}\nbackend=null\ndevice=null\nvolume=-60\nquickstart=0\n"
        "metaon=0\nmetallm=0\nroomcorrauto=0\nanlmaster=0\nautoanl=0\n"
        "cleanup=0\nisp=0\nperf_power=off\nperf_cores=auto\nperf_isolate=0\n", encoding="utf-8")
    original_settings = settings.read_bytes()
    silence = root / "silence.wav"
    with wave.open(str(silence), "wb") as wav:
        wav.setparams((2, 2, 44100, 0, "NONE", ""))
        for _ in range(60):
            wav.writeframes(bytes(44100 * 2 * 2))
    env = dict(os.environ, RTA_NO_DEVICE="1", RTA_NET_TESTS="0", RLPLAYER_FILTER_CACHE="0",
               RTA_TEST_GPU_OUTCOME=fixture_outcome,
               RLPLAYER_LIBRARY_DIR=str(runtime / "library"), RLPLAYER_UPDATE_DIR=str(update_dir),
               RLPLAYER_UPDATE_MANIFEST="http://127.0.0.1:1/manifest.json", RLPLAYER_UPDATE_ALLOW_LOCAL="1",
               APPDATA=str(runtime / "profile"), LOCALAPPDATA=str(runtime / "profile"),
               TEMP=str(runtime / "temp"), TMP=str(runtime / "temp"),
               PATH=str(Path(os.environ["SystemRoot"]) / "System32"))
    env.pop("RLPLAYER_GPU", None)
    if environment_off:
        env["RLPLAYER_GPU"] = "off"

    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    base = f"http://127.0.0.1:{port}"
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))

    def request(path, data=None, timeout=5):
        payload = None if data is None else urllib.parse.urlencode(data).encode()
        with opener.open(base + path, data=payload, timeout=timeout) as response:
            if path == "/":
                return response.read()
            body = json.load(response)
            assert body.get("ok"), (path, body)
            return body

    def events(name):
        path = root / (name + ".events")
        return path.read_text(encoding="ascii").splitlines() if path.is_file() else []

    def event_counts():
        counts = {}
        for name in DLL_NAMES:
            recorded = events(name)
            counts[name] = {event: recorded.count(event) for event in ("load", "probe", "exception", "resample")}
        return counts

    def wait_for(probe, process, timeout=8):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            assert process.poll() is None, f"rtaweb exited with {process.returncode}"
            try:
                result = probe()
            except OSError:
                result = None
            if result:
                return result
            time.sleep(.03)
        raise AssertionError(f"condition timed out; backend events: {event_counts()}")

    def startup_banner():
        path = root / "rlplayer-playback.log"
        if path.is_file():
            return next((line for line in path.read_text(encoding="utf-8", errors="replace").splitlines()
                         if "STARTUP v" in line), None)

    disabled = preference == "off" or environment_off
    fixture_available = fixture_outcome == "1"
    expected_idle = "disabled" if disabled else "unprobed"
    expected_active = "disabled" if disabled else "available" if fixture_available else "unavailable"
    uses_gpu = fixture_available and not disabled

    with (root / "console.log").open("wb") as console:
        process = subprocess.Popen([str(server), "--port", str(port)], cwd=root, env=env,
                                   stdout=console, stderr=subprocess.STDOUT)
        try:
            ping = wait_for(lambda: request("/api/ping"), process)
            assert ping.get("app") == "RLPlayer", ping
            update = request("/api/update/state")
            assert Path(update["installDir"]) == update_dir, update
            if preference == "off":
                assert request("/api/opra/index")["items"] == [opra_item]
            banner = wait_for(startup_banner, process)
            startup_counts = event_counts()
            assert b"RLPlayer" in request("/"), "expected RLPlayer home page"
            # The browser polls status and loads settings. GPU also has a separate settings-page read.
            try:
                for _ in range(3):
                    status = request("/api/status")
                    gpu = request("/api/gpu")
                    saved = request("/api/settings")["kv"]
            except OSError as error:
                raise AssertionError(f"startup HTTP read failed; startup={startup_counts}, current={event_counts()}") from error
            counts = event_counts()
            assert not any(any(row.values()) for row in counts.values()), (
                "GPU backend was loaded or called before playback",
                {"startup": startup_counts, "after_http_reads": counts}, banner)
            assert re.search(rf"\bgpu={expected_idle}\b", banner), banner
            assert status["gpuProbeState"] == expected_idle and status["gpu"] is False, status
            assert gpu["probeState"] == gpu["cudaProbeState"] == expected_idle, gpu
            assert gpu["amd"] and gpu["cuda"] and not gpu["available"] and not gpu["cudaUsable"], gpu
            assert saved["gpuvendor"] == preference and settings.read_bytes() == original_settings, saved
            print(f"{root.name}: startup, polling, settings read, zero loads and probes ({expected_idle})", flush=True)

            play = dict(file=str(silence), backend="null", device="null", volume="-60", rate="88200",
                        rateFamilyPolicy="compatible", bits="24", dsd="0", filter="poly-sinc-short-lp",
                        shaper="none", twostage="0", isp="0", roomcorrauto="0", cleanup="0",
                        gpuvendor="auto")

            def playing():
                status = request("/api/status")
                assert not status.get("error"), status["error"]
                if status["playing"] and status["pos"] > .02:
                    return status

            def play_and_stop(expected_state, expected_gpu, while_playing=None):
                request("/api/play", play, timeout=20)
                status = wait_for(playing, process)
                assert status["outBackend"] == "null" and status["inRate"] == 44100 and status["outRate"] == 88200, status
                assert status["gpuProbeState"] == expected_state, status
                assert status["gpu"] is expected_gpu, status
                assert status["gpuResample"] is expected_gpu and status["gpuUsed"] is expected_gpu, status
                gpu = request("/api/gpu")
                assert gpu["probeState"] == expected_state and gpu["available"] is expected_gpu, gpu
                assert not gpu["cudaUsable"], gpu
                path = request("/api/signal")["path"]
                assert path["gpuProbeState"] == expected_state and path["gpuUsed"] is expected_gpu, path
                if while_playing is not None:
                    while_playing()
                request("/api/stop", {}, timeout=20)
                wait_for(lambda: not request("/api/status")["playing"], process)

            print(f"{root.name}: silent Null output, -60 dB setting, no physical output", flush=True)
            for _ in range(2):
                play_and_stop(expected_active, uses_gpu)
            counts = event_counts()
            assert counts["rtagpu.dll"]["probe"] == (0 if disabled else 1), counts
            assert counts["rtagpu_cuda.dll"]["probe"] == (1 if not disabled and not uses_gpu else 0), counts
            for name in DLL_NAMES:
                assert counts[name]["exception"] == (1 if fixture_outcome == "e" else 0), counts
            assert (counts["rtagpu.dll"]["resample"] > 0) is uses_gpu, counts
            assert not counts["rtagpu_cuda.dll"]["resample"], counts
            if disabled:
                assert not any(any(row.values()) for row in counts.values()), counts
            assert request("/api/ping")["app"] == "RLPlayer"
            print(f"{root.name}: two Null plays at 88200 Hz; {expected_active}; {counts}", flush=True)
            if uses_gpu:
                def disable_during_play():
                    request("/api/settings", {"gpuvendor": "off"})
                    assert request("/api/settings")["kv"]["gpuvendor"] == "off"
                    gpu = request("/api/gpu")
                    assert gpu["probeState"] == "disabled" and gpu["currentPlaybackUsesGpu"], gpu
                    path = request("/api/signal")["path"]
                    assert path["gpuProbeState"] == "available" and path["gpuUsed"], path

                play_and_stop("available", True, disable_during_play)
                counts = event_counts()
                assert counts["rtagpu.dll"]["probe"] == 1, counts
                play_and_stop("disabled", False)
                assert event_counts() == counts, "disabling a used backend must prevent subsequent calls"
                print(f"{root.name}: saved off kept current GPU playback; next play used CPU despite stale request",
                      flush=True)
        finally:
            if process.poll() is None:
                try:
                    request("/api/quit", {})
                    process.wait(timeout=8)
                except (AssertionError, OSError, ValueError, subprocess.TimeoutExpired):
                    # Only the owned child with a retained handle. Never stop a process tree.
                    process.terminate()
                    process.wait(timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rtaweb", type=Path)
    parser.add_argument("fixture", type=Path)
    parser.add_argument("--evidence-dir", type=Path, required=True)
    args = parser.parse_args()
    assert getattr(subprocess.Popen, "_rlplayer_guard", False), "Use Start-RLPlayerGuard.ps1 for this test"
    root = args.evidence_dir.resolve()
    workspace = Path(__file__).resolve().parents[1]
    if workspace.parent.name == "_development":
        workspace = workspace.parent.parent
    scratch = workspace / "build-temp"
    assert root.is_relative_to(scratch) and root != scratch, root
    root.mkdir()
    for name, preference, environment_off, outcome in (
        ("auto-unavailable", "auto", False, "0"),
        ("auto-available", "auto", False, "1"),
        ("auto-custom-exception", "auto", False, "e"),
        ("saved-off-播放器安装", "off", False, "1"),
        ("environment-off", "auto", True, "1"),
    ):
        case_root = root / name
        try:
            exercise(case_root, args.rtaweb.resolve(), args.fixture.resolve(), preference, environment_off, outcome)
        finally:
            # Keep the logs and event counts. Only remove the known fixture files, never traverse a directory.
            if case_root.resolve() == case_root:
                for filename in ("rtaweb.exe", "silence.wav", *DLL_NAMES):
                    (case_root / filename).unlink(missing_ok=True)


if __name__ == "__main__":
    main()
