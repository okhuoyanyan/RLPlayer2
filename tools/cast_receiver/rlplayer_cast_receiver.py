"""Opt-in LAN MediaRenderer that hands completed audio files to desktop RLPlayer."""

import argparse
import hashlib
import ipaddress
import json
import os
import re
import socket
import subprocess
import sys
import threading
import time
import uuid
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from http.client import HTTPConnection, HTTPException
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlencode, urlsplit
from xml.sax.saxutils import escape


DEVICE = "urn:schemas-upnp-org:device:MediaRenderer:1"
SERVICE = "urn:schemas-upnp-org:service:AVTransport:1"
CONNECTION = "urn:schemas-upnp-org:service:ConnectionManager:1"
MIME_SUFFIXES = {"audio/wav": ".wav", "audio/x-wav": ".wav", "audio/vnd.wave": ".wav",
                 "audio/flac": ".flac", "audio/x-flac": ".flac", "audio/x-dsf": ".dsf", "audio/dsf": ".dsf",
                 "audio/mpeg": ".mp3", "audio/mp3": ".mp3", "audio/x-mp3": ".mp3", "audio/x-mpeg": ".mp3",
                 "audio/aac": ".aac", "audio/aac-adts": ".aac", "audio/x-aac": ".aac", "audio/vnd.dlna.adts": ".aac",
                 "audio/mp4": ".m4a", "audio/x-m4a": ".m4a", "audio/m4a": ".m4a", "audio/x-mp4": ".m4a"}
SINK = ",".join("http-get:*:" + mime + ":*" for mime in MIME_SUFFIXES)
CONNECTION_ACTIONS = {"GetProtocolInfo": (("Source", "out", "SourceProtocolInfo"),
                                           ("Sink", "out", "SinkProtocolInfo"))}
