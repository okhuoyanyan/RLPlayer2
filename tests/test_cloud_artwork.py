"""Verify an already-indexed, authenticated cloud library over real HTTP."""
import base64
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import secrets
import shutil
import struct
import sys
import threading
from urllib.error import HTTPError
from urllib.parse import quote, unquote, urlencode, urlsplit
from urllib.request import urlopen
from xml.etree import ElementTree as ET
from zlib import compress, crc32

from test_cloud_library_views import register, scan, select
from test_cloud_range_playback import Dav, ThreadingHTTPServer, backend, short_test_directory, wait_for


SIDECAR = "侧车 & 封面"
EMBEDDED = "逐首嵌图"
SIDE_TRACK = SIDECAR + "/没有内嵌.dff"
PICTURE_A = EMBEDDED + "/第一首.flac"
PICTURE_B = EMBEDDED + "/第二首.flac"
MISSING = EMBEDDED + "/实际无图.flac"
PLACEHOLDER = EMBEDDED + "/占位.flac"


def png(pixel, side=30):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", crc32(kind + data))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", side, side, 8, 2, 0, 0, 0)) + chunk(
        b"tEXt", b"description\0" + b"fixture" * 30) + chunk(
        b"IDAT", compress((b"\0" + bytes(pixel) * side) * side)) + chunk(b"IEND", b"")


def flac(picture=None):
    metadata = b"\x80\0\0\x22" + bytes(34)
    if picture:
        mime = b"image/png"
        p = struct.pack(">II", 3, len(mime)) + mime + struct.pack(">IIIIII", 0, 30, 30, 24, 0, len(picture)) + picture
        metadata = b"\0\0\0\x22" + bytes(34) + b"\x86" + len(p).to_bytes(3, "big") + p
    return b"fLaC" + metadata


class ArtworkDav(Dav):
    def do_PROPFIND(self):
        self.rfile.read(int(self.headers.get("Content-Length", 0)))
        if not self.authorized():
            return
        name = unquote(urlsplit(self.path).path).strip("/")
        folders, files = self.server.folders, self.server.files
        if name not in folders and name not in files:
            self.send_error(404)
            return
        self.server.listings.append((name, self.headers.get("Depth")))
        names = [name]
        if self.headers.get("Depth") == "1":
            names += folders.get(name, [])
        doc = ET.Element("{DAV:}multistatus")
        for item in names:
            response = ET.SubElement(doc, "{DAV:}response")
            ET.SubElement(response, "{DAV:}href").text = "/" + quote(item) + ("/" if item in folders and item else "")
            propstat = ET.SubElement(response, "{DAV:}propstat")
            prop = ET.SubElement(propstat, "{DAV:}prop")
            ET.SubElement(prop, "{DAV:}displayname").text = item.rsplit("/", 1)[-1]
            resource = ET.SubElement(prop, "{DAV:}resourcetype")
            if item in folders:
                ET.SubElement(resource, "{DAV:}collection")
            else:
                ET.SubElement(prop, "{DAV:}getcontentlength").text = str(self.server.sizes[item])
            ET.SubElement(propstat, "{DAV:}status").text = "HTTP/1.1 200 OK"
        data = ET.tostring(doc, encoding="utf-8")
        self.send_response(207)
        self.send_header("Content-Type", "application/xml")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if not self.authorized():
            return
        name = unquote(urlsplit(self.path).path).strip("/")
        if name not in self.server.files:
            self.send_error(404)
            return
        requested = self.headers.get("Range", "")
        if not requested.startswith("bytes="):
            self.server.full_gets.append(name)
            self.send_error(400)
            return
        start, end = map(int, requested[6:].split("-"))
        size = self.server.sizes[name]
        if end >= size or end < start:
            self.send_error(416)
            return
        data = self.server.files[name][start:end+1].ljust(end-start+1, b"\0")
        self.server.reads.append((name, start, end))
        self.send_response(206)
        self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("ETag", '"cloud-artwork-fixture"')
        self.end_headers()
        self.wfile.write(data)


@contextmanager
def artwork_dav(side_pixel=(34, 159, 210)):
    password = secrets.token_urlsafe(18)
    with ThreadingHTTPServer(("127.0.0.1", 0), ArtworkDav) as server:
        server.auth = "Basic " + base64.b64encode(f"tester:{password}".encode()).decode()
        server.pictures = {
            SIDE_TRACK: png(side_pixel), PICTURE_A: png((179, 27, 52)), PICTURE_B: png((18, 190, 92))
        }
        audio_size = 600_000_000
        dff = b"FRM8" + struct.pack(">Q", audio_size-12) + b"DSD DSD " + struct.pack(">Q", audio_size-28)
        server.files = {
            SIDE_TRACK: dff, SIDECAR + "/COVER.jpg": b"\xff\xd8\xff" + bytes(200),
            SIDECAR + "/Folder.PNG": server.pictures[SIDE_TRACK],
            PICTURE_A: flac(server.pictures[PICTURE_A]), PICTURE_B: flac(server.pictures[PICTURE_B]),
            MISSING: flac(), PLACEHOLDER: flac(png((1, 2, 3), 1)),
        }
        server.sizes = {name: len(data) for name, data in server.files.items()}
        server.sizes[SIDE_TRACK] = audio_size
        server.folders = {"": [SIDECAR, EMBEDDED]}
        server.folders.update({d: [name for name in server.files if name.rsplit("/", 1)[0] == d]
                               for d in (SIDECAR, EMBEDDED)})
        server.reads, server.full_gets, server.listings = [], [], []
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            yield server, password
        finally:
            server.shutdown()
            worker.join()


