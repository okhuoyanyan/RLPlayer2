"""Exercise the shipped cloud DLL and the real Null player against an authenticated DAV server."""
import base64
import ctypes as C
import json
import os
from pathlib import Path
import secrets
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.error import HTTPError
from urllib.parse import quote, unquote, urlencode, urlsplit
from urllib.request import Request, urlopen
from xml.etree import ElementTree as ET

SOURCE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SOURCE / "tools"))
from project_test_temp import short_test_directory

ALBUM = "藏品/第二张 & Live"
TRACK = ALBUM + "/同名.wav"
FLAC_TRACK = ALBUM + "/样曲.flac"
MANAGED_HISTORY = "ab42904d-e3ef-41aa-834a-763bc4e0097d-historical.wav"
MANAGED_NEW = "db42904d-e3ef-41aa-834a-763bc4e0097d-new.wav"
RATE = 48000
FRAMES = RATE * 300
SIZE = 44 + FRAMES * 4
HEADER = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", SIZE - 8, b"WAVE", b"fmt ", 16,
                     1, 2, RATE, RATE * 4, 4, 16, b"data", SIZE - 44)
IMPORT_WAV = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 52, b"WAVE", b"fmt ", 16,
                         1, 2, RATE, RATE * 4, 4, 16, b"data", 16) + bytes(16)


def fixture_bytes(start, count):
    head = HEADER[start:start + count]
    return head + bytes(count - len(head))


