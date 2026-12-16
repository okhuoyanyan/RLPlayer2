# RLPlayer 3.6.18

**免费、开源的 Windows 本地高保真音乐播放器。**

聆听模式把复杂设置收起来，让你专心选音乐；专业模式把输出、升频、滤波、DSD、均衡与实际信号路径放进数字音乐台。支持本地无损/DSD、离线高码率格式转换、OpenList 网盘直连、CD、局域网/手机协同与便携投放接收。

[获取 Windows 3.6.18 完整包](https://github.com/okhuoyanyan/RLPlayer2/releases/tag/v3.6.18) · [官方网站](https://rlplayer.rainlain.com/) · [使用说明](https://rlplayer.rainlain.com/manual.html) · [技术细节](https://rlplayer.rainlain.com/features.html) · [实测数据](https://rlplayer.rainlain.com/measurements.html)

![Windows 10/11 x64](https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-0078D6) ![GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue) ![Version 3.6.18](https://img.shields.io/badge/version-3.6.18-green)

## 先听音乐，也能掌控每一环

### 聆听模式

以专辑、文件夹、歌单、艺术家、流媒体与网盘浏览收藏。封面、歌词与音乐资料可异步补全；温和、均衡、锐利三种听音风格，让首次使用无需逐项理解参数。每次打开「输出」卡片都会强制重新枚举本机音频设备，实时识别热插拔的 USB DAC。

![聆听模式的专辑音乐库](docs/images/homepage/listening-albums.webp)

*图片复用官网现有素材，展示聆听模式的音乐库与界面风格。*

![墨绿色聆听室](docs/images/homepage/listening-room.webp)

### 专业模式（数字音乐台）

**A—D 四组完全独立调音**：每组各自记忆参数、输出后端、输出设备、已保存均衡以及 **独立音量**；组卡片内置简化圆形音量旋钮与中心数字直输，可直接在卡片上预调非当前组音量而不打断正在播放的声音。当某个预设组保存的设备当前未连接或未就绪时，仍可自由切至该组查看、重选输出设备或编辑其他非设备参数。

![数字音乐台与四组独立配置](docs/images/homepage/pro-console.webp)

| 能力 | 具体内容 |
|---|---|
| PCM 滤波 | 79 个命名预设，1x / Nx 独立选择；详情弹窗集成全频带 FFT 证书（32,769 频点）、频响/群延迟/冲激图与实时抖动建议 |
| DSD 路径 | DoP 与 ASIO 原生 1-bit、PCM 转 DSD，最高 DSD1024；DirectSDM 同速率尝试直通 |
| 数字音乐台 | A—D 独立配置组（含各自音量、输出后端与设备；断连设备不阻塞切换）、实际信号路径、同曲片段对比；三组高级参数按逻辑分节排版 |
| 离线格式转换 | 曲目/队列右键「格式转换…」，内建静态编码器输出 **WAV / FLAC / MP3 / DSF**，PCM 支持升频/自定义至 `1764000` Hz（含 `1736000` Hz），DSD 至 `DSD1024` |
| 均衡与校准 | 20 段参数 EQ、16 套保存槽位、OPRA 耳机 EQ（6,230 款预设）、声道微调与房间 IR 卷积 |
| 网盘与云曲库 | 内置 OpenList 4.2.10 云存储内核（`rlcloud.dll`），支持网盘挂载、OAuth 授权、异步封面回填、限速缓冲与断点重试连续播放 |
| 网络投放与接收 | UPnP / DLNA 投放（含本地 DSF 兼容供源）、移动端配对控制/无线传输，以及随包便携投放接收器 `CastReceiver` |
| GPU 与性能 | AMD HIP（25 架构）与 NVIDIA CUDA 12.x（19 架构）按需探测不卡启动；CPU 支持 50/80/100% 基频锁定与 Boost 档位 |
| 多语言 | 中文、英文、日文、法文、俄文、西班牙文、阿拉伯文 |

官网展示图片保留既有素材，来源与 SHA256 见 [图片来源清单](docs/images/homepage/provenance.json)。

## 近期主要更新（3.5.x → 3.6.18）

- **3.6.18：断开设备预设自由切换与曲目右键「格式转换…」**
  - **断开/未就绪预设组切换与编辑**：切换 A–D 预设组不再因目标设备当前未连接或未就绪而强行失败回滚；改为停止当前播放并提示设备未就绪警告，保留原设备标识并允许直接在卡片/工作台重选设备或调整音量、滤波、PEQ 等非设备参数。
  - **曲目栏右键「格式转换…」离线高码率制作**：曲目页与播放队列行右键菜单新增格式转换及二级参数弹窗，内建静态 `libFLAC 1.5.0` 与 `LAME` 编码库，支持输出 **WAV**（>4 GiB 自动升级 RF64）、**FLAC**（压缩等级 0–8，规范拦截 >655,350 Hz）、**MP3**（CBR 192/256/320 kbps 与 VBR V0/V2）与 **DSF**；PCM 支持原采样率、最高 `1764000` Hz 预设及 `custom` 自定义采样率（如 `1736000` Hz），DSD 支持 `DSD64`–`DSD1024`，含 CUE 分轨切片、ISP 过采样峰值扫描、标签与封面写入以及可选继承工作台 DSP。
- **3.6.17：聆听室 DAC 热插拔刷新、数字音乐台重构与四组独立音量**：每次打开「输出」卡强制刷新 `/api/devices`；「输出规格」直出后端/设备，`采样率族策略` 收口入结构化三级 `高级` 弹窗；`PCM 滤波` 抖动建议并入详情；A–D 独立记忆音量与简化旋钮；修复拖入队列行卡住遮罩并隐藏上传哈希前缀。
- **OpenList 网盘与云曲库（`rlcloud.dll`）**：内置原版 OpenList 4.2.10 与多网盘驱动接入，支持账号/授权管理、云目录分页浏览、可见专辑封面与艺术家图片异步回填，以及弱网/限速场景下大码率 DSD（如 DSD128）的先缓存/重试续播与正常直链无缝播放。
- **移动端协同与便携接收器 `CastReceiver`**：包内随附独立便携接收器 `CastReceiver\RLPlayerCastReceiver.exe`，支持局域网移动端配对重连、电脑曲库音频播放与无线投放格式校验。
- **GPU 按需探测与 CPU 算力控制**：GPU 后端改为按需探测，启动与状态查询直接读取缓存不再阻塞页面；支持基于 CPU 拓扑的逻辑核亲和与 50% / 80% / 100% 基频锁定及 Boost 档位。
- **UPnP / 播放控制与浏览体验（3.6.15–3.6.16）**：修复本地 DSF 的 UPnP 供源与常见解码器（如 Meitner MA3）的规格兼容；支持**暂停状态直接拖动进度条**，恢复播放时从新位置起播；保留文件夹、专辑与曲目页的浏览滚动位置。

### 验证概况与适用范围

- `3.6.18` 编译完成后通过 27 项 CTest 验证（含离线高码率格式转换单测 `audio_convert`、真实 `rtaweb.exe` 断连切组与 HTTP 转换端到端测试 `offline_preset_and_convert`、隐私门禁 `private_material_gate`、10 项更新协议/签名/恢复测试与 UI/工作台/控制回归套件），以及真实 `3.6.17 -> 3.6.18` 线上服务端（`rlplayer.rainlain.com`）签名增量自动更新闭环实测（8 个增量文件 `16,028,791` 字节，重启自举应用后 `RLPlayer.exe` / `rtaweb.exe` 哈希逐字节一致、用户配置全数保留）。
- **版本适用说明**：`3.6.18` 基于经过审计的 `3.5.10` 独立运行时基线打包（继承经过校验的 GPU 核、FFmpeg 精简版、Pinned WebView2 Runtime 与 `CastReceiver`，替换当前编译的 `RLPlayer.exe`、`rtaweb.exe`、`rlcloud.dll` 与完整源码快照）；硬件实听、NVIDIA 实卡与特定老旧驱动差异仍受既知边界约束。

## 下载与升级

系统：**Windows 10 / Windows 11，x64**。GPU 为可选加速；显卡和音频设备仍需各自的厂商驱动。解压后的程序与内置运行时约 1.4 GB，缓存和音乐文件另计。

1. 从 [3.6.18 发布页](https://github.com/okhuoyanyan/RLPlayer2/releases/tag/v3.6.18) 下载 `RLPlayer-3.6.18-win64.zip`（**3.6.17 用户**亦可直接在程序内「设置 → 关于与更新」通过官方更新服务器一键增量升级）。
2. 解压到普通、可写目录，例如 `D:\RLPlayer`。
3. 双击 `RLPlayer.exe`，选择音乐文件夹、网盘来源与输出设备。
4. 在聆听模式选择听音风格，或进入专业模式使用数字音乐台。

> **重要升级提示（更新签名密钥轮换）**：自 **3.6.17** 起，Windows 签名更新密钥轮换为 `rlplayer-win-e0262fa08ad9e8be`。**3.6.16 及更早版本无法直接通过应用内自动更新验证新清单**，请先从发布页或官网手动下载完整包解压覆盖一次（可预先备份个人 `.conf`/`.txt`/`.json` 配置）；**3.6.17 及以上版本可正常通过自有服务器签名增量自动更新至 3.6.18**。

| 文件 | 字节数 | SHA256 |
|---|---:|---|
| `RLPlayer-3.6.18-win64.zip` | 528,610,802 | `8a0ca168fed599f30b471a46d1483badff5e824f0dc7152c3bb6c03c9247e92e` |
| `RLPlayer-3.6.18-source.zip` | 31,818,858 | `83bfdb5d3c10b30c7d92b472e9a11deb49cbbf2a61ba864284f8c31593c14d7f` |

发布页同步提供 `SHA256SUMS.txt`；`RLPlayer-3.6.18-source.zip` 包含 2,014 项源码与清单条目（对应源码快照记录见 [docs/release-3.6.18-source.json](docs/release-3.6.18-source.json)）。

国内访问 GitHub 较慢时，可从 [官网下载页](https://rlplayer.rainlain.com/download.html) 获取下载入口。

## 已知边界

- **旧版自动更新提示**：由于历史签名私钥未保留，3.6.16 及更早版本内嵌旧公钥，需要手动覆盖升级一次后方可接入新密钥自动增量更新链路。
- **硬件与长时验证范围**：部分硬件边界（NVIDIA 实卡真机验证、特定 DAC 驱动缓冲对齐、模拟回录与主观听感）与此前说明一致；DSD 纯域异速率转换、实时多电平 AHM 与 D3D12/oneAPI 后端尚未实现；格式转换中 FLAC 容器受规范限制不接受 >655,350 Hz。
- **CD 使用 Windows MCI 直通**：不经过播放器 DSP、软件音量或 EQ；没有读出 CD-Text 时显示 `Track NN`。
- **测量解释边界**：滤波器频响图与 FFT 证书取决于实际输入/输出采样率与抽头预算，不构成对 DAC 内部硬件模拟输出的等效证明。

## 联网与反馈

本地播放与本地扫描无需账号。封面、歌词、音乐资料、网盘（OpenList）、AI、自动更新与主动诊断反馈涉及外部服务，可在设置中按需开启或管理。

遇到问题，优先使用程序里的 **意见反馈**：提交前可预览脱敏诊断信息，不上传音乐文件，工单直接送达自有服务后台。

- 官网：[rlplayer.rainlain.com](https://rlplayer.rainlain.com/)
- 粉丝和反馈 Q 群：**895816505**
- macOS 独立项目：[BH2VOQ/RLPlayer-Mac](https://github.com/BH2VOQ/RLPlayer-Mac)

## 开发与构建

这是 Windows 主线；macOS 项目独立维护。构建需要 Windows SDK、MSVC 工具链环境、Clang C/C++（`C`/`CXX`）、CMake、Ninja、Python 3.13，以及构建 `rlcloud.dll` 所需的 Go 与 x64 MinGW C 工具链。

```powershell
python -m pip install --target .source-audit-deps -r tools/requirements-audit.txt -i https://pypi.tuna.tsinghua.edu.cn/simple
$auditDeps = (Resolve-Path -LiteralPath '.source-audit-deps').Path
python tools/configure_windows.py -B build-source -D CMAKE_BUILD_TYPE=Release -D CMAKE_CXX_COMPILER="C:/Program Files/AMD/ROCm/7.2/bin/clang++.exe" -D CMAKE_C_COMPILER="C:/Program Files/AMD/ROCm/7.2/bin/clang.exe" -D CMAKE_RC_COMPILER="C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64/rc.exe" -D "RTA_CERTIFICATE_PYTHON_PATH=$auditDeps"
cmake --build build-source --parallel 4
```

测试与打包请使用项目内安全入口（避免写入系统根临时目录并遵守无可听音频保护）：[安全门禁脚本](tools/run_safe_ctest.ps1)、[打包脚本](tools/make_dist.ps1)（支持 `-DevelopmentCandidate` 基于已审计基线增量重装）。

## 开发与致谢

项目开发：**RainLain、猫与小行星**。协助开发：聆听风暴。媒体与美术：Gosed。测试鸣谢：Miyu、正在下载99%，以及提交反馈和帮助验证的朋友。

## 许可

[GPL-3.0-or-later](LICENSE)。第三方组件各自遵循原许可，见 [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt)（含 `libFLAC 1.5.0` BSD-3-Clause、`LAME/libmp3lame` LGPL-2.0-or-later 等）、[OPRA-NOTICE.txt](OPRA-NOTICE.txt) 与随包 `third-party/` 目录（含 OpenList AGPL v3 与 OpenList-Frontend MIT 说明）。AMD、NVIDIA、Microsoft 等厂商组件不因随包分发而改用本项目许可。

RLPlayer 为独立开源项目，与商业播放器厂商无隶属关系。
