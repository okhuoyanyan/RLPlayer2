"""Local full 3.6.25 upgrade. Run tools/make_dist.ps1 -FromVerified3624."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import zipfile

from project_test_temp import project_workspace, require_safe_output
from make_source_archive import create_archive

SOURCE = Path(__file__).resolve().parents[1]
ROOT = project_workspace()
WORK = require_safe_output(ROOT/'build-temp'/'rlp-3.6.25', 'work')
DIST = require_safe_output(ROOT/'dist', 'dist')
BASE = DIST/'RLPlayer-3.6.24-win64.zip'
PIN = '730504f417f349dc73cb959278446a378e12d0d8bbfd8be769236dd8d459ad20'
VERSION = re.search(r'^#define RLPLAYER_VERSION "([\d.]+)"', (SOURCE/'src/version.h').read_text('utf-8'), re.M)[1]
NAME = f'RLPlayer-{VERSION}-win64'
CHANGED = {'RLPlayer.exe': WORK/'build/RLPlayer.exe', 'rtaweb.exe': WORK/'build/rtaweb.exe',
           'RLPlayerEQ.exe': WORK/'RLPlayerEQ.exe', 'README.txt': SOURCE/'README.txt'}


def require(ok, detail):
    if not ok:
        raise RuntimeError(detail)


def sha(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def files(folder):
    return {p.relative_to(folder).as_posix():sha(p) for p in folder.rglob('*') if p.is_file()}


def zip_hashes(archive):
    with zipfile.ZipFile(archive) as z:
        result = {name:hashlib.sha256(z.read(name)).hexdigest() for name in z.namelist()}
        require(len(result) == len(z.namelist()), 'Duplicate archive members')
        return result


def smoke(stage, tmp):
    gpu = tmp/'gpu'
    gpu.mkdir()
    for p in [WORK/'build/test_gpu_bridge.exe', stage/'rtagpu.dll', stage/'amdhip64_7.dll']:
        shutil.copyfile(p, gpu/p.name)
    env = dict(os.environ, PATH=os.path.join(os.environ['SystemRoot'],'System32'), RTA_NO_DEVICE='1')
    result = subprocess.run([gpu/'test_gpu_bridge.exe'], cwd=gpu, env=env, capture_output=True, timeout=90)
    msg = result.stdout + result.stderr
    print(msg.decode('utf-8', errors='replace'), flush=True)
    require(result.returncode == 0 and b'[PASS]' in msg and b'[FAIL]' not in msg and b'[SKIP]' not in msg, 'GPU smoke failed')
    env['PATH'] = str(stage) + os.pathsep + env['PATH']
    def run(name, *args):
        subprocess.run([stage/'tools'/name, *args], cwd=tmp, env=env, check=True, timeout=60)
    run('make_dsd.exe','--out','tone.dsf','--seconds','1','--amp','-80','--verify')
    for kind, path in [('flac', SOURCE/'tests/fixtures/waveform336.flac'), ('dsf', tmp/'tone.dsf')]:
        wav = tmp/(kind+'.wav')
        run('aidecode.exe', path, wav)
        header = wav.read_bytes()[:12]
        require(header[:4] == b'RIFF' and header[8:] == b'WAVE' and wav.stat().st_size > 100, kind+' decode failed')


def package(tmp):
    os.environ['PSModulePath'] = os.path.join(os.environ['SystemRoot'],r'System32\WindowsPowerShell\v1.0\Modules')
    os.environ['TEMP'] = os.environ['TMP'] = str(tmp)
    require(VERSION == '3.6.25' and sha(BASE) == PIN, 'Unexpected source version or base archive')
    targets = [DIST/(NAME+suffix) for suffix in ('','.zip','.zip.sha256')]
    for dest in targets:
        require(not os.path.lexists(dest), f'Output already exists: {dest}')
    stage = tmp/NAME
    stage.mkdir()
    old = zip_hashes(BASE)
    unchanged = {k:v for k,v in old.items() if k not in CHANGED and not k.startswith('source/RLPlayer-')}
    with zipfile.ZipFile(BASE) as z:
        z.extractall(stage, list(unchanged))
    require(files(stage) == unchanged, 'Base extraction mismatch')
    for name, src in CHANGED.items():
        shutil.copyfile(src,stage/name)
    require(VERSION.encode() in (stage/'rtaweb.exe').read_bytes(), 'Wrong service version')
    subprocess.run(['powershell.exe','-NoProfile','-Command',
                    "if ((Get-Item -LiteralPath '.\\RLPlayer.exe').VersionInfo.FileVersion -ne '"+VERSION+".0') { exit 1 }"], cwd=stage, check=True)
    smoke(stage, tmp)
    subprocess.run(['powershell.exe','-NoProfile','-ExecutionPolicy','Bypass','-File',
                    SOURCE/'tools/check_compat.ps1','-Dir',stage,'-Recursive','-Report',WORK/(tmp.name+'-pe.json')],check=True)
    srczip = stage/'source'/f'RLPlayer-{VERSION}-source.zip'
    info = create_archive(SOURCE,srczip)
    inventory = zip_hashes(srczip)
    protocol = {p.relative_to(SOURCE).as_posix() for p in (SOURCE/'tools/RlpProtocol').rglob('*')
                if p.is_file() and not {'obj','bin'}.intersection(p.parts) and p.suffix in {'.cs','.proj','.manifest','.csproj'}}
    require({'tools/RlpProtocol/Build.proj','tools/RlpProtocol/app.manifest','tools/RlpProtocol/Program.cs'} <= protocol, 'Protocol sources missing')
    for p in protocol | {'src/version.h','tools/launcher.cpp','tools/launcher_eq_protocol.h','tools/rtaweb.cpp'}:
        require(inventory[srczip.stem+'/'+p] == sha(SOURCE/p), 'Source mismatch: '+p)
    expected = unchanged | {name:sha(p) for name,p in CHANGED.items()}
    for suffix in ('','.manifest.json','.source-sha256.txt','.sha256'):
        member = 'source/'+srczip.name+suffix
        expected[member] = sha(stage/member)
    require(files(stage) == expected, 'Unexpected changes to staged files')
    archive = tmp/(NAME+'.zip')
    with zipfile.ZipFile(archive, 'x', compression=zipfile.ZIP_DEFLATED, compresslevel=4) as z:
        for name in sorted(expected):
            z.write(stage/name,name)
    require(zip_hashes(archive) == expected, 'Final ZIP differs from verified files')
    digest = sha(archive)
    checksum = tmp/(NAME+'.zip.sha256')
    checksum.write_text(digest+' *'+archive.name+'\n', encoding='ascii')
    evidence = dict(sha256=digest, bytes=archive.stat().st_size, files=len(expected), preserved=len(unchanged),
                    source_count=info['source_files'], protocol=sorted(protocol), base=PIN)
    (WORK/(tmp.name+'-inventory.json')).write_text(json.dumps(dict(evidence,hashes=expected),indent=2), encoding='utf-8')
    for item,dest in zip([stage,archive,checksum],targets):
        item.rename(dest)
    print(json.dumps(evidence,indent=2))


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='release-', dir=WORK) as scratch:
        package(Path(scratch))
