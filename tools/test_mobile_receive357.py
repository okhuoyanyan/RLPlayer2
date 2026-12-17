"""Real isolated Windows listener, physical-NIC SSDP and desktop top-bar smoke."""
import argparse
from contextlib import contextmanager
import http.client
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import time
from urllib.parse import urlencode, urlsplit

from project_test_temp import short_test_directory


def call(ip, port, path, form=None, token=None):
    conn = http.client.HTTPConnection(ip, port, timeout=3)
    headers = {"Connection": "close"}
    if form is not None:
        headers["Content-Type"] = "application/x-www-form-urlencoded"
    if token:
        headers["Authorization"] = "Bearer " + token
    try:
        conn.request("GET" if form is None else "POST", path,
                     None if form is None else urlencode(form), headers)
        response = conn.getresponse()
        return response.status, response.read()
    finally:
        conn.close()


def free_port():
    with socket.socket() as port:
        port.bind(("127.0.0.1", 0))
        return port.getsockname()[1]


def discover(ip, expected):
    st = b"urn:rlplayer-org:service:MobileRemote:1"
    query = b'M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: "ssdp:discover"\r\nMX: 1\r\nST: ' + st + b"\r\n\r\n"
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        udp.bind((ip, 0))
        udp.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(ip))
        udp.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
        udp.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
        for _ in range(3):
            udp.sendto(query, ("239.255.255.250", 1900))
            deadline = time.monotonic() + 0.6
            while time.monotonic() < deadline:
                udp.settimeout(max(0.01, deadline - time.monotonic()))
                try:
                    data, endpoint = udp.recvfrom(4096)
                except TimeoutError:
                    break
                locations = re.findall(rb"(?im)^LOCATION: ([^\r\n]+)", data)
                if expected.encode() in locations:
                    return endpoint[0] == ip and b"\r\nST: " + st + b"\r\n" in data
    return False


@contextmanager
def desktop_instance(binary, folder):
    folder.mkdir()
    exe = folder / "rtaweb.exe"
    shutil.copyfile(binary, exe)
    (folder / "rlplayer-settings.conf").write_text("backend=null\nmetaon=0\nmetallm=0\nanlmaster=0\n", encoding="utf8")
    desktop = free_port()
    env = {**os.environ, "RTA_NET_TESTS": "0", "RTA_NO_DEVICE": "1", "RLPLAYER_GPU": "off",
           "RLPLAYER_LIBRARY_DIR": str(folder), "RLPLAYER_UPDATE_DIR": str(folder),
           "TEMP": str(folder), "TMP": str(folder), "USERPROFILE": str(folder),
           "APPDATA": str(folder), "LOCALAPPDATA": str(folder)}
    child = subprocess.Popen([str(exe), "--port", str(desktop)], cwd=folder, env=env,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    def local(endpoint="/api/mobile-admin", form=None):
        return call("127.0.0.1", desktop, endpoint, form)
    try:
        for _ in range(100):
            try:
                if local("/api/ping")[0] == 200:
                    break
            except OSError:
                time.sleep(.05)
        else:
            raise RuntimeError("Fixture desktop did not start")
        yield desktop, local
    finally:
        try:
            local("/api/quit", {})
        except OSError:
            pass
        child.wait(timeout=20)


def bound_endpoint(body, ip):
    endpoints = json.loads(body)["endpoints"]
    return next((urlsplit(item["address"]) for item in endpoints if urlsplit(item["address"]).hostname == ip), None)


def test(binary, ip, folder):
    assertions = []
    def check(label, ok):
        assertions.append(ok)
        print(("PASS " if ok else "FAIL ") + label, flush=True)
    with desktop_instance(binary, folder / "primary") as (desktop, local):
        status, page = local("/")
        check("Desktop serves phone control beside the two local modes",
              status == 200 and re.search(rb"<div id=rlViewModes.*?id=rlMobileOpen", page) is not None)
        check("Remote is disabled before opt-in", not json.loads(local()[1])["enabled"])
        try:
            call(ip, desktop, "/api/ping")
        except OSError:
            check("Ordinary desktop listener stays on loopback", True)
        else:
            check("Ordinary desktop listener stays on loopback", False)
        with socket.socket() as occupied:
            occupied.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
            occupied.bind((ip, 0))
            taken = occupied.getsockname()[1]
            occupied.listen()
            check("Manual port collision is reported without enabling a listener",
                  local(form={"action": "enable", "address": ip, "port": taken})[0] == 409 and
                  not json.loads(local()[1])["enabled"])
            status, body = local(form={"action": "activate"})
        check("Desktop activation starts an authenticated LAN service", status == 200)
        if status != 200:
            return False
        state = json.loads(body)
        check("One-use PIN is immediately present", bool(re.fullmatch(r"[0-9]{6}", state.get("code", ""))))
        choice = bound_endpoint(body, ip)
        check("Physical adapter has a bound IPv4 and independent port", choice is not None and choice.port != desktop)
        if choice is None:
            return False
        location = f"{choice.scheme}://{choice.netloc}/api/mobile/v1/hello"
        check("Real multicast response advertises the reachable source address", discover(ip, location))
        check("Advertised service responds to hello", call(ip, choice.port, "/api/mobile/v1/hello")[0] == 200)
        check("Remote desktop management is not accessible", call(ip, choice.port, "/api/mobile-admin")[0] == 401)
        status, body = call(ip, choice.port, "/api/mobile/v1/pair", {"code": state["code"], "name": "Fixture"})
        check("Pairing over the advertised IP succeeds", status == 200)
        if status != 200:
            return False
        token = json.loads(body)["token"]
        check("Paired session is usable", call(ip, choice.port, "/api/mobile/v1/status", token=token)[0] == 200)
        with desktop_instance(binary, folder / "second") as (other_desktop, other_local):
            other_status, other_body = other_local(form={"action": "activate"})
            second = bound_endpoint(other_body, ip) if other_status == 200 else None
            check("Two running instances get distinct dedicated ports",
                  second is not None and second.port not in (choice.port, desktop, other_desktop))
            if second is None:
                return False
            other_location = f"{second.scheme}://{second.netloc}/api/mobile/v1/hello"
            check("Both instances advertise independently on the same NIC",
                  discover(ip, location) and discover(ip, other_location))
            check("Disable clears receiving state", not json.loads(local(form={"action": "disable"})[1])["enabled"])
            try:
                call(ip, choice.port, "/api/mobile/v1/hello")
            except OSError:
                check("Dedicated listener closes", True)
            else:
                check("Dedicated listener closes", False)
            check("Closing one instance stops its SSDP reply and leaves the other discoverable",
                  not discover(ip, location) and discover(ip, other_location))
            check("Tokens cannot authorize a different instance",
                  call(ip, second.port, "/api/mobile/v1/status", token=token)[0] == 401)
        status, body = local(form={"action": "activate"})
        check("Can enable again", status == 200)
        again = bound_endpoint(body, ip) if status == 200 else None
        check("Restart does not restore old sessions", again is not None and
              call(ip, again.port, "/api/mobile/v1/status", token=token)[0] == 401)
    return all(assertions)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--lan-ip", required=True)
    args = parser.parse_args()
    with short_test_directory("mobile-lan-") as work:
        raise SystemExit(0 if test(args.exe.resolve(), args.lan_ip, Path(work)) else 1)
