"""Build the Windows cloud DLL with Go/cgo and verify the ABI consumed by rtaweb."""
import argparse
import ctypes
import os
from pathlib import Path
import shutil
import subprocess

from project_test_temp import project_workspace, require_safe_output, short_test_directory


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--go", type=Path)
    parser.add_argument("--cc", type=Path)
    args = parser.parse_args()
    build = require_safe_output(args.build, "--build")
    build.mkdir(parents=True, exist_ok=True)
    scratch = project_workspace() / "build-temp"
    go = args.go or scratch / "go1.27.3/go/bin/go.exe"
    if not go.is_file() and not args.go and shutil.which("go"):
        go = Path(shutil.which("go"))
    cc = args.cc or next(scratch.glob("llvm-mingw/llvm-mingw-*-ucrt-x86_64/bin/clang.exe"), None)
    if cc is None and shutil.which("x86_64-w64-mingw32-gcc"):
        cc = Path(shutil.which("x86_64-w64-mingw32-gcc"))
    if not go.is_file() or not cc or not cc.is_file():
        parser.error("需要与 go.mod 匹配的 Go 及 x64 MinGW C 编译器；可指定 --go 和 --cc")
    source = Path(__file__).resolve().parents[1] / "cloudcore"
    with short_test_directory("cloud-go-") as temp:
        env = {**os.environ, "GOENV": "off", "GOTOOLCHAIN": "local", "GOTELEMETRY": "off",
               "CGO_ENABLED": "1", "GOOS": "windows", "GOARCH": "amd64",
               "GOROOT": str(go.resolve().parent.parent), "CC": str(cc.resolve()),
               "TEMP": temp, "TMP": temp,
               "PATH": os.pathsep.join((str(cc.parent), str(go.parent), os.environ["PATH"]))}
        original = Path(subprocess.check_output([go, "env", "GOMODCACHE"], cwd=source, env=env, text=True).strip())
        proxy = original / "cache/download"
        env.update(GOCACHE=str(build/"cloud-go-cache"), GOMODCACHE=str(build/"cloud-go-modules"),
                   GOPROXY=(proxy.as_uri()+"|" if proxy.is_dir() else "")+"https://goproxy.cn|https://goproxy.io|direct")
        staged = Path(temp) / "rlcloud.dll"
        subprocess.run([go, "build", "-mod=readonly", "-trimpath", "-buildmode=c-shared", "-ldflags", "-s -w",
                        "-o", staged, "./rlcloud"], cwd=source, env=env, check=True)
        # Verify in a child so Windows releases the file before it is installed.
        import sys
        subprocess.run([sys.executable, "-B", __file__, "--verify-dll", staged], check=True)
        os.replace(staged.with_suffix(".h"), build/"rlcloud.h")
        os.replace(staged, build/"rlcloud.dll")


if __name__ == "__main__":
    import sys
    if len(sys.argv) == 3 and sys.argv[1] == "--verify-dll":
        lib = ctypes.CDLL(str(Path(sys.argv[2]).resolve(strict=True)))
        for name in ("version", "init", "list", "link", "fetch", "fetch_mobile", "prepare", "open_read", "read_at",
                     "read_mobile_at", "close_read", "playback_begin", "playback_status", "playback_cancel", "playback_close",
                     "close", "free_string", "driver_names", "config_snapshot", "source_id",
                     "oauth_start", "oauth_poll", "oauth_cancel", "openlist_available",
                     "scan_page", "scan_tree_page", "cancel_scan_page", "prewarm_links"):
            getattr(lib, "rlcloud_" + name)
        if lib.rlcloud_openlist_available() != 1:
            raise RuntimeError("rlcloud.dll 未注册 OpenList 网盘连接驱动")
    else:
        main()
