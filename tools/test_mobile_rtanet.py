"""Exercise Java-generated RTANet PCM packets through a dedicated Null desktop."""
import argparse
import http.client
import json
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import time
from urllib.parse import urlencode

API = '/api/mobile/v1'
ADMIN = '/api/mobile-admin'
RTA = API + '/rtanet/'
VIRTUAL = '{0.0.0.00000000}.{631587F9-6673-4A7F-B1C3-E6AC590A200F}'


def free_port():
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        return sock.getsockname()[1]


def request(port, path, body=None, token=None, expected=200):
    headers = {'Connection': 'close'}
    if token:
        headers['Authorization'] = 'Bearer ' + token
    if isinstance(body, dict):
        body = urlencode(body).encode()
        headers['Content-Type'] = 'application/x-www-form-urlencoded'
    elif body is not None:
        headers['Content-Type'] = 'application/octet-stream'
    conn = http.client.HTTPConnection('127.0.0.1', port, timeout=5)
    try:
        conn.request('GET' if body is None else 'POST', path, body, headers)
        response = conn.getresponse()
        payload = response.read()
        if response.status not in (expected if isinstance(expected, tuple) else (expected,)):
            raise AssertionError(f'{path}: HTTP {response.status}, expected {expected}, {payload[:300]!r}')
        return json.loads(payload)
    finally:
        conn.close()


def reject_declared(port, path, size, token=None):
    conn = http.client.HTTPConnection('127.0.0.1', port, timeout=5)
    try:
        conn.putrequest('POST', path)
        conn.putheader('Content-Length', str(size))
        if token:
            conn.putheader('Authorization', 'Bearer ' + token)
        conn.endheaders()  # A rejected length must never require uploading the data.
        response = conn.getresponse()
        assert response.status == 413, (path, size, response.status)
        response.read()
    finally:
        conn.close()


def wait_for(check):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        try:
            result = check()
            if result:
                return result
        except (ConnectionRefusedError, ConnectionResetError):
            pass
        time.sleep(.04)
    raise AssertionError('timed out waiting for state')


