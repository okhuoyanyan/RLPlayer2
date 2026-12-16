"""Production playback API with an in-process, loopback-only UPnP renderer."""

import argparse
import html
import http.server
import json
import os
from pathlib import Path
import re
import shutil
import socket
import struct
import subprocess
import threading
import time
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET
import zipfile


def synthetic_dsf(path):
    channel = bytes((0x69, 0x96)) * 2048
    data = channel * 2
    frame_bits = len(channel) * 8
    fmt = struct.pack('<4sQ6IQ2I', b'fmt ', 52, 1, 0, 2, 2, 5644800, 1,
                      frame_bits, len(channel), 0)
    path.write_bytes(struct.pack('<4sQQQ', b'DSD ', 28, 92 + len(data), 0) + fmt +
                     struct.pack('<4sQ', b'data', 12 + len(data)) + data)


def boundary_dsf(path, padded, truncated=False):
    block_size = 17
    bits = 283
    planes = [bytes((index * 29 + channel * 63 + 17) % 256 for index in range(36)) for channel in range(2)]
    blocks = [plane[offset:offset + block_size] for offset in range(0, 36, block_size) for plane in planes]
    payload = b''.join(block.ljust(block_size, b'\xff') if padded else block for block in blocks)
    if truncated:
        payload = payload[:-2]
    title = b'\x03Metadata must not be packed into DoP'
    tag_frame = b'TIT2\0\0\0' + bytes([len(title)]) + b'\0\0' + title
    tag = b'ID3\x04\0\0\0\0\0' + bytes([len(tag_frame)]) + tag_frame
    metadata_offset = 92 + len(payload)
    fmt = struct.pack('<4sQ6IQ2I', b'fmt ', 52, 1, 0, 2, 2, 5644800, 1, bits, block_size, 0)
    path.write_bytes(struct.pack('<4sQQQ', b'DSD ', 28, metadata_offset + len(tag), metadata_offset) +
                     fmt + struct.pack('<4sQ', b'data', 12 + len(payload)) + payload + tag)
    expected = bytearray()
    for frame in range(18):
        for plane in planes:
            first, second = (int(f'{value:08b}'[::-1], 2) for value in plane[frame * 2:frame * 2 + 2])
            if frame == 17:
                second = (second & 0xE0) | (0x69 & 0x1F)
            expected.extend((second, first, 0xFA if frame % 2 else 0x05))
    return expected


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--exe', type=Path, required=True, help='rtaweb.exe or a release zip')
    parser.add_argument('--work', type=Path, required=True, help='fresh project build-temp subdirectory')
    parser.add_argument('--dsf', type=Path, help='optional real DSF, opened read-only')
    parser.add_argument('--real-pcm', action='store_true', help='verify compatible PCM for the optional real DSF')
    parser.add_argument('--real-pcm-only', action='store_true', help='test only the real DSF via a dedicated loopback port')
    parser.add_argument('--boundaries-only', action='store_true', help='test only DSF chunk limits and Sink MIME parameters')
    args = parser.parse_args()
    if (args.real_pcm or args.real_pcm_only) and not args.dsf:
        parser.error('--dsf is required for a real PCM verification')
    source = Path(__file__).resolve().parents[1]
    project = source.parent.parent if source.parent.name == '_development' else source
    project_scratch = project / 'build-temp'
    work = args.work.resolve()
    if not work.is_relative_to(project_scratch) or work == project_scratch:
        parser.error('--work must be a fresh directory under the project build-temp')
    work.mkdir()
    scratch = work / 'temp'
    scratch.mkdir()
    fixture = work / '茜-合成回归.dsf'
    synthetic_dsf(fixture)
    if args.exe.suffix == '.zip':
        with zipfile.ZipFile(args.exe) as release, release.open('rtaweb.exe') as source:
            with (work / 'rtaweb.exe').open('wb') as target:
                shutil.copyfileobj(source, target)
    else:
        shutil.copy2(args.exe, work / 'rtaweb.exe')
    (work / 'rlplayer-settings.conf').write_text('backend=null\nvolume=-60\ngpuvendor=off\nisp=0\nmetaon=0\nmetallm=0\nanlmaster=0\ncleanup=0\nroomcorrauto=0\n', encoding='utf-8')
    env = {**os.environ, 'TEMP': str(scratch), 'TMP': str(scratch), 'USERPROFILE': str(work),
           'APPDATA': str(work), 'LOCALAPPDATA': str(work), 'RLPLAYER_LIBRARY_DIR': str(work),
           'RLPLAYER_UPDATE_DIR': str(work), 'RTA_NO_DEVICE': '1', 'RTA_NET_TESTS': '0',
           'RLPLAYER_UPDATE_ALLOW_LOCAL': '1',
           'RLPLAYER_UPDATE_MANIFEST': 'http://127.0.0.1:1/api/v1/update/windows/latest'}

    wav = 'http-get:*:audio/wav;rate=192000;bits=24;channels=2:*'
    native_dsf = 'http-get:*:audio/x-dsf;rate=5644800;channels=2:*'
    scenario = {'sink': wav, 'records': [], 'partial': False, 'stop_immediately': False}

    class Renderer(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def answer(self, message):
            body = message.encode()
            self.send_response(200)
            self.send_header('Content-Length', str(len(body)))
            self.send_header('Content-Type', 'text/xml')
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            self.answer('<root><device><friendlyName>Private DSF regression</friendlyName><serviceList>'
                        '<service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>'
                        '<controlURL>/av</controlURL></service><service>'
                        '<serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType>'
                        '<controlURL>/cm</controlURL></service></serviceList></device></root>')

        def do_POST(self):
            body = self.rfile.read(int(self.headers.get('Content-Length', 0))).decode()
            action = self.headers['SOAPAction'].split('#')[-1].strip('"')
            payload = ''
            if action == 'GetProtocolInfo':
                payload = '<Source/><Sink>' + html.escape(scenario['sink']) + '</Sink>'
            elif action == 'SetAVTransportURI':
                uri = html.unescape(re.search(r'<CurrentURI>(.*?)</CurrentURI>', body, re.S)[1])
                didl = html.unescape(re.search(r'<CurrentURIMetaData>(.*?)</CurrentURIMetaData>', body, re.S)[1])
                resource = ET.fromstring(didl).find('.//{*}res')
                scenario['records'].append({'uri': uri, 'res': resource.attrib})
            elif action == 'Play':
                record = scenario['records'][-1]
                uri = record['uri']
                assert urllib.parse.urlsplit(uri).hostname == '127.0.0.1'
                headers = {'Range': 'bytes=0-720895'} if scenario['partial'] else {}
                with urllib.request.urlopen(urllib.request.Request(uri, headers=headers), timeout=15) as response:
                    data = response.read()
                    record.update(mime=response.headers['Content-Type'], code=response.status,
                                  range=response.headers.get('Content-Range'), data=data)
                if not scenario['partial']:
                    request = urllib.request.Request(uri, headers={'Range': 'bytes=-32'})
                    with urllib.request.urlopen(request, timeout=10) as response:
                        record['range_ok'] = response.status == 206 and response.read() == data[-32:]
            elif action == 'GetTransportInfo':
                state = 'NO_MEDIA_PRESENT' if scenario['stop_immediately'] else 'PLAYING'
                payload = f'<CurrentTransportState>{state}</CurrentTransportState><CurrentTransportStatus>OK</CurrentTransportStatus>'
            elif action == 'GetPositionInfo':
                payload = '<Track>1</Track><RelTime>00:00:00</RelTime>'
            self.answer('<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>'
                        f'<u:{action}Response xmlns:u="urn:schemas-upnp-org:service:AVTransport:1">'
                        f'{payload}</u:{action}Response></s:Body></s:Envelope>')

    renderer = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Renderer)
    threading.Thread(target=renderer.serve_forever, daemon=True).start()
    dev = f'http://127.0.0.1:{renderer.server_port}/description.xml'
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]

    def request(route, data=None):
        data = None if data is None else urllib.parse.urlencode(data).encode()
        with urllib.request.urlopen(f'http://127.0.0.1:{port}{route}', data=data, timeout=20) as response:
            return json.load(response)

    def until(predicate, seconds=40):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            answer = predicate()
            if answer:
                return answer
            time.sleep(.08)
        raise AssertionError('timeout waiting for app/cast state')

    def play(path=fixture, backend='upnp', **extra):
        response = request('/api/play', dict(file=str(path), backend=backend, upnpdev=dev,
                                             dsd='0', rate='src', upnpUpsample='0', cleanup='0',
                                             isp='0', gpuvendor='off', **extra))
        assert response.get('ok'), response
        assert bool(response.get('upnp')) == (backend == 'upnp'), response

    def stop():
        request('/api/stop', {})
        request('/api/clear', {})
        scenario['records'].clear()

    def cast_state():
        return request('/api/cast/state')

    def fetched():
        state = cast_state()
        if state.get('error'):
            raise AssertionError(state)
        return next((item for item in scenario['records'] if item.get('data')), None)

    def check_real_pcm():
        scenario.update(sink=wav, partial=True)
        with socket.socket() as listener:
            listener.bind(('127.0.0.1', 0))
            stream_port = listener.getsockname()[1]
        result = request('/api/cast/start', dict(file=str(args.dsf.resolve()), dev=dev,
                                                 dsdToPcm='1', port=stream_port, rateCeiling='192000'))
        assert result.get('ok'), result
        record = until(fetched, 240)
        assert len(record['data']) == 720896 and record['code'] == 206 and record['mime'] == 'audio/wav'
        assert struct.unpack_from('<HHI', record['data'], 20) == (1, 2, 192000)
        assert record['range'] == 'bytes 0-720895/' + record['res']['size']
        state = cast_state()
        with args.dsf.open('rb') as source:
            header = source.read(80)
        duration = struct.unpack_from('<Q', header, 64)[0] / struct.unpack_from('<I', header, 56)[0]
        assert not state['softwareBitPerfect'] and abs(state['durationSec'] - duration) < 0.1, state
        print('REAL_DSF_PCM=' + repr({k: v for k, v in record.items() if k != 'data'}), flush=True)
        stop()

    def check_boundaries():
        def manual_dop(path):
            with socket.socket() as listener:
                listener.bind(('127.0.0.1', 0))
                stream_port = listener.getsockname()[1]
            assert request('/api/cast/start', dict(file=str(path), dev=dev, dop='1', port=stream_port))['ok']

        def assert_rejected(path, part):
            manual_dop(path)
            state = until(lambda: (state if (state := cast_state()).get('error') or scenario['records'] else None))
            valid = not scenario['records'] and part in state['error']
            print(('PASS ' if valid else 'FAIL ') + part, flush=True)
            stop()
            return valid

        results = []
        scenario['sink'] = 'http-get:*:audio/wav; Rate = 352800; Channels = 2:*'
        for padded in (False, True):
            path = work / f'boundary-{padded}.dsf'
            expected = boundary_dsf(path, padded)
            manual_dop(path)
            record = until(fetched)
            assert record['data'][44:] == expected and record['range_ok'], 'channel order, block seam or tail bits changed'
            print(f'PASS DSF DoP crosses odd-sized blocks and preserves distinct channels, with padded={padded}', flush=True)
            stop()

        bad = work / 'boundary-truncated.dsf'
        boundary_dsf(bad, padded=False, truncated=True)
        results.append(assert_rejected(bad, 'data 块边界'))
        for param in ('; BiTs = 16', '; bitsPerSample = "16"'):
            scenario['sink'] = f'http-get:*:audio/wav{param}:*'
            results.append(assert_rejected(fixture, '352800'))
        scenario['sink'] = 'http-get:*:audio/wav; Rate = 352800; Channels = 2:DLNA.ORG_PN=wav'
        manual_dop(fixture)
        terminal = until(lambda: (state if (state := cast_state()).get('error') or scenario['records'] else None))
        valid = not terminal['error'] and until(fetched)['mime'] == 'audio/wav'
        results.append(valid)
        print(('PASS ' if valid else 'FAIL ') + 'generic WAV profile permits a 24-bit carrier', flush=True)
        stop()
        assert all(results), results

    with (work / 'app.log').open('wb') as log:
        child = subprocess.Popen([str(work / 'rtaweb.exe'), '--port', str(port)], cwd=work, env=env,
                                 stdout=log, stderr=log, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            def ready():
                if child.poll() is not None:
                    raise AssertionError(f'private app exited {child.returncode}')
                try:
                    return request('/api/ping')
                except OSError:
                    return False

            until(ready)
            if args.boundaries_only:
                check_boundaries()
                return
            if args.real_pcm_only:
                check_real_pcm()
                return
            if args.dsf:
                # End-to-end reconstruction of the real source byte counts without sending audio to a device.
                scenario.update(partial=True, stop_immediately=True)
                play(args.dsf.resolve())
                terminal = until(lambda: (state if (state := cast_state()).get('error') else None))
                print('REAL_DSF_STATE=' + json.dumps(terminal, ensure_ascii=True), flush=True)
                for record in scenario['records']:
                    print('REAL_DSF_HTTP=' + repr({k: v for k, v in record.items() if k != 'data'}), flush=True)
                stop()
                scenario.update(partial=False, stop_immediately=False)

            play(backend='null')
            assert not cast_state()['running'] and not scenario['records']
            print('PASS local Null play bypasses renderer, even with a stale renderer URL', flush=True)
            stop()

            scenario['sink'] = f'{wav},{native_dsf}'
            play()
            record = until(fetched)
            assert record['mime'] == 'audio/x-dsf' and record['uri'].endswith('.dsf'), record['res']
            assert record['res']['protocolInfo'] == 'http-get:*:audio/x-dsf:*', record['res']
            assert record['data'] == fixture.read_bytes() and record['range_ok']
            assert record['res']['size'] == str(fixture.stat().st_size) and record['res']['sampleFrequency'] == '5644800'
            assert cast_state()['softwareBitPerfect']
            print('PASS explicit native DSF Sink receives original bytes with matching MIME/DIDL and working Range', flush=True)
            stop()

            for incompatible in (wav, 'http-get:*:audio/wav;bits=16:*', 'http-get:*:audio/l24;rate=352800;channels=2:*',
                                 wav + ',http-get:*:audio/x-dsf;rate=2822400;channels=2:*'):
                scenario['sink'] = incompatible
                play()
                terminal = until(lambda: (state if (state := cast_state()).get('error') or scenario['records'] else None))
                assert not scenario['records'] and 'DoP' in terminal['error'] and '352800' in terminal['error'], terminal
                print('PASS explicit incompatible Sink stopped before SetURI/Play: ' + incompatible, flush=True)
                stop()

            scenario['sink'] = f'{native_dsf},http-get:*:audio/wav;rate=352800;bits=24;channels=2:*'
            result = request('/api/cast/start', dict(file=str(fixture), dev=dev, dop='1'))
            assert result['ok'], result
            record = until(fetched)
            data = record['data']
            assert record['mime'] == 'audio/wav' and record['uri'].endswith('.wav') and record['range_ok']
            assert record['res']['protocolInfo'] == 'http-get:*:audio/wav:*' and record['res']['size'] == str(len(data))
            assert data[:4] == b'RIFF' and data[8:12] == b'WAVE' and struct.unpack_from('<HHI', data, 20) == (1, 2, 352800)
            assert len(data) == 44 + 2048 * 6
            expected = bytes.fromhex('69 96 05 69 96 05 69 96 fa 69 96 fa') * 1024
            assert data[44:] == expected
            print('PASS explicit DoP keeps 352800 Hz 24-bit WAV and every marker/payload byte', flush=True)
            stop()

            assert request('/api/settings', dict(upnpDsdToPcm='1'))['ok']
            scenario['sink'] = f'{wav},{native_dsf},http-get:*:audio/x-wav;rate=176400;bits=24;channels=2:*'
            play()
            record = until(fetched)
            state = cast_state()
            assert record['mime'] == 'audio/wav' and record['range_ok'] and not state['softwareBitPerfect']
            assert record['res']['protocolInfo'] == 'http-get:*:audio/wav:*' and record['res']['size'] == str(len(record['data']))
            assert struct.unpack_from('<HHI', record['data'], 20) == (1, 2, 192000)
            assert struct.unpack_from('<H', record['data'], 34)[0] == 24
            assert '兼容 PCM' in state['serveFormat']
            print('PASS explicit compatible PCM overrides native/DoP and selects a declared 192kHz/24-bit WAV', flush=True)
            stop()

            scenario['sink'] = 'http-get:*:audio/wav:*'
            play()
            record = until(fetched)
            assert struct.unpack_from('<HHI', record['data'], 20) == (1, 2, 44100)
            assert struct.unpack_from('<H', record['data'], 34)[0] == 16
            print('PASS unconstrained WAV uses conservative 44100 Hz/16-bit PCM', flush=True)
            stop()

            if args.real_pcm:
                check_real_pcm()
            check_boundaries()
        finally:
            if child.poll() is None:
                try:
                    request('/api/stop', {})
                    request('/api/quit', {})
                except OSError:
                    pass
                child.wait(timeout=40)
            renderer.shutdown()
            renderer.server_close()


if __name__ == '__main__':
    main()
