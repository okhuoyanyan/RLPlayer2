param(
    [Parameter(Mandatory)] [string] $OutputFolder,
    [string] $Environment = (Join-Path $env:TEMP 'rlplayer-cast-build'),
    [string] $IndexUrl = 'https://mirrors.aliyun.com/pypi/simple'
)
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'rlplayer_cast_receiver.py'
$destination = [System.IO.Path]::GetFullPath($OutputFolder)
$bundle = Join-Path $destination 'RLPlayerCastReceiver'
if (Test-Path -LiteralPath $bundle) { throw "Output already exists: $bundle" }
$python = Join-Path $Environment 'Scripts/python.exe'
if (!(Test-Path -LiteralPath $python)) {
    & py.exe -3.13 -m venv $Environment
    if ($LASTEXITCODE -ne 0) { throw 'Creating the temporary Python environment failed.' }
}
& $python -c 'import platform, sys; assert sys.version_info[:2] == (3, 13) and platform.machine().upper()=="AMD64"'
if ($LASTEXITCODE -ne 0) { throw 'The build environment must be Windows x64 Python 3.13.' }
& $python -m pip install --disable-pip-version-check --index-url $IndexUrl -r (Join-Path $PSScriptRoot 'cast-build-requirements.txt')
if ($LASTEXITCODE -ne 0) { throw 'Installing the isolated build prerequisites failed.' }
$intermediate = Join-Path $Environment ("work-" + [Guid]::NewGuid().ToString('N'))
[void](New-Item -ItemType Directory -Path $intermediate)
$options = @('--onedir', '--console', '--noupx', '--name', 'RLPlayerCastReceiver',
    '--exclude-module', 'ssl', '--exclude-module', '_hashlib', '--workpath', (Join-Path $intermediate 'build'),
    '--specpath', $intermediate, '--distpath', $destination, $source)
& $python -m PyInstaller @options
if ($LASTEXITCODE -ne 0) { throw 'Building RLPlayer Cast Receiver failed.' }
$licenses = Join-Path $bundle 'licenses'
[void](New-Item -ItemType Directory -Path $licenses)
$pythonLicense = & $python -c 'from pathlib import Path; import sys; print(Path(sys.base_prefix) / "LICENSE.txt")'
if ($LASTEXITCODE -ne 0) { throw 'Could not resolve the CPython license.' }
$packagerLicense = & $python -c 'from importlib.metadata import distribution; print(distribution("pyinstaller").locate_file("pyinstaller-6.16.0.dist-info/licenses/COPYING.txt"))'
if ($LASTEXITCODE -ne 0) { throw 'Could not resolve the PyInstaller license.' }
Copy-Item -LiteralPath $pythonLicense -Destination (Join-Path $licenses 'CPython-LICENSE.txt')
Copy-Item -LiteralPath $packagerLicense -Destination (Join-Path $licenses 'PyInstaller-COPYING.txt')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'CastReceiver-NOTICE.txt') -Destination (Join-Path $bundle 'NOTICE.txt')
Get-FileHash -LiteralPath (Join-Path $bundle 'RLPlayerCastReceiver.exe') -Algorithm SHA256
