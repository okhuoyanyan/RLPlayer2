# RLPlayer cloudcore（OpenList 派生）

本目录是 OpenList v4.2.10 的裁剪/二次开发副本，用于 RLPlayer 内置云盘内核。

- 上游：https://github.com/OpenListTeam/OpenList
- 上游版本：v4.2.10（commit 7c26f10）
- 许可证：AGPL-3.0，见本目录 LICENSE
- RLPlayer 经 C ABI 调用 `rlcloud.dll`。需要由原版 OpenList 提供目录和文件时，可连接已有实例，或使用包内的原版程序。阿里云盘的共享授权走单独的临时本机原版进程。

## 3.6.7 默认接入

1. 在 RLPlayer 打开 [OpenList 官方授权页](https://api.oplist.org/)，选择相应网盘，并使用由 OpenList 提供的应用参数。
2. 在网盘官方页面用自己的账号登录并同意授权，把授权页返回的令牌填回 RLPlayer。
3. 在 RLPlayer 勾选音乐文件夹或单曲，扫描后从公共曲库查看。

百度网盘、115 网盘、123 云盘、OneDrive（全球版）和 Google Drive 的共享授权由 `rlcloud.dll` 接入。阿里云盘使用同一授权入口，由包内原版 OpenList 在独立的本机环回进程中挂载。该进程使用内存数据库，退出后重新按账号建立挂载。夸克网盘、迅雷云盘、天翼云盘和中国移动云盘可以通过已配置该网盘的 OpenList 实例连接。实例可以是已有服务，也可以是包内原版在本机启动的服务。

共享的是 OpenList 的应用身份，每位用户确认授权后签发的令牌只对应自己的网盘账号。Windows 上由 RLPlayer 管理的账号凭据通过当前用户的 DPAPI 加密保存。按驱动使用 OpenList 官方续期服务或网盘官方接口续期，轮换后的个人令牌由 Windows 宿主保存。

Google Drive 与 OneDrive 之前使用的自有应用授权以及经用户同意使用的 rclone 只读连接保留兼容。历史 rclone 线路中，Google 请求 `drive.readonly`，OneDrive 请求 `Files.Read offline_access`。

rclone 上游源码为 [v1.75.2](https://github.com/rclone/rclone/tree/v1.75.2)。
`go.mod` 固定版本，`go.sum` 校验 Go 模块，`RCLONE-LICENSE.txt`
保留上游 MIT 许可证原文。发行包也在 `third-party/rclone/COPYING` 附该许可证。

## 旧版开发者接入（兼容记录）

保留 `Local`、`WebDav` 和 S3 驱动。以下商业连接只使用各服务的官方授权。

| 网盘 | 旧版注册名 | 旧版开发者接入所需授权 | 官方资料 |
| --- | --- | --- | --- |
| 百度网盘 | `BaiduNetdisk` | 为本应用申请 `client_id`、`client_secret`，由用户授权得到 `refresh_token`。 | [百度网盘开放平台](https://yun.baidu.com/union/openAbility/openCapabilityDetails) |
| 迅雷网盘 | 暂无 | 已公开的迅雷下载 SDK、微应用和第三方账号登录均缺已有个人盘文件列表和读取的公开授权接口。 | [迅雷开放平台](https://open.xunlei.com/doc) |
| 夸克网盘 | `QuarkOpen` | 由平台分配 `app_id`、`sign_key`，以及本应用获授权的 `access_token`。到期后从授权渠道换新。 | [夸克开放平台](https://open.quark.cn/) |
| 阿里云盘 | `AliyundriveOpen` | 开放平台为本应用分配 `client_id`、`client_secret`，由用户授权得到 `refresh_token`。选择已获授权的资料库。 | [阿里云盘开放平台开发者服务协议](https://terms.alicdn.com/legal-agreement/terms/c_end_product_protocol/20230417091441833/20230417091441833.pdf) |
| 115 网盘 | `115 Open` | 使用应用登记后由用户完成官方开放平台授权取得的 `refresh_token`，可同时配置 `access_token`。 | [115 开放平台](https://www.yuque.com/115yun/open) |
| 123 云盘 | `123 Open` | 填写开发者开放平台发放的 `ClientID` 和 `ClientSecret`，内核向官方 API 换取访问令牌。 | [123 云盘开放平台](https://www.123pan.com/developer/) |
| 天翼云盘 | `189CloudOpen` | 由天翼账号开放平台批准接入「账号+云」旧版合作 REST，应用使用 `app_secret` 与云存储授权的 `access_token`。默认打开合作应用获授的目录。 | [天翼合作能力](https://id.189.cn/html/api_detail_191.html)、[REST 规范](https://id.189.cn/html/api_detail_121.html) |
| 中国移动云盘 | `139CloudOpen` | 企业入驻并申请个人云盘基础能力及目标渠道，按审批配置白名单。使用本应用的 `app_id`、`app_secret`、`channel_id`、用户授权时的 `device_id` 和 `access_token`。可填文件宿主手机号 `owner_msisdn`。令牌续期使用上次访问令牌，快照更新 `access_token` 和 `expires_at`。 | [授权及刷新](https://open.yun.139.com/open/index.html#/help-document-new/index?type=API&id=51)、[目录](https://open.yun.139.com/open/index.html#/help-document-new/index?type=API&id=67)、[下载](https://open.yun.139.com/open/index.html#/help-document-new/index?type=API&id=91) |
| OneDrive | `Onedrive` | 注册 Microsoft Entra 应用，申请文件读取权限和离线访问。设备代码授权使用 `client_id`、`refresh_token` 和完成授权时的 `tenant`、`region`。旧授权码配置可带 `redirect_uri` 与应用 `client_secret`。 | [Microsoft 设备代码流程](https://learn.microsoft.com/en-us/entra/identity-platform/v2-oauth2-device-code) |
| Google Drive | `GoogleDrive` | 启用 Drive API，为本应用创建 OAuth 客户端，使用 `client_id`、`client_secret` 与用户授权的 `refresh_token`。全盘浏览取决于获授范围。 | [Google Drive OAuth 范围](https://developers.google.com/workspace/drive/api/guides/api-specific-auth) |

## 播放器与内核的接口

- rlcloud_version
- rlcloud_init(config_json) -> handle。接收 `driver`、`root`、`addition`、`data_dir`、`mount_id`。后者由宿主为商业授权身份生成并保存，同一账号轮换令牌时必须延用，切换授权账号时必须更换。
- rlcloud_list(handle, relative_path) -> json
- rlcloud_link(handle, relative_path) -> json
- rlcloud_prepare(handle, relative_path) -> json。Local 和 WebDAV 的 PCM WAV 返回带挂载标识的队列路径。商业 HTTP 下载先验证服务端确实返回正确字节区间，再启用 WAV 按需播放。旧版阿里云盘驱动的 callback reader 使用完整下载缓存方式。其他格式按原解码流程使用缓存。
- rlcloud_config_snapshot(handle) -> json。仅供本地宿主持久化，返回 `addition` 内允许保存的变化令牌。由宿主合并并加密保存。公开 HTTP API、驱动名单和日志均不提供此数据。
- rlcloud_fetch(handle, relative_path) -> json。显式完整下载供需要本地文件的解码器和投放使用。
- rlcloud_open_read(handle, path, &reader, &size)、rlcloud_read_at(reader, offset, buffer, bytes)、rlcloud_close_read(reader)。打开和读取成功返回空指针，错误字符串交给 rlcloud_free_string。每次最多 1 MiB，已打开的读取器持有文件和挂载，直至关闭。
- rlcloud_close(handle)
- rlcloud_driver_names
- rlcloud_openlist_grant_supported(provider)。供宿主检查当前 DLL 支持的共享授权方式。
- rlcloud_free_string

## 构建

Windows 的 CMake 目标 rtaweb 会一并构建 rlcloud。单独编译 DLL 可在 PowerShell 执行：

    python -B 'D:\RTA-hqplayer\_development\RLPlayer-3.5.8\tools\build_cloudcore.py' --build 'D:\RTA-hqplayer\_development\RLPlayer-3.5.8\build358'

开发机实际使用 D:\RTA-hqplayer\build-temp 下的 Go/LLVM 工具链，不进入发布包。

## 注意

- 这是 AGPL 代码的修改版；发布二进制时必须同时提供对应源码/合规获取方式并保留许可证。
- Local 和本机 WebDAV 回归覆盖逐字比对、多级目录、起播与跳转。3.6.6 已用真实百度账号验证单曲与文件夹中的两首专用 WAV 入库及文件字节。3.6.7 的共享授权和阿里云盘挂载已用合成夹具验证相应协议与运行路径。3.6.7 尚待逐家完成真实账号验收，S3 也待实机验证。
- WAV 解码保留原始整数或浮点位型，当前支持 RIFF/WAVE 的 8、16、24、32 位整数与 32 位浮点。主数据前的头部上限为 1 MiB。WebDAV 需要提供文件长度并正确响应 HTTP Range。返回整文件、区间错位或响应提前结束都会报告错误。
- Windows 由当前用户的 DPAPI（系统凭据加密）保存已管理连接。旧开发用 `cloudcore.json` 仍可读取。二进制和对应源码包应排除私有配置、凭据与运行日志。
