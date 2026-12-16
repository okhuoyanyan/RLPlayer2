"""Exercise authenticated PC-library audio without opening an audio device."""

import http.client
import hashlib
import hmac
import json
import os
from pathlib import Path
import shutil
import secrets
import sys
from urllib.parse import urlencode

from test_cloud_library_views import dav_fixture, local_index, register, scan, select
from test_cloud_range_playback import FLAC_TRACK, TRACK, SIZE, backend, fixture_bytes, free_port, short_test_directory, wait_for


def call(port, path, *, form=None, token=None, method=None, headers=None):
    headers = dict(headers or {})
    if form is not None:
        headers['Content-Type'] = 'application/x-www-form-urlencoded'
    if token:
        headers['Authorization'] = 'Bearer ' + token
    connection = http.client.HTTPConnection('127.0.0.1', port, timeout=15)
    try:
        connection.request(method or ('GET' if form is None else 'POST'), '/api/mobile/v1' + path,
                           None if form is None else urlencode(form), headers)
        response = connection.getresponse()
        return response.status, {key.lower(): value for key, value in response.getheaders()}, response.read()
    finally:
        connection.close()


def paired(api, port):
    assert api('/api/mobile-admin', {'action': 'enable', 'address': '127.0.0.1', 'port': port})['enabled']
    request = {'request': secrets.token_hex(32), 'name': 'Mobile Library Audio QA'}
    status, _, body = call(port, '/pairrequest', form=request)
    assert status == 200 and json.loads(body)['state'] == 'pending'
    pending, = api('/api/mobile-admin')['pending']
    assert api('/api/mobile-admin', {'action': 'approve', 'id': pending['id']})['ok']
    status, _, body = call(port, '/pairresult', form=request)
    assert status == 200 and json.loads(body)['state'] == 'approved'
    return json.loads(body)


def source_response(port, path, token, start, end, total, expected):
    status, headers, body = call(port, path, token=token, headers={'Range': f'bytes={start}-{end}'})
    assert status == 206, f'Paired library source returned HTTP {status}, expected 206'
    assert headers['content-range'] == f'bytes {start}-{end}/{total}', headers
    assert headers['accept-ranges'] == 'bytes' and int(headers['content-length']) == len(expected)
    assert body == expected, 'Library source changed the requested audio bytes'


