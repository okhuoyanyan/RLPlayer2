# RLPlayer 3.6.25

**免费、开源的 Windows 本地高保真音乐播放器。**

聆听模式把复杂设置收起来，让你专心选音乐；专业模式把输出、升频、滤波、DSD、均衡与实际信号路径放进数字音乐台。支持本地无损/DSD、离线高码率格式转换、OpenList 网盘直连、原生透明桌面歌词、CD、局域网/手机协同与便携投放接收。

[获取 Windows 3.6.25 完整包](https://github.com/okhuoyanyan/RLPlayer2/releases/tag/v3.6.25) · [官方网站](https://rlplayer.rainlain.com/) · [使用说明](https://rlplayer.rainlain.com/manual.html) · [技术细节](https://rlplayer.rainlain.com/features.html) · [实测数据](https://rlplayer.rainlain.com/measurements.html)

![Windows 10/11 x64](https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-0078D6) ![GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue) ![Version 3.6.25](https://img.shields.io/badge/version-3.6.25-green)

## 先听音乐，也能掌控每一环

### 聆听模式

以专辑、文件夹、歌单、艺术家、流媒体与网盘浏览收藏。队列、最近播放、我的最爱与歌单列表均显示曲目封面缩略图与时长；播放页采用「左侧大图封面 + 单句歌词 + 简洁进度条」排布，支持悬停模糊呼出封面/歌词替换入口、原生透明桌面歌词与无边框全屏切换。每次打开「输出」卡片都会强制重新枚举本机音频设备，实时识别热插拔的 USB DAC。

![聆听模式的专辑音乐库](docs/images/homepage/listening-albums.webp)

*图片复用官网现有素材，展示聆听模式的音乐库与界面风格。*

![墨绿色聆听室](docs/images/homepage/listening-room.webp)

### 专业模式（数字音乐台）

**A—D 四组完全独立调音**：采用黑曜石板岩暗色调，侧边栏与聆听模式严格对齐；每组各自记忆参数、输出后端、输出设备、已保存均衡（输出规格区直出 16 槽「加载 EQ」）以及 **独立音量**；支持多段落「同曲片段」A-B 书签对比、全曲波形 + 瀑布流歌词播放页、10 类结构化曲目信息侧栏以及高对比度单屏免滚动滤波器详情浮层。

![数字音乐台与四组独立配置](docs/images/homepage/pro-console.webp)

| 能力 | 具体内容 |
|---|---|
| PCM 滤波 | 79 个命名预设，1x / Nx 独立选择；悬停详情浮层与列表同高单屏直出，集成全频带 FFT 证书（32,769 频点）、频响/群延迟/冲激图与实时抖动建议 |
| DSD 路径 | DoP 与 ASIO 原生 1-bit、PCM 转 DSD，最高 DSD1024；DirectSDM 同速率尝试直通 |
| 数字音乐台 | A—D 独立配置组（含各自音量、输出后端/设备与 16 槽「加载 EQ」快捷入口；断连设备不阻塞切换）、实际信号路径、多段落 A-B 片段书签对比与简洁工作台版面 |
| 播放页与桌面歌词 | 聆听/专业双模式独立播放页布局、滑入式右侧「队列 + 10 类曲目信息」抽屉、歌词右键无级字号/带刻度时间偏移与繁简音译切换、原生 Win32/GDI+ 透明桌面歌词与 `F11` 全屏模式 |
| 离线格式转换 | 曲目/队列右键「格式转换…」，内建静态编码器输出 **WAV / FLAC / MP3 / DSF**，PCM 支持升频/自定义至 `1764000` Hz（含 `1736000` Hz），DSD 至 `DSD1024` |
| 均衡与校准 | 20 段参数 EQ、16 套保存槽位、OPRA 耳机 EQ（6,230 款预设）、声道微调与房间 IR 卷积 |
| 网盘与云曲库 | 内置 OpenList 4.2.10 云存储内核（`rlcloud.dll`），支持网盘挂载、OAuth 授权、异步封面回填、限速缓冲与断点重试连续播放 |
| 网络投放与接收 | UPnP / DLNA 投放（含本地 DSF 兼容供源）、移动端配对控制/无线传输，以及随包便携投放接收器 `CastReceiver` |
| GPU 与性能 | AMD HIP（25 架构）与 NVIDIA CUDA 12.x（19 架构）按需探测不卡启动；CPU 支持 50/80/100% 基频锁定与 Boost 档位 |
| 多语言 | 中文、英文、日文、法文、俄文、西班牙文、阿拉伯文 |

官网展示图片保留既有素材，来源与 SHA256 见 [图片来源清单](docs/images/homepage/provenance.json)。

## 从耳机报告导入 EQ

1. 在 Windows 上完整解压 [RLPlayer 3.6.25](https://github.com/okhuoyanyan/RLPlayer2/releases/tag/v3.6.25)，先启动一次 `RLPlayer.exe`。播放器会为当前用户注册 `rlplayer://` 链接。保留旁边的 `RLPlayerEQ.exe`。
2. 用浏览器打开 [RLA 1.1.1](https://github.com/okhuoyanyan/RLA/releases/tag/v1.1.1) 或更新版本生成的 HTML 检测报告，滚到最下面，选择一条拟合曲线。浏览器询问时，核对来源后允许打开 RLPlayer。接收方无需安装 RLA。
3. 在导入窗口核对预设名称和前置增益，选择 16 个 EQ 槽位中的一个。替换已有预设前会再次确认。保存后在播放器的「加载 EQ」里选择该预设即可试听。

<img src="docs/images/eq-import-3.6.25.png" width="688" alt="从报告选择 Harman In-Ear 2019，导入窗口选中空闲的 16 号槽位" />

导入只写入所选槽位，当前 A–D 配置组保持不变。若网站过滤了自定义链接，请用浏览器打开原始 HTML 文件，或让发送者从 RLA 导出独立的 EQ 导入 EXE。请仅运行来源可信的程序。

如需移除关联，在注册它的播放器目录打开 PowerShell，执行 `.\RLPlayer.exe --unregister-eq-protocol`。移动播放器后，启动新目录中的 `RLPlayer.exe` 可重新注册。

## 近期主要更新（3.5.x → 3.6.25）

- **3.6.25 新增网页 EQ 导入**。报告链接携带预设名和 EQ 参数，先由播放器校验，再由用户选槽确认。写入后读回核对。
- **3.6.24 新增单独保存 EQ**。第三方工具可以只保存指定槽位，无需切换正在使用的配置组。播放器界面改用系统 WebView2，减少下载体积。

- **3.6.23：数字音乐台界面清理、A–B 多段落书签与滤波器详情面板重排**
  - **专业模式侧栏对齐**：移除专业模式左侧木纹竖条并统一 `.side` 内边距，消除切模式时的按钮横向位移。
  - **工作台版面精简**：清理输出区域冗余状态字样、机架下方大段脚注文本与底部重复的「播放队列」区块。
  - **「同曲片段」多段落书签**：新增「标记开始 / 标记结束 / 循环播放 / ＋ 保存段落 / 清除」控制条，支持为同一首曲目保存并随时点击切换多段 A–B 对比书签。
  - **滤波器详情浮层优化**：调亮详情面板与卡片背景色以拉开对比度，消除选项行原生白色提示条，使右侧详情框与左侧列表等高并在单屏内完整展示全部指标与曲线。
- **3.6.22：黑曜石板岩配色、原生桌面歌词与全屏模式**
  - **视觉与动效升级**：专业模式改用黑曜石板岩暗色调；右上角切换键调整为「聆听模式｜专业模式」并加入平滑过渡动效与全屏按钮（`F11`）；右下角静音与音量按钮合并为弹出式滑块。
  - **原生透明桌面歌词**：新增独立悬浮桌面歌词窗口，支持播放/暂停、上一首/下一首、红心收藏、翻译开关、界面锁定（鼠标穿透）与自由拖拽。
  - **EQ 与抽屉适配**：在「输出规格」内纳入 16 槽「加载 EQ」快捷候选；窄视口下右侧队列/曲目信息抽屉保持垂直通高占满右侧。
- **3.6.19–3.6.21：双模式播放页区分、10 类曲目信息与元数据搜刮修复**
  - **列表封面与时长补全**：播放队列、最近播放、我的最爱与保存歌单均展示曲目封面缩略图与队列时长。
  - **双模式播放页与封面交互**：聆听模式采用左大封面 + 单句歌词 + 条纹进度条；专业模式采用全曲波形 + 瀑布流歌词；悬停封面平滑模糊显示「封面与歌词」入口。
  - **右侧「队列 + 曲目信息」与 10 类整理**：整合队列与 10 类曲目信息（曲目、人物、时代、风格、体裁、乐器、机构、地域、技法、专辑），去框化扁平排版；无 API Key 时点击徽标可直达配置页。修复多源封面检索与 QQ 音乐中文翻译歌词刮削；歌词右键菜单增加连续字号滑块、带刻度偏移滑块并修复翻译/音译/假名/繁体实时切换。
- **3.6.18：断开设备预设自由切换与曲目右键「格式转换…」**
  - 切换 A–D 预设组时不再因目标设备断开或未就绪而报错回滚，保留原配置并允许在卡片/工作台重选设备或继续微调非设备参数；曲目与队列右键新增离线格式转换（`libFLAC 1.5.0` / `LAME` / WAV / DSF，PCM 至 `1764000` Hz、DSD 至 `DSD1024`）。
- **3.6.17：聆听室 DAC 热插拔刷新、数字音乐台重构与四组独立音量**：打开「输出」卡自动强制枚举设备；「输出规格」直出后端/设备，`采样率族策略` 收入三级 `高级` 弹窗；A–D 四组各自记忆音量与简化旋钮；修复拖入队列遮罩卡死问题。
- **3.6.15–3.6.16 与核心能力**：内置 OpenList 4.2.10 云存储内核（`rlcloud.dll`）、随包便携接收器 `CastReceiver`、GPU 按需探测与 CPU 基频锁频、暂停状态直接拖动进度条以及本地 DSF 的 UPnP 供源兼容修复。

## 下载与升级

适用于 **Windows 10 / 11 x64**。播放器使用系统 WebView2，链接导入助手使用 .NET Framework 4.8。若系统 WebView2 缺失或无法启动，播放器可能联网下载并安装经微软签名校验的运行时。压缩包保留 FFmpeg、GPU 组件、网盘和投放工具。

1. 下载 [RLPlayer-3.6.25-win64.zip](https://github.com/okhuoyanyan/RLPlayer2/releases/download/v3.6.25/RLPlayer-3.6.25-win64.zip)，核对发布页的 `SHA256SUMS.txt`。源码包供开发者使用。
2. 初次使用请解压到普通、可写的目录。升级时先退出旧版，备份个人配置和曲库资料，再完整解压，保留各子目录。
3. 启动 `RLPlayer.exe`，选好音乐文件夹和输出设备。网页导入需要先运行新版一次。

本页提供 GitHub 完整包的手动升级方式。应用内更新和其他下载站点的版本以各自实际显示为准。

### 文件校验

| 文件 | 字节数 | SHA256 |
| --- | ---: | --- |
| [RLPlayer-3.6.25-win64.zip](https://github.com/okhuoyanyan/RLPlayer2/releases/download/v3.6.25/RLPlayer-3.6.25-win64.zip) | 153,302,217 | `1a19c7ca2dab3f6282f9a7cefc17165fd784ce970c736385ac36336fd59d27e1` |
| [RLPlayer-3.6.25-source.zip](https://github.com/okhuoyanyan/RLPlayer2/releases/download/v3.6.25/RLPlayer-3.6.25-source.zip) | 32,821,515 | `3406f87ed455b033c104975d3beb014274f553c78c22070019182f369849db72` |

[下载校验文件](https://github.com/okhuoyanyan/RLPlayer2/releases/download/v3.6.25/SHA256SUMS.txt) · [源码与成品对应记录](docs/release-3.6.25-source.json)

### 验证范围

- 音量、参数均衡、预设与工作台配置四项隔离测试通过。用 RLA 报告中的三条链接分别写入空位，重启后核对全部 EQ 参数、其他槽位和 A–D 组。
- 成品包已完成 GPU 卷积、FLAC 和 DSF 解码检查。此次验证未覆盖全部自动测试或所有显卡和音频设备。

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

这是 Windows 主线，macOS 项目独立维护。编译网页导入助手还需要 .NET SDK 和 Windows .NET Framework 4.8 程序集。构建需要 Windows SDK、MSVC 工具链环境、Clang C/C++（`C`/`CXX`）、CMake、Ninja、Python 3.13，以及构建 `rlcloud.dll` 所需的 Go 与 x64 MinGW C 工具链。

```powershell
python -m pip install --target .source-audit-deps -r tools/requirements-audit.txt -i https://pypi.tuna.tsinghua.edu.cn/simple
$auditDeps = (Resolve-Path -LiteralPath '.source-audit-deps').Path
python tools/configure_windows.py -B build-source -D CMAKE_BUILD_TYPE=Release -D CMAKE_CXX_COMPILER="C:/Program Files/AMD/ROCm/7.2/bin/clang++.exe" -D CMAKE_C_COMPILER="C:/Program Files/AMD/ROCm/7.2/bin/clang.exe" -D CMAKE_RC_COMPILER="C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64/rc.exe" -D "RTA_CERTIFICATE_PYTHON_PATH=$auditDeps"
cmake --build build-source --parallel 4
dotnet msbuild tools/RlpProtocol/Build.proj "-p:OutDir=$((Resolve-Path -LiteralPath build-source).Path)"
```

测试与打包请使用项目内安全入口（避免写入系统根临时目录并遵守无可听音频保护）：[安全门禁脚本](tools/run_safe_ctest.ps1)、[打包脚本](tools/make_dist.ps1)（支持 `-DevelopmentCandidate` 基于已审计基线增量重装）。

## 开发与致谢

项目开发：**RainLain、猫与小行星**。协助开发：聆听风暴。媒体与美术：Gosed。测试鸣谢：Miyu、正在下载99%，以及提交反馈和帮助验证的朋友。

## 许可

[GPL-3.0-or-later](LICENSE)。第三方组件各自遵循原许可，见 [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt)（含 `libFLAC 1.5.0` BSD-3-Clause、`LAME/libmp3lame` LGPL-2.0-or-later 等）、[OPRA-NOTICE.txt](OPRA-NOTICE.txt) 与随包 `third-party/` 目录（含 OpenList AGPL v3 与 OpenList-Frontend MIT 说明）。AMD、NVIDIA、Microsoft 等厂商组件不因随包分发而改用本项目许可。

RLPlayer 为独立开源项目，与商业播放器厂商无隶属关系。
