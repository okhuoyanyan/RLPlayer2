"""Paired playlist CRUD and PC-origin media: private loopback and silent fixtures."""
from base64 import b64decode
import hashlib
import http.client
import json
import os
import random
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from urllib.parse import urlencode
import wave
import zlib

from test_mobile_remote import port

ARTIST = "Fixture Artist"
TITLE = "Paired Fixture One"
LYRIC = "[00:01.00]First fixture line\n[00:03.00]Second fixture line\n"
BIO = "Fixture Artist is the fictional performer for this isolated playback test."
JPEG = b64decode("/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgyPC4zNDL/2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjL/wAARCAAIAAgDASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDzmiiisjxz/9k=")

def fnv(text):
    h = 1469598103934665603
    for b in text.encode("utf8"):
        h = ((h ^ b) * 1099511628211) & ((1<<64)-1)
    return f"{h:016x}"

def chunk(tag, data):
    return tag + struct.pack("<I", len(data)) + data + (b"\0" if len(data) % 2 else b"")

def png(width, height, random_bytes=0):
    def pack(kind, data):
        payload = kind + data
        return struct.pack(">I",len(data)) + payload + struct.pack(">I",zlib.crc32(payload))
    color_bytes=width*height*3
    noise=random.Random(352).randbytes(random_bytes)
    pixels=noise+bytes(color_bytes-len(noise))
    scanlines=b"".join(b"\0"+pixels[start:start+width*3] for start in range(0,color_bytes,width*3))
    return b"\x89PNG\r\n\x1a\n"+pack(b"IHDR",struct.pack(">IIBBBBB",width,height,8,2,0,0,0))+           pack(b"IDAT",zlib.compress(scanlines,1))+pack(b"IEND",b"")

def jpeg_size(data):
    assert data.startswith(b"\xff\xd8")
    start=2
    while start+4<len(data):
        assert data[start]==255
        m=data[start+1]
        length=int.from_bytes(data[start+2:start+4],"big")
        if m in (0xc0,0xc1,0xc2):
            h,w=struct.unpack_from(">HH",data,start+5)
            return w,h
        start+=2+length
    raise AssertionError("JPEG contains no supported dimensions")

def prepare(executable, root):
    root.mkdir(parents=True,exist_ok=False)
    shutil.copyfile(executable,root/"rtaweb.exe")
    for helper in ("ffprobe.exe","ffmpeg.exe"):
        available = executable.parent/helper
        if available.is_file(): shutil.copyfile(available,root/helper)
    music=root/"music"
    music.mkdir()
    (music/"cover.png").write_bytes(png(3000,2437,8_410_000))
    for count, title in enumerate((TITLE, "Paired Fixture Two"),1):
        path=music/f"{count}.wav"
        with wave.open(str(path),"wb") as wav:
            wav.setparams((2,2,44100,0,"NONE",""))
            wav.writeframes(bytes(44100*2*2*20))
        tags=chunk(b"LIST",b"INFO"+chunk(b"INAM",title.encode()+b"\0")+
                   chunk(b"IART",ARTIST.encode()+b"\0"))
        content=path.read_bytes()+tags
        path.write_bytes(content[:4]+struct.pack("<I",len(content)-8)+content[8:])
    (music/"1.lrc").write_text(LYRIC,encoding="utf8")
    shutil.copyfile(music/"2.wav",music/"Cue Image.wav")
    (music/"Cue Image.cue").write_text(
        'TITLE "Cue Album"\nPERFORMER "Fixture Artist"\nFILE "Cue Image.wav" WAVE\n'
        '  TRACK 01 AUDIO\n    TITLE "Fixture Intro"\n    INDEX 01 00:00:00\n'
        '  TRACK 02 AUDIO\n    TITLE "Fixture Cue"\n    INDEX 01 00:02:00\n',encoding="utf8")
    (root/"rlplayer-settings.conf").write_text(
        "backend=null\nrate=src\nvolume=-120\nmetaon=0\nmetallm=0\nanlmaster=0\n",encoding="utf8")
    image=root/"artistimg"/(fnv(ARTIST)+".jpg")
    image.parent.mkdir()
    image.write_bytes(JPEG)
    key=fnv("person\x1f"+ARTIST.lower())
    knowledge=root/"rlplayer-meta"/"entities"/key/"knowledge.json"
    knowledge.parent.mkdir(parents=True)
    (knowledge).write_text(json.dumps({"entity_id":key,"subject":ARTIST,"materials":[{
        "source":"test-fixture","kind":"biography","subject":ARTIST,"title":ARTIST,
        "text":BIO,"url":"https://example.invalid/fixture-artist","lang":"zh",
        "fetched_at":1700000000,"expires_at":4102444800,"authority":100}]}),encoding="utf8")
    return music

