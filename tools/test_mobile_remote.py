"""Desktop mobile v1 contract smoke using a fresh loopback instance and silent test audio."""
from concurrent.futures import ThreadPoolExecutor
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
import urllib.parse
import wave

API = '/api/mobile/v1'
DEFAULT = '/api/mobile-admin'

def port():
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        return probe.getsockname()[1]

def main(exe):
    root = Path(tempfile.mkdtemp(prefix='rlplayer-mobile35-'))
    binary = root / 'rtaweb.exe'
    shutil.copyfile(exe, binary)
    (root / 'rlplayer-settings.conf').write_text('backend=null\nvolume=-120\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\n', encoding='utf8')
    music = root / 'library'
    music.mkdir()
    song = music / '随机波形 - 验收.wav'
    with wave.open(str(song), 'wb') as wav:
        wav.setparams((2, 2, 44100, 0, 'NONE', ''))
        wav.writeframes(bytes(44100 * 36 * 4))
    shutil.copyfile(song, music / '第二个队列样本.wav')
    desktop, remote = port(), port()
    if desktop == remote or 8899 in (desktop, remote):
        raise RuntimeError('Test requires two private ports')

    def request(server, path, body=None, token=None, expected=200, extra=None):
        conn = http.client.HTTPConnection('127.0.0.1', server, timeout=4)
        headers = {'Host': f'127.0.0.1:{server}', 'Connection': 'close'}
        if body is not None:
            headers['Content-Type'] = 'application/x-www-form-urlencoded'
        if token:
            headers['Authorization'] = 'Bearer ' + token
        if extra:
            headers.update(extra)
        try:
            conn.request('GET' if body is None else 'POST',path,
                         None if body is None else urllib.parse.urlencode(body).encode(),headers)
            response = conn.getresponse()
            raw = response.read()
            try: value = json.loads(raw)
            except (ValueError, UnicodeDecodeError): value = raw
            if response.status not in (expected if isinstance(expected, tuple) else (expected,)):
                raise AssertionError((path,response.status,expected,value))
            return value
        finally:
            conn.close()

    with (root/'console.log').open('wb') as log:
        child = subprocess.Popen([str(binary),'--port',str(desktop)],cwd=root,stdout=log,
                    stderr=subprocess.STDOUT,creationflags=subprocess.CREATE_NO_WINDOW,
                    env=dict(os.environ,RTA_NET_TESTS='0',RLPLAYER_GPU='off'))
        try:
            for i in range(60):
                try: request(desktop, '/api/status'); break
                except OSError: time.sleep(.1)
            assert request(desktop, DEFAULT)['enabled'] is False
            request(desktop, '/api/lib/roots', {'add':str(music)})
            request(desktop, '/api/lib/scan', {})
            assert request(desktop, DEFAULT, {'action':'enable','address':'127.0.0.1','port':remote})['enabled']
            assert request(remote, API+'/hello')['version']=='3.5.0'
            request(remote, API+'/status', expected=401)
            request(remote, '/api/status', expected=401)
            request(remote, DEFAULT, {'action':'code'}, expected=401)
            request(remote, API+'/pair', {'code':'000000'}, expected=403)
            code = request(desktop, DEFAULT, {'action':'code'})['code']
            request(remote, API+'/pair', {'code':code}, expected=403,
                    extra={'Origin':'http://example.test'})
            token = request(remote, API+'/pair', {'code':code,'name':'Desktop contract QA'})['token']
            request(remote, API+'/pair', {'code':code}, expected=403)
            request(remote, '/api/status', token=token, expected=404)
            request(remote, '/api/cover?file=C%3A%5CWindows%5Cwin.ini', token=token, expected=404)
            for i in range(60):
                items=request(remote,API+'/library?q='+urllib.parse.quote('验收')+'&limit=1',token=token)['items']
                if items: break
                time.sleep(.1)
            item=items[0]
            rid=item['id']
            other=request(remote,API+'/library?q='+urllib.parse.quote('第二个'),token=token)['items'][0]['id']
            added=request(remote,API+'/queue',{'action':'append','id':rid},token)
            both=request(remote,API+'/queue',{'action':'append','id':other},token)
            assert [row['id'] for row in both['items']]==[rid,other]
            bad={'action':'remove','index':0,'id':rid,'revision':added['revision']}
            request(remote,API+'/queue',bad,token,expected=409)
            moving={'action':'move','index':1,'to':0,'id':other,'revision':both['revision']}
            moved=request(remote,API+'/queue',moving,token)
            assert [row['id'] for row in moved['items']]==[other,rid]
            removal={'action':'remove','index':0,'id':other,'revision':moved['revision']}
            emptied=request(remote,API+'/queue',removal,token)
            assert [row['id'] for row in emptied['items']]==[rid]
            assert 'path' not in item and item['sourceName']==song.name
            request(remote,API+'/favorites',{'action':'add','id':rid},token)
            assert request(remote,API+'/favorites',token=token)['items'][0]['id']==rid
            request(remote,API+'/favorites',{'action':'remove','id':rid},token)
            original=request(remote,API+'/studio',token=token)
            renamed=request(remote,API+'/studio',{'action':'rename','slot':'B','name':'离线验收'},token)
            assert original['active']==renamed['active'] and renamed['slots'][1]['name']=='离线验收'
            live_before = request(desktop,'/api/workbench/state')
            old = request(desktop,'/api/workbench/profile',
                          {'action':'save','id':'A','filter':'poly-sinc-short-mp'})
            assert old['ok'] and request(desktop,'/api/workbench/state')['settings']['filter'] == live_before['settings']['filter']
            initial_peq = renamed['slots'][1]['peq']
            quiet_peq = dict(initial_peq, preamp=-2)
            saved=request(remote,API+'/studio',{'action':'save','slot':'B','filter':'poly-sinc-short-mp','backend':'null',
                          'peq':json.dumps(quiet_peq),'ifPeq':json.dumps(initial_peq,sort_keys=True)},token)
            assert saved['ok'] and saved['active']=='A' and saved['slots'][1]['settings']['filter']=='poly-sinc-short-mp'
            assert saved['slots'][1]['peq']['preamp']==-2
            assert request(desktop,'/api/workbench/state')['peq']['preamp']==live_before['peq']['preamp']
            played=request(remote,API+'/command',{'action':'play','id':rid},token)
            assert played['ok'],played
            def await_state(cond):
                for i in range(80):
                    state=request(remote,API+'/status',token=token)
                    if cond(state): return state
                    time.sleep(.1)
                raise AssertionError(state)
            actual=await_state(lambda s:s['id']==rid and s['playing'] and s['dur']>35.9 and s['outRate']==44100)
            assert actual['volDb']==-120
            applied=request(remote,API+'/studio',{'action':'apply','slot':'B'},token)
            assert applied['ok'] and applied['active']=='B'
            baseline = applied['slots'][1]['peq']
            def competing(preamp):
                return request(remote,API+'/studio',{'action':'save','slot':'B',
                    'peq':json.dumps(dict(baseline,preamp=preamp)),
                    'ifPeq':json.dumps(baseline,sort_keys=True,separators=(',',':'))},token,expected=(200,409))
            with ThreadPoolExecutor(max_workers=2) as pool:
                both = list(pool.map(competing,(-4,-5)))
            assert sum(1 for result in both if result['ok'])==1, both
            winner = next(result for result in both if result['ok'])['slots'][1]['peq']['preamp']
            assert winner in (-4,-5)
            live = request(desktop,'/api/workbench/state')
            assert live['peq']['preamp']==winner and live['playing']
            stale = request(remote,API+'/studio',{'action':'save','slot':'B','peq':json.dumps(quiet_peq),
                            'ifPeq':json.dumps(baseline)},token,expected=409)
            assert not stale['ok'] and request(desktop,'/api/workbench/state')['peq']['preamp']==winner
            legacy = request(remote,API+'/studio',{'action':'save','slot':'B','name':'仍兼容旧客户端',
                             'peq':json.dumps(dict(baseline,preamp=-6))},token)
            assert legacy['ok'] and legacy['slots'][1]['name']=='仍兼容旧客户端'
            assert request(desktop,'/api/workbench/state')['peq']['preamp']==-6
            request(remote,API+'/command',{'action':'pause'},token)
            await_state(lambda s:s['paused'])
            request(remote,API+'/command',{'action':'seek','seconds':'5.3'},token)
            request(remote,API+'/command',{'action':'resume'},token)
            await_state(lambda s:s['playing'] and not s['paused'] and abs(s['pos']-5.3)<1.0)
            for action,fields in [('repeat',{'mode':'1'}),('shuffle',{'enabled':'1'}),('volume',{'db':'-120'}),('stop',{})]:
                result=request(remote,API+'/command',dict(action=action,**fields),token)
                assert result['ok'],result
            request(remote,API+'/revoke',{},token)
            request(remote,API+'/status',token=token,expected=401)
            assert request(desktop,DEFAULT,{'action':'disable'})['enabled'] is False
            print(json.dumps({'result':'PASS','workspace':str(root),'monoOrStereo':'stereo','decoderRate':actual['outRate'],
                              'auth':True,'library':True,'favorites':True,'queue':True,'studio':True,'studioInactiveSaveOnly':True,'studioActiveApplied':True,'concurrentPeqGuard':True,'legacyStudio':True,'transport':True},
                             ensure_ascii=False))
        finally:
            child.terminate()
            child.wait(timeout=8)

if __name__=='__main__':
    main(Path(sys.argv[1]).resolve())