SOAP = "http://schemas.xmlsoap.org/soap/envelope/"
GROUP = "239.255.255.250"
ACTIONS = {
    "SetAVTransportURI": (("InstanceID", "in", "A_ARG_TYPE_InstanceID"),
                          ("CurrentURI", "in", "AVTransportURI"),
                          ("CurrentURIMetaData", "in", "AVTransportURIMetaData")),
    "Play": (("InstanceID", "in", "A_ARG_TYPE_InstanceID"), ("Speed", "in", "TransportPlaySpeed")),
    "Stop": (("InstanceID", "in", "A_ARG_TYPE_InstanceID"),),
    "GetTransportInfo": (("InstanceID", "in", "A_ARG_TYPE_InstanceID"),
                         ("CurrentTransportState", "out", "TransportState"),
                         ("CurrentTransportStatus", "out", "TransportStatus"),
                         ("CurrentSpeed", "out", "TransportPlaySpeed")),
}
PRIVATE = tuple(ipaddress.IPv4Network(cidr) for cidr in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16"))
MIB = 1024 * 1024
PLAYBACK_KEYS = (
    "rate", "rateFamilyPolicy", "filter", "filterNx", "shaper", "gpuvendor", "loudness",
    "cleanup", "cleanup_auto", "cleanup_strength", "cleanup_noise_db",
    "crossfeed", "crossfeed_freq", "crossfeed_level", "dacbits",
    "rgmode", "rgclip", "isp", "twostage", "buffer", "modorder", "modfamily",
    "oobgain", "ahmbits", "device", "bits", "taps", "atten", "transition",
    "phase", "modcut", "moddith", "eq", "ir", "irgpu", "roomcorrauto", "ramp",
    "channels", "trim", "sdmfilt", "sdmfiltnx", "directsdm", "dsdkind", "dsdconv", "dsd2stage",
)
PLAYBACK_BOOL_KEYS = {
    "loudness", "cleanup", "cleanup_auto", "crossfeed", "rgclip", "isp",
    "irgpu", "roomcorrauto", "directsdm", "dsd2stage",
}


def info(message):
    print(message, flush=True)


class Fault(Exception):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code


def pc_connection(port, path, params=None):
    connection = HTTPConnection("127.0.0.1", port, timeout=2)
    try:
        method = "GET" if params is None else "POST"
        headers = {"Accept": "application/json", "Connection": "close"}
        body = None
        if params is not None:
            headers["Content-Type"] = "application/x-www-form-urlencoded"
            body = urlencode(params).encode("ascii")
        connection.request(method, path, body, headers)
        reply = connection.getresponse()
        payload = reply.read(MIB + 1)
        if len(payload) > MIB:
            raise OSError("RLPlayer 返回的状态超出大小限制")
        result = json.loads(payload)
        if not isinstance(result, dict):
            raise OSError("本机端口未返回 RLPlayer 状态对象")
        if reply.status != 200 or result.get("ok") is not True:
            raise OSError("RLPlayer 返回失败：" + str(result.get("error", reply.status))[:240])
        return result
    finally:
        connection.close()


def audio_suffix(head, length):
    if len(head) >= 12 and head[:4] == b"fLaC":
        return ".flac"
    if len(head) >= 12 and head[:4] in (b"RIFF", b"RF64", b"RIFX") and head[8:12] == b"WAVE":
        return ".wav"
    if (len(head) >= 92 and head[:4] == b"DSD " and int.from_bytes(head[4:12], "little") == 28
            and int.from_bytes(head[12:20], "little") == length and head[28:32] == b"fmt "
            and head[80:84] == b"data"):
        rate = int.from_bytes(head[56:60], "little")
        if rate in {base * level for base in (44100, 48000) for level in (64, 128, 256, 512, 1024)}:
            return ".dsf"
    if len(head) >= 12 and head[4:8] == b"ftyp":
        return ".m4a"
    if len(head) >= 10 and head[:3] == b"ID3":
        return None
    if len(head) >= 7 and head[0] == 0xff and head[1] & 0xe0 == 0xe0:
        return ".aac" if head[1] & 0xf6 == 0xf0 else ".mp3"
    raise OSError("文件内容未识别为 WAV、FLAC、DSF、MP3、ADTS AAC 或音频 M4A")


COMPRESSED = {".mp3": ("mp3", {"mp3"}), ".aac": ("aac", {"aac"}), ".m4a": ("mov", {"aac", "alac"})}


def probe_compressed(path, hint, declared, executable):
    if executable is None:
        raise OSError("MP3、AAC 或 M4A 需要同目录或电脑版目录中的 ffprobe.exe")
    executable = Path(executable)
    if not executable.is_absolute() or not executable.is_file():
        raise OSError("找不到本机媒体格式检查器")
    if hint in COMPRESSED:
        allowed = {hint}
    else:  # ID3v2 can prefix either MP3 or raw ADTS.
        allowed = {".mp3", ".aac"}
    if declared:
        allowed &= set(declared)
    if not allowed:
        raise OSError("音频内容与声明的 MIME 类型不符")
    formats = ",".join(COMPRESSED[s][0] for s in sorted(allowed))
    command = [str(executable), "-v", "error", "-protocol_whitelist", "file", "-max_streams", "8",
               "-format_whitelist", formats]
    if ".m4a" in allowed:
        command += ["-enable_drefs", "0"]

    def run(arguments, timeout):
        try:
            result = subprocess.run([*command, *arguments, "-of", "json", "-i", str(path.resolve())],
                                    capture_output=True, timeout=timeout,
                                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            if result.returncode or result.stderr or len(result.stdout) > 65536:
                raise OSError("收到的压缩音频没有通过格式或解码检查")
            return json.loads(result.stdout)
        except (subprocess.SubprocessError, ValueError) as failure:
            raise OSError("收到的压缩音频检查失败或超时") from failure

    metadata = run(["-show_entries", "format=format_name:stream=codec_type,codec_name:stream_disposition=attached_pic"], 10)
    names = metadata.get("format", {}).get("format_name", "").split(",")
    suffix = next((item for item in allowed if COMPRESSED[item][0] in names), None)
    streams = metadata.get("streams", [])
    audio = [entry for entry in streams if entry.get("codec_type") == "audio"]
    if (suffix is None or len(audio) != 1 or audio[0].get("codec_name") not in COMPRESSED[suffix][1]
            or any(entry.get("codec_type") != "audio"
                   and not (entry.get("codec_type") == "video" and entry.get("disposition", {}).get("attached_pic") == 1)
                   for entry in streams)):
        raise OSError("只接受 MP3、ADTS AAC 和只含一条 AAC/ALAC 音轨的 M4A")
    verified = run(["-select_streams", "a:0", "-count_frames", "-show_entries", "stream=nb_read_frames"], 35)
    try:
        count = int(verified.get("streams", [{}])[0].get("nb_read_frames", 0))
    except (IndexError, ValueError, TypeError):
        count = 0
    if count <= 0:
        raise OSError("收到的压缩音频没有可解码帧")
    return suffix


def ffprobe_for(explicit):
    if explicit is not None:
        return explicit.expanduser().resolve()
    executable = Path(sys.executable if getattr(sys, "frozen", False) else __file__).resolve()
    for folder in (executable.parent, executable.parent.parent):
        for candidate in (folder / "ffprobe.exe", folder / "ffmpeg-lite" / "ffprobe.exe"):
            if candidate.is_file():
                return candidate
    return None


def file_key(path):
    return os.path.normcase(os.path.normpath(str(path)))


def playback_parameters(settings, backend_override):
    if not isinstance(settings, dict):
        raise OSError("电脑未返回可用的已保存播放设置")
    backend = backend_override or settings.get("backend") or "wasapi"
    if backend == "upnp":
        raise OSError("电脑的输出模式为 UPnP。请先在电脑选择本地输出设备")
    if backend not in ("wasapi", "wasapi-shared", "asio", "null"):
        raise OSError("电脑保存的输出模式不受支持")
    if "volume" in settings:
        volume = str(settings["volume"])
        if re.fullmatch(r"[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)", volume) is None or not -120 <= float(volume) <= 20:
            raise OSError("电脑保存的音量无效，请在 RLPlayer 重新设置音量")
    result = {"backend": backend, "rate": "src", "filter": "poly-sinc-short-lp", "shaper": "auto"}
    for key in PLAYBACK_KEYS:
        if key not in settings:
            continue
        value = settings[key]
        if not isinstance(value, (str, int, float)):
            raise OSError(f"电脑保存的播放设置格式无效（{key}）")
        value = str(value)
        if key in PLAYBACK_BOOL_KEYS:
            if value.lower() in ("1", "true"):
                value = "1"
            elif value.lower() in ("0", "false"):
                value = "0"
            else:
                raise OSError(f"电脑保存的播放开关无效（{key}）")
        if key == "rate" and not value:
            continue
        result[key] = value
    raw_dsd = str(settings.get("dsd", "0")).strip().lower()
    dsd = re.fullmatch(r"(nat|dop)?(0|64|128|256|512|1024)", raw_dsd)
    if dsd is None:
        raise OSError("电脑保存的 DSD 输出模式无效")
    mode, multiplier = dsd.groups()
    result["dsd"] = multiplier
    if mode is not None:
        result["dsdnative"] = "1" if mode == "nat" else "0"
    else:
        result["dsdnative"] = "1" if str(settings.get("dsdnative", "0")).lower() in ("1", "true") else "0"
    # RLPlayer resolves its latest saved volume itself, including its -120 dB mute setting.
    return result


@dataclass
class Transfer:
    peer: str
    source: object
    length: int | None
    mime: str = ""
    created: float = field(default_factory=time.monotonic)
    cancel: threading.Event = field(default_factory=threading.Event)
    stage: str = "ready"
    file: Path | None = None


class Renderer:
    def __init__(self, options):
        self.options = options
        self.address = str(options.network.ip)
        self.subnet = options.network.network
        self.uuid = "uuid:" + str(uuid.uuid4())
        self.base = f"http://{self.address}:{options.listen_port}"
        self.location = self.base + "/device.xml"
        self.lock = threading.Lock()
        self.session = None
        self.worker = None
        self.finished = threading.Event()
        self.failed = False

    def pc(self, path, params=None):
        return pc_connection(self.options.player_port, path, params)

    def allowed(self, host):
        addr = ipaddress.IPv4Address(host)
        return addr in self.subnet and any(addr in block for block in PRIVATE)

    def status(self):
        state = self.pc("/api/status")
        if not isinstance(state.get("playing"), bool) or not isinstance(state.get("paused"), bool):
            raise OSError("电脑端未返回 RLPlayer 播放状态")
        return state

    def playback_settings(self):
        return playback_parameters(self.pc("/api/settings").get("kv"), self.options.backend)

    @staticmethod
    def busy(state):
        return state["playing"] or state["paused"]

    @staticmethod
    def owns(track, state):
        return (track.file is not None and isinstance(state.get("current"), str)
                and file_key(track.file) == file_key(state["current"]))

    def set_uri(self, peer, value, metadata):
        try:
            source = urlsplit(value)
            source_port = source.port or 80
        except ValueError as invalid:
            raise Fault(714, "音频地址无效") from invalid
        if (source.scheme != "http" or source.hostname != peer or source.username is not None
                or source.password is not None or source.fragment or not source.path.startswith("/")
                or len(value) > 2048 or not 1 <= source_port <= 65535):
            raise Fault(714, "仅接受同一局域网内控制端自身提供的 HTTP 音频地址")
        length = None
        mime = ""
        if metadata:
            if "<!DOCTYPE" in metadata.upper() or "<!ENTITY" in metadata.upper():
                raise Fault(402, "媒体描述格式无效")
            try:
                didl = ET.fromstring(metadata)
                for resource in didl.iter("{urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/}res"):
                    if resource.text != value:
                        continue
                    if "size" in resource.attrib:
                        length = int(resource.attrib["size"])
                        if not 12 <= length <= self.options.max_mib * MIB:
                            raise Fault(714, "音频文件长度超出接收限制")
                    protocol = resource.attrib.get("protocolInfo", "").split(":", 3)
                    if len(protocol) == 4 and protocol[2] not in ("", "*"):
                        mime = protocol[2].strip().lower()
                        if mime not in MIME_SUFFIXES:
                            raise Fault(714, "接收器只接受 WAV、FLAC、DSF、MP3、ADTS AAC 或音频 M4A")
                    break
            except (ET.ParseError, ValueError) as metadata_error:
                raise Fault(402, "媒体描述格式无效") from metadata_error
        with self.lock:
            state = self.status()
            if self.busy(state):
                raise Fault(701, "电脑正在播放或暂停其它曲目，请先在电脑上停止")
            try:
                self.playback_settings()
            except OSError as error:
                raise Fault(701, str(error)) from error
            track = self.session
            if track and track.stage in ("downloading", "starting"):
                raise Fault(701, "正在接收上一首曲目")
            if track and track.stage == "ready" and track.peer != peer and time.monotonic() - track.created < 60:
                raise Fault(701, "另一台手机正在准备投放")
            if self.finished.is_set():
                raise Fault(701, "接收器正在退出")
            self.session = Transfer(peer, source, length, mime)
            self.failed = False

    def play(self, peer):
        with self.lock:
            track = self.session
            if not track or track.peer != peer or self.finished.is_set():
                raise Fault(701, "请先从该设备设置要投放的文件")
            if track.stage in ("downloading", "starting", "playing"):
                return
            if track.stage != "ready" or time.monotonic() - track.created >= 60:
                raise Fault(701, "投放请求已失效，请重新选择文件")
            if self.busy(self.status()):
                raise Fault(701, "电脑正忙，请先在电脑上停止当前播放")
            track.stage = "downloading"
            self.worker = threading.Thread(target=self.receive_and_play, args=(track,), daemon=True)
            self.worker.start()

    def stop(self, peer):
        with self.lock:
            track = self.session
            if not track:
                return
            if track.peer != peer:
                raise Fault(701, "当前投放由另一台设备发起")
            track.cancel.set()
            if track.file is not None:
                state = self.status()
                if self.owns(track, state) and (self.busy(state) or track.stage == "starting"):
                    self.pc("/api/stop", {})
            if track.stage != "downloading":
                self.session = None
            self.failed = False
            info("已结束本次投放。")

    def transport(self, peer):
        with self.lock:
            track = self.session
            state = "STOPPED"
            if track and track.peer == peer:
                if track.stage in ("downloading", "starting") and not track.cancel.is_set():
                    state = "TRANSITIONING"
                if track.stage == "playing":
                    current = self.status()
                    if self.owns(track, current):
                        if current["paused"]:
                            state = "PAUSED_PLAYBACK"
                        elif current["playing"]:
                            state = "PLAYING"
            return {"CurrentTransportState": state,
                    "CurrentTransportStatus": "ERROR_OCCURRED" if self.failed else "OK", "CurrentSpeed": "1"}

    def download(self, track, temporary):
        source = track.source
        target = source.path + ("?" + source.query if source.query else "")
        connection = HTTPConnection(track.peer, source.port or 80, timeout=4)
        deadline = time.monotonic() + 600
        try:
            connection.request("GET", target, headers={"Accept-Encoding": "identity", "Connection": "close"})
            response = connection.getresponse()
            if (response.status != 200 or response.headers.get("Transfer-Encoding") is not None
                    or response.headers.get("Content-Encoding", "identity").lower() != "identity"):
                raise OSError("手机未返回完整的 HTTP 文件")
            lengths = response.headers.get_all("Content-Length", [])
            if len(lengths) != 1:
                raise OSError("手机未提供明确的文件长度")
            length = int(lengths[0])
            if not 12 <= length <= self.options.max_mib * MIB:
                raise OSError("文件超过接收上限或长度无效")
            if track.length is not None and track.length != length:
                raise OSError("手机返回的长度与投放描述不一致")
            cache_size = sum(file.stat().st_size for file in self.options.cache.glob("rlp-cast-*.*") if file.is_file())
            if cache_size + length > self.options.cache_mib * MIB:
                raise OSError("投放缓存已满，请从电脑播放队列移除不再使用的投放曲目后清理对应缓存")
            digest = hashlib.sha256()
            content_type = response.headers.get("Content-Type", "").split(";", 1)[0].strip().lower()
            declared = set()
            for mime in (track.mime, content_type):
                if not mime or mime in ("application/octet-stream", "binary/octet-stream"):
                    continue
                if mime not in MIME_SUFFIXES:
                    raise OSError("收到的文件 MIME 类型不在音频白名单内")
                declared.add(MIME_SUFFIXES[mime])
            if len(declared) > 1:
                raise OSError("手机传输和投放声明的 MIME 类型不一致")
            with temporary.open("xb") as output:
                head = response.read(min(92, length))
                suffix = audio_suffix(head, length)
                if suffix is not None and declared and suffix not in declared:
                    raise OSError("音频内容与投放声明的格式不符")
                output.write(head)
                digest.update(head)
                remaining = length - len(head)
                while remaining:
                    if track.cancel.is_set() or self.finished.is_set() or time.monotonic() >= deadline:
                        raise OSError("下载取消或超时")
                    block = response.read1(min(64 * 1024, remaining))
                    if not block:
                        raise OSError("手机提前结束传输")
                    output.write(block)
                    digest.update(block)
                    remaining -= len(block)
            if suffix is None or suffix in COMPRESSED:
                suffix = probe_compressed(temporary, suffix, declared, getattr(self.options, "ffprobe", None))
            return suffix, length, digest.hexdigest()
        finally:
            connection.close()

    def receive_and_play(self, track):
        temporary = self.options.cache / ("rlp-cast-" + uuid.uuid4().hex + ".part")
        try:
            info("正在从手机接收完整音频，收齐后由电脑处理。")
            suffix, length, digest = self.download(track, temporary)
            with self.lock:
                if track.cancel.is_set() or self.finished.is_set():
                    return
                params = self.playback_settings()
                if self.busy(self.status()):
                    raise OSError("下载期间电脑开始了另一首曲目，已取消本次播放")
                track.file = temporary.with_suffix(suffix)
                temporary.replace(track.file)
                params["file"] = str(track.file)
                self.pc("/api/play", params)
                track.stage = "starting"
            start_deadline = time.monotonic() + 8
            while not track.cancel.is_set() and not self.finished.is_set() and time.monotonic() < start_deadline:
                state = self.status()
                if self.owns(track, state):
                    if state["playing"]:
                        with self.lock:
                            if self.session is not track or track.cancel.is_set():
                                return
                            track.stage = "playing"
                        info(f"RLPlayer 已开始播放。文件 {length} 字节，SHA-256 {digest}")
                        return
                    if state.get("error"):
                        raise OSError(str(state["error"])[:240])
                time.sleep(0.1)
            if not track.cancel.is_set() and not self.finished.is_set():
                raise OSError("RLPlayer 接受文件后未确认开始播放，详情可查看电脑端状态")
        except (OSError, HTTPException, ValueError, TypeError, KeyError) as error:
            if not track.cancel.is_set() and not self.finished.is_set():
                with self.lock:
                    self.failed = True
                info(f"投放失败。{error}")
        finally:
            try:
                temporary.unlink(missing_ok=True)
            except OSError as error:
                info(f"未能清理未完成的投放文件。{error}")
            with self.lock:
                if self.session is track:
                    if track.cancel.is_set():
                        self.session = None
                    elif track.stage in ("downloading", "starting"):
                        track.stage = "failed"

    def shutdown(self):
        self.finished.set()
        with self.lock:
            peer = self.session.peer if self.session is not None else None
        if peer:
            try:
                self.stop(peer)
            except (OSError, HTTPException, ValueError) as error:
                info(f"电脑未确认停止。{error}")
        if self.worker is not None:
            self.worker.join(timeout=5)

    def discover(self):
        services = {"upnp:rootdevice", self.uuid, DEVICE, SERVICE, CONNECTION}
        try:
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP) as receiver:
                receiver.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                receiver.bind(("", 1900))
                membership = socket.inet_aton(GROUP) + socket.inet_aton(self.address)
                receiver.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, membership)
                receiver.settimeout(0.5)
                with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
                    sender.bind((self.address, 0))
                    while not self.finished.is_set():
                        try:
                            packet, peer = receiver.recvfrom(4096)
                        except socket.timeout:
                            continue
                        if not self.allowed(peer[0]):
                            continue
                        lines = packet.decode("ascii", errors="replace").splitlines()
                        if not lines or lines[0] != "M-SEARCH * HTTP/1.1":
                            continue
                        fields = {key.strip().lower(): value.strip()
                                  for key, value in (line.split(":", 1) for line in lines[1:] if ":" in line)}
                        if fields.get("man", "").strip('"').lower() != "ssdp:discover":
                            continue
                        target = fields.get("st")
                        replies = services if target == "ssdp:all" else services.intersection((target,))
                        for item in replies:
                            usn = self.uuid if item == self.uuid else self.uuid + "::" + item
                            answer = (f"HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nEXT:\r\n"
                                      f"SERVER: Windows/11 UPnP/1.0 RLPlayerCast/0.1\r\n"
                                      f"LOCATION: {self.location}\r\nST: {item}\r\nUSN: {usn}\r\n\r\n")
                            sender.sendto(answer.encode("ascii"), peer)
        except OSError as error:
            info(f"SSDP 搜索不可用，可在手机上填写设备描述地址。{error}")

    def description(self):
        name = escape(self.options.name)
        return (f'<root xmlns="urn:schemas-upnp-org:device-1-0">'
                f'<specVersion><major>1</major><minor>0</minor></specVersion><device>'
                f'<deviceType>{DEVICE}</deviceType><friendlyName>{name}</friendlyName>'
                f'<manufacturer>RLPlayer</manufacturer><modelName>RLPlayer Windows Cast Receiver</modelName>'
                f'<UDN>{self.uuid}</UDN><serviceList><service><serviceType>{SERVICE}</serviceType>'
                f'<serviceId>urn:upnp-org:serviceId:AVTransport</serviceId><SCPDURL>/transport.xml</SCPDURL>'
                f'<controlURL>/avtransport</controlURL><eventSubURL>/events</eventSubURL>'
                f'</service><service><serviceType>{CONNECTION}</serviceType>'
                f'<serviceId>urn:upnp-org:serviceId:ConnectionManager</serviceId><SCPDURL>/connection.xml</SCPDURL>'
                f'<controlURL>/connection</controlURL><eventSubURL>/events</eventSubURL>'
                f'</service></serviceList></device></root>')


