import json
import os
import pathlib
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def http_req(base: str, path: str, method: str = "GET", body: str | None = None, content_type: str = "application/x-www-form-urlencoded"):
    data = body.encode("utf-8") if body is not None else None
    headers = {"Content-Type": content_type} if data is not None else {}
    req = urllib.request.Request(base + path, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            return r.status, r.read().decode("utf-8")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode("utf-8")


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: test_offline_preset_and_convert.py <path-to-rtaweb.exe>")
    rtaweb_src = pathlib.Path(sys.argv[1]).resolve()
    repo_root = pathlib.Path(__file__).resolve().parent.parent
    fixture = repo_root / "tests" / "fixtures" / "waveform336.flac"
    assert fixture.is_file(), f"missing fixture {fixture}"

    dist3617 = pathlib.Path(r"D:\RTA-hqplayer\dist\RLPlayer-3.6.17-win64")
    tmpdir = pathlib.Path(tempfile.mkdtemp(prefix="rlp-conv-e2e-"))
    proc = None
    try:
        shutil.copy2(rtaweb_src, tmpdir / "rtaweb.exe")
        for tool in ("ffmpeg.exe", "ffprobe.exe"):
            src_tool = dist3617 / tool
            if src_tool.is_file():
                shutil.copy2(src_tool, tmpdir / tool)
        data_src = repo_root / "data"
        if data_src.is_dir():
            shutil.copytree(data_src, tmpdir / "data")
        src_fixture = tmpdir / "sample_track.flac"
        shutil.copy2(fixture, src_fixture)

        (tmpdir / "rlplayer-settings.conf").write_text("backend=null\nvolume=-60\n", encoding="utf-8")
        port = free_port()
        env = dict(os.environ)
        env["RLPLAYER_GPU"] = "off"
        env["RLPLAYER_NO_AUDIO"] = "1"
        proc = subprocess.Popen(
            [str(tmpdir / "rtaweb.exe"), "--port", str(port)],
            cwd=str(tmpdir),
            env=env,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        base = f"http://127.0.0.1:{port}"
        for _ in range(60):
            try:
                code, txt = http_req(base, "/api/ping")
                if code == 200:
                    break
            except Exception:
                time.sleep(0.2)
        else:
            raise RuntimeError("rtaweb did not start in time")

        # --- Verification 1: Switching to preset group B with a disconnected WASAPI device ---
        st, txt = http_req(base, "/api/workbench/profiles")
        assert st == 200, (st, txt)

        dead_dev = "{0.0.0.00000000}.{deadbeef-1111-2222-3333-444455556666}"
        form_save_b = urllib.parse.urlencode({
            "action": "save",
            "id": "B",
            "backend": "wasapi",
            "device": dead_dev,
            "rate": "384000",
            "volume": "-18.5",
            "filter": "poly-sinc-gauss-medium",
        })
        st, txt = http_req(base, "/api/workbench/profile", "POST", form_save_b)
        j = json.loads(txt)
        assert st == 200 and j.get("ok"), (st, txt)

        # Select A cleanly first
        st, txt = http_req(base, "/api/workbench/profile", "POST", urllib.parse.urlencode({"action": "select", "id": "A"}))
        j = json.loads(txt)
        assert st == 200 and j.get("active") == "A", (st, txt)

        # Now switch from A -> B even though B's WASAPI device is disconnected!
        st, txt = http_req(base, "/api/workbench/profile", "POST", urllib.parse.urlencode({"action": "select", "id": "B"}))
        j = json.loads(txt)
        assert st == 200 and j.get("ok") and j.get("active") == "B", f"Expected switching to B to succeed, got {st} {txt}"
        assert "断开" in j.get("warning", "") or "未就绪" in j.get("warning", ""), f"Expected non-blocking device warning, got {txt}"

        st, state_txt = http_req(base, "/api/workbench/state")
        sj = json.loads(state_txt)
        assert sj["settings"]["device"] == dead_dev, sj
        assert float(sj["volume"]) == -18.5, sj

        # Also test updating volume on B while device is disconnected and playback is stopped
        st, txt = http_req(base, "/api/workbench/profile", "POST", urllib.parse.urlencode({"action": "update", "id": "B", "volume": "-12.0"}))
        j = json.loads(txt)
        assert st == 200 and j.get("ok") and j.get("active") == "B", (st, txt)
        print("PASS: Issue #1 disconnected B-group switching and editing")

        # --- Verification 2: Track Context Menu + UI Assets + Live HTTP Conversion ---
        st, js_txt = http_req(base, "/app.js")
        assert st == 200 and "格式转换…" in js_txt and "openConvertModal" in js_txt
        assert "1764000" in js_txt and "DSD1024" in js_txt
        assert "已切换 · 设备未就绪" in js_txt

        # Probe source
        st, probe_txt = http_req(base, "/api/convert/probe?file=" + urllib.parse.quote(str(src_fixture)))
        pj = json.loads(probe_txt)
        assert st == 200 and pj.get("ok") and pj["sampleRate"] > 0, (st, probe_txt)

        # Reject GET on side-effect endpoint
        st, _ = http_req(base, "/api/convert/start")
        assert st == 405, f"Expected 405 for GET /api/convert/start, got {st}"

        out_dir = tmpdir / "converted"
        for fmt_name, extra in [
            ("wav", {"rate": "1764000", "bits": "24", "outname": "hi_1764k.wav"}),
            ("flac", {"rate": "192000", "bits": "24", "flaclevel": "5", "outname": "hi_192k.flac"}),
            ("mp3", {"rate": "0", "mp3quality": "cbr320", "outname": "port_320.mp3"}),
            ("dsf", {"dsd": "256", "dsdbase": "44100", "modfamily": "dsd", "modorder": "5", "outname": "hi_dsd256.dsf"}),
        ]:
            payload = {"file": str(src_fixture), "format": fmt_name, "outdir": str(out_dir), "isp": "1", "tags": "1"}
            payload.update(extra)
            st, start_txt = http_req(base, "/api/convert/start", "POST", urllib.parse.urlencode(payload))
            sj2 = json.loads(start_txt)
            assert st == 200 and sj2.get("ok") and sj2.get("id"), (fmt_name, st, start_txt)
            jid = sj2["id"]
            for _ in range(120):
                st, stat_txt = http_req(base, "/api/convert/status?id=" + urllib.parse.quote(jid))
                stj = json.loads(stat_txt)
                if stj.get("status") != "running":
                    assert stj.get("status") == "done", (fmt_name, stat_txt)
                    out_p = pathlib.Path(stj["outPath"])
                    assert out_p.is_file() and out_p.stat().st_size > 1000, (fmt_name, stj)
                    print(f"PASS: HTTP convert -> {fmt_name} ({out_p.name}, {out_p.stat().st_size} bytes)")
                    break
                time.sleep(0.15)
            else:
                raise RuntimeError(f"Timed out waiting for {fmt_name}")

        http_req(base, "/api/quit", "POST", "")
    finally:
        if proc and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except Exception:
                proc.kill()
        shutil.rmtree(tmpdir, ignore_errors=True)
    print("ALL_HTTP_E2E_CHECKS_PASSED")


if __name__ == "__main__":
    main()