def fnv64(source):
    x = 14695981039346656037
    for byte in source:
        x = ((x ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return str(x)


def silent_packets(raw):
    output = bytearray(raw)
    cursor = 0
    while cursor < len(output):
        payload = struct.unpack_from('<H', output, cursor + 30)[0]
        start = cursor + 40
        output[start:start + payload] = bytes(payload)
        cursor = start + payload
    assert cursor == len(output)
    return bytes(output)


def verify(exe, wire, root, shared_virtual):
    project = Path(__file__).resolve().parents[1]
    root = root.resolve()
    if project not in root.parents:
        raise ValueError('Run directory must be an unused child of the 3.5.7 project')
    root.mkdir(exist_ok=False)
    binary = root / 'rtaweb.exe'
    shutil.copyfile(exe, binary)
    backend = f'backend=wasapi-shared\ndevice={VIRTUAL}' if shared_virtual else 'backend=null'
    (root / 'rlplayer-settings.conf').write_text(
        backend + '\nvolume=-120\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\n', encoding='utf-8')
    desktop, mobile = free_port(), free_port()
    while desktop == mobile:
        mobile = free_port()
    env = dict(os.environ, RTA_NO_DEVICE='0' if shared_virtual else '1', RTA_NET_TESTS='0', RLPLAYER_GPU='off')
    with (root / 'console.log').open('wb') as log:
        proc = subprocess.Popen([str(binary), '--port', str(desktop)], cwd=root,
                                stdout=log, stderr=subprocess.STDOUT, env=env,
                                creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda: request(desktop, ADMIN))
            assert request(desktop, ADMIN)['enabled'] is False
            mix = None
            if shared_virtual:
                devices = request(desktop, '/api/devices')['devices']
                mix = next(d for d in devices if d['id'].casefold() == VIRTUAL.casefold())
                assert 'VBMatrix In 2' in mix['name'] and not mix['default'], mix
                assert mix['mixRate'] == 48000 and mix['channels'] == 6 and mix['mixChannelMask'] == 0x3f, mix
            request(desktop, ADMIN, {'action': 'enable', 'address': '127.0.0.1', 'port': mobile})

            def pair():
                code = request(desktop, ADMIN, {'action': 'code'})['code']
                return request(mobile, API + '/pair', {'code': code, 'name': 'PCM contract'})['token']

            owner, other = pair(), pair()
            assert request(mobile, API + '/status', token=owner)['rtanetPcm']
            reject_declared(mobile, RTA + 'frames', 20_000)
            reject_declared(mobile, RTA + 'frames', 20_000, 'f' * 64)
            reject_declared(mobile, RTA + 'stop', 20_000, owner)
            reject_declared(mobile, RTA + 'frames', 65_537, owner)
            results = []
            for bits in ((24,) if shared_virtual else (16, 24, 32)):
                files = wire / str(bits)
                start = (files / 'start.rta').read_bytes()
                frames = sorted(files.glob('frames-*.rta'))
                request(mobile, RTA + 'start', start, expected=401)
                started = request(mobile, RTA + 'start', start, owner)
                assert started['bits'] == bits and started['maxBatchBytes'] == 65_536, started
                request(mobile, RTA + 'start', start, other, expected=409)
                first = frames[0].read_bytes()
                if shared_virtual:
                    first = silent_packets(first)
                request(mobile, RTA + 'frames', first, other, expected=404)
                tampered = bytearray(first)
                tampered[8] ^= 1
                request(mobile, RTA + 'frames', bytes(tampered), owner, expected=400)
                request(mobile, RTA + 'stop', struct.pack('<I', 999), owner, expected=409)
                for frame in frames:
                    body = frame.read_bytes()
                    request(mobile, RTA + 'frames', silent_packets(body) if shared_virtual else body, owner)
                request(mobile, RTA + 'frames', (files / 'end.rta').read_bytes(), owner)

                def finished():
                    state = request(mobile, RTA + 'status', token=owner)
                    if state['state'] in ('failed', 'stopped'):
                        raise AssertionError(state)
                    return state if state['state'] == 'finished' else None
                status = wait_for(finished)
                expected = (files / 'pcm.raw').read_bytes()
                if shared_virtual:
                    expected = bytes(len(expected))
                    assert 'VBMatrix In 2' in status['output'] and '2→6' in status['output'], status
                    assert status['channels'] == 2 and status['outputChannels'] == 6, status
                    assert status['outputChannelMask'] == 0x3f, status
                else:
                    assert status['output'] == 'Null', status
                assert status['exactOutput'] is False, status
                assert status['receivedFrames'] == status['renderedFrames'] == len(expected) // (2 * (bits // 8)), status
                assert status['transportPcmFnv64'] == fnv64(expected), status
                results.append(status)

            short = wire / '16'
            start = (short / 'start.rta').read_bytes()
            test_bits = 24 if shared_virtual else 16
            clip = wire / str(test_bits) / 'start.rta'
            tiny_start = clip.read_bytes()
            fmt = list(struct.unpack('<IHHIQIHHHHII', tiny_start))
            pcm = bytes(64 * 2 * (test_bits // 8))
            fmt[2], fmt[8], fmt[9] = 0, 64, len(pcm)
            assert request(mobile, RTA + 'start', tiny_start, owner)['state'] == 'starting'
            queued = request(mobile, RTA + 'frames', struct.pack('<IHHIQIHHHHII', *fmt) + pcm, owner)
            assert queued['state'] == 'starting' and queued['renderedFrames'] == 0, queued
            fmt[2], fmt[3], fmt[4], fmt[8], fmt[9] = 2, 1, 64, 0, 0
            request(mobile, RTA + 'frames', struct.pack('<IHHIQIHHHHII', *fmt), owner)
            compact = wait_for(finished)
            assert compact['renderedFrames'] == compact['receivedFrames'] == 64, compact
            assert compact['transportPcmFnv64'] == fnv64(pcm), compact
            minimum = None
            shared_clock = None

            def packet(rate, channels, bits, flags, seq, pos, count=0):
                payload = bytes(count * channels * (bits // 8))
                return struct.pack('<IHHIQIHHHHII', 0x4e415452, 1, flags, seq, pos, rate,
                                   channels, bits, count, len(payload), 124, 0) + payload

            if not shared_virtual:
                request(mobile, RTA + 'start', packet(8000, 1, 16, 1, 0, 0), owner)
                would_never_fit = b''.join(packet(8000, 1, 16, 0, n, n * 128, 128) for n in range(70))
                request(mobile, RTA + 'frames', would_never_fit, owner, expected=400)
                first = b''.join(packet(8000, 1, 16, 0, n, n * 128, 128) for n in range(25))
                request(mobile, RTA + 'frames', first, owner)
                wait_for(lambda: request(mobile, RTA + 'status', token=owner)['renderedFrames'] == 3200)
                time.sleep(.18)
                second = b''.join(packet(8000, 1, 16, 0, n, n * 128, 128) for n in range(25, 50))
                refill_start = time.monotonic()
                request(mobile, RTA + 'frames', second, owner)
                request(mobile, RTA + 'frames', packet(8000, 1, 16, 2, 50, 6400), owner)
                minimum = wait_for(finished)
                assert minimum['receivedFrames'] == minimum['renderedFrames'] == 6400, minimum
                assert minimum['transportPcmFnv64'] == fnv64(bytes(12800)), minimum
                assert minimum['sourceWaitEvents'] >= 1 and minimum['sourceWaitUs'] >= 120_000, minimum
                minimum['refillPlaybackMs'] = int((time.monotonic() - refill_start) * 1000)
                assert minimum['refillPlaybackMs'] >= 370, minimum
            else:
                full_frames = 186000
                began = time.monotonic()
                request(mobile, RTA + 'start', packet(48000, 2, 24, 1, 0, 0), owner)
                seq, pos = 0, 0
                while pos < full_frames:
                    body = bytearray()
                    for _ in range(81):
                        count = min(128, full_frames - pos)
                        if not count:
                            break
                        body.extend(packet(48000, 2, 24, 0, seq, pos, count))
                        seq += 1
                        pos += count
                    while not request(mobile, RTA + 'frames', body, owner, expected=(200, 429))['ok']:
                        if time.monotonic() - began > 10:
                            raise AssertionError('Shared renderer never made enough queue room')
                        time.sleep(.01)
                request(mobile, RTA + 'frames', packet(48000, 2, 24, 2, seq, pos), owner)
                shared_clock = wait_for(finished)
                shared_clock.update(elapsedMs=int((time.monotonic() - began) * 1000), nominalMs=3875)
                assert shared_clock['renderedFrames'] == shared_clock['receivedFrames'] == full_frames, shared_clock
                assert shared_clock['transportPcmFnv64'] == fnv64(bytes(full_frames * 6)), shared_clock
                assert shared_clock['sourceWaitEvents'] == shared_clock['sharedEmptyPaddingEvents'] == 0, shared_clock
                assert 3675 <= shared_clock['elapsedMs'] <= 4875, shared_clock
            request(mobile, RTA + 'start', start, owner)
            request(mobile, RTA + 'stop', struct.pack('<I', 124), owner)
            wait_for(lambda: request(mobile, RTA + 'status', token=owner)['state'] == 'stopped')
            request(mobile, RTA + 'start', start, owner)
            request(mobile, API + '/revoke', {}, owner)
            request(mobile, RTA + 'status', token=owner, expected=401)
            wait_for(lambda: not request(desktop, '/api/status')['playing'])
            request(desktop, ADMIN, {'action': 'disable'})
            assert request(desktop, ADMIN)['enabled'] is False
            evidence = {'nullOnly': not shared_virtual, 'silentVirtualOnly': shared_virtual, 'liveMix': mix,
                        'formatResults': results, 'shortEof': compact, 'minimumFormat': minimum,
                        'sharedPacing': shared_clock,
                        'checks': ['paired owner', 'other token refused', 'sequence damage refused',
                                   'wrong stream stop refused', 'explicit stop', 'revoke', 'disabled listener']}
            (root / 'results.json').write_text(json.dumps(evidence, indent=2) + '\n', encoding='utf-8')
            print(f'RTANET_PASS formats={len(results)} path={root}')
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=6)


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('--exe', type=Path, required=True)
    p.add_argument('--wire', type=Path, required=True)
    p.add_argument('--run-root', type=Path, required=True)
    p.add_argument('--shared-virtual', action='store_true')
    args = p.parse_args()
    verify(args.exe, args.wire, args.run_root, args.shared_virtual)