def service_description(commands=ACTIONS):
    actions = []
    variables = {"A_ARG_TYPE_InstanceID": "ui4"} if commands == ACTIONS else {}
    for name, parameters in commands.items():
        entries = []
        for parameter, direction, variable in parameters:
            variables.setdefault(variable, "string")
            entries.append(f"<argument><name>{parameter}</name><direction>{direction}</direction>"
                           f"<relatedStateVariable>{variable}</relatedStateVariable></argument>")
        actions.append(f"<action><name>{name}</name><argumentList>{''.join(entries)}</argumentList></action>")
    table = [f'<stateVariable sendEvents="no"><name>{name}</name><dataType>{kind}</dataType></stateVariable>'
             for name, kind in variables.items()]
    return ('<scpd xmlns="urn:schemas-upnp-org:service-1-0"><specVersion><major>1</major><minor>0</minor>'
            f"</specVersion><actionList>{''.join(actions)}</actionList><serviceStateTable>{''.join(table)}"
            "</serviceStateTable></scpd>")


class HttpHandler(BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(4)

    def log_message(self, *_args):
        pass

    def xml(self, code, body, head=False):
        payload = ('<?xml version="1.0" encoding="utf-8"?>' + body).encode()
        self.send_response(code)
        self.send_header("Content-Type", "text/xml; charset=utf-8")
        self.send_header("Content-Length", str(len(payload)))
        self.send_header("Connection", "close")
        self.end_headers()
        if not head:
            self.wfile.write(payload)

    def metadata(self, head=False):
        renderer = self.server.renderer
        if not renderer.allowed(self.client_address[0]):
            self.send_error(403)
            return
        if self.path == "/device.xml":
            self.xml(200, renderer.description(), head)
        elif self.path == "/transport.xml":
            self.xml(200, service_description(), head)
        elif self.path == "/connection.xml":
            self.xml(200, service_description(CONNECTION_ACTIONS), head)
        else:
            self.send_error(404)

    def do_GET(self):
        self.metadata()

    def do_HEAD(self):
        self.metadata(head=True)

    def do_POST(self):
        renderer = self.server.renderer
        peer = self.client_address[0]
        if not renderer.allowed(peer):
            self.send_error(403)
            return
        if self.path == "/avtransport":
            service, commands = SERVICE, ACTIONS
        elif self.path == "/connection":
            service, commands = CONNECTION, CONNECTION_ACTIONS
        else:
            self.send_error(404)
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 128 * 1024:
                raise Fault(402, "SOAP 请求大小无效")
            body = self.rfile.read(length)
            if b"\x00" in body or re.search(br"<!\s*(?:DOCTYPE|ENTITY)", body, re.IGNORECASE):
                raise Fault(402, "SOAP 请求格式无效")
            payload = ET.fromstring(body).find(f"{{{SOAP}}}Body")
            if payload is None or len(payload) != 1:
                raise Fault(402, "SOAP 请求格式无效")
            action = payload[0]
            namespace = "{" + service + "}"
            command = action.tag.removeprefix(namespace)
            header = self.headers.get("SOAPACTION", "").strip().strip('"')
            if not action.tag.startswith(namespace) or command not in commands or header != service + "#" + command:
                raise Fault(401, "不支持该投放指令")
            if service == SERVICE and action.findtext("InstanceID") != "0":
                raise Fault(718, "仅支持 InstanceID 0")
            result = {}
            if command == "GetProtocolInfo":
                result = {"Source": "", "Sink": SINK}
            elif command == "SetAVTransportURI":
                renderer.set_uri(peer, action.findtext("CurrentURI", ""), action.findtext("CurrentURIMetaData", ""))
            elif command == "Play":
                if action.findtext("Speed") != "1":
                    raise Fault(717, "仅支持原速播放")
                renderer.play(peer)
            elif command == "Stop":
                renderer.stop(peer)
            else:
                result = renderer.transport(peer)
            fields = "".join(f"<{key}>{escape(value)}</{key}>" for key, value in result.items())
            result_xml = f'<u:{command}Response xmlns:u="{service}">{fields}</u:{command}Response>'
            self.xml(200, f'<s:Envelope xmlns:s="{SOAP}"><s:Body>{result_xml}</s:Body></s:Envelope>')
        except (Fault, ET.ParseError, ValueError, OSError, HTTPException) as error:
            code = error.code if isinstance(error, Fault) else 501
            message = escape(str(error)[:240])
            fault = ('<s:Fault><faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring>'
                     '<detail><UPnPError xmlns="urn:schemas-upnp-org:control-1-0">'
                     f'<errorCode>{code}</errorCode><errorDescription>{message}</errorDescription>'
                     '</UPnPError></detail></s:Fault>')
            self.xml(500, f'<s:Envelope xmlns:s="{SOAP}"><s:Body>{fault}</s:Body></s:Envelope>')


class HttpServer(ThreadingHTTPServer):
    def __init__(self, renderer):
        self.renderer = renderer
        self.slots = threading.BoundedSemaphore(8)
        super().__init__((renderer.address, renderer.options.listen_port), HttpHandler)

    def process_request(self, request, client_address):
        if not self.slots.acquire(blocking=False):
            self.shutdown_request(request)
            return
        try:
            super().process_request(request, client_address)
        except Exception:
            self.slots.release()
            raise

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self.slots.release()


def choose_windows_network():
    """Return the selected RFC1918 address and subnet from an active Windows adapter."""
    powershell = Path(os.environ["SystemRoot"]) / "System32" / "WindowsPowerShell" / "v1.0" / "powershell.exe"
    command = (
        "[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false);"
        "$routes=@(Get-NetIPConfiguration -ErrorAction Stop | Where-Object "
        "{$_.NetAdapter.Status -eq 'Up' -and $_.IPv4DefaultGateway} | ForEach-Object {$_.IPv4Address} | "
        "Where-Object {$_.AddressState -eq 'Preferred'} | Select-Object InterfaceAlias,IPAddress,PrefixLength);"
        "ConvertTo-Json -InputObject $routes -Compress"
    )
    probe = subprocess.run([str(powershell), "-NoProfile", "-NonInteractive", "-Command", command],
                           capture_output=True, encoding="utf-8", timeout=12, check=True)
    choices = []
    for row in json.loads(probe.stdout):
        try:
            address = ipaddress.IPv4Interface(f'{row["IPAddress"]}/{row["PrefixLength"]}')
        except (KeyError, ValueError):
            continue
        if any(address.network.subnet_of(block) for block in PRIVATE) and all(
                address != existing for _, existing in choices):
            choices.append((str(row.get("InterfaceAlias", "")), address))
    if not choices:
        raise ValueError("未找到已连接的私有 IPv4 局域网。可用 --network 指定电脑地址和子网前缀")
    if len(choices) == 1:
        label, address = choices[0]
        info(f"选用局域网网卡 {label} · {address}")
        return address
    for number, (label, address) in enumerate(choices, 1):
        info(f"{number}. {label} · {address}")
    response = input("请选择与手机在同一局域网的网卡编号：").strip()
    if not response.isascii() or not response.isdecimal() or len(response) > 5:
        raise ValueError("网卡编号无效")
    number = int(response)
    if not 1 <= number <= len(choices):
        raise ValueError("网卡编号无效")
    return choices[number - 1][1]


def main():
    parser = argparse.ArgumentParser(description="RLPlayer Windows 投放接收器")
    parser.add_argument("--network", type=ipaddress.IPv4Interface,
                        help="电脑局域网 IPv4 地址和子网前缀，省略时选择活动网卡")
    parser.add_argument("--player-port", type=int, default=8899, help="本机 RLPlayer 端口，默认 8899")
    parser.add_argument("--listen-port", type=int, default=8756, help="接收器 HTTP 端口，默认 8756")
    parser.add_argument("--backend", choices=("null",), help="仅用于测试，显式指定 null 时不向声卡输出")
    parser.add_argument("--ffprobe", type=Path, help="指定本机随播放器提供的 ffprobe.exe")
    parser.add_argument("--name", default="RLPlayer 电脑投放接收器", help="在手机上显示的接收器名称")
    parser.add_argument("--cache", type=Path, default=Path(os.environ["LOCALAPPDATA"]) / "RLPlayerCast" / "cache",
                        help="收齐的原文件保留在缓存中，供桌面队列再次播放")
    parser.add_argument("--max-mib", type=int, default=512, help="单个音频文件大小上限，单位 MiB")
    parser.add_argument("--cache-mib", type=int, default=4096, help="缓存总量上限，单位 MiB")
    options = parser.parse_args()
    if options.network is None:
        try:
            options.network = choose_windows_network()
        except (EOFError, KeyboardInterrupt):
            return 0
        except (OSError, subprocess.SubprocessError, ValueError) as error:
            info(f"无法选择局域网网卡。{error}")
            return 1
    if not any(options.network.network.subnet_of(block) for block in PRIVATE):
        parser.error("请选择电脑在可信局域网中的私有 IPv4 地址和前缀")
    if any(not 1024 <= port <= 65535 for port in (options.player_port, options.listen_port)):
        parser.error("端口必须在 1024 至 65535 之间")
    if not 1 <= options.max_mib <= options.cache_mib <= 16384:
        parser.error("文件和缓存大小限制无效")
    options.ffprobe = ffprobe_for(options.ffprobe)
    options.cache = options.cache.expanduser().resolve()
    options.cache.mkdir(parents=True, exist_ok=True)
    renderer = Renderer(options)
    try:
        renderer.status()
        with HttpServer(renderer) as server:
            threading.Thread(target=renderer.discover, daemon=True).start()
            info(f"接收器已启动。设备描述地址 {renderer.location}")
            output = "静音测试后端" if options.backend == "null" else "沿用电脑已保存的输出设备和播放设置"
            info(f"电脑端口 {options.player_port}，{output}，缓存 {options.cache}")
            accepted = "WAV/FLAC/DSF/MP3/AAC/M4A" if options.ffprobe else "WAV/FLAC/DSF（未找到本机 ffprobe）"
            info(f"仅在该局域网接收 {accepted}。收齐后沿用电脑播放设置。按 Ctrl+C 退出。")
            try:
                server.serve_forever(poll_interval=0.2)
            finally:
                renderer.shutdown()
    except KeyboardInterrupt:
        return 0
    except (OSError, HTTPException, ValueError) as error:
        info(f"无法启动。请先打开桌面 RLPlayer，并核对电脑和接收器端口。{error}")
        return 1
    return 0


if __name__ == "__main__":
    result = main()
    if result and len(sys.argv) == 1 and getattr(sys, "frozen", False):
        try:
            input("按回车关闭接收器窗口。")
        except (EOFError, KeyboardInterrupt):
            pass
    sys.exit(result)