def main(executable):
    if os.environ.get('RTA_NO_DEVICE') != '1' or os.environ.get('RTA_NET_TESTS') != '0':
        raise RuntimeError('Use the isolated Windows runner with audio devices and LAN discovery disabled')
    with short_test_directory('pc-remote-audio-') as folder, dav_fixture() as fixture:
        private = Path(folder)
        for name in ('rtaweb.exe', 'rlcloud.dll', 'ffmpeg.exe', 'ffprobe.exe'):
            src = executable.with_name(name)
            if src.is_file():
                shutil.copyfile(src, private / name)
        (private / 'rlplayer-settings.conf').write_text(
            'backend=null\nvolume=-120\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\nisp=0\n', encoding='utf8')
        local_index(private)
        env = {**os.environ, 'RLPLAYER_CLOUDCORE_DLL': str(private / 'rlcloud.dll'), 'RLPLAYER_GPU': 'off',
               'RLPLAYER_LIBRARY_DIR': str(private), 'RLPLAYER_UPDATE_DIR': str(private / 'update')}
        env.pop('RLPLAYER_CLOUDCORE_CONF', None)
        with backend(private, env) as api:
            account = register(api, fixture, '隔离网盘音频')
            select(api, account, TRACK)
            select(api, account, FLAC_TRACK)
            assert scan(api, account) == 2
            port = free_port()
            authorization = paired(api, port)
            token = authorization['token']

            def mobile(path, form=None):
                status, _, body = call(port, path, form=form, token=token)
                assert status == 200, (path, status)
                return json.loads(body)

            hello = mobile('/hello')
            challenge = secrets.token_hex(32)
            status, _, body = call(port, '/trust', form={'id': authorization['id'], 'challenge': challenge})
            expected_proof = hmac.digest(
                token.encode(), f"RLNet/v1/{hello['computerId']}/{challenge}".encode(), hashlib.sha256
            ).hex()
            assert status == 200 and hmac.compare_digest(json.loads(body)['proof'], expected_proof)
            library = mobile('/library?' + urlencode({'q': '同名'}))
            row, = library['items']
            by_id = '/source?' + urlencode({'id': row['id']})
            assert call(port, by_id, headers={'Range': 'bytes=0-3'})[0] == 401
            source_response(port, by_id, token, 0, 31, SIZE, fixture_bytes(0, 32))
            assert hello['libraryAudio'] and hello['libraryAudioPrepare'] and row['libraryAudio'] and 'path' not in row
            assert row['libraryAudioSource'] == 'cloud' and not fixture[0].full_gets
            source_response(port, by_id, token, SIZE - 4, SIZE - 1, SIZE, bytes(4))
            end = 256 * 1024 + 3
            source_response(port, by_id, token, 0, end, SIZE, fixture_bytes(0, end + 1))
            status, headers, data = call(port, by_id, token=token, method='HEAD')
            assert (status, headers['content-type'], headers['content-length'], data) == (200, 'audio/wav', str(SIZE), b'')
            status, headers, _ = call(port, by_id, token=token, headers={'Range': f'bytes={SIZE}-'})
            assert status == 416 and headers['content-range'] == f'bytes */{SIZE}'
            assert call(port, by_id, token=token, headers={'Range': 'bytes=0-1,3-4'})[0] == 416
            assert call(port, by_id, token=token, headers={'Origin': 'http://example.invalid'})[0] == 403
            assert call(port, '/source?id=' + '0' * 16, token=token)[0] == 404
            assert call(port, '/source?' + urlencode({'id': row['id'], 'file': FLAC_TRACK}), token=token)[0] == 400

            local, = mobile('/library?q=Local-000')['items']
            local_file = next(private.glob('*/Local-000.wav')).read_bytes()
            local_path = '/source?id=' + local['id']
            source_response(port, local_path, token, 10, 20, len(local_file), local_file[10:21])
            status, _, data = call(port, local_path, token=token)
            assert status == 200 and data == local_file
            status, _, data = call(port, local_path, token=token, headers={'Range': 'bytes=-4'})
            assert status == 206 and data == local_file[-4:]

            flac, = mobile('/library?q=' + urlencode({'q': '样曲'}).split('=', 1)[1])['items']
            flac_path = '/source?id=' + flac['id']
            expected_flac = fixture[0].flac
            source_response(port, flac_path, token, 3, 200, len(expected_flac), expected_flac[3:201])
            source_response(port, flac_path, token, 200, 250, len(expected_flac), expected_flac[200:251])
            assert fixture[0].full_gets == [FLAC_TRACK], fixture[0].full_gets
            request = {'id': flac['id'], 'action': 'start'}
            assert call(port, '/source/prepare', form=request)[0] == 401
            preparation = mobile('/source/prepare', request)
            job = preparation['job']
            arguments = {'id': flac['id'], 'job': job, 'action': 'status'}
            code = api('/api/mobile-admin', {'action': 'code'})['code']
            second_status, _, second_body = call(port, '/pair', form={'code': code, 'name': 'Other Fixture Device'})
            assert second_status == 200
            other = json.loads(second_body)['token']
            assert call(port, '/source/prepare', form=arguments, token=other)[0] == 404
            assert call(port, '/source/prepare', form={**arguments, 'action': 'cancel'}, token=other)[0] == 404
            preparation = wait_for(lambda: mobile('/source/prepare', arguments), lambda v: v['state'] != 'running')
            assert preparation['state'] == 'ready', preparation.get('error', '')
            assert preparation['bytes'] == preparation['total'] == len(expected_flac)
            assert 'path' not in preparation and not preparation['reused']
            source_response(port, flac_path, token, 57, 109, len(expected_flac), expected_flac[57:110])
            assert fixture[0].full_gets == [FLAC_TRACK, FLAC_TRACK]
            again = mobile('/source/prepare', request)
            assert again['job'] != job
            assert call(port, '/source/prepare', form=arguments, token=token)[0] == 404
            preparation = wait_for(lambda: mobile('/source/prepare', {**arguments, 'job': again['job']}),
                                   lambda v: v['state'] != 'running')
            assert preparation['state'] == 'ready' and preparation['reused']
            assert fixture[0].full_gets == [FLAC_TRACK, FLAC_TRACK]

            print('=== Null 输出，单次观测少于 8 秒，峰值静音，不打开声卡 ===', flush=True)
            assert mobile('/command', {'action': 'play', 'id': row['id']})['ok']
            status = wait_for(lambda: mobile('/status'), lambda s: s['playing'] and s['pos'] > 0)
            assert status['id'] == row['id'] and not status['error'], status
            mobile('/command', {'action': 'stop'})
            saved = mobile('/playlists', {'action': 'create', 'name': 'Cloud QA', 'ifRevision': mobile('/playlists')['revision']})
            playlist = {'id': saved['playlist']['id']}
            saved = mobile('/playlists', {**playlist, 'action': 'append', 'trackId': row['id'], 'ifRevision': saved['revision']})
            assert mobile('/playlists', {**playlist, 'action': 'play', 'ifRevision': saved['revision']})['ok']
            status = wait_for(lambda: mobile('/status'), lambda s: s['playing'] and s['pos'] > 0)
            assert status['id'] == row['id'] and not status['error'], status
            mobile('/command', {'action': 'stop'})
            select(api, account, TRACK, selected=False)
            removed = wait_for(lambda: mobile('/library?' + urlencode({'q': '同名'})), lambda page: not page['items'])
            assert removed['revision'] != library['revision']
            assert call(port, by_id, token=token)[0] == 404
            assert call(port, flac_path, token=token, headers={'Range': 'bytes=0-3'})[0] == 206
            previous_port = port
            port = free_port()
            assert api('/api/mobile-admin', {'action': 'disable'})['ok']
            assert api('/api/mobile-admin', {'action': 'enable', 'address': '127.0.0.1', 'port': port})['enabled']
            try:
                call(previous_port, '/hello')
            except ConnectionRefusedError:
                pass
            else:
                raise AssertionError('old listener still accepts requests after moving ports')
            status, _, body = call(port, '/trust', form={'id': authorization['id'], 'challenge': challenge})
            assert status == 200 and hmac.compare_digest(json.loads(body)['proof'], expected_proof)
            assert call(port, flac_path, token=token, headers={'Range': 'bytes=0-3'})[0] == 206
            assert mobile('/revoke', {})['ok']
            assert call(port, flac_path, token=token)[0] == 401
            print('PC_MOBILE_LIBRARY_AUDIO_PASS: WAV/FLAC bytes, Range/HEAD, trust and revoke, library revisions, PC Null control')


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve())