def http(port, route, **params):
    url = f"http://127.0.0.1:{port}" + route + ("?" + urlencode(params) if params else "")
    try:
        response = urlopen(url, timeout=20)
    except HTTPError as error:
        response = error
    with response:
        return response.status, response.headers.get_content_type(), response.read()


def main(exe, dll):
    with short_test_directory("cloud-art-") as temp, artwork_dav() as primary, artwork_dav((248, 192, 33)) as second:
        private = Path(temp)
        shutil.copy2(exe, private / "rtaweb.exe")
        shutil.copy2(dll, private / "rlcloud.dll")
        (private / "rlplayer-settings.conf").write_text("backend=null\nmetaon=0\nanlmaster=0\n")
        (private / "rlplayer-playlist.txt").touch()
        env = {**os.environ, "RLPLAYER_CLOUDCORE_DLL": str(private / "rlcloud.dll"), "RTA_NO_DEVICE": "1",
               "RTA_NET_TESTS": "0", "RLPLAYER_GPU": "off", "RLPLAYER_LIBRARY_DIR": str(private),
               "RLPLAYER_UPDATE_DIR": str(private / "update")}
        env.pop("RLPLAYER_CLOUDCORE_CONF", None)
        ids = []
        with backend(private, env) as api:
            for fixture in (primary, second):
                account = register(api, fixture, "Artwork fixture")
                ids.append(account)
                for folder in (SIDECAR, EMBEDDED) if fixture is primary else (SIDECAR,):
                    select(api, account, "/" + folder, "directory")
                assert scan(api, account) == (5 if fixture is primary else 1)
        assert not primary[0].reads and not second[0].reads, "Cover discovery must be lazy"
        saved = (private / "data" / "cloud-library.json").read_bytes()
        with backend(private, env) as api:
            rows = wait_for(lambda: api("/api/lib/search?source=cloud")["tracks"], lambda rows: len(rows) == 6)
            art_albums = api("/api/lib/albums?source=cloud")["albums"]
            assert len(art_albums) == 3 and all(a.get("cvPending") for a in art_albums), art_albums
            assert not primary[0].reads and not second[0].reads, "Listing albums must not start artwork I/O"
            paths = {(row["path"].split("/", 3)[2], row["path"].split("/", 3)[3]): row["path"] for row in rows}
            accounts = json.loads(saved)["accounts"]
            sources = {item["id"]: item["sourceId"] for item in accounts}
            first_id, second_id = (sources[i] for i in ids)
            cold_uri = paths[first_id, SIDE_TRACK]
            cold = api("/api/meta?" + urlencode({"file": cold_uri, "art": "cache"}))
            assert cold["ok"] and not cold["hasCover"] and not primary[0].reads
            observed = wait_for(lambda: api("/api/cover/observe?" + urlencode({"file": cold_uri})),
                                lambda art: art.get("hasCover"))
            assert observed["ok"] and observed["hasCover"], "Independent observer must resolve a cold cover"
            redacted = []
            for source, name, fixture in ((first_id, SIDE_TRACK, primary), (first_id, PICTURE_A, primary),
                                          (first_id, PICTURE_B, primary), (second_id, SIDE_TRACK, second)):
                uri = paths[source, name]
                code, mime, image = http(api.port, "/api/cover", file=uri)
                expected = fixture[0].pictures[name]
                assert (code, mime, image) == (200, "image/png", expected), (
                    name, code, mime, len(image), fixture[0].reads, fixture[0].listings, fixture[0].full_gets)
                meta = api("/api/meta?" + urlencode({"file": uri}))
                assert meta["hasCover"] and meta["coverSource"] == ("dir" if name == SIDE_TRACK else "embed"), meta
                assert http(api.port, meta["coverUrl"])[2] == expected
                assert hashlib.sha256(image).hexdigest() in meta["coverUrl"]
                redacted.append(hashlib.sha256(image).hexdigest()[:12])
            assert len(set(redacted)) == 4, "Two mounts / embedded tracks must keep distinct image fingerprints"
            for name in (MISSING, PLACEHOLDER):
                uri = paths[first_id, name]
                assert http(api.port, "/api/cover", file=uri)[::2] == (404, b""), name
                assert not api("/api/meta?" + urlencode({"file": uri}))["hasCover"]
            for album in art_albums:
                code, mime, data = http(api.port, album["cvUrl"])
                assert code == 200 and mime == "image/png" and data in (
                    list(primary[0].pictures.values()) + list(second[0].pictures.values()))
            reads = len(primary[0].reads) + len(second[0].reads)
            for source, name in ((first_id, SIDE_TRACK), (first_id, PICTURE_A), (first_id, PICTURE_B)):
                assert http(api.port, "/api/cover", file=paths[source, name])[0] == 200
            assert reads == len(primary[0].reads) + len(second[0].reads), "Cache missed an unchanged image"
            # Credentials and paths belong to the index/fixture, not the image result.
            before = len(primary[0].reads) + len(second[0].reads)
            assert http(api.port, "/api/cover", file=paths[first_id, SIDE_TRACK] + ".fake")[0] == 404
            assert before == len(primary[0].reads) + len(second[0].reads)
            assert not primary[0].full_gets and not second[0].full_gets
            assert all(end < 32768 for fixture in (primary, second) for name, start, end in fixture[0].reads)
        assert (private / "data" / "cloud-library.json").read_bytes() == saved
        print(f"PASS old index, four distinct real images, two no-image controls, three album covers, "
              f"unchanged index, {reads} bounded range reads, zero full downloads; SHA: {' '.join(redacted)}")


if __name__ == "__main__":
    exe = Path(sys.argv[1]).resolve()
    main(exe, Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else exe.with_name("rlcloud.dll"))
