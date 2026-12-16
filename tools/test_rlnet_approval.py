"""Exercise RLNet approval with a disposable, silent PC instance."""
import hashlib
import hmac
import http.client
import json
import os
from pathlib import Path
import secrets
import shutil
import socket
import subprocess
import sys
import time
from urllib.parse import urlencode

from project_test_temp import short_test_directory

ADMIN = '/api/mobile-admin'
MOBILE = '/api/mobile/v1'


def free_port():
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        return probe.getsockname()[1]


def call(port, path, form=None, token=None, expect=200, origin=None):
    headers = {'Connection': 'close'}
    if form is not None:
        headers['Content-Type'] = 'application/x-www-form-urlencoded'
    if token:
        headers['Authorization'] = 'Bearer ' + token
    if origin:
        headers['Origin'] = origin
    with_connection = http.client.HTTPConnection('127.0.0.1', port, timeout=5)
    try:
        with_connection.request('GET' if form is None else 'POST', path,
                                None if form is None else urlencode(form), headers)
        reply = with_connection.getresponse()
        body = reply.read()
        assert reply.status == expect, f'{path}: expected {expect}, received {reply.status}'
        return json.loads(body) if reply.getheader('Content-Type').startswith('application/json') else body
    finally:
        with_connection.close()


def wait_ready(port):
    for _ in range(100):
        try:
            return call(port, ADMIN)
        except OSError:
            time.sleep(.10)
    raise RuntimeError('Isolated PC backend did not start')


def run(executable, root, browser, expiry):
    exe = root / 'rtaweb.exe'
    shutil.copyfile(executable, exe)
    (root / 'rlplayer-settings.conf').write_text(
        'backend=null\nvolume=-120\nrate=src\nmetaon=0\nmetallm=0\nanlmaster=0\n', encoding='utf-8')
    local, endpoint = free_port(), free_port()
    assert local != endpoint
    with (root / 'console.log').open('wb') as log:
        def start():
            return subprocess.Popen([str(exe), '--port', str(local)], cwd=root, stdout=log,
                                    stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW,
                                    env=dict(os.environ, TEMP=str(root), TMP=str(root), RLPLAYER_GPU='off'))

        def stop(process):
            if process.poll() is None:
                try:
                    call(local, '/api/quit', {})
                except OSError:
                    pass
                process.wait(timeout=15)

        def admin(action, **form):
            return call(local, ADMIN, {'action': action, **form})

        def mobile(path, form=None, token=None, expect=200, origin=None):
            return call(endpoint, MOBILE + '/' + path, form, token, expect, origin)

        def request(name):
            secret = secrets.token_hex(32)
            assert mobile('pairrequest', {'request': secret, 'name': name})['state'] == 'pending'
            matches = [item for item in call(local, ADMIN)['pending'] if item['name'] == name]
            assert len(matches) == 1 and secret not in str(matches)
            return secret, matches[0]['id']

        def proof(secret, session_id, computer_id):
            challenge = secrets.token_hex(32)
            proof = mobile('trust', {'id': session_id, 'challenge': challenge})['proof']
            expected = hmac.new(secret.encode(), f'RLNet/v1/{computer_id}/{challenge}'.encode(), hashlib.sha256)
            assert hmac.compare_digest(proof, expected.hexdigest())

        process = start()
        try:
            assert not wait_ready(local)['enabled']
            admin('enable', address='127.0.0.1', port=endpoint)
            hello = mobile('hello')
            computer_id = hello['computerId']
            assert len(computer_id) == 64 and hello['pairApproval'] is True
            assert 'token' not in hello and 'code' not in hello
            mobile('status', expect=401)
            assert admin('code')['code'] and not call(local, ADMIN)['code']
            mobile('pairrequest', {'request': secrets.token_hex(32)}, expect=403, origin='http://other.example')
            denied, pending_id = request('Denied fixture')
            assert 'token' not in mobile('pairresult', {'request': denied})
            admin('deny', id=pending_id)
            assert mobile('pairresult', {'request': denied})['state'] == 'denied'
            canceled, pending_id = request('Canceled fixture')
            mobile('paircancel', {'request': canceled})
            call(local, ADMIN, {'action': 'approve', 'id': pending_id}, expect=410)
            assert mobile('pairresult', {'request': canceled})['state'] == 'expired'
            if expiry:
                timed_out, pending_id = request('Expiring fixture')
                time.sleep(hello['pairSeconds'] + 0.25)
                assert mobile('pairresult', {'request': timed_out})['state'] == 'expired'
                call(local, ADMIN, {'action': 'approve', 'id': pending_id}, expect=410)
            accepted, pending_id = request('Accepted fixture')
            assert mobile('pairresult', {'request': pending_id})['state'] == 'expired'
            call(endpoint, ADMIN, {'action': 'approve', 'id': pending_id}, expect=401)
            admin('approve', id=pending_id)
            granted = mobile('pairresult', {'request': accepted})
            token, session_id = granted['token'], granted['id']
            assert granted['state'] == 'approved' and mobile('pairresult', {'request': accepted}) == granted
            for document in (call(local, ADMIN), mobile('hello'), mobile('status', token=token)):
                assert token not in str(document) and accepted not in str(document)
            proof(token, session_id, computer_id)

            assert not admin('disable')['enabled']
            admin('enable', address='127.0.0.1', port=endpoint)
            proof(token, session_id, computer_id)
            stop(process)
            process = start()
            assert not wait_ready(local)['enabled']  # Diagnostic manual binding is process-local.
            admin('enable', address='127.0.0.1', port=endpoint)
            assert mobile('hello')['computerId'] == computer_id
            proof(token, session_id, computer_id)
            assert mobile('status', token=token)['ok']
            admin('revoke-device', id=session_id)
            mobile('status', token=token, expect=401)
            if browser:
                subprocess.run(['node', str(Path(__file__).resolve().parents[1] / 'tests/test_listening_modes.js'),
                                '--phone-backend', str(local), '--phone-remote', str(endpoint),
                                '--work-root', str(root / 'browser')], cwd=root, check=True, timeout=120,
                               env=dict(os.environ, TEMP=str(root), TMP=str(root)))
            stop(process)
            process = start()
            wait_ready(local)
            admin('enable', address='127.0.0.1', port=endpoint)
            mobile('status', token=token, expect=401)
            assert not call(local, ADMIN)['devices']
        finally:
            stop(process)


if __name__ == '__main__':
    with short_test_directory('rlnet-approval-') as directory:
        run(Path(sys.argv[1]).resolve(), Path(directory), '--browser' in sys.argv[2:], '--expiry' in sys.argv[2:])
    print('PASS RLNet approval, denial, cancellation, peer proof, retention and revocation across restart')
