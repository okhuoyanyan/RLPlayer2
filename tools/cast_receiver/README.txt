RLPlayer Windows 投放接收器源码
=============================
普通听众只需双击发行包 CastReceiver 文件夹里的 RLPlayerCastReceiver.exe。此文件夹须完整保留。源码构建时需已有 Windows x64 Python 3.13，构建脚本把依赖放到独立临时环境。

从解压后的 RLPlayer 源码根目录运行 PowerShell：

    $receiverOutput = Join-Path $env:TEMP ("rlplayer-cast-" + [guid]::NewGuid().ToString("N"))
    & '.\tools\cast_receiver\Build-RLPlayerCast.ps1' -OutputFolder $receiverOutput
    $receiverFolder = Join-Path $receiverOutput 'RLPlayerCastReceiver'
    $receiverFile = Join-Path $receiverFolder 'RLPlayerCastReceiver.exe'
    $receiverHash = (Get-FileHash -LiteralPath $receiverFile -Algorithm SHA256).Hash
    & $receiverFile --help

如果要把它纳入已配置编译目录的官方 FULL 包，将以下两个参数传给 tools\make_dist.ps1：

    -CastReceiverDirectory $receiverFolder -CastReceiverEntrySha256 $receiverHash

构建使用与 Android 项目一致的 Python 实现。第三方组件许可随便携目录的 NOTICE.txt 及 licenses 发放。

发行包随附的 ffprobe.exe 核对 MP3、ADTS AAC 和包含 AAC 或 ALAC 的音频 M4A。
接收器仅在文件收齐并通过格式检查后播放，缓存保留原字节。

如需使用最终发布包验证接收器，可运行测试脚本 test_cast_formats.py。
用 --release 指向完整发行目录，用 --fixture-ffmpeg 指定能编码测试格式的 FFmpeg。
加 --network 并指定当前电脑的私有 IPv4 地址和子网，可等待 Thor 连入隔离的静音播放服务。