class Dav(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def authorized(self):
        if self.headers.get("Authorization") == self.server.auth:
            return True
        self.send_response(401)
        self.send_header("WWW-Authenticate", 'Basic realm="rlplayer-test"')
        self.end_headers()
        return False

    def do_PROPFIND(self):
        self.rfile.read(int(self.headers.get("Content-Length", 0)))
        if not self.authorized():
            return
        if getattr(self.server, "index_unavailable", False):
            self.send_error(503)
            return
        pause = getattr(self.server, "index_pause", None)
        if pause is not None:
            self.server.index_entered.set()
            pause.wait(12)
        name = unquote(urlsplit(self.path).path).strip("/")
        children = {"": ["藏品"], "藏品": [ALBUM, "藏品/同名.wav"],
                    ALBUM: [TRACK, FLAC_TRACK, ALBUM + "/忽略.wav", ALBUM + "/错位.wav", ALBUM + "/截断.wav"]}
        if name not in children and not any(name in names for names in children.values()):
            self.send_error(404)
            return
        doc = ET.Element("{DAV:}multistatus")
        names = [name]
        if self.headers.get("Depth") == "1":
            names += children.get(name, [])
        for item in names:
            response = ET.SubElement(doc, "{DAV:}response")
            ET.SubElement(response, "{DAV:}href").text = "/" + quote(item) + ("/" if item in children and item else "")
            propstat = ET.SubElement(response, "{DAV:}propstat")
            props = ET.SubElement(propstat, "{DAV:}prop")
            ET.SubElement(props, "{DAV:}displayname").text = item.split("/")[-1]
            rtype = ET.SubElement(props, "{DAV:}resourcetype")
            if item in children:
                ET.SubElement(rtype, "{DAV:}collection")
            else:
                size = len(self.server.flac) if item == FLAC_TRACK else SIZE
                ET.SubElement(props, "{DAV:}getcontentlength").text = str(size)
            ET.SubElement(propstat, "{DAV:}status").text = "HTTP/1.1 200 OK"
        data = ET.tostring(doc, encoding="utf-8", xml_declaration=True)
        self.send_response(207)
        self.send_header("Content-Type", "application/xml")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if not self.authorized():
            return
        name = unquote(urlsplit(self.path).path).strip("/")
        value = self.headers.get("Range", "")
        if not value.startswith("bytes="):
            self.server.full_gets.append(name)
            if name != FLAC_TRACK:
                self.send_error(400)
                return
            self.send_response(200)
            self.send_header("Content-Type", "audio/flac")
            self.send_header("Content-Length", str(len(self.server.flac)))
            self.end_headers()
            self.wfile.write(self.server.flac)
            return
        if name == FLAC_TRACK:
            self.send_error(416)
            return
        start, end = map(int, value[6:].split("-"))
        count = end - start + 1
        if name.endswith("/忽略.wav"):
            self.send_response(200)
            self.send_header("Content-Length", str(SIZE))
            self.end_headers()
            return
        if name.endswith("/错位.wav"):
            start += 1
        self.send_response(206)
        self.send_header("Content-Range", f"bytes {start}-{end}/{SIZE}")
        self.send_header("Content-Length", str(count))
        self.send_header("ETag", '"test-version-1"')
        self.end_headers()
        if name.endswith("/截断.wav"):
            count //= 2
        self.wfile.write(fixture_bytes(start, count))
        self.server.reads.append((name, start, end, count))


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def wait_for(read, accept, limit=8):
    deadline = time.monotonic() + limit
    last = None
    while time.monotonic() < deadline:
        try:
            last = read()
        except OSError:
            pass
        else:
            if accept(last):
                return last
        time.sleep(.055)
    raise AssertionError(f"expected state not reached: {last!r}")


@contextmanager
def backend(private, env):
    port = free_port()
    origin = f"http://127.0.0.1:{port}"
    def api(path, form=None):
        data = None if form is None else urlencode(form).encode()
        req = Request(origin + path, data=data, headers={"Origin": origin})
        try:
            response = urlopen(req, timeout=8)
        except HTTPError as err:
            response = err
        with response:
            return json.load(response)
    api.port = port
    with (private/"cloud-test-backend.log").open("ab") as log:
        proc = subprocess.Popen([str(private/"rtaweb.exe"), "--port", str(port)], cwd=private,
                                env={**env, "RLPLAYER_PORT": str(port)}, stdout=log, stderr=log,
                                creationflags=subprocess.CREATE_NO_WINDOW)
        api.pid = proc.pid
        try:
            wait_for(lambda: api("/api/ping"), lambda j: j.get("ok") and j.get("app") == "RLPlayer")
            yield api
        finally:
            if proc.poll() is None:
                api("/api/quit", {})
                proc.wait(timeout=12)


def prepare_flac(api, dav, cache):
    start = len(dav.full_gets)
    prepared = api("/api/cloudcore/prepare?path=" + quote(FLAC_TRACK), {})
    assert prepared["ok"] and prepared["mode"] == "cache" and prepared["size"] == len(dav.flac), prepared
    cached = Path(prepared["path"])
    assert cached.parent == cache and cached.read_bytes() == dav.flac
    assert list(cache.iterdir()) == [cached], "Cache must contain only the finished FLAC"
    assert dav.full_gets[start:] == [FLAC_TRACK], dav.full_gets[start:]
    return cached


def managed_settings(exe, dav, password, home, root):
    private = home / "managed"
    private.mkdir()
    for name in ("rtaweb.exe", "rlcloud.dll"):
        shutil.copy2(exe.parent/name, private/name)
    (private/"rlplayer-settings.conf").write_text("backend=null\nmetaon=0\nanlmaster=0\ngpuvendor=off\n")
    (private/"rlplayer-playlist.txt").touch()
    env = {**os.environ, "RLPLAYER_CLOUDCORE_DLL": str(private/"rlcloud.dll"), "RTA_NO_DEVICE": "1",
           "RTA_NET_TESTS": "0", "RLPLAYER_GPU": "off", "RLPLAYER_LIBRARY_DIR": str(private),
           "RLPLAYER_UPDATE_DIR": str(private/"update")}
    env.pop("RLPLAYER_CLOUDCORE_CONF", None)
    route = "/api/cloudcore/config"
    web = {"driver": "WebDav", "root": "/", "address": f"http://127.0.0.1:{dav.server_port}",
           "username": "tester", "password": password}
    dat = private/"cloudcore.dat"
    with backend(private, env) as api:
        first = api(route)
        assert first["ok"] and not first["configured"], first
        local = api(route, {"driver": "Local", "root": str(root)})
        assert local["ok"] and api(route)["driver"] == "Local", local
        old_uri = api("/api/cloudcore/prepare?path="+quote(TRACK), {})["path"]
        valid = api(route, web)
        assert valid["ok"], valid
        public = api(route)
        assert public["driver"] == "WebDav" and public["hasPassword"] and "password" not in public, public
        assert dat.is_file() and not (private/"cloudcore.json").exists()
        assert not api("/api/cloudcore/fetch?path="+quote(old_uri))["ok"]
        persisted = dat.read_bytes()
        for bad in ({**web, "password":"invalid-test-only"}, {**web, "username":"another", "password":""},
                    {"driver":"Local", "root":str(root/"missing")}):
            assert not api(route, bad)["ok"]
            assert dat.read_bytes() == persisted and api(route) == public
        assert api(route, {**web, "password":""})["ok"]
        cached = prepare_flac(api, dav, private / "data" / "cloudcache")
    before_restart_reads = len(dav.full_gets)
    with backend(private, env) as api:
        assert api(route)["hasPassword"] and api(route)["driver"] == "WebDav"
        rows = api("/api/cloudcore/list?path="+quote(ALBUM))["items"]
        assert TRACK in [row["rel"] for row in rows]
        assert cached.read_bytes() == dav.flac and list(cached.parent.iterdir()) == [cached]
        assert len(dav.full_gets) == before_restart_reads
    for artifact in private.rglob("*"):
        if artifact.is_file() and artifact.suffix in {".dat", ".log", ".conf", ".json", ".txt"}:
            content = artifact.read_bytes()
            assert password.encode() not in content and password.encode("utf-16-le") not in content
    return {"managedRestart": True, "managedFlacCacheRetained": True,
            "managedFlacCacheUnderInstallData": True, "failedChangesPreserved": 3, "plainPasswordMatches": 0}


def protect_legacy_config(document):
    class Blob(C.Structure):
        _fields_ = [("size", C.c_ulong), ("data", C.c_void_p)]

    plain = json.dumps(document).encode()
    backing = C.create_string_buffer(plain)
    src = Blob(len(plain), C.addressof(backing))
    result = Blob()
    protect = C.WinDLL("crypt32", use_last_error=True).CryptProtectData
    protect.argtypes = [C.POINTER(Blob), C.c_wchar_p, C.c_void_p, C.c_void_p,
                        C.c_void_p, C.c_ulong, C.POINTER(Blob)]
    protect.restype = C.c_int
    if not protect(C.byref(src), "RLPlayer Cloud", None, None, None, 1, C.byref(result)):
        raise C.WinError(C.get_last_error())
    release = C.WinDLL("kernel32").LocalFree
    release.argtypes, release.restype = [C.c_void_p], C.c_void_p
    try:
        return C.string_at(result.data, result.size)
    finally:
        release(result.data)


def multiple_accounts(exe, dav, password, home, root):
    private = home / "accounts"
    private.mkdir()
    for name in ("rtaweb.exe", "rlcloud.dll"):
        shutil.copy2(exe.parent / name, private / name)
    (private / "rlplayer-settings.conf").write_text("backend=null\nmetaon=0\nanlmaster=0\ngpuvendor=off\n")
    (private / "rlplayer-playlist.txt").touch()
    env = {**os.environ, "RLPLAYER_CLOUDCORE_DLL": str(private / "rlcloud.dll"), "RTA_NO_DEVICE": "1",
           "RTA_NET_TESTS": "0", "RLPLAYER_GPU": "off", "RLPLAYER_LIBRARY_DIR": str(private),
           "RLPLAYER_UPDATE_DIR": str(private / "update")}
    env.pop("RLPLAYER_CLOUDCORE_CONF", None)
    route = "/api/cloudcore/config"
    dat = private / "cloudcore.dat"
    address = f"http://127.0.0.1:{dav.server_port}"
    dat.write_bytes(protect_legacy_config({
        "driver": "WebDav", "root": "/", "addition": {
            "root_folder_path": "/", "address": address, "username": "tester", "password": password}
    }))
    imports = private / "data" / "cloud-import" / "xunlei"
    imports.mkdir(parents=True)
    (imports / MANAGED_HISTORY).write_bytes(IMPORT_WAV)
    (imports / "manual-copy.wav").write_bytes(IMPORT_WAV)
    with backend(private, env) as api:
        catalog = {row["id"]: row for row in api("/api/cloudcore/providers")["providers"]}
        assert set(catalog) == {"local", "webdav", "baidu", "xunlei", "quark", "aliyun",
                                "115", "123", "189", "139", "onedrive", "google"}
        for provider in set(catalog) - {"local", "webdav"}:
            row = catalog[provider]
            assert row["defaultMode"] == "officialImport" and not row["managedAuthorization"]
            fallback = api("/api/cloudcore/connect/begin", {"provider": provider})
            assert fallback["status"] == "actionRequired" and fallback["officialUrl"].startswith("https://")
            assert fallback["importAccountId"] == f"official:{provider}" and "accountId" not in fallback
            assert fallback["embedded"] == (provider in {"xunlei", "quark", "139"})
        invalid = api("/api/cloudcore/connect/begin", {"provider": "google", "client_secret": "do-not-echo"})
        assert not invalid["ok"] and "do-not-echo" not in str(invalid)
        assert api("/api/cloudcore/connect/sync") == {"ok": True, "roots": []}
        assert not api("/api/cloudcore/connect/sync", {"syncId": "unregistered"} )["ok"]
        assert not api("/api/cloudcore/connect/sync", {"syncId": "unregistered", "path": str(private)})["ok"]
        assert {row["id"] for row in catalog["123"]["fields"]} == {"ClientID", "ClientSecret"}
        assert catalog["xunlei"]["availability"] == "unavailable" and catalog["xunlei"]["reason"]
        assert not api(route, {"provider": "xunlei"})["ok"]
        mobile = catalog["139"]
        assert mobile["availability"] == "ready" and mobile["driver"] == "139CloudOpen"
        assert mobile["rootType"] == "id" and mobile["officialWeb"] and mobile["oauth"]
        assert {"app_id", "app_key", "app_secret", "channel_id", "device_id", "access_token", "refresh_token"} <= {
            row["id"] for row in mobile["fields"]}
        assert all(row["type"] == "password" for row in mobile["fields"] if row["id"] in
                   {"app_key", "app_secret", "device_id", "owner_msisdn", "access_token", "refresh_token"})
        assert catalog["google"]["oauth"] and catalog["baidu"]["oauth"]
        assert {key for key, row in catalog.items() if row["officialWeb"]} == {"xunlei", "quark", "139"}
        legacy = api(route)
        assert legacy["activeId"] == "legacy" and legacy["hasPassword"]
        old_uri = api("/api/cloudcore/prepare?path=" + quote(TRACK), {})["path"]
        local = api(route, {"provider": "local", "label": "工作室本地", "root": str(root)})
        assert local["ok"] and local["activeId"] != legacy["activeId"]
        assert len(local["accounts"]) == 2 and local["accounts"][0] == legacy["accounts"][0]
        local_id = local["activeId"]
        library_contract(api, private, local_id, dav)
        persisted = dat.read_bytes()
        expired = "expired-local-fixture-credential"
        assert not api(route, {"provider": "webdav", "label": "拒绝过期凭据", "root": "/",
                               "field.address": address, "field.username": "tester",
                               "field.password": expired})["ok"]
        assert not api(route, {"provider": "google", "field.client_id": "placeholder",
                               "field.client_secret": "placeholder"})["ok"]
        assert not api(route, {"provider": "google", "address": "https://drive.google.com"})["ok"]
        mobile_config = {"provider": "139", "label": "移动测试", "field.app_id": "fixture-app",
                         "field.app_key": "fixture-key", "field.app_secret": "fixture-secret",
                         "field.channel_id": "fixture-channel", "field.device_id": "fixture-device"}
        no_token = api(route, mobile_config)
        rejected = api(route, {**mobile_config, "field.access_token": expired})
        assert not no_token["ok"] and not rejected["ok"]
        assert all(value not in json.dumps(rejected) for value in ("fixture-key", "fixture-secret", "fixture-device", expired))
        assert dat.read_bytes() == persisted and api(route)["activeId"] == local_id
        denied = api("/api/cloudcore/switch", {"id": "does-not-exist"})
        assert not denied["ok"] and dat.read_bytes() == persisted
        selected = api("/api/cloudcore/switch", {"id": "legacy"})
        assert selected["ok"] and selected["activeId"] == "legacy"
        assert api("/api/cloudcore/prepare?path=" + quote(TRACK), {})["path"] == old_uri
        assert password not in json.dumps(selected) and expired not in json.dumps(selected)
    with backend(private, env) as api:
        assert api(route)["activeId"] == "legacy"
        wall = {account["id"]: account for account in api("/api/cloudcore/library")["accounts"]}
        assert wall[local_id]["trackCount"] == 2 and wall["legacy"]["trackCount"] >= 1
        assert wall["official:xunlei"]["trackCount"] == 1
        assert [item["path"] for item in wall["official:xunlei"]["selections"]] == [MANAGED_NEW]
        assert wall[local_id]["lastReadAt"] > 0 and wall["legacy"]["lastReadAt"] > 0
        assert api("/api/cloudcore/list?path=" + quote(ALBUM))["ok"]
        selected = api("/api/cloudcore/switch", {"id": local_id})
        assert selected["ok"] and selected["label"] == "工作室本地" and len(selected["accounts"]) == 2
        assert api("/api/cloudcore/list?path=" + quote(ALBUM))["ok"]
        before = api("/api/cloudcore/prepare?accountId=" + local_id + "&path=" + quote(TRACK), {})
        replacement = home / "replacement-mount"
        replacement.mkdir()
        assert before["ok"] and api(route, {"provider": "local", "id": local_id, "root": str(replacement)})["ok"]
        rebound = next(a for a in api("/api/cloudcore/library")["accounts"] if a["id"] == local_id)
        assert rebound["selections"] == [] and rebound["trackCount"] == 0
        assert not api("/api/cloudcore/prepare?path=" + quote(before["path"]), {})["ok"]
    for file in (dat, private / "cloud-test-backend.log"):
        content = file.read_bytes()
        for secret in (password, expired):
            assert secret.encode() not in content and secret.encode("utf-16-le") not in content
    return {"multiAccountLegacyMigration": True, "multiAccountSwitchRestart": True,
            "invalidAccountChangesRejected": 6, "providerCatalogEntries": len(catalog)}


def library_contract(api, private, local_id, dav):
    from urllib.parse import urlencode

    library = "/api/cloudcore/library"
    official = "official:xunlei"
    imports = private / "data" / "cloud-import" / "xunlei"

    def browse(account, path=""):
        return api("/api/cloudcore/list?" + urlencode({"accountId": account, "path": path}))

    def select(account, path, kind):
        return api(library + "/selection", {"accountId": account, "path": path, "kind": kind, "selected": "1"})

    def state():
        return {account["id"]: account for account in api(library)["accounts"]}

    assert [item["rel"] for item in browse(official)["items"]] == [MANAGED_HISTORY]
    assert state()[official]["trackCount"] == 1
    (imports / MANAGED_NEW).write_bytes(IMPORT_WAV)
    assert api("/api/add", {"file": str(imports / MANAGED_NEW)})["ok"]
    assert state()[official]["trackCount"] == 2
    assert api(library + "/selection", {"accountId": official, "path": MANAGED_HISTORY,
                                        "kind": "file", "selected": "0"})["ok"]
    assert api("/api/add", {"file": str(imports / MANAGED_HISTORY)})["ok"]
    assert state()[official]["trackCount"] == 1 and not api("/api/status")["playing"]
    injected = api(library + "/pick", {"accountId": official, "kind": "directory", "path": str(private)})
    assert not injected["ok"]
    assert not select(official, "../unselected.wav", "file")["ok"]
    assert not browse(official, "@local/unknown/.. /unselected.wav")["ok"]
    assert any(item["rel"] == TRACK for item in browse("legacy", ALBUM)["items"])
    assert any(item["rel"] == TRACK for item in browse(local_id, ALBUM)["items"])
    assert api("/api/cloudcore/config")["activeId"] == local_id
    assert select(local_id, "藏品", "directory")["ok"]
    assert select(local_id, TRACK, "file")["ok"]
    assert select("legacy", ALBUM, "directory")["ok"]
    assert api(library + "/scan", {"accountId": ""})["ok"]
    rows = wait_for(state, lambda current: all(current[a]["status"] == "ready" for a in (local_id, "legacy", official)))
    assert rows[local_id]["trackCount"] == 2, rows[local_id]
    assert rows[official]["trackCount"] == 1 and "tracks" not in rows[official]
    assert rows[local_id]["selectedFileCount"] == 1 and rows[local_id]["selectedDirectoryCount"] == 1
    old_count = rows["legacy"]["trackCount"]
    assert old_count >= 1
    wait_for(lambda: api(library), lambda current: not current["busy"])

    # An interrupted DAV scan never replaces its prior successful result.
    dav.index_unavailable = True
    try:
        assert api(library + "/scan", {"accountId": "legacy"})["ok"]
        failed = wait_for(state, lambda current: current["legacy"]["status"] == "error")["legacy"]
        assert failed["trackCount"] == old_count and failed["error"]
        wait_for(lambda: api(library), lambda current: not current["busy"])
    finally:
        dav.index_unavailable = False
    dav.index_pause = threading.Event()
    dav.index_entered = threading.Event()
    try:
        assert api(library + "/scan", {"accountId": ""})["ok"]
        assert dav.index_entered.wait(7), state()
        wait_for(state, lambda current: current[local_id]["status"] == "ready")
        assert api(library + "/cancel", {"accountId": "legacy"})["ok"]
    finally:
        dav.index_pause.set()
        dav.index_pause = None
    done = wait_for(lambda: api(library), lambda current: not current["busy"])
    cancelled = next(a for a in done["accounts"] if a["id"] == "legacy")
    assert cancelled["status"] == "cancelled" and cancelled["trackCount"] == old_count
    assert api("/api/cloudcore/config")["activeId"] == local_id


def dll_checks(dll_path, local_root, data):
    lib = C.CDLL(str(dll_path))
    def bind(name, result, *args):
        fn = getattr(lib, "rlcloud_" + name)
        fn.argtypes, fn.restype = args, result
        return fn

    ptr, integer, key = C.c_void_p, C.c_int, C.c_char_p
    init = bind("init", integer, key)
    close = bind("close", integer, integer)
    free = bind("free_string", None, ptr)
    listing = bind("list", ptr, integer, key)
    fetch = bind("fetch", ptr, integer, key)
    prepare = bind("prepare", ptr, integer, key)
    open_read = bind("open_read", ptr, integer, key, C.POINTER(integer), C.POINTER(C.c_longlong))
    read = bind("read_at", ptr, integer, C.c_longlong, ptr, integer)
    close_read = bind("close_read", None, integer)
    def take(p):
        if not p:
            return None
        try:
            return C.string_at(p).decode("utf-8")
        finally:
            free(p)

    addition = {"root_folder_path": str(local_root), "video_thumb_pos": "20%"}
    config = {"driver": "Local", "addition": addition, "data_dir": str(data)}
    handle = init(json.dumps(config).encode())
    assert handle > 0
    children = json.loads(take(listing(handle, ALBUM.encode())))["items"]
    assert [x["rel"] for x in children] == [TRACK]
    raw = (local_root / TRACK).read_bytes()
    result = json.loads(take(fetch(handle, TRACK.encode())))
    assert result["ok"] and Path(result["path"]).read_bytes() == raw
    uri = json.loads(take(prepare(handle, TRACK.encode())))["path"].encode()
    rid, length = integer(), C.c_longlong()
    assert take(open_read(handle, uri, C.byref(rid), C.byref(length))) is None and length.value == len(raw)
    assert close(handle) == 0  # a reset must not invalidate a reader held by playback
    try:
        for offset, n in [(0, 31), (4000, 300), (len(raw)-16, 16), (12, 170)]:
            buf = C.create_string_buffer(n)
            assert take(read(rid, offset, buf, n)) is None and buf.raw == raw[offset:offset+n]
    finally:
        close_read(rid)
    local_file = local_root / TRACK
    local_file.rename(local_file.with_suffix(".closed"))
    local_file.with_suffix(".closed").rename(local_file)
    return len(raw)


def test_player(exe, dav, password, home):
    private = home / "player"
    private.mkdir()
    for name in ("rtaweb.exe", "rlcloud.dll"):
        shutil.copy2(exe.parent / name, private / name)
    (private / "rlplayer-settings.conf").write_text(
        "backend=null\nvolume=-80\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\nisp=0\ngpuvendor=off\n",
        encoding="utf-8")
    (private / "rlplayer-playlist.txt").write_text("", encoding="utf-8")
    data = home / "DAV数据"
    config = {"driver": "WebDav", "data_dir": str(data), "addition": {"root_folder_path": "/",
              "address": f"http://127.0.0.1:{dav.server_port}", "username": "tester", "password": password}}
    cfg_path = private / "临时网盘.json"
    cfg_path.write_text(json.dumps(config), encoding="utf-8")
    env = {**os.environ, "RLPLAYER_CLOUDCORE_CONF": str(cfg_path),
           "RLPLAYER_CLOUDCORE_DLL": str(private/"rlcloud.dll"),
           "RTA_NO_DEVICE": "1", "RTA_NET_TESTS": "0", "RLPLAYER_GPU": "off",
           "RLPLAYER_LIBRARY_DIR": str(home), "RLPLAYER_UPDATE_DIR": str(home/"update")}
    with backend(private, env) as api:
        assert api("/api/settings")["kv"]["backend"] == "null"
        assert not api("/api/status")["playing"]
        status = api("/api/cloudcore/status")
        assert status["ok"] and "0.2." in status["version"], status
        current = ""
        for name in ("藏品", "第二张 & Live", "同名.wav"):
            items = api("/api/cloudcore/list?path="+quote(current))["items"]
            current = next(item["rel"] for item in items if item["name"] == name)
        assert current == TRACK
        link = api("/api/cloudcore/link?path="+quote(current))
        assert link["ok"] and link["requires_headers"] and "header" not in link
        def select(name):
            return api("/api/cloudcore/prepare?path="+quote(name), {})
        def play(uri):
            print("Null 输出 / 300 秒全零素材 / 峰值 -∞ dBFS / 每次观测少于 8 秒 / 不打开声卡", flush=True)
            return api("/api/play", {"file":uri, "backend":"null", "volume":"-80", "rate":"src", "isp":"0"})
        sel = select(current)
        assert sel["mode"] == "range"
        assert play(sel["path"])["ok"]
        initial = wait_for(lambda: api("/api/status"), lambda s: s.get("pos", 0) > 0 and s["playing"])
        signal = wait_for(lambda: api("/api/signal"), lambda reply: reply.get("ok"))["path"]
        assert signal["stream"] and signal["inBufMb"] == 0 and signal["inRate"] == RATE, signal
        before = sum(c for name, _, _, c in dav.reads if name == TRACK)
        assert 0 < before < SIZE // 4
        assert api("/api/pause?on=1", {})["ok"]
        paused = wait_for(lambda: api("/api/status"), lambda s: s.get("paused"))
        assert paused["current"] == initial["current"] and paused["pos"] < 10, paused
        assert api("/api/seek", {"pos":"0.8"})["ok"]
        after = wait_for(lambda: api("/api/status"), lambda s: 239.9 <= s.get("pos", 0) <= 240.1)
        assert after["paused"] and after["playing"] and after["current"] == initial["current"], after
        wait_for(lambda: dav.reads[:], lambda reads:
                 any(name == TRACK and start > SIZE * .75 for name, start, _, _ in reads))
        frozen = api("/api/status")
        assert frozen["paused"] and frozen["pos"] == after["pos"] and not frozen["error"], frozen
        assert api("/api/pause?on=0", {})["ok"]
        resumed = wait_for(lambda: api("/api/status"), lambda s: not s.get("paused") and s.get("pos", 0) > 240.1)
        assert resumed["playing"] and resumed["current"] == initial["current"], resumed
        assert resumed["pos"] < 241 and not resumed["error"] and not initial["error"], resumed
        api("/api/stop", {})
        for label in ("忽略", "错位", "截断"):
            selection = select(f"{ALBUM}/{label}.wav")
            assert play(selection["path"])["ok"]
            failure = wait_for(lambda: api("/api/status"), lambda s: bool(s.get("error")) and not s["playing"])
            assert not failure["playing"] and ("网盘" in failure["error"] or "EOF" in failure["error"]), failure
            api("/api/stop", {})
        assert not dav.full_gets and not (data/"cloudcache").exists()
        assert all(name != "藏品/同名.wav" for name, *_ in dav.reads)
        wav_full_gets = len(dav.full_gets)
        cached = prepare_flac(api, dav, data / "cloudcache")
        return {"sourceBytes": SIZE, "atStartBytes": before, "seekSeconds": after["pos"],
                "seekWhilePaused": after["paused"], "resumedSeconds": resumed["pos"],
                "seekOffset": max(start for name, start, _, _ in dav.reads if name == TRACK),
                "fullFileGETs": wav_full_gets, "cacheFiles": 0,
                "flacPrepareMode": "cache", "flacFullFileGETs": len(dav.full_gets) - wav_full_gets,
                "flacCacheBytes": cached.stat().st_size, "flacCacheByteIdentical": True, "flacCachePartFiles": 0,
                "rangeErrorsRejected": 3}


def compare_decoders(exe, root, home):
    config = home/"samples.json"
    config.write_text(json.dumps({"driver": "Local", "data_dir": str(home/"sample-data"),
                                 "addition": {"root_folder_path": str(root), "video_thumb_pos": "20%"}}))
    env = {**os.environ, "RLPLAYER_CLOUDCORE_CONF": str(config),
           "RLPLAYER_CLOUDCORE_DLL": str(exe.with_name("rlcloud.dll"))}
    checked = 0
    for tag, bits in ((1, 8), (1, 16), (1, 24), (1, 32), (3, 32)):
        channels, frames = 3, 100003
        align = channels * (bits // 8)
        size = frames * align
        # The decoders compare raw words, including sign bits and distinct channel values.
        payload = (bytes(range(251)) * (size // 251 + 1))[:size]
        header = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + size + (size % 2), b"WAVE", b"fmt ", 16,
                             tag, channels, RATE, RATE * align, align, bits, b"data", size)
        name = f"samples-{tag}-{bits}.wav"
        (root/name).write_bytes(header + payload + bytes(size % 2))
        # All sample comparisons are offline; only the separate digital-silence fixture is played.
        result = subprocess.run([str(exe.with_name("test_cloud_wav_samples.exe")), name, name],
                                cwd=root, env=env, check=True, capture_output=True, timeout=15)
        checked += int(result.stdout)
    return checked


def main():
    exe = Path(sys.argv[1]).resolve()
    with short_test_directory("cloud-test-") as tmp:
        print(f"Fixture scratch: {tmp}", flush=True)
        home = Path(tmp)
        root = home/"本地"
        (root/ALBUM).mkdir(parents=True)
        (root/"藏品"/"同名.wav").write_bytes(b"other")
        (root/TRACK).write_bytes(bytes(range(251))*80)
        local_bytes = dll_checks(exe.with_name("rlcloud.dll"), root, home/"local-data")
        samples = compare_decoders(exe, root, home)
        password = secrets.token_urlsafe(18)
        with ThreadingHTTPServer(("127.0.0.1", 0), Dav) as dav:
            dav.auth = "Basic " + base64.b64encode(("tester:"+password).encode()).decode()
            dav.flac = (SOURCE / "tests/fixtures/waveform336.flac").read_bytes()
            dav.reads, dav.full_gets = [], []
            worker = threading.Thread(target=dav.serve_forever, daemon=True)
            worker.start()
            try:
                results = test_player(exe, dav, password, home)
                results.update(managed_settings(exe, dav, password, home, root))
                results.update(multiple_accounts(exe, dav, password, home, root))
            finally:
                dav.shutdown()
                worker.join()
        print(json.dumps({**results, "localComparedBytes": local_bytes, "sampleWordsCompared": samples}), flush=True)


if __name__ == "__main__":
    main()
