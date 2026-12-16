param(
    [string] $Network,
    [ValidateRange(1024, 65535)] [int] $PlayerPort = 8899,
    [ValidateRange(1024, 65535)] [int] $ListenPort = 8756,
    [ValidateSet('null')] [string] $Backend,
    [string] $Cache
)

$ErrorActionPreference = 'Stop'
if (!$Network) {
    $addresses = @(Get-NetIPConfiguration |
        Where-Object { $_.IPv4DefaultGateway -and $_.NetAdapter.Status -eq 'Up' } |
        ForEach-Object { $_.IPv4Address } |
        Where-Object { $_.AddressState -eq 'Preferred' -and $_.IPAddress -match '^(10\.|192\.168\.|172\.(1[6-9]|2[0-9]|3[01])\.)' })
    if (!$addresses.Count) {
        throw '没有找到连接到局域网的 IPv4，请用 -Network 填写电脑 IPv4 和子网前缀。'
    }
    if ($addresses.Count -gt 1) {
        for ($i = 0; $i -lt $addresses.Count; $i++) {
            $address = $addresses[$i]
            Write-Host "$($i + 1). $($address.InterfaceAlias)  $($address.IPAddress)/$($address.PrefixLength)"
        }
        $selection = 0
        if ((![int]::TryParse((Read-Host '请选择和手机在同一局域网的网卡编号'), [ref]$selection)) -or
            $selection -lt 1 -or $selection -gt $addresses.Count) {
            throw '网卡编号无效。'
        }
        $preferred = $addresses[$selection - 1]
    } else {
        $preferred = $addresses[0]
    }
    $Network = "$($preferred.IPAddress)/$($preferred.PrefixLength)"
}

$python = Get-Command py.exe -ErrorAction SilentlyContinue
$pythonFlags = @()
if ($python) {
    $pythonFlags += '-3'
} else {
    $python = Get-Command python.exe -ErrorAction SilentlyContinue
}
if (!$python) {
    throw '需要本机已有的 Python 3.10 或更新版本。'
}
& $python.Source @pythonFlags -c 'import sys; sys.exit(sys.version_info < (3, 10))'
if ($LASTEXITCODE) {
    throw '需要本机已有的 Python 3.10 或更新版本。'
}

$receiver = Join-Path $PSScriptRoot 'rlplayer_cast_receiver.py'
$receiverFlags = @(
    '--network', $Network,
    '--player-port', $PlayerPort,
    '--listen-port', $ListenPort
)
if ($Backend) { $receiverFlags += @('--backend', $Backend) }
if ($Cache) { $receiverFlags += @('--cache', $Cache) }
& $python.Source @pythonFlags -X utf8 -B -u $receiver @receiverFlags
exit $LASTEXITCODE
