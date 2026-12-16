"""Cold and reused artwork through the production routes and an old cloud index."""
from collections import Counter
from contextlib import ExitStack, contextmanager
from io import BytesIO
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
import threading
import time
from urllib.parse import quote, urlencode, urlsplit

from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from PIL import Image
from test_cloud_artwork import artwork_dav, flac, http
from test_cloud_library_views import register, scan, select
from test_cloud_range_playback import backend, short_test_directory, wait_for
from test_track_cover_resolution import png


ALBUM_A = "The Doors/01 The Doors - The Doors (1967) [SACD]/The Doors - The Doors"
ALBUM_B = "The Doors/02 The Doors - L.A. Woman (1971) [SACD]/The Doors - L.A. Woman"
ALBUM_MISS = "The Doors/The Doors - Nowhere"
FILES = {
    ALBUM_A + "/01 - The Doors - Break On Through.flac": "first",
    ALBUM_A + "/02 - The Doors - Soul Kitchen.flac": "first",
    ALBUM_B + "/01 - The Doors - The Changeling.flac": "second",
    ALBUM_B + "/02 - The Doors - Love Her Madly.flac": "second",
    ALBUM_MISS + "/01 - The Doors - Missing Song.flac": "missing",
}


class PublicArt(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def send(self, kind, data):
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        try:
            self.end_headers()
            self.wfile.write(data)
        except (BrokenPipeError,ConnectionResetError):
            pass

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8")
        text = body.casefold()
        try:
            data = json.loads(body)
        except ValueError:
            self.send_error(400)
            return
        time.sleep(.34)
        if "req" in data:
            self.server.calls["portrait"] += 1
            port = self.server.server_port
            result = {"req":{"data":{"body":{"singer":{"list": [
                {"singerMID":"fixtureartist","singerName":"The Doors","singerPic":f"http://127.0.0.1:{port}/portrait.png"}
            ]}}}}}
        else:
            if any(query in text for query in ("l.a. woman", "changeling", "love her madly")):
                which = "second"
                tracks = [("The Changeling", "L.A. Woman", "FixtureSecond"), ("Love Her Madly", "L.A. Woman", "FixtureSecond")]
            elif any(query in text for query in ("missing song", "nowhere")):
                which, tracks = "missing", []
            else:
                which = "first"
                tracks = [("Break On Through","The Doors","FixtureFirst"), ("Soul Kitchen","The Doors","FixtureFirst")]
            self.server.calls[which] += 1
            rows=[{"title":song,"singer":[{"name":"The Doors"}],"album":{"name":album,"mid":mid},
                    "interval":222,"mid":"track_"+str(i)} for i,(song,album,mid) in enumerate(tracks)]
            result = {"req_1":{"data":{"body":{"song":{"list":rows}}}}}
        self.send("application/json", json.dumps(result).encode("utf-8"))

    def do_GET(self):
        path = urlsplit(self.path).path
        if "FixtureFirst" in path:
            key = "first"
        elif "FixtureSecond" in path:
            key = "second"
        elif path == "/portrait.png":
            key = "portrait"
        else:
            self.send_error(404)
            return
        self.server.calls[key+"Image"] += 1
        self.send("image/png", self.server.images[key])


@contextmanager
def service():
    with ThreadingHTTPServer(("127.0.0.1", 0), PublicArt) as server:
        server.images = {"first":png(11,512),"second":png(12),"portrait":png(13)}
        server.calls = Counter()
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            yield server
        finally:
            server.shutdown()
            worker.join()


def settings(home, on):
    (home / "rlplayer-settings.conf").write_text(
        f"backend=null\nmetaon={int(on)}\nmetallm=0\nanlmaster=0\ngpuvendor=off\n" +
        "".join("metasrc_"+s+"=0\n" for s in ("netease","dizzylab","itunes","discogs","musicbrainz","lrclib","bgm","anilist","apple")),
        encoding="ascii")


def run(exe, legacy=False):
    with ExitStack() as stack:
        home = Path(stack.enter_context(short_test_directory("cloud-online-")))
        public = stack.enter_context(service())
        dav = stack.enter_context(artwork_dav())
        old = dav[0]
        old.files = {path:flac() for path in FILES}
        old.sizes = {k:len(v) for k,v in old.files.items()}
        old.folders = {"": ["The Doors"]}
        for f in old.files:
            parts = f.split("/")
            for i in range(1,len(parts)):
                folder, child = "/".join(parts[:i]), "/".join(parts[:i+1])
                if child not in old.folders.setdefault(folder, []):
                    old.folders[folder].append(child)
        for f in ("rtaweb.exe","rlcloud.dll"):
            shutil.copyfile(exe.with_name(f), home/f)
        settings(home, False)
        (home/"rlplayer-playlist.txt").touch()
        mirror = f"http://127.0.0.1:{public.server_port}"
        env = {**os.environ,"RLPLAYER_CLOUDCORE_DLL":str(home/"rlcloud.dll"),"RLPLAYER_LIBRARY_DIR":str(home),
               "RLPLAYER_UPDATE_DIR":str(home/"update"),"RTA_NO_DEVICE":"1","RTA_NET_TESTS":"0","RLPLAYER_GPU":"off",
               "RLPLAYER_COVER_HOST_QQ":mirror,"RLPLAYER_COVER_IMG_QQ":mirror,"RLPLAYER_ARTISTIMG_HOST_QQ":mirror}
        with backend(home,env) as api:
            account = register(api,dav,"Old cloud profile")
            select(api,account,"/The Doors","directory")
            assert scan(api,account)==5
        saved = (home/"data/cloud-library.json").read_bytes()
        settings(home,True)
        avatar_cache=home/"artistimg"
        avatar_cache.mkdir(exist_ok=True)
        def legacy_miss(name):
            acc=1469598103934665603
            for byte in name.encode("utf-8"):
                acc=((acc^byte)*1099511628211)&0xffffffffffffffff
            (avatar_cache/f"{acc:016x}.none").write_text(
                f"ts={int(time.time())}\nsrc=qq kind=miss reason=old guess\n",encoding="ascii")
        legacy_miss("The Doors")
        artist_form={"names":"01 The Doors - The Doors (1967) [SACD]\n02 The Doors - L.A. Woman (1971) [SACD]"}
        with backend(home,env) as api:
            rows = wait_for(lambda: api("/api/lib/search?source=cloud")["tracks"],lambda r:len(r)==5)
            albums = api("/api/lib/albums?source=cloud")["albums"]
            keys = {row["name"]:row["k"] for row in albums}
            by_kind={FILES[row["path"].split("/",3)[-1]]:row["path"] for row in rows}
            if legacy:
                started=time.perf_counter()
                meta=api("/api/cover/observe?"+urlencode({"file":by_kind["first"]}))
                assert not meta["hasCover"] and not meta["pending"] and not public.calls
                print(f"BASELINE red: old cloud song neither resolved nor queued, {(time.perf_counter()-started)*1000:.0f} ms")
                return
            portrait=wait_for(lambda:api("/api/artist/images/observe",artist_form)["items"],
                              lambda rows:all(row["state"]=="ready" for row in rows),limit=10)
            assert public.calls["portrait"]==1,portrait
            assert all(http(api.port,item["url"])[2]==public.images["portrait"] for item in portrait)
            first, second, missing=[keys[leaf.rsplit("/",1)[-1]] for leaf in (ALBUM_A,ALBUM_B,ALBUM_MISS)]
            route="/api/lib/cover/observe"
            form={"k":"\n".join((first,second,missing))}
            def observe():
                return {row["key"]:row for row in api(route,form)["items"]}
            started=time.perf_counter()
            cold=observe()
            cold_ms=round(1000*(time.perf_counter()-started))
            assert cold_ms<280 and set(cold)=={first,second,missing}
            assert all(x["state"]=="pending" for x in cold.values()),cold
            result=wait_for(observe,lambda rows: all(v["state"]!="pending" for v in rows.values()),limit=20)
            assert result[missing]["state"]=="missing",result
            for key,kind in ((first,"first"),(second,"second")):
                row=result[key]
                assert row["state"]=="ready",result
                status,mime,image=http(api.port,row["url"])
                if kind=="first":
                    assert status==200 and mime=="image/jpeg" and len(image)<len(public.images[kind])/2,(status,mime,len(image))
                    assert Image.open(BytesIO(image)).size==(384,384)
                else:
                    assert (status,mime,image)==(200,"image/png",public.images[kind]),(status,mime,len(image))
                assert http(api.port,"/api/lib/cover",k=key)[2]==public.images[kind]
                meta=api("/api/cover/observe?"+urlencode({"file":by_kind[kind]}))
                assert meta["hasCover"] and http(api.port,meta["coverUrl"])[2]==public.images[kind]
            assert all(row["artistDisplay"]=="The Doors" for row in api("/api/lib/albums?source=cloud")["albums"])
            before = public.calls.copy()
            started=time.perf_counter()
            for _ in range(5):
                assert observe()[missing]["state"]=="missing"
            warm_ms=round(1000*(time.perf_counter()-started)/5)
            assert warm_ms<160 and public.calls==before,public.calls
        assert (home/"data/cloud-library.json").read_bytes()==saved
        settings(home,False)
        before=public.calls.copy()
        with backend(home,env) as api:
            wait_for(lambda:api("/api/lib/search?source=cloud")["tracks"],lambda r:len(r)==5)
            assert api(route,form)["items"][0]["state"]=="ready"
            assert http(api.port,"/api/lib/cover",k=first)[2]==public.images["first"]
            assert api("/api/artist/images/observe",{"names":"Definitely not cached"})["items"][0]["state"]=="missing"
        assert public.calls==before
        print(f"PASS previous cloud index, two distinct provider images, preserved no-match, "
              f"one artist request, disabled network, cold={cold_ms}ms warm={warm_ms}ms, calls={dict(before)}, "
              + " ".join(hashlib.sha256(public.images[x]).hexdigest()[:12] for x in ("first","second","portrait")))


if __name__ == "__main__":
    run(Path(sys.argv[1]).resolve(), "--legacy" in sys.argv[2:])
