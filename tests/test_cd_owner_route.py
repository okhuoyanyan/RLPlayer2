"""Run the real player routing with PCM null, fake WinMM, and a synthetic CDDA read/render loop."""
import http.client
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from urllib.parse import urlencode
import wave


def private_port():
    with socket.socket() as control:
        control.bind(('127.0.0.1', 0))
        return control.getsockname()[1]


def run(binary, fixture):
    with tempfile.TemporaryDirectory(prefix='rlp-cd-owner-') as folder:
        folder = Path(folder)
        exe = folder / 'rtaweb.exe'
        shutil.copyfile(binary, exe)
        track = folder / 'digital.wav'
        with wave.open(str(track), 'wb') as audio:
            audio.setparams((2, 2, 44100, 0, 'NONE', ''))
            audio.writeframes(bytes(44100 * 4 * 12))
        settings_text = 'backend=null\nvolume=-120\nrate=src\nmetaon=0\n'
        if fixture == 'pcm':
            settings_text += 'device=fixture-missing-saved-endpoint\n'
        (folder/'rlplayer-settings.conf').write_text(settings_text,
                                                        encoding='utf-8')
        port = private_port()

        def request(path, args=None, *, target=None, token=None):
            conn = http.client.HTTPConnection('127.0.0.1', target or port, timeout=8)
            headers = {'Content-Type': 'application/x-www-form-urlencoded'}
            if token:
                headers['Authorization'] = 'Bearer ' + token
            try:
                conn.request('GET' if args is None else 'POST', path,
                             None if args is None else urlencode(args), headers)
                result = conn.getresponse()
                return result.status, json.loads(result.read())
            finally:
                conn.close()

        def await_status(holds):
            state = {}
            for _ in range(80):
                try:
                    _, state = request('/api/status')
                    if holds(state):
                        return state
                except OSError:
                    pass
                time.sleep(.08)
            raise AssertionError(('private null instance did not reach desired state', state))

        with (folder/'console.log').open('wb') as output:
            child = subprocess.Popen([str(exe), '--port', str(port)], cwd=folder,
                    stdout=output, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW,
                    env=dict(os.environ, RTA_NO_DEVICE='1', RTA_NET_TESTS='0', RLPLAYER_GPU='off',
                             RLPLAYER_CD_TEST_MCI='1' if fixture == 'mci' else '0',
                             RLPLAYER_CD_TEST_PCM='1' if fixture == 'pcm' else '0'))
            try:
                await_status(lambda s: s['ok'])
                settings = dict(backend='null', rate='src', volume='-120', crossfeed='1', dacbits='24')
                code, started = request('/api/play', dict(file=str(track), **settings))
                assert code == 200 and started['ok'], started
                before = await_status(lambda s: s['current'] == str(track) and s['playing'] and s['pos'] > .25)
                assert before['crossfeed'] and before['outBits'] == 24, before
                state_file = folder/'rlplayer-settings.conf'
                before_settings = state_file.read_bytes()
                queue = request('/api/queue')[1]
                def cd_args(number=1, drive='X'):
                    return dict(file=f'{drive}:\\Track{number:02d}.cda', **settings)

                if not fixture:
                    for number in (1, 1, 2):
                        code, cd = request('/api/play', cd_args(number))
                        assert code == 409 and cd.get('cd') is True and '离线回归' in cd['error'], (code, cd)
                    after = await_status(lambda s: s['playing'] and s['pos'] > before['pos'])
                    assert after['current'] == before['current'] and not after['cd']
                    assert request('/api/queue')[1] == queue and state_file.read_bytes() == before_settings
                    print('PASS: inherited DSP routes to CD but offline safety prevents actual device access')
                    return
                if fixture == 'pcm':
                    def play_cd(number=1, *, device='fixture-selected', backend='wasapi'):
                        args = dict(settings, backend=backend, file=f'X:\\cache-44-Track{number:02d}.cda')
                        if device is not None:
                            args['device'] = device
                        return request('/api/play', args)

                    for output_error in (play_cd(device=None), play_cd(backend='asio')):
                        code, reply = output_error
                        assert code == 409 and not reply['ok'] and reply['cd'], reply
                    assert 'fixture-missing-saved-endpoint' in play_cd(device=None)[1]['error']
                    still_digital = await_status(lambda s: not s['cd'] and s['pos'] > before['pos'])
                    assert still_digital['current'] == before['current'] and still_digital['playing']

                    code, failed = play_cd(device='fixture-no-stream')
                    assert code == 409 and not failed['ok'] and 'fixture-no-stream' in failed['error'], failed
                    assert not request('/api/status')[1]['cd']
                    code, stalled = play_cd(device='fixture-stalled')
                    assert code == 409 and '播放头没有继续前进' in stalled['error'], stalled
                    assert not request('/api/status')[1]['cd']

                    code, started = play_cd(device='FiXtUrE-SeLeCtEd')
                    assert code == 200 and started['cdOutputEndpoint'] == 'fixture-selected', started
                    playing = await_status(lambda s: s['cd'] and s['pos'] > .12)
                    assert playing['cdTitle'] == 'Track01.cda' and playing['cdTransport'] == 'cdda', playing
                    assert playing['outBackend'] == 'wasapi-exclusive' and playing['outAccess'] == 'exclusive', playing
                    assert playing['seekWritable'] and playing['cdCanSeek'] and not playing['outShared'], playing
                    assert playing['volumeWritable'] and playing['volumeDbObserved'] == -120, playing
                    assert request('/api/volume?db=-60', {})[1]['db'] == -60
                    await_status(lambda s: s['cd'] and s['volumeDbObserved'] == -60)
                    signal = request('/api/signal')[1]['path']
                    assert signal['cdTitle'] == 'Track01.cda' and signal['cdCanSeek'], signal
                    assert signal['outRate'] == 44100 and signal['cdOutputEndpoint'] == 'fixture-selected', signal
                    assert signal['volume'] == -60 and signal['bitPerfect'] == 'no', signal
                    for fraction in (float('nan'), float('inf')):
                        assert request('/api/seek', {'pos': fraction})[0] == 400
                    code, moved = request('/api/seek', {'pos': '.24567891', 'ifRevision': playing['cdRevision']})
                    assert code == 200 and 7.37 < moved['pos'] < 7.6 and not moved['paused'], moved
                    await_status(lambda s: s['pos'] > moved['pos'] + .15)
                    assert request('/api/pause?on=1', {})[1]['ok']
                    code, moved = request('/api/seek?pos=0.53125', {})
                    assert code == 200 and abs(moved['pos'] - 15.9375) < .0001 and moved['paused'], moved
                    pause = request('/api/status')[1]
                    time.sleep(.25)
                    frozen = request('/api/status')[1]
                    assert frozen['cdRenderedFrames'] == pause['cdRenderedFrames'] and frozen['pos'] == pause['pos'], frozen
                    assert frozen['cdOutputEndpoint'] == 'fixture-selected'
                    assert request('/api/seek?pos=-2', {})[1]['pos'] == 0
                    assert request('/api/pause?on=0', {})[1]['ok']
                    await_status(lambda s: s['pos'] > .12 and not s['paused'])

                    for number, direction in ((2, 1), (3, 1), (2, -1)):
                        code, switched = request(f'/api/skip?dir={direction}', {})
                        assert code == 200 and switched['cdTitle'] == f'Track{number:02d}.cda', switched
                        assert switched['cdOutputEndpoint'] == 'fixture-selected', switched
                        skipped = await_status(lambda s: s['cdTrack'] == number and s['pos'] > .12)
                        assert skipped['startDb'] == skipped['volDb'] == -60, skipped
                    assert request('/api/seek', {'pos': '.5', 'ifRevision': playing['cdRevision']})[0] == 409

                    remote = private_port()
                    assert remote != port
                    admin = '/api/mobile-admin'
                    api = '/api/mobile/v1'
                    assert request(admin, dict(action='enable', address='127.0.0.1', port=remote))[1]['enabled']
                    code = request(admin, {'action': 'code'})[1]['code']
                    token = request(api + '/pair', dict(code=code, name='CD seek fixture'), target=remote)[1]['token']
                    mobile = request(api + '/status', target=remote, token=token)[1]
                    assert mobile['seekWritable'] and mobile['cdCanSeek'] and not mobile['handoffAvailable'], mobile
                    assert mobile['sourceName'] == mobile['title'] == 'Track02.cda', mobile
                    assert mobile['id'] != mobile['title'] and not mobile['artist'] and not mobile['album'], mobile
                    assert mobile['cdOutputEndpoint'] == 'fixture-selected', mobile
                    command = dict(action='seek', seconds='4.123', id=mobile['id'], ifRevision=mobile['handoffRevision'])
                    assert request(api + '/command', command, target=remote)[0] == 401
                    assert request(api + '/command', dict(command, id='old-track'), target=remote, token=token)[0] == 409
                    assert request(api + '/command', dict(command, ifRevision='0'), target=remote, token=token)[0] == 409
                    code, mobile_seek = request(api + '/command', command, target=remote, token=token)
                    assert code == 200 and 4.123 <= mobile_seek['pos'] < 4.3, mobile_seek
                    remote_volume = dict(command, action='volume', db='-67')
                    code, changed = request(api + '/command', remote_volume, target=remote, token=token)
                    assert code == 200 and changed['db'] == -67, changed
                    await_status(lambda s: s['cd'] and s['volumeDbObserved'] == -67)
                    assert request(api + '/command', dict(remote_volume, id='old-track'), target=remote, token=token)[0] == 409
                    assert request(api + '/command', dict(remote_volume, ifRevision='0'), target=remote, token=token)[0] == 409
                    assert request('/api/volume', {'db': '-30', 'ifRevision': '0'})[0] == 409
                    assert request('/api/status')[1]['volumeDbObserved'] == -67
                    assert request('/api/pause?on=1', {})[1]['ok']
                    assert request('/api/seek?pos=2', {})[1]['pos'] == 30.0
                    assert request('/api/pause?on=0', {})[1]['ok']
                    ended = await_status(lambda s: s['cd'] and not s['playing'])
                    assert ended['pos'] == ended['dur'] and not ended['seekWritable'], ended
                    assert request('/api/seek?pos=0.5', {})[0] == 409

                    code, shared = play_cd(device='', backend='wasapi-shared')
                    assert code == 200 and shared['cdOutputEndpoint'] == 'fixture-default', shared
                    alternate = await_status(lambda s: s['cd'] and s['pos'] > .12)
                    assert alternate['seekWritable'] and alternate['outShared'], alternate
                    code, asio = play_cd(device='FIXTURE-ASIO', backend='asio')
                    assert code == 200 and asio['cdOutputEndpoint'] == 'fixture-asio', asio
                    asio_state = await_status(lambda s: s['seekWritable'] and s['pos'] > .12)
                    assert asio_state['outBackend'] == 'asio' and not asio_state['outShared'], asio_state
                    assert request('/api/pause?on=1', {})[1]['ok']
                    pause_asio = request('/api/status')[1]
                    assert pause_asio['paused']
                    assert request('/api/pause?on=0', {})[1]['ok']
                    await_status(lambda s: s['pos'] > pause_asio['pos'] + .12)
                    assert request('/api/pause?on=1', {})[1]['ok']
                    assert request('/api/seek?pos=0.45321', {})[1]['paused']
                    assert request('/api/pause?on=0', {})[1]['ok']
                    await_status(lambda s: s['pos'] > 13.7)
                    code, asio_next = request('/api/skip?dir=1', {})
                    assert code == 200 and asio_next['cdOutputEndpoint'] == 'fixture-asio', asio_next
                    await_status(lambda s: s['cdTrack'] == 2 and s['outBackend'] == 'asio' and s['pos'] > .12)
                    assert request('/api/stop', {})[1]['ok']
                    assert request('/api/queue')[1] == queue and state_file.read_bytes() == before_settings
                    print('PASS: CDDA output checked every sample around seek; WASAPI and ASIO routing, output failure, bounds, and paired seek/volume verified')
                    return

                result = request('/api/play', cd_args(4))[1]
                assert not result['ok'] and '第 4 轨' in result['error'], result
                assert '当前数字曲目仍在播放' in result['error'], result
                after_invalid = await_status(lambda s: s['current'] == str(track) and s['playing']
                                              and s['pos'] > before['pos'])
                assert not after_invalid['cd'] and after_invalid['crossfeed']
                assert request('/api/queue')[1] == queue and state_file.read_bytes() == before_settings

                def expect_cd(number):
                    state = await_status(lambda s:s['cd'] and s['cdTrack']==number and s['pos'] > .12)
                    assert state['cdTracks']==3 and state['playing'] and state['current']==cd_args(number)['file']
                    assert state['cdNoDsp'] and state['cdSourceRate']==44100 and not state['cdClockVerified']
                    assert state['bitPerfect']=='unknown' and not state['gpuUsed'] and not state['crossfeed']
                    assert state['cdTransport']=='mci' and state['outRate']==0 and state['outBits']==0
                    assert not state['outShared'] and not state['cdOutputEndpoint'] and not state['resample']
                    assert not state['volumeWritable'] and state['dsd']==0
                    signal=request('/api/signal')[1]
                    assert signal['cd'] and signal['cdNoDsp'] and signal['codec']=='CD-DA'
                    assert signal['inRate']==44100 and signal['inBits']==16 and signal['outRate']==0
                    assert not signal['gpuUsed'] and not signal['eq'] and not signal['resample']
                    assert signal['path']['cdTransport']=='mci' and signal['path']['bitPerfect']=='unknown'
                    assert signal['path']['outRate']==signal['outRate']

                    return state

                code, cd = request('/api/play',cd_args())
                assert code==200 and cd['ok']
                expect_cd(1)
                assert request('/api/pause?on=1',{})[1]['ok']
                paused = await_status(lambda s:s['cd'] and s['paused'])
                time.sleep(.3)
                frozen = request('/api/status')[1]
                assert frozen['cdTrack'] == 1 and frozen['paused'] and frozen['pos'] == paused['pos'], frozen
                assert request('/api/pause?on=0',{})[1]['ok']
                advanced = await_status(lambda s:s['cd'] and s['cdTrack'] == 1 and not s['paused']
                                        and s['cdRawMode'] == 'playing' and s['pos'] > paused['pos'] + .35)
                assert advanced['pos'] < paused['pos'] + 2, advanced
                assert request('/api/play',dict(file=str(track),**settings))[1]['ok']
                resumed_digital = await_status(lambda s:not s['cd'] and s['playing'] and s['pos'] > .25)
                assert resumed_digital['outRate'] == 44100 and resumed_digital['outBits'] == 24, resumed_digital
                assert resumed_digital['crossfeed'] and not resumed_digital['cdTransport']
                assert resumed_digital['cdRenderedFrames'] == 0 and not resumed_digital['cdOutputEndpoint']
                assert request('/api/play',cd_args())[1]['ok']
                expect_cd(1)
                assert request('/api/skip?dir=1',{})[1]['ok']
                expect_cd(2)
                code, seek = request('/api/seek?pos=0.5',{})
                assert code == 409 and not seek['ok'] and seek['cd'] and '不支持进度条定位' in seek['error'], seek
                result=request('/api/play',cd_args(4))[1]
                assert not result['ok'] and '第 4 轨' in result['error'],result
                assert '当前数字曲目仍在播放' not in result['error'],result
                assert request('/api/play',dict(file=str(track),**settings))[1]['ok']
                before_slow = await_status(lambda s:not s['cd'] and s['playing'] and s['pos'] > .9)
                started_at = time.monotonic()
                result=request('/api/play',cd_args(drive='Z'))[1]
                assert not result['ok'] and '响应超时' in result['error'],result
                assert 5.0 < time.monotonic()-started_at < 7.5
                progressed=await_status(lambda s:not s['cd'] and s['playing']
                                        and s['pos'] > before_slow['pos'] + 5.0)
                assert progressed['current']==str(track)
                assert request('/api/queue')[1] == queue and state_file.read_bytes() == before_settings
                print('PASS: simulated MCI CD > real null WAV > same CD > next CD; missing track and late CD cannot take ownership')
            finally:
                try: request('/api/quit', {})
                except OSError: pass
                try: child.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    child.terminate()
                    child.wait(timeout=5)


if __name__ == '__main__':
    binary=Path(sys.argv[1]).resolve()
    run(binary, None)
    run(binary, 'mci')
    run(binary, 'pcm')