def check(exe):
    # The safe runner nests TEMP beneath a UUID and test name. Keep the owned
    # instance basename short so the legacy Windows cover cache can atomically
    # create its generated hash-and-GUID temporary names.
    root=Path(tempfile.mkdtemp(prefix="r"))/"i"
    music=prepare(exe,root)
    desktop=port()
    mobile=port()
    assert desktop != mobile and 8899 not in (desktop,mobile)
    api="/api/mobile/v1"
    token=""

    def send(p,path,form=None,status=200,bearer=False,binary=False):
        conn=http.client.HTTPConnection("127.0.0.1",p,timeout=5)
        headers={}
        if bearer: headers["Authorization"]="Bearer "+token
        body = form
        if form is not None:
            headers["Content-Type"] = "image/png" if isinstance(form,bytes) else "application/x-www-form-urlencoded"
            if not isinstance(form,bytes): body = urlencode(form)
        try:
            conn.request("GET" if form is None else "POST",path,body,headers)
            reply=conn.getresponse()
            body=reply.read()
            assert reply.status==status,(path,reply.status,status,body[:250])
            return (reply.getheader("Content-Type"),body) if binary else json.loads(body)
        finally: conn.close()

    def get(path,form=None,status=200,binary=False):
        return send(mobile,api+path,form,status,True,binary)

    def wait(condition):
        until=time.monotonic()+9
        while time.monotonic()<until:
            try:
                result=condition()
                if result: return result
            except OSError: pass
            time.sleep(.10)
        raise AssertionError("Timed out waiting for private server")

    with (root/"console.log").open("wb") as log:
        command=[str(root/"rtaweb.exe"),"--port",str(desktop)]
        env=dict(os.environ,RTA_NO_DEVICE="1",RTA_NET_TESTS="0",RLPLAYER_GPU="off")
        child=subprocess.Popen(command,cwd=root,stdout=log,stderr=subprocess.STDOUT,
                               creationflags=subprocess.CREATE_NO_WINDOW,env=env)
        try:
            wait(lambda:send(desktop,"/api/status"))
            assert send(desktop,"/api/lib/roots",{"add":str(music)})["ok"]
            assert send(desktop,"/api/lib/scan",{})["ok"]
            assert send(desktop,"/api/mobile-admin",{"action":"enable","address":"127.0.0.1","port":mobile})["enabled"]
            code=send(desktop,"/api/mobile-admin",{"action":"code"})["code"]
            token=send(mobile,api+"/pair",{"code":code,"name":"Library QA"})["token"]
            send(mobile,api+"/playlists",status=401)
            tracks=wait(lambda:get("/library")["items"])
            by_title={row["title"]:row for row in tracks}
            first=by_title[TITLE]["id"]
            second=by_title["Paired Fixture Two"]["id"]
            assert by_title[TITLE]["artist"]==ARTIST,by_title[TITLE]
            lyric=get("/lyrics?id="+first)
            assert lyric["text"]==LYRIC and lyric["timed"] and lyric["source"]=="sidecar",lyric
            assert get("/artist?id="+first)["description"]==BIO
            assert get("/artist/image?id="+first,binary=True)==("image/jpeg",JPEG)
            avatar_file=root/"artistimg"/(fnv(ARTIST)+".jpg")
            tiny_png=png(2,2)
            avatar_file.write_bytes(tiny_png)
            assert get("/artist/image?id="+first,binary=True)==("image/png",tiny_png)
            large_png=(music/"cover.png").read_bytes()
            assert 8*1024*1024 < len(large_png) < 12*1024*1024
            avatar_file.write_bytes(large_png)
            assert get("/artist?id="+first)["hasImage"]
            mime,display=get("/artist/image?id="+first,binary=True)
            assert mime=="image/jpeg" and jpeg_size(display)==(1024,831) and len(display)<2*1024*1024
            assert get("/artist/image?id="+first,binary=True)==(mime,display)
            assert avatar_file.read_bytes()==large_png
            cover_query=urlencode({"file":str(music/"1.wav")})
            write_cover=send(desktop,"/api/cover/set?"+cover_query,large_png)
            assert write_cover["ok"],write_cover
            cover_mime,cover=get("/cover?id="+first,binary=True)
            assert cover_mime=="image/jpeg" and jpeg_size(cover)==(1024,831)
            assert send(desktop,"/api/cover?"+cover_query,binary=True)==("image/png",large_png)
            send(mobile,api+"/artist/image?id="+first,status=401)
            get("/lyrics?file="+str(music/"1.lrc").replace(" ","%20"),status=404)
            initial_queue=get("/queue")
            revision=get("/playlists")["revision"]
            assert send(desktop,"/api/sq/create",{"name":"Desktop Fixture"})["ok"]
            get("/playlists",{"action":"create","name":"Android Fixture","ifRevision":revision},status=409)
            desktop_row=get("/playlists")["playlists"][0]
            assert desktop_row["name"]=="Desktop Fixture"
            assert send(desktop,"/api/sq/delete",{"name":"Desktop Fixture"})["ok"]
            revision=get("/playlists")["revision"]
            created=get("/playlists",{"action":"create","name":"Android Fixture","ifRevision":revision})
            choice,revision=created["playlist"]["id"],created["revision"]
            get("/playlists",{"action":"create","name":"Android Fixture","id":choice,"ifRevision":revision},status=400)
            get("/playlists",{"action":"create","name":"Android Fixture","ifRevision":revision},status=409)
            first_add=get("/playlists",{"action":"append","trackId":first,"id":choice,"ifRevision":revision})
            get("/playlists",{"action":"append","trackId":second,"id":choice,"ifRevision":revision},status=409)
            assert send(desktop,"/api/sq/info?name=Android%20Fixture")["items"][0]["file"].endswith("1.wav")
            second_add=get("/playlists",{"action":"append","trackId":second,"id":choice,"ifRevision":first_add["revision"]})
            moved=get("/playlists",{"action":"move","id":choice,"from":1,"to":0,"ifRevision":second_add["revision"]})
            assert get("/playlists?id="+choice+"&offset=1&limit=1")["tracks"][0]["id"]==first
            get("/playlists",{"action":"append","trackId":str(music/"1.wav"),"id":choice,
                              "ifRevision":moved["revision"]},status=404)
            renamed=get("/playlists",{"action":"rename","id":choice,"name":"Renamed Fixture","ifRevision":moved["revision"]})
            identifier=renamed["playlist"]["id"]
            cue=by_title["Fixture Cue"]
            assert cue["cueStart"]==2 and cue["duration"]==18 and cue["id"] not in (first,second)
            assert cue["libraryAudio"] is False
            get("/source?id="+cue["id"],status=409)
            with_cue=get("/playlists",{"action":"append","id":identifier,"trackId":cue["id"],
                                       "ifRevision":renamed["revision"]})
            persisted_cue=get("/playlists?id="+identifier+"&offset=2&limit=1")["tracks"][0]
            assert persisted_cue["id"]==cue["id"] and persisted_cue["cueStart"]==2
            renamed=get("/playlists",{"action":"remove","id":identifier,"from":2,"ifRevision":with_cue["revision"]})
            saved=(root/"rlplayer-savedqueues.conf").read_text(encoding="utf8")
            assert "name=Renamed Fixture" in saved and saved.index("2.wav") < saved.index("1.wav")
            assert get("/queue")==initial_queue
            assert get("/playlists",{"action":"play","id":identifier,"from":1,"ifRevision":renamed["revision"]})["ok"]
            played=wait(lambda:(lambda s:s if s["id"]==first and s["playing"] and s["pos"]>0.2 else None)(get("/status")))
            assert played["id"]==first and [row["id"] for row in get("/queue")["items"]]==[second,first]
            remove=get("/playlists",{"action":"remove","id":identifier,"from":0,"ifRevision":renamed["revision"]})
            assert remove["playlist"]["count"]==1
            assert get("/playlists",{"action":"delete","id":identifier,"ifRevision":remove["revision"]})["ok"]
            assert get("/playlists")["total"]==0
            print("PC_MOBILE_LIBRARY_PASS: authenticated local LRC and large cached portrait/cover with true MIME, CRUD, stale revision, no arbitrary paths, explicit queue playback")
        finally:
            try: send(desktop,"/api/quit",{})
            except OSError: pass
            child.wait(timeout=8)

if __name__=="__main__":
    if len(sys.argv)==4 and sys.argv[1]=="--prepare":
        fixture=Path(sys.argv[3]).resolve()
        print(prepare(Path(sys.argv[2]).resolve(),fixture))
    else:
        check(Path(sys.argv[1]).resolve())
