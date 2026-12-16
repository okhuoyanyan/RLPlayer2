// src/meta/tags_native.h — 原生标签快速通道（FLAC / WAV / MP3 / OGG）
//
// 为什么要有这个文件（261025-01 一.1 / 一.8「15000 首要等几分钟」）：
//   旧实现每次全量扫描对**每个文件**起一次 ffprobe 进程（library.h lib_probe_one），
//   实测 45.9 首/s（3000 首 65.4 s）。瓶颈不是解码，而是 CreateProcess + ffprobe 启动。
//   FLAC/WAV/MP3/OGG 四类容器的「标题/艺术家/专辑/碟号/流派/年份/采样率/位深/声道/时长/封面有无」
//   全都在文件头部几个 KB 里，本地解析 0.1~0.5 ms 就能拿到，不需要进程。
//
// 设计约束（铁律 3/4：判据要能单独否定，未解决项必须写明）：
//   1. **只做加法，不做假设**：任何结构异常/不支持的变体 ⟹ 返回 false，调用方原样回退 ffprobe。
//      绝不「猜一个值」—— 解析器宁可什么都不给，也不能给错（错值会进索引，之后按 mtime+size 复用）。
//   2. **与 ffprobe 的语义逐字段对齐**，因为回归判据是「同一份夹具下，开关 RLPLAYER_NATIVE_TAGS 的
//      扫描结果完全一致」。为此本文件刻意复刻了 ffprobe/ffmpeg 的若干行为（每条都有实测依据，见下）：
//        * FLAC 时长 = STREAMINFO.total_samples / sample_rate（不是按文件大小估）
//        * WAV 时长 = data 字节 / block_align / sample_rate（data 声明长度超出文件时按实际长度截断）
//        * MP3 有 Xing/Info：时长 = (frames*spf - LAME delay - LAME padding) / sr
//          （实测 10 个真实 MP3：只算 frames*spf 会偏 26~51 ms = 1~2 帧；减掉 LAME 头里的
//            delay/padding 后与 ffprobe **逐样本相等**）
//        * MP3 无 Xing（纯 CBR）：时长 = (文件字节 - ID3v2 长度) * 8 / 首帧码率
//          （实测 noxing 夹具与 ffprobe 相等；注意 ffmpeg **不减** ID3v1 的 128 字节，这里也不减）
//        * OGG 时长 = 末页 granulepos / 采样率（实测与 ffprobe 逐样本相等）
//        * 位深：ffprobe 的 bits_per_raw_sample 对 16-bit WAV / MP3 / OGG 是 **N/A**，旧代码于是
//          统一写成 16；原生解析必须复刻这一点（WAV 16-bit→16、24-bit→24，MP3/OGG→16）。
//   3. **整体关闭**：环境变量 RLPLAYER_NATIVE_TAGS=0（也认 off/false/no）⟹ 一律走 ffprobe。
//
// 能力与保底（每条都对应本文件里的 early-return）：
//   FLAC：STREAMINFO（采样率/位深/声道/总样本）+ VORBIS_COMMENT（TITLE/ARTIST/ALBUM/
//         ALBUMARTIST/DATE/GENRE/TRACKNUMBER/DISCNUMBER）+ PICTURE 块与 METADATA_BLOCK_PICTURE
//         （**只判 ffprobe 会不会建封面流**：MIME 必须是它认识的图片类型，见 picture_mime_accepted）；
//         跳过 ID3v2 前缀（ffprobe 对 FLAC 也只认 Vorbis comment，实测）；total_samples=0（流式 FLAC）⟹ 回退。
//   WAV ：RIFF/WAVE + fmt （PCM/float，含 WAVE_FORMAT_EXTENSIBLE）+ data 长度算时长
//         + LIST/INFO（INAM/IART/IPRD/IGNR/ICRD/ITRK/IPRT）
//         + "id3 " 块（ID3v2 in RIFF；帧解析与 MP3 **共用** parse_id3v2_tag）
//         + bext（origination_date → date，偏移 320 起 10 字节）。
//         三类标签合并成最终值，口径是**先到先得**（第一个非空值赢）—— 不是 ffmpeg 的语义，
//         而是 net::library.h lib_probe_one 的**实际**行为（段标记因 CRLF 匹配不上，见未解决项 8）.
//         APIC（id3 块里）的有效性判据与 MP3 相同：MIME 必须是 ffprobe 认识的图片类型才建封面流。
//         RF64/RIFX/非 PCM/iXML/axml ⟹ 回退（XML 元数据的字段映射未实测，见未解决项 5）。
//   MP3 ：ID3v2.3/2.4 文本帧（TIT2/TPE1/TALB/TPE2/TPOS/TCON/TDRC/TYER/TRCK）+ APIC
//         + 首帧 Xing/Info（含 LAME delay/padding）或 CBR 估算。ID3v2.2 / unsynchronisation /
//         帧标志位 / 数字流派引用（TCON='(17)'）⟹ 回退。
//         ⚠️ **ID3v1 故意不读**：实测 ffprobe 9.0 对「只有 ID3v1」的 MP3 返回**零标签**，
//            读了反而与 ffprobe 不一致（会把「没有标签」变成「有标签」）。
//         ⚠️ APIC 的**描述**会成为封面流的 title；ffprobe 先打印流、后打印 format，而 lib_probe_one
//            只取第一个非空值 ⟹ **描述压过 TIT2**（实测：TIT2=TitleFromTIT2 + 描述=DescFromAPIC
//            时 ffprobe 路径给的是 DescFromAPIC）。这里照做，否则 A/B 会红。
//   OGG ：第一页的 Vorbis identification（声道/采样率）+ 注释包（可跨页）
//         的 TITLE/ARTIST/ALBUM/ALBUMARTIST/DATE/GENRE/TRACKNUMBER/DISCNUMBER
//         + METADATA_BLOCK_PICTURE（base64 前缀解出 MIME 后按同一口径判）+ 末页 granulepos 算时长。
//         Opus/Speex/Theora/链式流/找不到末页 ⟹ 回退。
//
// 实测覆盖（MUSIC）：WAV 71/71 全部原生（原先 19/71 —— 52 个带 "id3 " 块/bext 的此前每次都要起
// ffprobe 进程）；四类容器合计 654 个文件，原生 654（100%）。build/testdata 98 个文件也是 100%。
// 扫描吞吐见 tests/test_tags_native.cpp 的 [3]，WAV 专项 A/B 见 [5]。
//
// ⚠️ 未解决项（铁律 4）：
//   1) ID3v2 文本帧 enc=0（ISO-8859-1）按**原字节透传**，与 ffmpeg 的行为一致（实测）；但如果将来
//      ffmpeg 改成转码 Latin-1，这里会与 ffprobe 有非 ASCII 差异（真实库的 MP3 全是 enc=1，A/B 未出现）。
//   2) TCON 数字流派引用（"(17)" / "17"）会回退 ffprobe —— 没抄 ffmpeg 的 192 条流派表，
//      抄不全就是错值，宁可慢一次。
//   3) WAV INFO 原字节留在 dump_wav_sources。读者显示值按同文件 Unicode / CSET / RIFF 默认字符集解析。
//   4) 只覆盖 4 类容器；ape/wv/m4a/dsf/dff 等一律回退 ffprobe。
//   5) WAV 的 iXML/axml 仍回退 ffprobe（XML 字段到 ffprobe 键的映射没实测过，本库 0 个样本）。
//   6) WAV 的 "id3 " 块里的 ID3v2.2 / unsynchronisation / 帧标志位同样回退（与 MP3 同口径）；
//      bext 长度 < 337 也回退 —— 实测 ffmpeg 9.0 对短 bext 会**整份文件报 invalid data**，
//      这时原生解析"成功"反而与 ffprobe 不一致。
//   7) 数字流派引用（TCON="(17)"）只有**真的入库**才回退：WAV 里如果前面的 LIST/INFO 已经占了
//      genre（先到先得），这个数字值根本进不了最终标签（实测），就不必多起一个 ffprobe。
//   8) ⚠️ **依赖 library.h 的一个既有缺陷**（不在本任务可改范围，记录在案）：lib_probe_one 用
//      `-of default=nw=0` 的段标记 [FORMAT]/[STREAM] 判断标签权威性，但 ffprobe 输出是 CRLF，
//      行末的 '\r' 让 `line == "[FORMAT]"` **永远为假** ⟹ inFormat 恒 false ⟹ put() 只在目标为空时
//      赋值。后果有两个：
//        a) 多个来源的同键标签（WAV 的 LIST + id3 块，ffprobe 会打出两条）取**第一条**，与 ffmpeg
//           的"后者覆盖"相反；本文件因此也按"先到先得"实现（否则 A/B 与索引逐字节两条判据全红）。
//        b) 流标签（APIC 描述 / OGG 的流内 Vorbis comment）会**压过** format 标签，与代码注释里
//           写的"format 优先、缺失回退 stream"不一致。
//      修 library.h 会让本条与本文件的合并口径一起失效，必须同步改（并重跑 [5] 的两条判据）。
#pragma once
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "platform/env.h"    // get_env_wide（线程安全的 GetEnvironmentVariableW 包装）
#include "platform/text.h"   // utf8_to_wide / wide_to_utf8_checked
#include "meta/cue.h"        // strict UTF-8 validation used by local metadata readers

namespace rta::meta::native {

// ---------------------------------------------------------------------------
// 解析结果：字段与 net::LibTrack 一一对应（lib_probe_one 原样拷贝）
// ---------------------------------------------------------------------------
struct TagInfo {
    std::string title, artist, album, albumArtist, genre, date;
    int    trackNo = 0, discNo = 0, year = 0;
    int    sampleRate = 0, channels = 0, bits = 0;
    double duration = 0.0;
    bool   hasCover = false;
    bool   wavHasCharset = false;
    std::string codec;        // ffprobe 的 codec_name（flac / pcm_s16le / mp3 / vorbis）
};

// 统计（无锁原子量）：调用方用它报告「原生命中 / 回退」比例。
struct SharedStats {
    std::atomic<unsigned long long> attempted{0};
    std::atomic<unsigned long long> parsed{0};
    std::atomic<unsigned long long> fellBack{0};
};
inline SharedStats& stats() { static SharedStats s; return s; }

// RLPLAYER_NATIVE_TAGS=0/off/false/no ⟹ 关闭原生通道（默认开）
//
// 为什么用 GetEnvironmentVariableW 而不是 _wgetenv：扫描是 8 线程并行，每个文件都会问一次开关；
// MS CRT 的 _wgetenv 返回的是**共享缓冲**（它自己被标记为 deprecated，建议 _wdupenv_s），
// 并发读有撕裂风险。GetEnvironmentVariableW 是线程安全的，且不用分配内存。
// RLPLAYER_TAG_GUESS=0/off/false/no ⟹ 关闭「问号标签智能修复」整条链路（跨块择优 + 文件名兜底），
// 行为回到 261025-02（只做"纯占位不占位"）。默认开。
// 为什么要有总开关：这是**唯一**会在解析器里"推断"值的地方（推错了会进索引），
// 用户必须能在不改代码的情况下整体关掉（设置项 RLPLAYER_TAG_GUESS 由 launcher/配置写入环境变量）。
inline bool guess_enabled() {
    // 平台层：GetEnvironmentVariableW + 64 个 UTF-16 单元的缓冲（与原实现同一缓冲语义）
    std::wstring v;
    const unsigned n = rta::platform::get_env_wide("RLPLAYER_TAG_GUESS", 64, v);
    if (n == 0 || n >= 64) return true;
    std::string s;
    for (unsigned i = 0; i < n; ++i) if (v[i] < 128) s.push_back((char)v[i]);
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    if (s == "0" || s == "off" || s == "false" || s == "no") return false;
    return true;
}

// ---------------------------------------------------------------------------
// 261027-01 新增：两个**独立**开关（用户要求「新增的能力必须能单独关掉，出问题能回退」）
//
//   RLPLAYER_TAG_FILL=0/off/false/no
//     ⟹ 关闭「'?' 填坑（残值补齐）」这条 261027-01 新能力：同文件第二来源的同长同形补齐、
//        外部源补全、文件名模式匹配三阶段全部不生效。行为与 261026-02 收尾版**逐字节相同**
//        （回归判据：真实库 655 个文件逐字段 TSV 与旧二进制 diff = 0，见 tests [8]）。
//   RLPLAYER_TAG_ONLINE=0/off/false/no
//     ⟹ 关闭「外部源补全」这一阶段（QQ / 网易云 / iTunes / dizzylab）。
//        默认开，但**没有安装发现者时它什么都不做**（见 set_online_finder 的注释），
//        所以默认状态下它既不联网、也不改变任何字节。
//
// 为什么另开开关而不是并进 RLPLAYER_TAG_GUESS：
//   261026-02 的 −97.8% 已经过用户验收，任何新增的「推断」都必须能单独回退；
//   把新规则塞进已有开关就做不到「只退新的、不退旧的」。
// ---------------------------------------------------------------------------
// 通用的「这个环境变量是不是被设成了关」：存在且（去首尾空白、忽略大小写后）等于 0/off/false/no。
// 实现照抄 enabled()/guess_enabled() 的口径（GetEnvironmentVariableW 而不是 _wgetenv —— 扫描是
// 多线程，_wgetenv 返回共享缓冲）；新开关复用这一份，避免第三份复制粘贴出偏差。
inline bool env_switch_off(const char* name) {
    std::wstring v;
    const unsigned got = rta::platform::get_env_wide(name, 64, v);
    if (got == 0 || got >= 64) return false;               // 未设置 = 开
    // ⚠️ 用 .data() + 长度：std::wstring(v, got) 在 v 也是 std::wstring 时命中"子串构造函数"
    //    （从下标 got 到结尾），而不是"前 got 个字符"。改这一行会让开关静默失效（实测会红）。
    std::wstring s(v.data(), (size_t)got);
    for (auto& c : s) c = (wchar_t)::towlower((wint_t)c);
    const size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return false;             // 全空白 = 当成没设
    const size_t b = s.find_last_not_of(L" \t\r\n");
    s = s.substr(a, b - a + 1);
    return s == L"0" || s == L"off" || s == L"false" || s == L"no";
}
inline bool fill_enabled()   { return !env_switch_off("RLPLAYER_TAG_FILL"); }
inline bool online_enabled() { return !env_switch_off("RLPLAYER_TAG_ONLINE"); }

// ---------------------------------------------------------------------------
// 261027-01：外部源补全的**发现者接口**（QQ / 网易云 / iTunes / dizzylab）
//
// 为什么是「回调」而不是在本文件里直接联网：
//   本文件是解析器（每文件一次、扫描默认 8 线程）。在这里直接发 HTTP 会让
//     a) 扫描吞吐被网络 RTT 支配（离线用户还会被超时拖死）；
//     b) 解析器从「只读本地字节」变成「有外部依赖」，A/B 判据（native vs ffprobe）不再可复现。
//   所以：**匹配逻辑留在本文件**（纯函数、可离线单测），**取候选的那一步由调用方注入**。
//   注入点只需一行：rta::meta::native::set_online_finder(fn);（fn 里调 provider.h 的搜索链）。
//   ⚠️ 截至本次交付，src/meta/enrich.h / net/library.h 里**还没有**这一行（不在本任务可改范围），
//      所以默认状态下外部源阶段是空转的；真实库上真正生效的是阶段 1（同文件第二来源）。
//      需要接入时见 tests/test_tags_native.cpp [9] 的 stub，照抄即可。
// ---------------------------------------------------------------------------
struct OnlineCandidate {
    std::string title, artist, album;
    std::string source;        // "qq" / "netease" / "itunes" / "dizzylab"（只进日志）
};
struct OnlineQuery {
    std::string file;          // 完整路径（可能为空）
    std::string artist, albumArtist, album, title;
    int trackNo = 0;
};
// 返回 true 且 out 非空 ⟹ 拿到了候选（失败/超时返回 false —— 调用方会退到下一阶段）。
using OnlineFinder = bool (*)(void* user, const OnlineQuery& q, std::vector<OnlineCandidate>* out);

namespace detail {
inline std::atomic<OnlineFinder>& online_finder_slot() {
    static std::atomic<OnlineFinder> p{nullptr};
    return p;
}
inline std::atomic<void*>& online_finder_user_slot() {
    static std::atomic<void*> p{nullptr};
    return p;
}
} // namespace detail

// 安装/卸载发现者（启动时调一次；可传 nullptr 卸载）。
// 线程安全：probe_file 可能在扫描线程里并发读，这里用原子量发布。
inline void set_online_finder(OnlineFinder fn, void* user = nullptr) {
    detail::online_finder_user_slot().store(user, std::memory_order_release);
    detail::online_finder_slot().store(fn, std::memory_order_release);
}
inline OnlineFinder online_finder() { return detail::online_finder_slot().load(std::memory_order_acquire); }

inline bool enabled() {
    std::wstring v;
    const unsigned n = rta::platform::get_env_wide("RLPLAYER_NATIVE_TAGS", 64, v);
    if (n == 0 || v[0] == L'\0') return true;              // 未设置 = 开
    std::wstring s(v.data(), (n > 64 ? 64 : (size_t)n));   // .data()：同上，别用子串构造函数
    std::wstring low;
    for (wchar_t c : s) low.push_back((wchar_t)::towlower((wint_t)c));
    // 去首尾空白（用户可能写 " 0 "）
    const size_t a = low.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return true;
    const size_t b = low.find_last_not_of(L" \t\r\n");
    low = low.substr(a, b - a + 1);
    return !(low == L"0" || low == L"off" || low == L"false" || low == L"no");
}

namespace detail {

// ---- 小工具 ----
inline uint16_t le16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t le32(const unsigned char* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline uint32_t be32(const unsigned char* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
inline uint64_t be64(const unsigned char* p) { return ((uint64_t)be32(p) << 32) | (uint64_t)be32(p + 4); }
inline uint64_t le64s(const unsigned char* p) {   // granulepos 是有符号 64 位，-1 表示无
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}
// ID3v2 的「syncsafe」整数（每字节只用 7 位）
inline uint32_t syncsafe28(const unsigned char* p) {
    return ((uint32_t)(p[0] & 0x7f) << 21) | ((uint32_t)(p[1] & 0x7f) << 14) |
           ((uint32_t)(p[2] & 0x7f) << 7) | (uint32_t)(p[3] & 0x7f);
}
inline bool starts_with(const unsigned char* p, size_t n, const char* lit) {
    const size_t m = std::strlen(lit);
    return n >= m && std::memcmp(p, lit, m) == 0;
}
// 与 net/library.h lib_probe_one 的 put() 完全相同的尾部修剪（'\r' 与空格），再加 NUL 与制表语料的尾部清理。
// 为什么要在这里做：ffprobe 路径的标签值会经过 lib_probe_one 的 put() 修剪，原生路径必须给出同样的值，
// 否则「开关变量的 A/B」在带尾随空格的标签上会不一致。
inline std::string trim_tag_tail(std::string v) {
    // 尾部清理与 net/library.h lib_probe_one 的 put() **逐字符一致**：只砍 '\r' 与空格；
    // 额外砍 '\0'（ID3/INFO 的 C 字符串终止符在 ffprobe 的输出里本来就被截断了）。
    // 刻意不砍 '\t'/'\n'：put() 不砍，多砍就会与 ffprobe 路径产生差异。
    while (!v.empty() && (v.back() == '\r' || v.back() == ' ' || v.back() == '\0')) v.pop_back();
    return v;
}
inline std::string lower_ascii(std::string k) {
    for (auto& c : k) c = (char)std::tolower((unsigned char)c);
    return k;
}

// UTF-16（LE/BE）→ UTF-8。失败（非法代理对外的超长/截断）返回 false ⟹ 调用方回退。
inline bool utf16_to_utf8(const unsigned char* p, size_t n, bool big, std::string* out) {
    out->clear();
    if (n & 1u) return false;                       // 奇数长度：编码坏了
    if (n == 0) return true;
#ifdef _WIN32
    std::wstring w;
    w.reserve(n / 2);
    for (size_t i = 0; i + 1 < n; i += 2) {
        const uint16_t u = big ? (uint16_t)((p[i] << 8) | p[i + 1]) : (uint16_t)(p[i] | (p[i + 1] << 8));
        w.push_back((wchar_t)u);
    }
    // 平台层：CP_UTF8, flags=0, 显式长度；返回 false = 平台转换失败（原实现在 m <= 0 时回退）
    return rta::platform::wide_to_utf8_checked(w, *out);
#else
    for (size_t i = 0; i + 1 < n; i += 2) {
        uint32_t u = big ? (uint32_t)((p[i] << 8) | p[i + 1]) : (uint32_t)(p[i] | (p[i + 1] << 8));
        if (u >= 0xD800 && u <= 0xDBFF) {
            if (i + 3 >= n) return false;
            const uint32_t lo = big ? (uint32_t)((p[i + 2] << 8) | p[i + 3])
                                    : (uint32_t)(p[i + 2] | (p[i + 3] << 8));
            if (lo < 0xDC00 || lo > 0xDFFF) return false;
            u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
            i += 2;
        } else if (u >= 0xDC00 && u <= 0xDFFF) {
            return false;
        }
        if (u < 0x80) out->push_back((char)u);
        else if (u < 0x800) { out->push_back((char)(0xC0 | (u >> 6))); out->push_back((char)(0x80 | (u & 0x3F))); }
        else if (u < 0x10000) {
            out->push_back((char)(0xE0 | (u >> 12)));
            out->push_back((char)(0x80 | ((u >> 6) & 0x3F)));
            out->push_back((char)(0x80 | (u & 0x3F)));
        } else {
            out->push_back((char)(0xF0 | (u >> 18)));
            out->push_back((char)(0x80 | ((u >> 12) & 0x3F)));
            out->push_back((char)(0x80 | ((u >> 6) & 0x3F)));
            out->push_back((char)(0x80 | (u & 0x3F)));
        }
    }
    return true;
#endif
}

// ---------------------------------------------------------------------------
// 只读随机访问字节流接口（本地 FileReader 与网盘 CloudBufferedStreamReader 共用）
// ---------------------------------------------------------------------------
class ByteStreamReader {
public:
    virtual ~ByteStreamReader() = default;
    virtual bool ok() const = 0;
    virtual long long size() const = 0;
    virtual bool read_at(long long off, void* dst, size_t n) const = 0;
    virtual size_t read_up_to(long long off, void* dst, size_t n) const = 0;
    virtual long long mp3_scan_limit() const { return 1 << 20; }
};

class FileReader final : public ByteStreamReader {
public:
    bool open(const std::string& utf8Path) {
        std::error_code ec;
        std::filesystem::path p = make_path(utf8Path);
        size_ = (long long)std::filesystem::file_size(p, ec);
        if (ec) { ok_ = false; return false; }
        f_.open(p, std::ios::binary);
        ok_ = (bool)f_ && size_ > 0;
        return ok_;
    }
    bool ok() const override { return ok_; }
    long long size() const override { return size_; }
    // 精确读 n 字节（越界/短读返回 false）
    bool read_at(long long off, void* dst, size_t n) const override {
        if (off < 0 || n == 0 || off + (long long)n > size_) return false;
        f_.clear();
        f_.seekg((std::streamoff)off, std::ios::beg);
        f_.read((char*)dst, (std::streamsize)n);
        return (size_t)f_.gcount() == n;
    }
    size_t read_up_to(long long off, void* dst, size_t n) const override {
        if (off < 0 || off >= size_) return 0;
        const size_t want = (size_t)std::min<long long>((long long)n, size_ - off);
        if (want == 0) return 0;
        f_.clear();
        f_.seekg((std::streamoff)off, std::ios::beg);
        f_.read((char*)dst, (std::streamsize)want);
        return (size_t)f_.gcount();
    }
private:
    static std::filesystem::path make_path(const std::string& utf8) {
        // 宽字符构造（见 library.h p8 注释）：平台层 utf8_to_wide 用的就是 CP_UTF8/flags 0，
        // 与迁移前的 platform::detail::widen 同一个 API —— 只差"-1 长度"vs"显式长度"，
        // 对路径（不含内嵌 NUL）逐字节等价。
        return std::filesystem::path(rta::platform::utf8_to_wide(utf8));
    }
    mutable std::ifstream f_;
    long long size_ = 0;
    bool ok_ = false;
};

// ---------------------------------------------------------------------------
// Vorbis Comment（FLAC 元数据块与 OGG 注释包共用）：vendor_len + count + [len + "KEY=value"]*
// 键名大小写不敏感；重复键「后者覆盖前者」（与 ffmpeg 把每条都 av_dict_set 的行为一致）。
// 已知键到字段的映射刻意复刻 ffprobe 的 vorbiscomment metadata_conv：
//   ALBUMARTIST -> album_artist、TRACKNUMBER -> track、DISCNUMBER -> disc
// 但也接受 ALBUM_ARTIST/TRACK/DISC 这类本身就叫 album_artist/track/disc 的键 —— 因为
// lib_probe_one 是「键名小写后按 album_artist/track/disc 取值」，ffprobe 会把未知键原样打出来，
// 所以这两种拼写在 ffprobe 路径上是**同一个结果**。
// ---------------------------------------------------------------------------
struct VorbisCommentOut { bool hasPicture = false; bool hasCoverArt = false; };

// ---------------------------------------------------------------------------
// 内嵌封面「存在性」判定的唯一口径（2026-10-25 实测，必须与 ffprobe 一致）：
//   ffmpeg 只在 MIME 是它认识的图片类型时才真的**建一条 video 流**；其它情况（空 MIME / 未知类型 /
//   MIME 长度 > 64）它只是忽略（有的还会打一行 warning）。而 lib_probe_one 的 hasCover 判据就是
//   「有没有 codec_type=video 的流」——所以原生通道也必须按 MIME 判，而不是「见到 PICTURE 块就算」。
//   实测（本机 ffprobe 9.0）：
//     FLAC PICTURE：image/jpeg|jpg|png|gif|bmp|webp|tiff → 有 video 流；"" / "image/xyz" /
//                   "image/JPEG"（大写）/ 64~65 字节未知串 → 无 video 流。**大小写敏感**。
//     ID3 APIC   ：同一组类型都建流，且**大小写不敏感**（image/JPEG 也建流）。
//   真实库现状（MUSIC 572 个 FLAC）：333 个文件的 PICTURE 块 MIME 是**空串**（作者工具写坏了），
//   ffprobe 因此报 hasCover=0 —— 原生命中同样给 0，才与旧索引逐字段一致。
// ---------------------------------------------------------------------------
inline bool mime_is_known_image(const std::string& mime, bool caseInsensitive) {
    static const char* kOk[] = { "image/jpeg", "image/jpg", "image/png", "image/gif",
                                 "image/bmp", "image/webp", "image/tiff" };
    for (const char* k : kOk) {
        if (mime.size() != std::strlen(k)) continue;
        if (caseInsensitive) { if (_strnicmp(mime.c_str(), k, mime.size()) == 0) return true; }
        else if (mime == k) return true;
    }
    return false;
}
// p 指向 FLAC picture 结构起点：[type u32][mime_len u32][mime ...]
inline bool picture_mime_accepted(const unsigned char* p, size_t n, bool caseInsensitive) {
    if (n < 8) return false;
    const uint32_t mimeLen = be32(p + 4);
    if (mimeLen == 0 || mimeLen > 64) return false;
    if (n < 8 + (size_t)mimeLen) return false;
    return mime_is_known_image(std::string((const char*)p + 8, (size_t)mimeLen), caseInsensitive);
}
// ID3 APIC 帧体：encoding(1) + MIME(ISO-8859-1, NUL 结尾) + picture type(1) + description + data
inline bool apic_mime_accepted(const unsigned char* body, size_t n) {
    if (n < 3) return false;
    size_t i = 1;
    while (i < n && body[i] != 0) ++i;
    const size_t mimeLen = i - 1;
    if (mimeLen == 0 || mimeLen > 64) return false;
    return mime_is_known_image(std::string((const char*)body + 1, mimeLen), true);   // APIC 大小写不敏感（实测）
}

// base64 前缀解码（METADATA_BLOCK_PICTURE 是 base64 的 FLAC picture 结构；只要前 ~96 字节即可判 MIME）
inline int b64val(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}
inline bool base64_prefix(const char* s, size_t n, size_t need, std::vector<unsigned char>& out) {
    out.clear();
    out.reserve(need);
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n && out.size() < need; ++i) {
        const int v = b64val((unsigned char)s[i]);
        if (v < 0) return false;                 // '=' 或非法字符：前缀里不该出现
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((unsigned char)((acc >> bits) & 0xFF));
        }
    }
    return out.size() >= need;
}
// 从 base64 的 METADATA_BLOCK_PICTURE 值判断「ffprobe 会不会建封面流」
inline bool comment_picture_has_cover(const std::string& b64) {
    std::vector<unsigned char> head;
    if (!base64_prefix(b64.data(), b64.size(), 8 + 64, head)) {
        // 长度不够 72 字节 → 图片结构必然读不全，ffmpeg 会失败 ⟹ 不算有封面
        return false;
    }
    return picture_mime_accepted(head.data(), head.size(), false);
}

inline void apply_vorbis_tag(TagInfo& t, const std::string& key, const std::string& val) {
    const std::string v = trim_tag_tail(val);
    if (key == "title")                     t.title = v;
    else if (key == "artist")               t.artist = v;
    else if (key == "album")                t.album = v;
    else if (key == "albumartist" || key == "album_artist") t.albumArtist = v;
    else if (key == "date")                 t.date = v;
    else if (key == "genre")                t.genre = v;
    else if (key == "track" || key == "tracknumber") t.trackNo = std::atoi(v.c_str());
    else if (key == "disc" || key == "discnumber")   t.discNo = std::atoi(v.c_str());
}

inline bool parse_vorbis_comment(const unsigned char* p, size_t n, TagInfo& t, VorbisCommentOut& vo,
                                 std::string& why) {
    if (n < 8) { why = "Vorbis comment 过短"; return false; }
    size_t q = 0;
    const uint32_t vendor = le32(p + q);
    q += 4;
    if (vendor > n - q) { why = "Vorbis vendor 长度越界"; return false; }
    q += vendor;
    if (q + 4 > n) { why = "Vorbis comment 计数缺失"; return false; }
    const uint32_t cnt = le32(p + q);
    q += 4;
    if (cnt > 100000u) { why = "Vorbis comment 条数异常"; return false; }
    for (uint32_t i = 0; i < cnt; ++i) {
        if (q + 4 > n) { why = "Vorbis comment 条目长度缺失"; return false; }
        const uint32_t len = le32(p + q);
        q += 4;
        if (len > n - q) { why = "Vorbis comment 条目越界"; return false; }
        const char* s = (const char*)(p + q);
        const char* eq = (const char*)std::memchr(s, '=', len);
        if (eq) {
            std::string key = lower_ascii(std::string(s, (size_t)(eq - s)));
            std::string val((const char*)(eq + 1), len - (size_t)(eq - s) - 1);
            if (key == "metadata_block_picture") vo.hasPicture = vo.hasPicture || comment_picture_has_cover(val);
            else if (key == "coverart")          vo.hasCoverArt = true;   // 非标准键：留给 ffprobe 判定
            apply_vorbis_tag(t, key, val);
        }
        q += len;
    }
    return true;
}

// ---------------------------------------------------------------------------
// FLAC
// ---------------------------------------------------------------------------
inline bool parse_flac(const ByteStreamReader& r, TagInfo& t, std::string& why) {
    long long pos = 0;
    unsigned char magic[4];
    if (!r.read_at(0, magic, 4)) { why = "FLAC: 读不到文件头"; return false; }
    if (std::memcmp(magic, "ID3", 3) == 0) {
        // 前置 ID3v2：ffprobe 对 FLAC 只认 Vorbis comment（实测带 ID3 前缀的夹具仍报 Vorbis 标签），
        // 所以这里也只是跳过，不解析。
        unsigned char h[10];
        if (!r.read_at(0, h, 10)) { why = "FLAC: ID3 头读不到"; return false; }
        const long long tagLen = 10 + (long long)syncsafe28(h + 6) + ((h[5] & 0x10) ? 10 : 0);
        if (tagLen <= 0 || tagLen + 4 > r.size()) { why = "FLAC: ID3 前缀长度越界"; return false; }
        pos = tagLen;
        if (!r.read_at(pos, magic, 4)) { why = "FLAC: fLaC 标记读不到"; return false; }
    }
    if (std::memcmp(magic, "fLaC", 4) != 0) { why = "FLAC: 不是 fLaC 容器"; return false; }

    long long p = pos + 4;
    bool gotSI = false, gotVC = false;
    long long totalSamples = -1;
    std::string vcWhy;
    for (;;) {
        unsigned char b[4];
        if (!r.read_at(p, b, 4)) { why = "FLAC: 元数据块头越界"; return false; }
        const bool last = (b[0] & 0x80) != 0;
        const int type = b[0] & 0x7f;
        const long long len = ((long long)b[1] << 16) | ((long long)b[2] << 8) | (long long)b[3];
        p += 4;
        if (len < 0 || p + len > r.size()) { why = "FLAC: 元数据块长度越界"; return false; }
        if (type == 0) {                       // STREAMINFO
            if (len < 34) { why = "FLAC: STREAMINFO 过短"; return false; }
            unsigned char si[34];
            if (!r.read_at(p, si, 34)) { why = "FLAC: STREAMINFO 读失败"; return false; }
            t.sampleRate = ((int)si[10] << 12) | ((int)si[11] << 4) | ((int)si[12] >> 4);
            t.channels   = (int)(((si[12] >> 1) & 0x7)) + 1;
            t.bits       = (int)(((((int)si[12] & 0x1) << 4) | ((int)si[13] >> 4))) + 1;
            totalSamples = ((long long)(si[13] & 0x0f) << 32) | (long long)be32(si + 14);
            gotSI = true;
        } else if (type == 4) {                // VORBIS_COMMENT
            if (gotVC) { why = "FLAC: 多个 VORBIS_COMMENT 块"; return false; }
            if (len > (8 << 20)) { why = "FLAC: VORBIS_COMMENT 过大"; return false; }
            if (len > 0) {
                std::vector<unsigned char> buf((size_t)len);
                if (!r.read_at(p, buf.data(), (size_t)len)) { why = "FLAC: VORBIS_COMMENT 读失败"; return false; }
                VorbisCommentOut vo;
                if (!parse_vorbis_comment(buf.data(), buf.size(), t, vo, vcWhy)) { why = "FLAC: " + vcWhy; return false; }
                if (vo.hasPicture) t.hasCover = true;
                if (vo.hasCoverArt) { why = "FLAC: 非标准 COVERART 键（交给 ffprobe）"; return false; }
            }
            gotVC = true;
        } else if (type == 6) {                // PICTURE：只读 MIME 前缀，判 ffprobe 会不会建封面流
            const size_t want = (size_t)std::min<long long>(len, 8 + 64);
            unsigned char ph[8 + 64] = {0};
            if (want > 0 && r.read_at(p, ph, want) && picture_mime_accepted(ph, want, false))
                t.hasCover = true;
        } else if (type == 127) {
            why = "FLAC: 非法元数据块类型 127";
            return false;
        }
        p += len;
        if (last) break;
        if (p + 4 > r.size()) { why = "FLAC: 元数据块链越界"; return false; }
    }
    if (!gotSI) { why = "FLAC: 缺 STREAMINFO"; return false; }
    if (t.sampleRate <= 0 || t.channels <= 0 || t.bits <= 0) { why = "FLAC: STREAMINFO 参数无效"; return false; }
    if (totalSamples <= 0) { why = "FLAC: 总样本数未知（流式编码）"; return false; }
    t.duration = (double)totalSamples / (double)t.sampleRate;
    t.codec = "flac";
    return true;
}

// ---------------------------------------------------------------------------
// ID3v2（MP3 的标签前缀 与 WAV 的 "id3 " 块共用）
//   * decode_id3_text_enc / apic_desc_text：文本编码与 APIC 结构；
//   * TagValues / TagMerger：合并口径（见下面那段实测说明，别改成「后者覆盖前者」）；
//   * parse_id3v2_tag：两种容器共用的帧解析（按字节来源抽象读取，见 ByteSource）。
// 紧跟其后的 parse_mp3 只是把结果落到 TagInfo，并补首帧/Xing 的时长口径。
// ---------------------------------------------------------------------------
inline bool decode_id3_text_enc(unsigned char enc, const unsigned char* p, size_t len, std::string& out,
                                std::string& why) {
    out.clear();
    if (enc == 0) {
        // ISO-8859-1：ffmpeg 原字节透传（实测），这里同样透传；只砍到第一个 NUL。
        size_t k = 0;
        while (k < len && p[k] != '\0') ++k;
        out.assign((const char*)p, k);
        return true;
    }
    if (enc == 3) {                                  // UTF-8
        size_t k = 0;
        while (k < len && p[k] != '\0') ++k;
        out.assign((const char*)p, k);
        return true;
    }
    if (enc == 1 || enc == 2) {                      // UTF-16（带 BOM / 指定 BE）
        bool big = (enc == 2);
        if (enc == 1 && len >= 2) {
            if (p[0] == 0xFF && p[1] == 0xFE) { big = false; p += 2; len -= 2; }
            else if (p[0] == 0xFE && p[1] == 0xFF) { big = true; p += 2; len -= 2; }
        }
        // 去掉尾部 UTF-16 NUL（2 字节）
        while (len >= 2) {
            const uint16_t u = big ? (uint16_t)((p[len - 2] << 8) | p[len - 1]) : (uint16_t)(p[len - 2] | (p[len - 1] << 8));
            if (u != 0) break;
            len -= 2;
        }
        // 也接受奇数长度的坏标签：多余的尾字节丢掉（ffmpeg 同样容错）
        if (len & 1u) --len;
        if (!utf16_to_utf8(p, len, big, &out)) { why = "ID3 UTF-16 解码失败"; return false; }
        // 值内可能还含内嵌 NUL 分隔（ID3v2.4 多值）：与 ffmpeg 一致，截到第一个 NUL。
        const size_t z = out.find('\0');
        if (z != std::string::npos) out.resize(z);
        return true;
    }
    why = "ID3 文本编码不支持";
    return false;
}

inline bool decode_id3_text(const unsigned char* body, size_t n, std::string& out, std::string& why) {
    if (n < 1) { why = "ID3 文本帧为空"; return false; }
    return decode_id3_text_enc(body[0], body + 1, n - 1, out, why);
}

// APIC 帧体：encoding(1) + MIME(NUL) + picture type(1) + description(按 encoding，NUL 结尾) + data
// 为什么要读描述：ffmpeg 把 APIC 的 description 放到**封面流的 title** 上，而 lib_probe_one 的
// 「stream tags 补缺」会把第一个非空的流标题当成曲名（实测：只有 APIC、没有 TIT2 的 MP3，
// ffprobe 的 title = APIC 描述）。要逐字段对齐就只能照做。
inline bool apic_desc_text(const unsigned char* body, size_t n, std::string& out, std::string& why) {
    out.clear();
    if (n < 4) return true;                        // 没描述（结构太短）：不算失败
    const unsigned char enc = body[0];
    size_t i = 1;
    while (i < n && body[i] != 0) ++i;              // MIME
    if (i >= n) return true;
    ++i;                                            // 跳过 MIME 的 NUL
    if (i >= n) return true;
    ++i;                                            // picture type
    const size_t start = i;
    if (enc == 1 || enc == 2) {
        while (i + 1 < n && !(body[i] == 0 && body[i + 1] == 0)) i += 2;
        const size_t stop = std::min(i, n);
        if (stop <= start) return true;
        return decode_id3_text_enc(enc, body + start, stop - start, out, why);
    }
    while (i < n && body[i] != 0) ++i;
    return decode_id3_text_enc(enc, body + start, i - start, out, why);
}

// ---------------------------------------------------------------------------
// 标签值的合并口径（**先到先得**）。这一段是 A/B 与「索引逐字节」两条判据能不能过的关键，
// 不要按直觉改成「后者覆盖前者」。实测（本机 ffprobe 9.0 + 本仓库 net/library.h 的实际结果；
// 夹具 + 71 个真实 WAV）：
//   * 不同的块之间，ffmpeg 是**追加**（ID3 走 AV_DICT_MULTIKEY）⟹ ffprobe 会打出两条同键 tag：
//     LIST→id3 的文件先打 [TAG:title=INFO值] 再打 [TAG:title=ID3值]，id3→LIST 反过来。
//   * 同一个 LIST/INFO 块内重复键：ffmpeg 用覆盖 ⟹ **后者**赢（实测 INAM×2 → 取第二个）。
//   * 同一个 ID3 标签内重复帧：ffmpeg 用 DONT_OVERWRITE ⟹ **前者**赢（实测 TIT2×2 → 取第一个）。
//   * 而 lib_probe_one 按 -of default=nw=0 的段标记解析，比的却是 "[FORMAT]"/"[STREAM]"；
//     ffprobe 的输出是 CRLF（行尾带 '\r'）⟹ **段标记永远匹配不上**，inFormat 恒为 false
//     ⟹ put() 只在目标为空时赋值 ⟹ 最终入库的是**第一个非空值**（流标签先打印，所以
//     APIC 描述会压过 TIT2 —— 实测 x_id3_apic_desc_title.wav: FF=DescFromAPIC）。
// 结论：每个键取「第一个非空值」；「块内重复」先按 ffmpeg 的行为压成一条，再参与跨块合并。
// （library.h 的 CRLF 缺陷不在本文件可改范围，见本文件顶部未解决项 8。）
// ---------------------------------------------------------------------------
struct TagValues {
    std::string title, artist, album, albumArtist, genre, date, track, disc;
    bool hasTitle = false, hasArtist = false, hasAlbum = false, hasAlbumArtist = false;
    bool hasGenre = false, hasDate = false, hasTrack = false, hasDisc = false;
    // 直接覆盖 = ffmpeg 在**同一个 INFO 块内**的行为（后一条 av_dict_set 覆盖前一条）
    static void overwrite(std::string& dst, bool& has, const std::string& v) { dst = v; has = true; }
    // 只在槽还空着时写 = ffmpeg 在**同一个 ID3 标签内**的行为（DONT_OVERWRITE）；空值不占位
    // （lib_probe_one 的 put() 对空值同样不会锁住字段）
    static bool putFirst(std::string& dst, bool& has, const std::string& v) {
        if (has || v.empty()) return false;
        dst = v; has = true; return true;
    }
};

// ---- 「??」占位判定（261025-02 第 6 条修，真实库实测 16/16）----
// 本库里有一批 WAV 同时带 LIST/INFO 与 "id3 " 块，**FFI 那份是坏的**：INAM 的值是字面的
// ASCII '?' 重复（实测 33 字节 3F×25 + " (Live)"），而同文件的 ID3 TIT2 是完整的 UTF-16
// "たいせつなきみのために、ぼくにできるいちばんのこと (Live)"。那些 '?' 是**生成标签的工具
// 写盘时就已经变成问号的**（原始字节就是 0x3F），不是我们解码错了，也不是 UI 字体缺字。
// 于是「第一个非空值赢」这条口径会稳定地把好标签丢掉。这里只做一件事：**把"纯占位"判成空**。
//   纯占位 = 去掉数字与空白之后，剩下的字符全是 '?'（含全角 '？'）
//           且至少有一个 '?'（否则 "1080" 这种也是空的误判）。
// 为什么这个判据站得住（铁律 3：判据要能被单独否定）：
//   * 真实歌名几乎不可能只剩问号；本库 655 行里，被此判据判空的只有那 16 首 WAV 的 FFI 值，
//     同文件的 ID3 值全部是合法 UTF-8 且有内容（tests/test_tags_native.cpp [5] 逐条断言）。
//   * 它只影响 **空槽判断**，不改任何键的取值来源顺序：ID3 值仍然只在「INFO 那份为空」时才上位。
//   * 整份标签只有 '?' 时（某些 WAV 根本没有 ID3 块），结果仍是 '?' —— 那是文件本身的坏，
//     本文件无从修复，宁可原样透传（与 ffprobe 一致），也不凭空编名字。
inline bool tag_is_placeholder(const std::string& s) {
    bool sawQ = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (c == '?' ) { sawQ = true; continue; }
        if (c == ' ') continue;
        if (c >= '0' && c <= '9') continue;
        // 全角问号 U+FF1F = EF BC 9F
        if (c == 0xEF && i + 2 < s.size() && (unsigned char)s[i+1] == 0xBC && (unsigned char)s[i+2] == 0x9F) {
            sawQ = true; i += 2; continue;
        }
        return false;                                  // 有一个非问号字符 ⟹ 不是纯占位
    }
    return sawQ;
}

// ---- 261026-02 #4：「问号标题」的第二层判定（**混合占位**）----
// tag_is_placeholder 只认「去掉数字/空格后全是 '?'」——那只能救回一小部分。真实库里的坏值
// 大多是**混合**的：中文/日文那一段被写盘工具替换成了 '?'，拉丁字母与括号却是好的，例如
//     title  = "????? (Chinese Tea)"          同文件 ID3 TIT2 = "上海紅茶館 (Chinese Tea)"
//     album  = "Palace Memories NHK???????????????????????I"
//     artist = "Falcom Sound Team J.D.K. (??????????????????????)"
// 这类值不是"空"，但**明显残缺**：实义字符里问号占了大头。判据（可单独否定）：
//   * 至少有一个 '?'（全角 '？' 也算）；
//   * 实义字符数 (字母/数字/CJK/假名；不含空白与标点) <= 3  或  问号数 >= 实义字符数的一半
//     ⟹ 问号与实义字符同量级。
// 反面样本（必须判「不是占位」）："U.N.オーエンは彼女なのか？"（0 个 ASCII '?'，问号只在末尾）、
//   "May I May I？"（实义 9 > 问号 1*1.5）、"7PM"（无问号）—— tests/test_tags_native.cpp [6] 有断言。
// 为什么阈值选 1/2：本库 654 个文件里，被这条判为残缺的只有那些"整段变问号"的坏值
// （逐条列在 tests/test_tags_native.cpp [6] 的正反样本里）；正常标题里偶尔出现一个问号时
// 实义字符通常 >= 问号数的 2 倍（"May I May I？" = 实义 9 / 问号 1），不会被误判。
// 「实义字符」的口径（261026-02 #4，第二轮修正）：
//   * ASCII 字母/数字 —— 实义；
//   * CJK / 假名 / 韩文 / 全角字母数字 —— 实义；
//   * **空白、标点、符号**（" -~()<>/.:，。「」…）—— **不算实义**。
// 为什么标点不算：写盘工具把非 ASCII 文本变问号时，**标点照样被替换**（实测
//   "??? -snow amber- (Remix)"：后面的空格/连字符/圆括号是 ASCII 原文，不是被救回来的内容）。
// 如果标点算实义，"?" 与 " -()" 一比一，问号占比就会被稀释到判不出来。
// 反过来，三字节的 CJK 标点（全角括号、书名号）也不算 —— 它们同样是常驻原文。
// UTF-8 首字节 -> 该字符的字节数（1~4）。
// ⚠️ 每个位移比较都必须**显式加括号**：'&' 的优先级低于 '=='，写成 (c >> 5) & 0x7 == 0x6 会先算 0x7 == 0x6，
//    再算 & 0 —— 结果永远为 0，函数恒返回 1（261026-02 #4 实测踩过两次，症状是"CJK 全被拆成单字节"）。
inline size_t qm_cp_size(unsigned char c) {
    // UTF-8 首字节 -> 字节数。**查表**而不是算：位移/比较混写的表达式在这里连续踩过两次坑
    // （261026-02 #4：结果恒为 1，CJK 被拆成单字节；不报错，规则静默失效），查表没有歧义。
    static const unsigned char kLens[256] = {
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,   // 0x00..0x7F
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
        1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,   // 0x80..0xBF 续字节（按 1）
        2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2, 2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,   // 0xC0..0xDF
        3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,3,                                     // 0xE0..0xEF
        4,4,4,4,4,4,4,4,                                                     // 0xF0..0xF7
        1,1,1,1,1,1,1,1                                                      // 0xF8..0xFF（非法）
    };
    return (size_t)kLens[c];
}

struct PlaceholderStats { size_t q = 0, real = 0; };

inline bool qm_cp_is_symbol(unsigned cp) {
    if (cp < 0x80) {
        if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return false;
        return true;                                        // ASCII 空白/标点/符号
    }
    if (cp == 0x3000 || cp == 0x00A0 || cp == 0xFEFF) return true;          // 全角空格/NBSP/BOM
    if (cp >= 0x2000 && cp <= 0x2BFF) return true;       // 通用标点、箭头、数学、装饰符号
    if (cp >= 0x3001 && cp <= 0x303F) return true;       // CJK 标点 、。「」【】〜
    if (cp >= 0xFE10 && cp <= 0xFE6F) return true;       // 竖排/兼容标点
    if (cp >= 0xFF01 && cp <= 0xFF0F) return true;       // 全角 ！＂＃…／
    if (cp >= 0xFF1A && cp <= 0xFF20) return true;       // 全角 ：；＜＝＞？＠
    if (cp >= 0xFF3B && cp <= 0xFF40) return true;       // 全角 ［＼］＾＿｀
    if (cp >= 0xFF5B && cp <= 0xFF65) return true;       // 全角 ｛｜｝～
    if (cp == 0x00B7 || cp == 0x2019 || cp == 0x2018) return true;           // · ’ ‘
    return false;
}

inline PlaceholderStats tag_placeholder_stats(const std::string& s) {
    PlaceholderStats st;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        if (c == '?') { ++st.q; ++i; continue; }
        // 全角问号 U+FF1F = EF BC 9F
        if (c == 0xEF && i + 2 < s.size() && (unsigned char)s[i + 1] == 0xBC && (unsigned char)s[i + 2] == 0x9F) {
            ++st.q; i += 3; continue;
        }
        size_t len = qm_cp_size(c);
        if (i + len > s.size()) len = 1;
        unsigned cp = len == 1 ? c : 0;
        if (len > 1) {
            // 掩码必须 0x1F / 0x0F / 0x07（2/3/4 字节 UTF-8 首字节的有效位）。
            // 261026-02 #4 实测踩过：3 字节误写成 0x0F 会把码点算错（"）" U+FF09 算成 U+0FC9），
            // 于是"全角括号永远匹配不上" —— 不报错，只是规则静默失效。
            cp = c & (len == 2 ? 0x1Fu : (len == 3 ? 0x0Fu : 0x07u));   // 2/3/4 字节首字节有效位
            for (size_t k = 1; k < len; ++k) cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3Fu);
        }
        if (!qm_cp_is_symbol(cp)) ++st.real;
        i += len;
    }
    return st;
}

// 含 '?' 且"问号占了大头" ⟹ 残缺值（见上）。纯占位（tag_is_placeholder）一定是残缺值。
inline bool tag_is_corrupt(const std::string& s) {
    if (s.empty()) return false;
    if (tag_is_placeholder(s)) return true;
    const PlaceholderStats st = tag_placeholder_stats(s);
    if (st.q == 0) return false;
    if (st.real == 0) return true;                  // 一个实义字符都没有（"???"）
    if (st.q * 2 >= st.real) return true;           // 问号 >= 实义的一半
    // 短值补充：实义 <= 3 且问号 >= 2（"???x" / "x???" / "??????arr"）——
    // 这种"一句话里只坏了一小段"的值全局占比可能很低，但它照样是坏值。
    if (st.real <= 3 && st.q >= 2) return true;
    if (st.q >= 3 && st.q * 4 >= st.real) return true;   // 夹杂型：问号 >= 3 且占到实义的四分之一
    return false;
}

// 两个来源的同一字段：能不能用 better 覆盖 cur？（261026-02 #4 规则 1/2）
// 条件全部成立才覆盖：cur 残缺、better 不残缺、better 非空、**长度差 <= 3 倍**。
// 长度上限是"防呆"：它挡掉"残缺标题 25 个字符 vs 另一个来源完全不相干的 200 字长文本"这类误配。
// 261026-02 #4 规则 1b：**同键两来源互补拼接**（"????? (Chinese Tea)" + "上海紅茶館 (Chinese Tea)"）。
// 坏值不是"整段变问号"，而是"只有 CJK 段变问号、ASCII 段完好"（`?????:??????????` =
// "?????:??????????" vs "《黑神话：悟空》游戏音乐精选集"）。这种情况下两个来源**字节长度几乎相同**，
// 长度判据（<=3 倍）会放行，但"取后者"会把后者里本来就残的部分一起带进来 —— 更好的做法是
// 逐字符对齐：cur 里是 '?'、better 里不是 '?' ⟹ 取 better 的字符；cur 里是 '?'、better 里也是 '?'
// ⟹ 仍然是 '?'。要求：
//   * 只对**残缺**值生效（正常值一律原样保留，绝不"两个来源拼一拼"）；
//   * 逐**码点**对齐（CJK 一个码点 3 字节，按字节对会错位）；
//   * 拼接结果必须**不是残缺值**，且参与拼接的码点数 >= 总数的一半（防止"只捡回两个字符"就宣布成功）；
//   * 长度差 <= 2 倍（同一条防呆，比 tag_better_replaces 的 3 倍还严：拼接要求两边真的对得上）。
inline std::vector<std::string> qm_split_cp(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        size_t len = qm_cp_size(c);
        if (i + len > s.size()) len = 1;
        out.push_back(s.substr(i, len));
        i += len;
    }
    return out;
}
// 一个 UTF-8 码点字符串 -> 码点值（无效/截断时返回 0xFFFFFFFF）。
inline unsigned qm_cp_value(const std::string& cp) {
    if (cp.empty()) return 0xFFFFFFFFu;
    const unsigned char c0 = (unsigned char)cp[0];
    const size_t len = qm_cp_size(c0);
    if (len == 1) return (unsigned)c0;
    if (cp.size() < len) return 0xFFFFFFFFu;
    unsigned v = 0;
    if (len == 2)      v = (unsigned)(c0 & 0x1Fu);
    else if (len == 3) v = (unsigned)(c0 & 0x0Fu);
    else               v = (unsigned)(c0 & 0x07u);
    for (size_t k = 1; k < len; ++k) {
        const unsigned cont = (unsigned)((unsigned char)cp[k] & 0x3Fu);
        v = (v << 6) | cont;
    }
    return v;
}
inline bool qm_cp_is_q(const std::string& cp) {
    // 只认**恰好一个** ASCII '?' 或**恰好一个**全角 '？'（U+FF1F）。
    // ⚠️ 不能用 cp.find('?') != npos：多字节字符的续字节里也可能出现 0x3F，
    //    那样会把正常字符误判成问号（261026-02 #4 实测：拼接结果出现乱码）。
    if (cp == "?") return true;
    return cp.size() == 3 && (unsigned char)cp[0] == 0xEF && (unsigned char)cp[1] == 0xBC && (unsigned char)cp[2] == 0x9F;
}

// 空白码点（半角/全角空格、NBSP）
inline bool qm_cp_is_blank(const std::string& cp) {
    return cp == " " || cp == "\t" ||
           (cp.size() == 3 && (unsigned char)cp[0] == 0xE3 && (unsigned char)cp[1] == 0x80 && (unsigned char)cp[2] == 0x80);
}
// 标点/符号码点（用 qm_cp_is_symbol 的同一口径）
inline bool qm_cp_is_punct(const std::string& cp) {
    const unsigned v = qm_cp_value(cp);
    return v != 0xFFFFFFFFu && qm_cp_is_symbol(v);
}
// "实义"字符 = 不是空白、不是标点、不是问号
inline bool qm_cp_is_substantive(const std::string& cp) {
    return !qm_cp_is_blank(cp) && !qm_cp_is_q(cp) && !qm_cp_is_punct(cp);
}
// 把 cur 里的 '?' 用 better 的同位置字符补上；返回"补上的码点数"。
//   * 两边码点数相差 <= 2 倍才对齐（差得太多说明不是同一句话，宁可不拼）；
//   * better 比 cur 短/长时按 cur 的位置截断/补空（只补 cur 里确实是 '?' 的位置）。
inline size_t qm_merge_at(std::string& dst, const std::string& cur, const std::string& better) {
    const std::vector<std::string> a = qm_split_cp(cur), b = qm_split_cp(better);
    if (a.empty() || b.empty()) return 0;
    const size_t lo = std::min(a.size(), b.size()), hi = std::max(a.size(), b.size());
    if (hi > lo * 2) return 0;
    std::string out;
    out.reserve(cur.size() + 8);
    size_t fed = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (qm_cp_is_q(a[i]) && i < b.size() && !qm_cp_is_q(b[i])) { out += b[i]; ++fed; }
        else out += a[i];                          // 其余**一律保留 cur 的字符**（绝不引入 better 的残字）
    }
    if (fed == 0) return 0;
    dst = out;
    return fed;
}

inline bool tag_merge_replaces(const std::string& cur, const std::string& better, std::string* merged) {
    if (better.empty() || !tag_is_corrupt(cur)) return false;
    std::string out;
    const size_t fed = qm_merge_at(out, cur, better);
    if (fed == 0) return false;
    const size_t used = qm_split_cp(cur).size();
    if (fed * 2 < used) return false;              // 拼回不到一半 ⟹ 不算"补齐"
    if (out == cur || tag_is_corrupt(out)) return false;
    if (merged) *merged = out;
    return true;
}

// 同长对齐的**部分**补齐（261026-02 #4 收尾）：两边码点数**完全相等**时才允许"只补一部分"。
// 依据：等长 ⟹ 同一个位置就是同一句话的第 N 个字，取 better 的那一个字符是确定性的（不是猜）；
// 真实库里 "Kokoro no Ame ~???~" vs "Kokoro no Ame ~心の雨~"、" Partners ... (????????!)" vs
// "(伙伴〜游戏进行时!)" 都是这种"只坏了一小段"的形态，拼完仍是残缺值（问号占比没降下来），
// 但**用户看到的内容**确实更完整了 —— 所以判据不是"必须修成不残缺"，而是：
//   * 拼出来的每个字符都来自 cur（非 '?' 位置）或 better（'?' 位置）；
//   * 至少补回 1 个字符，且**补回后 '?' 变少**；
//   * 长度完全相同（否则就是两句话，不拼）。
inline bool tag_merge_equal_aligned(const std::string& cur, const std::string& better, std::string* merged) {
    // 判据：两边**码点数完全相等**（⟹ 同一个位置就是同一句话的第 N 个字），且 cur 是残缺值。
    // 逐位取值规则（确定性、不"猜"）：
    //   1) cur 这一位是 '?'、"全角空格" 或空 ⟹ 取 better 的同位字符；
    //   2) 否则保留 cur 的字符；
    //   3) 但若 better 的同位是**实义字符**、cur 的同位是空白/标点（也就是被翻车工具"吃掉"的段），
    //      也取 better —— 这正是 "J. Strauss … (?????????,??326)" 与
    //      "(自由射手快速波尔卡，作品326)" 那类"只有 CJK 段变问号、标点也一起丢"的形态。
    // 最后要求：至少补回 1 个码点、结果与原文不同、问号数严格下降（否则没有收益）。
    if (better.empty() || !tag_is_corrupt(cur)) return false;
    const std::vector<std::string> a = qm_split_cp(cur), b = qm_split_cp(better);
    if (a.size() != b.size() || a.empty()) return false;
    std::string out;
    out.reserve(cur.size() + 8);
    size_t fed = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        const bool curBad = qm_cp_is_q(a[i]) || qm_cp_is_blank(a[i]);
        const bool curFiller = qm_cp_is_q(a[i]) || qm_cp_is_blank(a[i]) || qm_cp_is_punct(a[i]);
        const bool betReal = qm_cp_is_substantive(b[i]);
        if (curBad || (curFiller && betReal)) { out += b[i]; if (!qm_cp_is_q(b[i])) ++fed; }
        else out += a[i];
    }
    if (fed == 0 || out == cur) return false;
    if (tag_placeholder_stats(out).q >= tag_placeholder_stats(cur).q) return false;
    if (merged) *merged = out;
    return true;
}

// ===========================================================================
// 261027-01：「'?' 填坑（残值补齐）」—— 上一轮（261026-02）明确留下的 2 个顽固案例
//
// 上一轮的结论是「两份来源都坏、没有外部元数据，宁可不猜」。**这个结论是错的**：逐字节读文件后
// 发现两份来源里 **ID3 那一份是完好的**，只是被「残缺值」判据漏掉了：
//   雪琥珀.wav    INFO INAM = "??? -snow amber- (Remix)"         （24 码点，3 个 '?'）
//                 id3 TIT2  = "雪琥珀 -snow amber- (Remix)"        （24 码点，位置 0/1/2 不同）
//   GENESIS.wav   INFO IPRD = '"Ys ORIGIN" ORIGINAL SOUND TRACK (??:?? ??)'  （43 码点，6 个 '?'）
//                 id3 TALB  = '"Ys ORIGIN" ORIGINAL SOUND TRACK (伊苏：起源 原声)'
//                                                                  （43 码点，位置 36 是 ':' vs '：'）
// 为什么去年的判据漏了它们：tag_is_corrupt 要求「问号占实义字符的一半」，而这两个值的 ASCII 尾巴
// （"-snow amber- (Remix)" / "ORIGINAL SOUND TRACK"）有 20~26 个实义字符，3~6 个问号被稀释了。
// 判据本身**不能改**（R2「正常值一个字节都不许动」已经用户验收），所以新增一条独立的规则。
// ===========================================================================

// 当前正在探测的文件路径（thread_local，只为让**解析内部**的推断日志也能带上 file=）。
// 为什么需要：跨块合并（TagMerger）发生在 parse_wav 里，那里没有路径参数；而审计日志的格式是
// 「TAGGUESS file=… field=… from=… value=…」，缺了 file= 事后就没法回溯到具体文件。
// thread_local 而不是传参：扫描是「每线程一个文件」的模型，传参要改 parse_* 的签名（无收益）。
inline std::string& qm_current_file() {
    static thread_local std::string s;
    return s;
}

// 连续 ASCII '?' 的个数 >= minRun ⟹ 这是「被写盘工具吃掉的整段文本」的签名。
// 为什么要求**连续 >= 2**：正常标题里可能出现一个真问号（"Are you OK?"），
// 单个 '?' 用「同形」去补等于允许把问号换成任意字符 —— 会改坏正常值。
// 全角 '？' **不算坑**：它本来就是中日文里合法的问号，本库有 8 处（7 张专辑名 + 1 首日文曲名），
// 一个字节都不许动（261026-02 已验收口径）。所以这里只认 0x3F。
inline bool qm_has_q_run(const std::string& s, size_t minRun = 2) {
    size_t run = 0;
    for (const char c : s) {
        if (c == '?') { if (++run >= minRun) return true; }
        else run = 0;
    }
    return false;
}

// 两个码点「宽松相等」：完全相同，或**两边都是标点/符号**。
// 为什么允许标点不同：写盘工具按单字节代码页落盘时全角标点会被吃成 '?'，而不同来源的全角/半角
// 也可能不一致（实测 GENESIS.wav：INFO 里是 ASCII ':'、ID3 里是全角 '：'）。实义字符必须逐位相同，
// 标点允许归一到 cand 的那一个 —— 这样结果就是 cand 本身，不是「拼出来的一句话」。
inline bool qm_cp_equal_loose(const std::string& a, const std::string& b) {
    if (a == b) return true;
    return qm_cp_is_punct(a) && qm_cp_is_punct(b) && a != "?" && b != "?";
}

// **阶段 1：同文件第二来源的同长同形补齐**（确定性，不是猜：两边码点数完全相等、
// 每个非 '?' 位置逐位相等，⟹ 同一个位置就是同一句话的第 N 个字）。
// 判据（全部成立才补）：
//   * cur 至少有一段连续 >= 2 个 ASCII '?'；cand 不含 '?'；
//   * 两边**码点数完全相等**（1 个 '?' = 1 个丢失的字符，这是写盘工具的实测行为）；
//   * 每个 '?' 位在 cand 里必须是**实义字符**（空白/标点/问号 ⟹ 等于没补上，判失败）；
//   * 其余位置必须宽松相等（标点允许不同，见 qm_cp_equal_loose）；
//   * 结果 = cand（逐位都验证过等价，所以不是拼接，而是「确认两份是同一条标签」）。
inline bool tag_fill_from_equal_shape(const std::string& cur, const std::string& cand, std::string* out,
                                      size_t* filled = nullptr) {
    if (cur.empty() || cand.empty() || cur == cand) return false;
    if (!qm_has_q_run(cur)) return false;
    if (cand.find('?') != std::string::npos) return false;
    const std::vector<std::string> a = qm_split_cp(cur), b = qm_split_cp(cand);
    if (a.empty() || a.size() != b.size()) return false;
    size_t nfill = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == "?") {
            if (!qm_cp_is_substantive(b[i])) return false;   // 坑位没被实义字符填上 ⟹ 不认
            ++nfill;
        } else if (!qm_cp_equal_loose(a[i], b[i])) {
            return false;                                   // 实义位置不同 ⟹ 两句话，不拼
        }
    }
    if (nfill == 0) return false;
    if (out) *out = cand;
    if (filled) *filled = nfill;
    return true;
}

// **阶段 2/3 的模式匹配**（可变长填坑，用于「外部源」与「文件名」这两个**猜**的阶段）。
// cur 里每段连续 '?' 当通配符（每段吃 1..maxFill 个码点），其余是字面段，必须按顺序、
// 贴边（首段贴前缀、末段贴后缀）地出现在 cand 里；另外要求字面段**覆盖率 >= minCover**。
// 覆盖率是防呆：文件名 "雪琥珀" 只有 3 个码点，拿它去套 "??? -snow amber- (Remix)" 时字面段
// 20 个码点一个都不在 cand 里 ⟹ 覆盖率 0 ⟹ 拒绝（这条判据直接否掉了「拿文件名硬套」的误伤）。
struct QmPattern {
    std::vector<std::vector<std::string>> segs;   // 字面段（码点数组），segs.size() = 坑数 + 1
    size_t maxFill = 12;
    double minCover = 0.6;
    bool litAt(size_t seg, size_t bi, const std::vector<std::string>& b) const {
        const std::vector<std::string>& L = segs[seg];
        if (bi + L.size() > b.size()) return false;
        for (size_t k = 0; k < L.size(); ++k)
            if (!qm_cp_equal_loose(L[k], b[bi + k])) return false;
        return true;
    }
    bool go(size_t seg, size_t bi, size_t cover, const std::vector<std::string>& b) const {
        const std::vector<std::string>& L = segs[seg];
        if (seg == 0 && !L.empty() && bi != 0) return false;                       // 首段贴前缀
        if (seg + 1 == segs.size() && !L.empty() && bi + L.size() != b.size()) return false; // 末段贴后缀
        if (!litAt(seg, bi, b)) return false;
        const size_t nb = bi + L.size();
        const size_t ncover = cover + L.size();
        if (seg + 1 == segs.size()) {
            if (nb != b.size() || b.empty() || ncover == 0) return false;
            return (double)ncover / (double)b.size() >= minCover;
        }
        for (size_t take = 1; take <= maxFill; ++take) {
            if (nb + take > b.size()) break;
            if (go(seg + 1, nb + take, ncover, b)) return true;
        }
        return false;
    }
};
inline bool qm_hole_pattern_match(const std::string& cur, const std::string& cand, double minCover,
                                  size_t maxFill = 12, double* coverOut = nullptr) {
    if (cur.empty() || cand.empty() || cur == cand) return false;
    if (!qm_has_q_run(cur)) return false;
    if (cand.find('?') != std::string::npos) return false;
    const std::vector<std::string> a = qm_split_cp(cur), b = qm_split_cp(cand);
    if (a.empty() || b.empty()) return false;
    QmPattern pat;
    pat.maxFill = maxFill ? maxFill : 12;
    pat.minCover = minCover;
    std::vector<std::string> seg;
    for (size_t i = 0; i < a.size();) {
        if (a[i] == "?") {
            while (i < a.size() && a[i] == "?") ++i;
            pat.segs.push_back(seg); seg.clear();
        } else { seg.push_back(a[i]); ++i; }
    }
    pat.segs.push_back(seg);
    if (pat.segs.size() < 2) return false;                 // 没有坑 ⟹ 不是本规则的事
    if (!pat.go(0, 0, 0, b)) return false;
    if (coverOut) {
        size_t lit = 0;
        for (const auto& L : pat.segs) lit += L.size();
        *coverOut = (double)lit / (double)b.size();
    }
    return true;
}

inline bool tag_better_replaces(const std::string& cur, const std::string& better) {
    if (better.empty() || cur == better) return false;
    if (!tag_is_corrupt(cur)) return false;
    if (tag_is_corrupt(better)) return false;
    const size_t a = cur.size(), b = better.size();
    if (a == 0 || b == 0) return true;
    const size_t lo = (a < b) ? a : b, hi = (a < b) ? b : a;
    return hi <= lo * 3;
}

// 跨块合并：把一块里读到的值「先到先得」地吃进去（槽空着且值非空才吃）；
// 261026-02 #4 起再加一条「**只覆盖占位**」的择优（见 tag_better_replaces）。
struct TagMerger {
    TagValues acc;                 // 已入库的（每个键的第一个非空值）
    std::string src[8];            // 每个键的来源块名（"INFO" / "id3" / "bext"），仅用于日志
    bool genreNumeric = false;     // 已入库的 genre 来自 ID3 的数字流派引用 ⟹ 需要回退
    // 261025-02 第 6 条：纯 '?' 的值**不占位**（见 tag_is_placeholder 的实测依据）。
    // 只在 WAV 的跨块合并里生效 —— MP3/OGG 没有"同键双来源"这个结构，不需要这条。
    void absorb(const TagValues& v, bool vGenreNumeric = false, const char* from = "") {
        TagValues vv = v;
        // ⚠️ 261026-02 #4：这里**不再**把"纯占位"整段清空 —— 混合占位（"????? (Chinese Tea)"）
        // 在纯占位判据下是"合法值"，先到先得会把后面 ID3 的完好值挡住（实测 17 首）。现在统统
        // 先吃进来，再由下面的 repick() 决定要不要用后来者覆盖（只覆盖残缺值，不覆盖正常值）。
        // 唯一仍要清空的是空串（空值不占位，与 lib_probe_one 的 put() 同口径）。
        bool tookGenre = false;
        // 261026-02 #4：已经入了一个**残缺**值时，后来的完好值可以覆盖它（只覆盖残缺值）。
        //   顺序：先试"整值替换"（tag_better_replaces，<=3 倍长度），不成再试"逐码点拼接"
        //   （tag_merge_replaces，<=2 倍长度）。两者都只对**残缺**值生效。
        //
        // ⚠️ 另有一条**更早**的既有规则必须先跑：261025-02 第 6 条「纯占位不占位」（去数字/空格后全是 '?'）。
        // 它比"残缺"更严（纯占位 ⊆ 残缺），语义是"这一份等于没有 ⟹ 后来的**任何非空值**都直接上位"，
        // 不看长度、不做拼接。实测证据：本库那 16 首 WAV 的 INAM 是 25 个 '?'，而 TIT2 是真名，
        // 长度可能差好几倍，靠"<=3 倍"会被误挡；而"纯占位"本来就没有"更差"的余地，取谁都更准。
        // （本函数是把两条规则放在一起的地方，所以顺序写死在这里：纯占位 → 整值替换 → 拼接。）
        auto repick = [&](std::string& dst, bool& has, std::string& srcOf, const std::string& cand, const char* field) {
            if (!has || !guess_enabled()) return;      // 总开关 RLPLAYER_TAG_GUESS=0 ⟹ 回到"先到先得"
            if (tag_is_placeholder(dst) && !cand.empty() && !tag_is_placeholder(cand)) {
                std::fprintf(stderr, "TAGGUESS field=%s from=crosschunk value=%s old=%s srcs=%s->%s rule=pure-placeholder\n",
                             field, cand.c_str(), dst.c_str(), srcOf.c_str(), from);
                dst = cand; srcOf = from;
                return;
            }
            if (tag_better_replaces(dst, cand)) {
                std::fprintf(stderr, "TAGGUESS field=%s from=crosschunk value=%s old=%s srcs=%s->%s\n",
                             field, cand.c_str(), dst.c_str(), srcOf.c_str(), from);
                dst = cand; srcOf = from;
                return;
            }
            std::string merged;
            bool merged_ = false;
            if (tag_merge_replaces(dst, cand, &merged) || tag_merge_equal_aligned(dst, cand, &merged)) {
                std::fprintf(stderr, "TAGGUESS field=%s from=crosschunk-merge value=%s old=%s srcs=%s+%s\n",
                             field, merged.c_str(), dst.c_str(), srcOf.c_str(), from);
                dst = merged; srcOf += "+";
                merged_ = true;
            }
            // ---- 261027-01 阶段 1：同长同形补齐（独立开关 RLPLAYER_TAG_FILL；默认开）----
            // 只在上面两条老规则都**没**修好（dst 仍含连续 '?'）时才有意义：
            // 上面若已修好，dst 里就没有 '?' 了，本函数第一句就返回 false。
            // ⚠️ 关掉 RLPLAYER_TAG_FILL ⟹ 这一整段不执行，行为与 261026-02 收尾版逐字节相同。
            if (!fill_enabled()) return;
            std::string filled;
            size_t nfill = 0;
            if (tag_fill_from_equal_shape(dst, cand, &filled, &nfill)) {
                std::fprintf(stderr,
                             "TAGGUESS file=%s field=%s from=crosschunk-fill value=%s old=%s filled=%zu srcs=%s->%s%s\n",
                             qm_current_file().c_str(), field, filled.c_str(), dst.c_str(), nfill,
                             srcOf.c_str(), from, merged_ ? "(after-merge)" : "");
                dst = filled; srcOf = from;
            }
        };
        if (!acc.hasTitle && !vv.title.empty())             { acc.title = vv.title; acc.hasTitle = true; src[0] = from; }
        if (!acc.hasArtist && !vv.artist.empty())           { acc.artist = vv.artist; acc.hasArtist = true; src[1] = from; }
        if (!acc.hasAlbum && !vv.album.empty())             { acc.album = vv.album; acc.hasAlbum = true; src[2] = from; }
        if (!acc.hasAlbumArtist && !vv.albumArtist.empty()) { acc.albumArtist = vv.albumArtist; acc.hasAlbumArtist = true; }
        if (!acc.hasGenre && !vv.genre.empty())             { acc.genre = vv.genre; acc.hasGenre = true; tookGenre = true; }
        if (!acc.hasDate && !vv.date.empty())               { acc.date = vv.date; acc.hasDate = true; }
        if (!acc.hasTrack && !vv.track.empty())             { acc.track = vv.track; acc.hasTrack = true; }
        if (!acc.hasDisc && !vv.disc.empty())               { acc.disc = vv.disc; acc.hasDisc = true; }
        repick(acc.title,  acc.hasTitle,  src[0], vv.title,  "title");
        repick(acc.artist, acc.hasArtist, src[1], vv.artist, "artist");
        repick(acc.album,  acc.hasAlbum,  src[2], vv.album,  "album");
        if (tookGenre) genreNumeric = vGenreNumeric;
    }
};

// 把一个 ID3v2 文本帧写进 TagValues（**同一个标签内先到先得**，见上）。
// genreNumeric：TCON 是数字流派引用（"(17)" / "(17)Rock" / "17"）——ffmpeg 会用 192 条表
// 转成名字，本地没抄那张表。**不在这里直接失败**：这个值可能根本进不了最终标签
// （前面的 INFO 已经占了 genre，或者后面还有别的块），由调用方按「它是否真的入库」决定回退。
inline bool apply_id3_text_frame(const std::string& id, const unsigned char* body, size_t n, TagValues& tv,
                                 bool* genreNumeric, std::string& why) {
    std::string v;
    if (!decode_id3_text(body, n, v, why)) return false;
    v = trim_tag_tail(v);
    if (id == "TIT2")      TagValues::putFirst(tv.title, tv.hasTitle, v);
    else if (id == "TPE1") TagValues::putFirst(tv.artist, tv.hasArtist, v);
    else if (id == "TALB") TagValues::putFirst(tv.album, tv.hasAlbum, v);
    else if (id == "TPE2") TagValues::putFirst(tv.albumArtist, tv.hasAlbumArtist, v);
    else if (id == "TPOS") TagValues::putFirst(tv.disc, tv.hasDisc, v);
    else if (id == "TRCK") TagValues::putFirst(tv.track, tv.hasTrack, v);
    else if (id == "TDRC" || id == "TYER") TagValues::putFirst(tv.date, tv.hasDate, v);
    else if (id == "TCON") {
        const bool numeric = !v.empty() &&
            (v[0] == '(' || (v.find_first_not_of("0123456789") == std::string::npos &&
                             v.find_first_of("0123456789") != std::string::npos));
        if (TagValues::putFirst(tv.genre, tv.hasGenre, v) && genreNumeric) *genreNumeric = numeric;
    }
    return true;
}

// ---------------------------------------------------------------------------
// ID3v2 帧解析（MP3 的 ID3v2 前缀 与 WAV 的 "id3 " 块共用这一份实现）
//
// 为什么抽出来：RIFF 里的 "id3 " 块装的就是**同一个 ID3v2 字节流**，ffmpeg 也是用同一个
// ff_id3v2_parse 处理的（实测：同一套帧 ID / 编码 / APIC 规则在两种容器里表现一致）。
// 复制两份必然漂移（铁律 3），所以只留一份，两种容器各给一个「字节来源」。
//
// 字节来源抽象：MP3 的标签里可能有几百 KB 的 APIC，**不能整块读进内存**（真实库里有 460 KB 的；
// 15000 首全量扫会白白多读几 GB），所以走 FileByteSource 按需读；WAV 的 "id3 " 块本来就要
// 按块长度整块读（和 LIST 一样），走 MemoryByteSource。
// ---------------------------------------------------------------------------
class ByteSource {
public:
    virtual ~ByteSource() = default;
    virtual bool readAt(long long off, void* dst, size_t n) const = 0;
};
class FileByteSource final : public ByteSource {
public:
    explicit FileByteSource(const ByteStreamReader& r) : r_(r) {}
    bool readAt(long long off, void* dst, size_t n) const override { return r_.read_at(off, dst, n); }
private:
    const ByteStreamReader& r_;
};
class MemoryByteSource final : public ByteSource {
public:
    MemoryByteSource(const unsigned char* p, size_t n) : p_(p), n_(n) {}
    bool readAt(long long off, void* dst, size_t n) const override {
        if (off < 0 || n == 0 || (size_t)off + n > n_) return false;
        std::memcpy(dst, p_ + (size_t)off, n);
        return true;
    }
private:
    const unsigned char* p_;
    size_t n_;
};

// ID3v2 解析的附加结果（TagValues 之外、WAV 合并与回退判断要用到的东西）
struct Id3Out {
    bool hasCover = false;          // 有「ffprobe 会真的建封面流」的 APIC（判据同 apic_mime_accepted）
    std::string firstApicDesc;      // 第一个这类 APIC 的描述：ffmpeg 把它放到封面流的 title 上
    bool genreNumeric = false;      // 入库的 genre 来自数字流派引用（"(17)" / "17"）
    long long totalLen = 0;         // ID3v2 标签总字节数（含 10 字节头/footer）；MP3 用它算音频起点
};

// 解析 off 处的一个完整 ID3v2 标签。帧字段写进 tv（**同一个标签内先到先得**，与 ffmpeg 的
// DONT_OVERWRITE 一致，见上面 TagValues 的实测说明）。avail = 从 off 起可用的字节数。
inline bool parse_id3v2_tag(const ByteSource& src, long long off, long long avail, TagValues& tv, Id3Out& out,
                            std::string& why) {
    out = Id3Out();
    unsigned char h[10];
    if (avail < 10 || !src.readAt(off, h, 10)) { why = "ID3v2 头读不到"; return false; }
    if (std::memcmp(h, "ID3", 3) != 0) { why = "ID3v2 幻数不符"; return false; }
    const int ver = h[3];
    if (ver != 3 && ver != 4) { why = "ID3v2 版本不是 2.3/2.4"; return false; }
    if (h[5] & 0x80) { why = "ID3v2 使用了 unsynchronisation"; return false; }
    const long long tagLen = 10 + (long long)syncsafe28(h + 6) + ((h[5] & 0x10) ? 10 : 0);
    if (tagLen > avail) { why = "ID3v2 长度越界"; return false; }
    out.totalLen = tagLen;
    long long fp = 10;                                  // 相对 off
    if (h[5] & 0x40) {                                  // 扩展头
        unsigned char e[4];
        if (!src.readAt(off + fp, e, 4)) { why = "ID3 扩展头读不到"; return false; }
        const long long ext = (ver == 4) ? (long long)syncsafe28(e) : (long long)le32(e);
        if (ext < 0 || fp + ext > tagLen) { why = "ID3 扩展头越界"; return false; }
        fp += ext;
    }
    while (fp + 10 <= tagLen) {
        unsigned char fh[10];
        if (!src.readAt(off + fp, fh, 10)) { why = "ID3 帧头读不到"; return false; }
        if (fh[0] == 0 && fh[1] == 0 && fh[2] == 0 && fh[3] == 0) break;   // padding
        for (int i = 0; i < 4; ++i) {
            const unsigned char c = fh[i];
            if (!(std::isalnum(c) || c == '_' || c == '-')) { why = "ID3 帧 ID 非法"; return false; }
        }
        const long long fsz = (ver == 4) ? (long long)syncsafe28(fh + 4) : (long long)be32(fh + 4);
        if (fh[8] || fh[9]) { why = "ID3 帧带标志（压缩/加密/分组）"; return false; }
        if (fsz < 0 || fp + 10 + fsz > tagLen) { why = "ID3 帧长度越界"; return false; }
        const std::string id((const char*)fh, 4);
        if (id == "APIC" || id == "PIC") {
            // 只读前 512 字节（MIME/描述就在最前面）：ffprobe 只在 MIME 是已知图片类型时才建封面流，
            // 空/未知 MIME 的 APIC 它直接忽略（实测）⟹ 我们也只按 MIME 判，不按帧存在判。
            // 同时取「第一个非空描述」：ffmpeg 把它放到封面流的 title 上，会成为补缺曲名。
            const size_t want = (size_t)std::min<long long>(fsz, 512);
            if (want > 0) {
                std::vector<unsigned char> ab(want);
                if (!src.readAt(off + fp + 10, ab.data(), ab.size())) { why = "ID3 APIC 读失败"; return false; }
                if (apic_mime_accepted(ab.data(), ab.size())) {
                    out.hasCover = true;
                    // 只有「真的建了封面流」的 APIC，它的描述才会成为流标题 ⟹ 只有这时才收集描述。
                    if (out.firstApicDesc.empty()) {
                        std::string d, dwhy;
                        if (apic_desc_text(ab.data(), ab.size(), d, dwhy)) out.firstApicDesc = trim_tag_tail(d);
                    }
                }
            }
        } else if (id == "TIT2" || id == "TPE1" || id == "TALB" || id == "TPE2" || id == "TPOS" ||
                   id == "TRCK" || id == "TDRC" || id == "TYER" || id == "TCON") {
            if (fsz > 0) {
                std::vector<unsigned char> body((size_t)fsz);
                if (!src.readAt(off + fp + 10, body.data(), body.size())) { why = "ID3 帧内容读失败"; return false; }
                if (!apply_id3_text_frame(id, body.data(), body.size(), tv, &out.genreNumeric, why))
                    return false;
            }
        }
        fp += 10 + fsz;
    }
    return true;
}

inline bool parse_mp3(const ByteStreamReader& r, TagInfo& t, std::string& why) {
    const long long fsize = r.size();
    long long audio = 0;
    unsigned char h[10];
    if (fsize >= 10 && r.read_at(0, h, 10) && std::memcmp(h, "ID3", 3) == 0) {
        // 帧解析与 WAV 的 "id3 " 块共用（parse_id3v2_tag）；这里只管把结果落进 TagInfo，
        // 外加两条 MP3 侧的口径：数字流派引用要回退、封面流标题补缺。
        FileByteSource src(r);
        TagValues tv;
        Id3Out io;
        std::string iw;
        if (!parse_id3v2_tag(src, 0, fsize, tv, io, iw)) { why = "MP3: " + iw; return false; }
        if (io.genreNumeric) { why = "MP3: TCON 是数字流派引用（交给 ffprobe）"; return false; }
        if (io.hasCover) t.hasCover = true;   // APIC 的 MIME 是 ffprobe 认识的图片类型 ⟹ 它会建封面流
        // 与 lib_probe_one 的实际结果一致：封面流的 title（APIC 描述）先打印、先入库，
        // 所以它压过 TIT2（实测 MP3 夹具：TIT2=TitleFromTIT2 + APIC 描述=DescFromAPIC ⟹ FF 取后者）。
        t.title       = io.firstApicDesc.empty() ? tv.title : io.firstApicDesc;
        t.artist      = tv.artist;
        t.album       = tv.album;
        t.albumArtist = tv.albumArtist;
        t.genre       = tv.genre;
        t.date        = tv.date;
        t.trackNo     = std::atoi(tv.track.c_str());
        t.discNo      = std::atoi(tv.disc.c_str());
        audio = io.totalLen;
    }

    // ---- 首帧 ----
    const long long scanLimit = r.mp3_scan_limit() > 0 ? r.mp3_scan_limit() : (1LL << 20);
    const long long winLen = std::min<long long>(fsize - audio, scanLimit);
    if (winLen < 4) { why = "MP3: 音频数据过短"; return false; }
    std::vector<unsigned char> win((size_t)winLen);
    if (r.read_up_to(audio, win.data(), win.size()) != win.size()) { why = "MP3: 音频窗口读失败"; return false; }
    long long off = -1;
    for (long long i = 0; i + 4 <= winLen; ++i) {
        const unsigned char b1 = win[(size_t)i + 1];
        if (win[(size_t)i] != 0xFF || (b1 & 0xE0) != 0xE0) continue;
        const unsigned char b2 = win[(size_t)i + 2];
        const int verBits = (b1 >> 3) & 0x3;        // 3=MPEG1 2=MPEG2 0=MPEG2.5 1=保留
        const int layer   = (b1 >> 1) & 0x3;        // 1=Layer III
        const int brIdx   = (b2 >> 4) & 0xF;
        const int srIdx   = (b2 >> 2) & 0x3;
        if (verBits == 1 || layer != 1) continue;
        if (brIdx == 0 || brIdx == 0xF || srIdx == 3) continue;
        off = i;
        break;
    }
    if (off < 0) { why = "MP3: 找不到合法的 MPEG 帧"; return false; }
    const unsigned char* f = win.data() + off;
    const unsigned char b1 = f[1], b2 = f[2], b3 = f[3];
    const int verBits = (b1 >> 3) & 0x3;
    const int brIdx = (b2 >> 4) & 0xF;
    const int srIdx = (b2 >> 2) & 0x3;
    const int pad = (b2 >> 1) & 0x1;
    const int mode = (b3 >> 6) & 0x3;           // 3 = 单声道
    static const int kSr[3] = { 44100, 48000, 32000 };
    static const int kBrMpeg1[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
    int sr = kSr[srIdx];
    int brKbps = kBrMpeg1[brIdx];
    if (verBits != 3) {                          // MPEG2 / MPEG2.5：表不同
        static const int kBrMpeg2[16] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 };
        static const int kSr2[3] = { 22050, 24000, 16000 };
        static const int kSr25[3] = { 11025, 12000, 8000 };
        brKbps = kBrMpeg2[brIdx];
        sr = (verBits == 2) ? kSr2[srIdx] : kSr25[srIdx];
    }
    if (sr <= 0 || brKbps <= 0) { why = "MP3: 首帧参数无效"; return false; }
    const int spf = (verBits == 3) ? 1152 : 576;
    const int channels = (mode == 3) ? 1 : 2;
    const int sideInfo = (verBits == 3) ? ((mode == 3) ? 17 : 32) : ((mode == 3) ? 9 : 17);
    const long long frameLen = (verBits == 3 ? 144LL : 72LL) * brKbps * 1000LL / sr + pad;
    const long long frameEnd = off + frameLen;
    t.sampleRate = sr;
    t.channels = channels;
    t.bits = 0;                                   // ffprobe 对 MP3 报 N/A ⟹ 未知位深保持 0，不虚构整数源精度
    t.codec = "mp3";

    // ---- Xing/Info ----
    const long long xoff = off + 4 + sideInfo;
    bool gotFrames = false;
    long long frames = 0;
    if (xoff + 8 <= (long long)win.size() && frameEnd <= (long long)win.size() &&
        (std::memcmp(win.data() + xoff, "Xing", 4) == 0 || std::memcmp(win.data() + xoff, "Info", 4) == 0)) {
        const long long xflags = (long long)be32(win.data() + xoff + 4);
        if (xflags & 0x1) {
            frames = (long long)be32(win.data() + xoff + 8);
            gotFrames = frames > 0;
        }
        if (gotFrames) {
            // LAME 标签固定在 Xing 头之后 120 字节处（'Xing'/'Info' + 全部可选字段 = 120 字节）；
            // 里面第 21..23 字节是「编码器延迟(12bit) + 填充(12bit)」，ffmpeg 会从时长里减掉它们。
            // 实测：不减会偏 1~2 帧（26~51 ms）；减掉后与 ffprobe **逐样本相等**。
            // 用编码器字符串前 4 字节识别 LAME 系标签（真实库全是 "LAME"；ffmpeg 新写的为 "Lavc"/"Lavf"）。
            long long delay = 0, padding = 0;
            const long long ltag = xoff + 120;
            if (ltag + 24 <= (long long)win.size() &&
                (std::memcmp(win.data() + ltag, "LAME", 4) == 0 || std::memcmp(win.data() + ltag, "Lavc", 4) == 0 ||
                 std::memcmp(win.data() + ltag, "Lavf", 4) == 0 || std::memcmp(win.data() + ltag, "GOGO", 4) == 0)) {
                const unsigned char* d = win.data() + ltag + 21;
                delay   = ((long long)d[0] << 4) | (d[1] >> 4);
                padding = (((long long)d[1] & 0x0F) << 8) | d[2];
                if (delay + padding < 0 || delay + padding >= frames * spf) { delay = padding = 0; }
            }
            const long long samples = frames * spf - delay - padding;
            if (samples > 0) {
                t.duration = (double)samples / (double)sr;
                return true;
            }
        }
    }
    // ---- 无 Xing / Xing 无帧数：CBR 估算（与 ffmpeg 同式：(文件字节 - ID3v2 长度) * 8 / 码率）----
    t.duration = (double)(fsize - audio) * 8.0 / ((double)brKbps * 1000.0);
    if (!(t.duration > 0.0)) { why = "MP3: 时长算不出来"; return false; }
    return true;
}

// ---------------------------------------------------------------------------
// WAV（RIFF/WAVE，PCM 或 IEEE float）
// ---------------------------------------------------------------------------
// 一个 LIST/INFO 块里的条目 → TagValues。**块内是后者覆盖前者**（ffmpeg 的 ff_read_riff_info
// 对该块逐条 av_dict_set 覆盖；实测 INAM×2 时 ffprobe 只打第二条，lib_probe_one 也只能拿到它）。
inline void apply_wav_info_tag(TagValues& tv, const std::string& id, const char* v, size_t n) {
    // 值以 NUL 结尾（长度字段常含 NUL 与填充），先取到第一个 NUL（与 C 字符串语义一致）
    size_t len = 0;
    while (len < n && v[len] != '\0') ++len;
    const std::string s = trim_tag_tail(std::string(v, len));
    if      (id == "INAM") TagValues::overwrite(tv.title, tv.hasTitle, s);
    else if (id == "IART") TagValues::overwrite(tv.artist, tv.hasArtist, s);
    else if (id == "IPRD") TagValues::overwrite(tv.album, tv.hasAlbum, s);
    else if (id == "IGNR") TagValues::overwrite(tv.genre, tv.hasGenre, s);
    else if (id == "ICRD") TagValues::overwrite(tv.date, tv.hasDate, s);
    else if (id == "ITRK" || id == "IPRT") TagValues::overwrite(tv.track, tv.hasTrack, s);
}

// ---------------------------------------------------------------------------
// 分别读取 WAV 的 LIST/INFO 与 "id3 "，供诊断和 ffprobe 折叠重复键后的字段恢复使用。
// 261026-02 #4 修「问号标题」时用来逐文件看清「同键两个来源各是什么」，也给 tests 用。
// 口径与 parse_wav 完全一致（同一个 apply_wav_info_tag / parse_id3v2_tag / TagMerger），
// 唯一的区别是**不合并**：两个来源各给一份，便于比较与打日志。
// ---------------------------------------------------------------------------
inline bool dump_wav_sources(const ByteStreamReader& r, TagValues& info, bool& hasInfo,
                            TagValues& id3, bool& hasId3, std::string& whyInfo, std::string& whyId3,
                            unsigned* declaredPage = nullptr) {
    hasInfo = hasId3 = false;
    bool sawCset = false;
    if (declaredPage) *declaredPage = 0;
    whyInfo.clear();
    whyId3.clear();
    unsigned char h[12];
    if (!r.read_at(0, h, 12)) return false;
    if (std::memcmp(h, "RIFF", 4) != 0 || std::memcmp(h + 8, "WAVE", 4) != 0) return false;
    const long long fsize = r.size();
    long long p = 12;
    while (p + 8 <= fsize) {
        unsigned char ch[8];
        if (!r.read_at(p, ch, 8)) break;
        const long long len = (long long)le32(ch + 4);
        const long long body = p + 8;
        if (len < 0 || body + len > fsize) break;
        if (declaredPage && std::memcmp(ch, "CSET", 4) == 0 && len == 8) {
            unsigned char cs[8];
            if (!r.read_at(body, cs, sizeof(cs))) break;
            const unsigned cp = le16(cs);
            *declaredPage = sawCset && *declaredPage != cp ? 0x10000u : cp;
            sawCset = true;
        } else if (std::memcmp(ch, "LIST", 4) == 0 && len >= 4 && len <= (1 << 20)) {
            std::vector<unsigned char> buf((size_t)len);
            if (!r.read_at(body, buf.data(), buf.size())) break;
            if (std::memcmp(buf.data(), "INFO", 4) == 0) {
                TagValues iv;
                size_t q = 4;
                while (q + 8 <= buf.size()) {
                    const char* sid = (const char*)buf.data() + q;
                    const long long sl = (long long)le32(buf.data() + q + 4);
                    q += 8;
                    if (sl < 0 || q + (size_t)sl > buf.size()) break;
                    apply_wav_info_tag(iv, std::string(sid, 4), (const char*)buf.data() + q, (size_t)sl);
                    q += (size_t)sl + ((size_t)sl & 1u);
                }
                info = iv;
                hasInfo = true;
            }
        } else if ((std::memcmp(ch, "id3 ", 4) == 0 || std::memcmp(ch, "ID3 ", 4) == 0) && len <= (32 << 20)) {
            std::vector<unsigned char> id3buf((size_t)len);
            if (len > 0 && !r.read_at(body, id3buf.data(), id3buf.size())) break;
            if (id3buf.size() >= 10 && std::memcmp(id3buf.data(), "ID3", 3) == 0) {
                MemoryByteSource ms(id3buf.data(), id3buf.size());
                TagValues dv;
                Id3Out io;
                if (parse_id3v2_tag(ms, 0, (long long)id3buf.size(), dv, io, whyId3)) {
                    id3 = dv;
                    hasId3 = true;
                }
            }
        }
        if (std::memcmp(ch, "data", 4) == 0 && body + len > fsize) break;
        p = body + len + (len & 1);
    }
    return hasInfo || hasId3;
}

inline bool parse_wav(const ByteStreamReader& r, TagInfo& t, std::string& why) {
    unsigned char h[12];
    if (!r.read_at(0, h, 12)) { why = "WAV: 文件头过短"; return false; }
    if (std::memcmp(h, "RIFF", 4) != 0 || std::memcmp(h + 8, "WAVE", 4) != 0) {
        why = "WAV: 不是 RIFF/WAVE（RF64/RIFX 不支持）";
        return false;
    }
    const long long fsize = r.size();
    long long p = 12;
    long long dataOff = -1, dataLen = 0;
    bool gotFmt = false;
    int  fmtTag = 0, bits = 0, blockAlign = 0;
    // ---- 标签合并（LIST/INFO、id3 块、bext）----
    // 口径见上面 TagValues/TagMerger 的实测说明：ffprobe 会把不同块的同键标签**都**打出来，
    // 而 lib_probe_one 实际只取**第一个非空值**（段标记因 CRLF 匹配不上）。所以：
    //   块与块之间 = 先到先得（LIST→id3 时 INFO 赢、id3→LIST 时 ID3 赢，与「后者覆盖」正好相反）；
    //   同一个 INFO 块内 = 后者覆盖前者（ffmpeg 自己就覆盖了）；
    //   同一个 ID3 标签内 = 先到先得（ffmpeg 用 DONT_OVERWRITE）。
    TagMerger mg;                     // 跨块合并（先到先得）
    std::string firstApicDesc;        // 封面流 title（APIC 描述）：流标签先打印，所以它优先于 format
    while (p + 8 <= fsize) {
        unsigned char ch[8];
        if (!r.read_at(p, ch, 8)) { why = "WAV: 块头越界"; return false; }
        const long long len = (long long)le32(ch + 4);
        const long long body = p + 8;
        // data 块声明长度可能大于实际文件（截断/流式录制）：ffmpeg 按实际可读长度截断，
        // 所以这里也只对「非 data 块」要求严格越界检查。
        const bool isData = std::memcmp(ch, "data", 4) == 0;
        if (len < 0 || (!isData && body + len > fsize)) { why = "WAV: 块长度越界"; return false; }
        if (body > fsize) { why = "WAV: 块头越界"; return false; }
        if (std::memcmp(ch, "fmt ", 4) == 0) {
            if (len < 16) { why = "WAV: fmt 块过短"; return false; }
            unsigned char f[40] = {0};
            const size_t want = (size_t)std::min<long long>(len, 40);
            if (!r.read_at(body, f, want)) { why = "WAV: fmt 读失败"; return false; }
            fmtTag      = (int)le16(f);
            t.channels  = (int)le16(f + 2);
            t.sampleRate= (int)le32(f + 4);
            blockAlign  = (int)le16(f + 12);
            bits        = (int)le16(f + 14);
            if (fmtTag == 0xFFFE) {                       // WAVE_FORMAT_EXTENSIBLE
                if (len < 40) { why = "WAV: extensible fmt 过短"; return false; }
                const int validBits = (int)le16(f + 18);
                const uint16_t sub = le16(f + 24);
                if (validBits != bits) { why = "WAV: 有效位深与容器位深不同（交给 ffprobe）"; return false; }
                if (sub != 1 && sub != 3) { why = "WAV: extensible 子格式非 PCM/float"; return false; }
                fmtTag = (int)sub;
            }
            if (fmtTag != 1 && fmtTag != 3) { why = "WAV: 非 PCM/float 编码"; return false; }
            gotFmt = true;
        } else if (std::memcmp(ch, "CSET", 4) == 0 && len == 8) {
            t.wavHasCharset = true;
        } else if (isData) {
            if (dataOff < 0) { dataOff = body; dataLen = std::min(len, fsize - body); }
        } else if (std::memcmp(ch, "LIST", 4) == 0) {
            if (len >= 4 && len <= (1 << 20)) {
                std::vector<unsigned char> buf((size_t)len);
                if (!r.read_at(body, buf.data(), buf.size())) { why = "WAV: LIST 读失败"; return false; }
                if (std::memcmp(buf.data(), "INFO", 4) == 0) {
                    TagValues iv;                       // 块内：后者覆盖前者（ffmpeg 的行为）
                    size_t q = 4;
                    while (q + 8 <= buf.size()) {
                        const char* sid = (const char*)buf.data() + q;
                        const long long sl = (long long)le32(buf.data() + q + 4);
                        q += 8;
                        if (sl < 0 || q + (size_t)sl > buf.size()) break;
                        apply_wav_info_tag(iv, std::string(sid, 4), (const char*)buf.data() + q, (size_t)sl);
                        q += (size_t)sl + ((size_t)sl & 1u);
                    }
                    mg.absorb(iv, false, "INFO");      // 跨块：先到先得 + 只覆盖残缺值（261026-02 #4）
                }
            }
        } else if (std::memcmp(ch, "id3 ", 4) == 0 || std::memcmp(ch, "ID3 ", 4) == 0) {
            // RIFF 里的 ID3v2（"ID3v2 in RIFF"）：ffmpeg 的 wav demuxer 就地解析这个块，标签并进
            // format tags。跨块口径是**先到先得**（见 TagValues/TagMerger 的实测说明）：
            // 实测本库 51 个真实文件 —— LIST→id3 的 30 个最终取 INFO 的值，id3→LIST 的 19 个取 ID3 的值。
            // 块里的 APIC 会让 ffmpeg 建一条 video 流（封面流），其描述成为该流的 title
            // ⟹ lib_probe_one 的 stream-tags 补缺会把它当曲名（与 MP3 同一条坑），这里同样收集。
            // 帧级解析与 MP3 共用 parse_id3v2_tag（同一种字节流，不复制第二份）。
            if (len > (32 << 20)) { why = "WAV: 'id3 ' 块过大"; return false; }
            std::vector<unsigned char> id3buf((size_t)len);
            if (len > 0 && !r.read_at(body, id3buf.data(), id3buf.size())) {
                why = "WAV: 'id3 ' 块读失败";
                return false;
            }
            if (id3buf.size() < 3 || std::memcmp(id3buf.data(), "ID3", 3) != 0) {
                // ffmpeg 的 ff_id3v2_read 找不到幻数时只打一行 debug 日志、**不加标签也不报错**
                // （实测夹具：块内是垃圾字节 ⟹ ffprobe 只报 INFO 的标签）。这里同样跳过，
                // 不要把它当解析失败——否则这类文件会白白多起一个 ffprobe 进程。
            } else if (id3buf.size() < 10) {
                why = "WAV: 'id3 ' 块过短";
                return false;
            } else {
                MemoryByteSource ms(id3buf.data(), id3buf.size());
                TagValues dv;
                Id3Out io;
                std::string iw;
                if (!parse_id3v2_tag(ms, 0, (long long)id3buf.size(), dv, io, iw)) {
                    why = "WAV: " + iw;
                    return false;
                }
                if (io.hasCover) t.hasCover = true;
                if (!io.firstApicDesc.empty() && firstApicDesc.empty()) firstApicDesc = io.firstApicDesc;
                mg.absorb(dv, io.genreNumeric, "id3");
            }
        } else if (std::memcmp(ch, "bext", 4) == 0) {
            // Broadcast Wave 的 bext：ffmpeg 把 origination_date（偏移 320，10 字节）写成 **date**，
            // originator → encoded_by、origination_time → creation_time（后两者 lib_probe_one 不取）。
            // 实测（本机 ffprobe 9.0，逐字节造块扫 330..346）：
            //   * 块长 < 337 ⟹ ffmpeg **整份文件报 invalid data**（连流都不给）⟹ 这里也必须回退，
            //     否则我们会比 ffprobe "多解析"出一个文件（真出现这种文件就是 A/B 红）；
            //   * 块长 >= 337 ⟹ date 照常读出；origination_date 为空 ⟹ ffmpeg 不写 date 键
            //     （所以不能把前面 LIST 的 ICRD 清成空）。
            if (len < 337) { why = "WAV: bext 块过短（ffprobe 会拒绝整个文件）"; return false; }
            unsigned char bx[330];
            if (!r.read_at(body, bx, sizeof(bx))) { why = "WAV: bext 读失败"; return false; }
            size_t dn = 0;
            while (dn < 10 && bx[320 + dn] != '\0') ++dn;
            TagValues bv;
            const std::string d = trim_tag_tail(std::string((const char*)bx + 320, dn));
            if (!d.empty()) TagValues::overwrite(bv.date, bv.hasDate, d);
            mg.absorb(bv, false, "bext");
        } else if (std::memcmp(ch, "iXML", 4) == 0 || std::memcmp(ch, "axml", 4) == 0) {
            // iXML/axml 是 XML 元数据，ffmpeg 会解析出若干键（本库 71 个 WAV 里 0 个）。
            // 没实测过它们的字段映射 ⟹ 照旧交给 ffprobe（保底不丢标签，铁律 3）。
            why = "WAV: 含 iXML/axml 元数据块（交给 ffprobe）";
            return false;
        }
        if (isData && body + len > fsize) break;      // 声明的 data 超出文件：已截断，后面没有块了
        p = body + len + (len & 1);
    }
    // 数字流派引用（"(17)"）要靠 ffmpeg 的 192 条表才能变成名字；只有它**真的入库**才需要回退。
    // （如果前面的 INFO 已经占了 genre，它的值根本不会出现在最终标签里 ⟹ 不必回退，实测验证过。）
    if (mg.genreNumeric) { why = "WAV: 'id3 ' 块的 TCON 是数字流派引用（交给 ffprobe）"; return false; }
    // 落位：封面流的 title（APIC 描述）先打印、先入库，所以它有最高优先级；没有才用 format 的 title。
    t.title       = firstApicDesc.empty() ? mg.acc.title : firstApicDesc;
    t.artist      = mg.acc.artist;
    t.album       = mg.acc.album;
    t.albumArtist = mg.acc.albumArtist;
    t.genre       = mg.acc.genre;
    t.date        = mg.acc.date;
    t.trackNo     = std::atoi(mg.acc.track.c_str());
    t.discNo      = std::atoi(mg.acc.disc.c_str());
    if (!gotFmt) { why = "WAV: 缺 fmt 块"; return false; }
    if (dataOff < 0) { why = "WAV: 缺 data 块"; return false; }
    if (t.sampleRate <= 0 || t.channels <= 0 || blockAlign <= 0 || bits <= 0) {
        why = "WAV: fmt 参数无效";
        return false;
    }
    // data 声明长度可能大于实际文件（截断/流式录制）：ffmpeg 按实际可读长度截断，这里同样处理。
    long long remain = fsize - dataOff;
    if (remain <= 0) { why = "WAV: data 块为空"; return false; }
    const long long used = std::min(dataLen > 0 ? dataLen : remain, remain);
    t.duration = (double)used / ((double)blockAlign * (double)t.sampleRate);
    if (!(t.duration > 0.0)) { why = "WAV: 时长算不出来"; return false; }
    // 位深口径必须与 ffprobe 的 bits_per_raw_sample 一致（实测本机 ffprobe 9.0）：
    //   pcm_s16le → N/A、pcm_u8 → N/A、pcm_f32le/f64le → N/A  ⟹ 旧代码把它们统一写成 16；
    //   pcm_s24le → 24、pcm_s32le → 32。
    // 所以这里只在 24/32 位整数 PCM 时报真值，其余情形报 0，由 lib_probe_one 的 upsell 逻辑写成 16。
    t.bits = (fmtTag == 1 || fmtTag == 3) ? bits : 0; // Actual source depth; float is not 16-bit PCM.
    if (fmtTag == 3)      t.codec = (bits == 64) ? "pcm_f64le" : "pcm_f32le";
    else if (bits == 8)   t.codec = "pcm_u8";
    else if (bits == 16)  t.codec = "pcm_s16le";
    else if (bits == 24)  t.codec = "pcm_s24le";
    else if (bits == 32)  t.codec = "pcm_s32le";
    else                  t.codec = "pcm";
    return true;
}

// ---------------------------------------------------------------------------
// OGG（Vorbis）
// ---------------------------------------------------------------------------
// 读第 i 个页头；成功时给出 body 偏移、段表、是否结束页。
struct OggPage {
    long long bodyOff = 0;
    long long bodyLen = 0;
    std::vector<int> segs;
    bool bos = false, eos = false;
    long long serial = 0;
    long long granule = 0;
};

inline bool ogg_read_page(const ByteStreamReader& r, long long off, OggPage& pg, long long* nextOff) {
    unsigned char h[27];
    if (!r.read_at(off, h, 27)) return false;
    if (std::memcmp(h, "OggS", 4) != 0) return false;
    if (h[4] != 0) return false;                        // 流版本必须是 0
    pg.bos = (h[5] & 0x02) != 0;
    pg.eos = (h[5] & 0x04) != 0;
    pg.granule = (long long)le64s(h + 6);
    pg.serial = (long long)((uint32_t)le32(h + 14));
    const int nseg = h[26];
    unsigned char seg[255];
    if (nseg > 0 && !r.read_at(off + 27, seg, (size_t)nseg)) return false;
    pg.segs.assign(seg, seg + nseg);
    long long body = 0;
    for (int s : pg.segs) body += s;
    pg.bodyOff = off + 27 + nseg;
    pg.bodyLen = body;
    if (pg.bodyOff + body > r.size()) return false;
    if (nextOff) *nextOff = pg.bodyOff + body;
    return true;
}

inline bool parse_ogg(const ByteStreamReader& r, TagInfo& t, std::string& why) {
    OggPage p0;
    long long next = 0;
    if (!ogg_read_page(r, 0, p0, &next)) { why = "OGG: 第一页不合法"; return false; }
    if (!p0.bos) { why = "OGG: 第一页不是 BOS"; return false; }
    if (p0.bodyLen < 30) { why = "OGG: 第一页过短"; return false; }
    unsigned char id[30];
    if (!r.read_at(p0.bodyOff, id, 30)) { why = "OGG: 识别头读不到"; return false; }
    if (!(id[0] == 0x01 && std::memcmp(id + 1, "vorbis", 6) == 0)) {
        why = "OGG: 不是 Vorbis（Opus/Speex/Theora 交给 ffprobe）";
        return false;
    }
    const int channels = id[11];
    const uint32_t rate = le32(id + 12);
    if (channels <= 0 || rate == 0) { why = "OGG: Vorbis 识别头参数无效"; return false; }
    t.channels = channels;
    t.sampleRate = (int)rate;
    t.bits = 0;                                    // ffprobe 对 Vorbis 报 N/A ⟹ 未知位深保持 0
    t.codec = "vorbis";

    // ---- 找注释包（第 2 个包；大封面会让它跨很多页）----
    std::vector<unsigned char> acc;
    bool packetDone = false;
    long long off = next;
    int pages = 0;
    while (!packetDone && pages < 4096 && off + 27 <= r.size()) {
        OggPage pg;
        long long nxt = 0;
        if (!ogg_read_page(r, off, pg, &nxt)) { why = "OGG: 页链断裂（注释包）"; return false; }
        ++pages;
        if (pg.serial != p0.serial) { why = "OGG: 出现链式逻辑流"; return false; }
        std::vector<unsigned char> data((size_t)pg.bodyLen);
        if (pg.bodyLen > 0 && !r.read_at(pg.bodyOff, data.data(), data.size())) { why = "OGG: 页数据读失败"; return false; }
        size_t pos = 0;
        for (size_t i = 0; i < pg.segs.size(); ++i) {
            const int s = pg.segs[i];
            if (pos + (size_t)s > data.size()) { why = "OGG: 段表越界"; return false; }
            acc.insert(acc.end(), data.begin() + pos, data.begin() + pos + (size_t)s);
            pos += (size_t)s;
            if (s < 255) { packetDone = true; break; }     // 包结束
        }
        if (acc.size() > (8u << 20)) { why = "OGG: 注释包过大"; return false; }
        off = nxt;
        if (packetDone) break;
    }
    if (!packetDone) { why = "OGG: 找不到完整的注释包"; return false; }
    if (acc.size() < 8 || !(acc[0] == 0x03 && std::memcmp(acc.data() + 1, "vorbis", 6) == 0)) {
        why = "OGG: 第二个包不是 Vorbis 注释头";
        return false;
    }
    VorbisCommentOut vo;
    std::string vcWhy;
    if (!parse_vorbis_comment(acc.data() + 7, acc.size() - 7, t, vo, vcWhy)) { why = "OGG: " + vcWhy; return false; }
    if (vo.hasPicture) t.hasCover = true;
    if (vo.hasCoverArt) { why = "OGG: 非标准 COVERART 键（交给 ffprobe）"; return false; }

    // ---- 末页 granulepos 算时长 ----
    // 强校验：候选页必须**恰好结束在文件末尾**（结构对得上才算数；音频里偶然出现的 "OggS" 会被排除）。
    const long long tailLen = std::min<long long>(r.size(), 1 << 16);
    std::vector<unsigned char> tail((size_t)tailLen);
    if (r.read_up_to(r.size() - tailLen, tail.data(), tail.size()) != tail.size()) {
        why = "OGG: 末页读取失败";
        return false;
    }
    bool gotLast = false;
    OggPage last;
    for (long long i = (long long)tail.size() - 27; i >= 0; --i) {
        if (!(tail[(size_t)i] == 'O' && tail[(size_t)i + 1] == 'g' && tail[(size_t)i + 2] == 'g' &&
              tail[(size_t)i + 3] == 'S'))
            continue;
        if (tail[(size_t)i + 4] != 0) continue;
        const int nseg = tail[(size_t)i + 26];
        if ((long long)i + 27 + nseg > (long long)tail.size()) continue;
        long long body = 0;
        for (int s = 0; s < nseg; ++s) body += tail[(size_t)i + 27 + s];
        if ((long long)i + 27 + nseg + body != (long long)tail.size()) continue;   // 必须正好到 EOF
        last.bos = (tail[(size_t)i + 5] & 0x02) != 0;
        last.eos = (tail[(size_t)i + 5] & 0x04) != 0;
        last.granule = (long long)le64s(tail.data() + i + 6);
        last.serial = (long long)((uint32_t)le32(tail.data() + i + 14));
        gotLast = true;
        break;
    }
    if (!gotLast) { why = "OGG: 找不到合法的末页"; return false; }
    if (last.serial != p0.serial) { why = "OGG: 末页不属于同一逻辑流"; return false; }
    if (last.granule <= 0) { why = "OGG: 末页 granulepos 无效"; return false; }
    t.duration = (double)last.granule / (double)t.sampleRate;
    if (!(t.duration > 0.0)) { why = "OGG: 时长算不出来"; return false; }
    return true;
}

inline std::string lower_ext(const std::string& path) {
    const size_t d = path.find_last_of("./\\");
    if (d == std::string::npos || path[d] != '.') return "";
    std::string e = path.substr(d);
    for (auto& c : e) c = (char)std::tolower((unsigned char)c);
    return e;
}

// ---------------------------------------------------------------------------
// 261026-02 #4 规则 3：**文件名兜底**（只对残缺值生效）
// 为什么需要：本库有些 WAV 的 LIST/INFO 与 "id3 " 两份都是坏的（例如
//   "均衡（二重奏） - 天空悲恋曲.wav" 的 INFO 是 "??????"、根本没有 id3 块），
// 但**文件名里就是正确名字**。这里从文件名推导，仅在标签值残缺时采用。
//
// 推导步骤（顺序固定，每步失败就停在该步）：
//   1) 去扩展名 + 去首尾空白；
//   2) 去行首曲号（"03. " / "01 - " / "[02]" …，规则见 qm_ 注释）；
//   3) 去「器乐音质（钢琴）- 」这类**中文括号前缀**：开头是 "（…）" 或 "(…)" 组、其后紧跟
//      " - " / "- " / " -" 时，连分隔符一起去掉（只去掉**一个**，可重复以处理多层）；
//   4) 去「艺人 - 」前缀：仅当 " - " 之前那一段与**已入库的 artist 相同**（或与 albumArtist 相同）
//      时去掉（大小写不敏感），避免把 "A - B" 这种标题拆错；
//   5) 结果必须：不含 '?'、不是残缺值、去空白后长度 >= 2。
// 专辑/艺术家同理但**更保守**：只在原值完全为空（或纯占位）时才用，且要求文件名确实带
// "艺人 - " 前缀（艺术家）；专辑不做文件名推导（文件名里从来不写专辑名，推必错）。
// ---------------------------------------------------------------------------
inline bool qm_is_ws(char c) { return c == ' ' || c == '\t'; }
inline bool qm_usable_guess(const std::string& s);   // 定义在下面（qm_strip_bracket_prefix 要用它做"剥完是否更好"）

inline std::string qm_trim(const std::string& s) {
    // ⚠️ 必须是 substr(b, e - b)：本函数**只有一个参数**，substr(npos) 会抛 std::out_of_range
    // （261026-02 #4 实测踩过：写成 substr(b, e) 时，只要串首有空白就抛异常/被捕获成空串，
    //  表现为"文件名末尾带空格时推导永远失败"）。
    size_t b = 0, e = s.size();
    while (b < e && qm_is_ws(s[b])) ++b;
    while (e > b && qm_is_ws(s[e - 1])) --e;
    return s.substr(b, e - b);
}

inline std::string qm_lower_ascii(const std::string& s) {
    std::string o(s);
    for (auto& c : o) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return o;
}

// 去掉开头的一到三位数字曲号：要求数字后是 '.' 或空白，或紧跟分隔符 "- " / "_ "。
// （"7PM" / "25 o'clock" 这类不动；整串全是数字也不动。）
inline std::string qm_strip_trackno(const std::string& s) {
    size_t k = 0;
    while (k < s.size() && s[k] >= '0' && s[k] <= '9' && k < 3) ++k;
    if (k == 0) return s;
    if (s[k] >= '0' && s[k] <= '9') return s;                 // 超过三位
    if (k < s.size() && s[k] != '.' && s[k] != ' ' && s[k] != '_' && s[k] != '-') return s;
    size_t q = k;
    while (q < s.size() && (s[q] == '.' || s[q] == ' ' || s[q] == '_' || s[q] == '-')) ++q;
    const std::string rest = qm_trim(s.substr(q));
    if (rest.empty()) return s;
    // "5.1" 这类版本号不当曲号
    if (k < s.size() && s[k] == '.' && k + 1 < s.size() && s[k + 1] >= '0' && s[k + 1] <= '9') return s;
    return rest;
}

// 去掉开头的「（…）/ (…) / 【…】/ […]」组 + 紧随其后的 " - "（"器乐音质（钢琴）- xxx" → "xxx"）。
// 只去掉"括号组后紧跟连字符"的形式：真实标题里的括号（"Kanon D-Dur (Quintet)"）不会被切掉。
inline std::string qm_strip_bracket_prefix(const std::string& s) {
    // 语义：「排在**第一个**『（…）』/【…】/(…) 等括号组、且该组之后紧跟 ' - '」的位置，
    // 把它以及前面的内容整段去掉（例如 "器乐音质（钢琴）- 标题" ⟹ "标题"）。
    // 括号组里**不含** '-'，所以"第一个括号 + '-'"是确定性的分隔点（不会把标题里的
    // "Kanon D-Dur (Quintet)" 误当前缀）。
    // 实现只用码点数组 + 码点值，不碰字节级 find/compare（全角括号 opener/closer 只差最后一个
    // 字节，字节级搜索会撞进多字节字符内部，261026-02 #4 踩过）。
    struct Pair { unsigned op; unsigned cl; };
    static const Pair kPairs[] = {
        { 0xFF08u, 0xFF09u },   // 全角 （）
        { 0x0028u, 0x0029u },   // ASCII ()
        { 0x3010u, 0x3011u },   // 【】
        { 0x300Cu, 0x300Du },   // 「」
        { 0x005Bu, 0x005Du },   // ASCII []
    };
    const std::vector<std::string> A = qm_split_cp(s);
    for (size_t close = 0; close < A.size(); ++close) {
        // close 处必须是一个 closer
        const unsigned cp = qm_cp_value(A[close]);
        const Pair* hit = nullptr;
        for (const Pair& pr : kPairs) if (cp == pr.cl) { hit = &pr; break; }
        if (!hit) continue;
        // 往前找配对的 opener（同族、不嵌套：遇到同族 opener 就停）
        size_t open = close;
        while (open > 0) {
            --open;
            const unsigned q = qm_cp_value(A[open]);
            if (q == hit->op) break;
            if (q == hit->cl) { open = close; break; }   // 嵌套的闭括号 ⟹ 这一组不完整
        }
        if (open >= close) continue;
        // 组后必须紧跟 ' - '（允许零或多个空格 + 一个连字符 + 零或多个空格）
        size_t p = close + 1;
        while (p < A.size() && A[p] == " ") ++p;
        if (p >= A.size() || A[p] != "-") continue;
        ++p;
        while (p < A.size() && A[p] == " ") ++p;
        if (p >= A.size()) continue;
        std::string rest;
        for (size_t k = p; k < A.size(); ++k) rest += A[k];
        rest = qm_trim(rest);
        if (rest.empty()) continue;
        if (!qm_usable_guess(rest)) continue;            // 剥完比原文更差 ⟹ 不剥
        return qm_trim(rest);
    }
    return qm_trim(s);
}

// 去「艺人 - 」前缀：仅当 " - " 前那段与已知艺术家一致时。
inline std::string qm_strip_known_artist_prefix(const std::string& s, const std::string& artist) {
    const size_t cut = s.find(" - ");
    if (cut == std::string::npos) return s;
    const std::string head = qm_trim(s.substr(0, cut));
    if (head.empty() || artist.empty()) return s;
    if (qm_lower_ascii(head) != qm_lower_ascii(qm_trim(artist))) return s;
    const std::string rest = qm_trim(s.substr(cut + 3));
    return rest.empty() ? s : rest;
}

// 结果可用性：不含 '?'（含全角 '？'）、不是残缺值、去掉空白后至少有 2 个码点
// （按码点算而不是字节：单字标题 "鲸" 只有一个 3 字节码点，不该因为"3 字节 >= 2"混过去；
//  真实库里的 "01. a"、"1 7PM" 这类两码点标题则应当能通过）。
inline bool qm_usable_guess(const std::string& s) {
    if (s.find('?') != std::string::npos) return false;
    if (tag_is_corrupt(s)) return false;
    size_t n = 0;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        if (c == 0xEF && i + 2 < s.size() && (unsigned char)s[i + 1] == 0xBC && (unsigned char)s[i + 2] == 0x9F) return false; // 全角？
        if (c == ' ' || c == '\t') { ++i; continue; }
        ++n; ++i;
    }
    return n >= 2;
}

// 给出文件名里"最像曲名"的候选（已按上面的步骤去掉前缀）。返回空串 = 推不出来。
// 「艺人 - 曲名」形式的文件名里，前缀是不是**真艺人**。排除两类：
//   * 占位词：未知艺术家 / 未知艺人 / 佚名 / unknown / various artists / VA（这些放进 artist 字段
//     只会多一个无用的"艺术家"分组，还不如留空让 UI 走"未知艺术家"的既有兜底）；
//   * 曲目占位：曲名那一段是「音轨01 / Track 01 / track01」（文件名本身就是占位）。
// 实测（本库 盈月纪年 / 盈月纪年2 共 19 个文件）：文件名是 "01. 未知艺术家 - 音轨01.wav"，
// 标签里没有任何艺术家 —— 这类必须**不猜**。
inline bool qm_placeholder_artist_word(const std::string& s) {
    // ⚠️ 中文词表用 \u 转义写：源文件的执行字符集是 Latin-1 时，直接写汉字会被编译器拆坏
    // （261026-02 #4 实测：MSVC 判据下 "未知艺术家" 匹配不上）。
    static const char* const kWords[] = {
        "\u672A\u77E5\u827A\u672F\u5BB6", "\u672A\u77E5\u827A\u4EBA", "\u672A\u77E5\u6B4C\u624B",
        "\u4F5A\u540D", "\u533F\u540D",
        "unknown artist", "unknown", "various artists", "various", "va", "v.a.", "n/a" };
    const std::string low = qm_lower_ascii(qm_trim(s));
    for (const char* w : kWords) if (low == w) return true;
    return false;
}
inline bool qm_track_placeholder_title(const std::string& s) {
    // 判据："音轨NN" / "Track NN" / "Audio NN"（大小写不敏感，允许空白/下划线/连字符/点连接）。
    // 实现说明（261026-02 #4 实测）：不要用 std::strlen / std::string::compare 去比"音轨"这类
    // 多字节常量 —— 在 -O2 内联之后它们在这台机器上会给出诡异结果（同一函数单独调用正确、
    // 被另一处调用就返回 0）。这里改成**逐字节、按显式长度**比较，且常量的长度写成 sizeof-1，
    // 不再依赖任何库函数的合同。
    static const char kYinGui[] = { (char)0xE9, (char)0x9F, (char)0xB3, (char)0xE8, (char)0xBD, (char)0xA8, 0 };
    const size_t kYinGuiLen = sizeof(kYinGui) - 1;
    const std::string low = qm_lower_ascii(qm_trim(s));
    struct Name { const char* p; size_t n; };
    const Name names[] = { { kYinGui, kYinGuiLen },
                           { "track", 5 }, { "audio", 5 } };
    for (const Name& nm : names) {
        if (low.size() < nm.n) continue;
        bool same = true;
        for (size_t i = 0; i < nm.n; ++i) { if (low[i] != nm.p[i]) { same = false; break; } }
        if (!same) continue;
        size_t k = nm.n;
        while (k < low.size() && (low[k] == ' ' || low[k] == '_' || low[k] == '-' || low[k] == '.')) ++k;
        const bool digits = k < low.size();
        while (k < low.size() && low[k] >= '0' && low[k] <= '9') ++k;
        if (digits && k == low.size()) return true;
    }
    return false;
}

inline std::string qm_guess_title_from_filename(const std::string& path, const std::string& artist,
                                                const std::string& albumArtist) {
    std::string s = path;
    const size_t slash = s.find_last_of("/\\");
    s = (slash == std::string::npos) ? s : s.substr(slash + 1);
    const std::string ext = lower_ext(s);
    if (!ext.empty()) s = s.substr(0, s.size() - ext.size());
    s = qm_trim(s);
    s = qm_trim(qm_strip_trackno(s));
    s = qm_strip_bracket_prefix(s);
    s = qm_strip_known_artist_prefix(s, artist);
    s = qm_strip_known_artist_prefix(s, albumArtist);
    s = qm_trim(s);
    // Ripper filenames "Album DISC 1 [12]" identify a disc and track number
    // but contain no track title. Keep the unresolved tag when ID3 is missing.
    const auto bracket = s.rfind('[');
    if (bracket != std::string::npos && !s.empty() && s.back() == ']' && bracket + 2 < s.size()) {
        const auto number = qm_trim(s.substr(bracket + 1, s.size() - bracket - 2));
        const auto disc = qm_lower_ascii(qm_trim(s.substr(0, bracket)));
        const auto labelEnd = disc.find_last_not_of("0123456789");
        if (!number.empty() && number.find_first_not_of("0123456789") == std::string::npos &&
            labelEnd != std::string::npos && labelEnd + 1 < disc.size()) {
            const auto prefix = qm_trim(disc.substr(0, labelEnd + 1));
            const auto word = prefix.find_last_not_of("abcdefghijklmnopqrstuvwxyz");
            const auto unit = prefix.substr(word == std::string::npos ? 0 : word + 1);
            if (unit == "disc" || unit == "disk" || unit == "cd") return {};
        }
    }
    if (qm_track_placeholder_title(s)) return std::string();        // "音轨01" 之类：文件名自己没信息
    return qm_usable_guess(s) ? s : std::string();
}

// 从「艺人 - 曲名」形式的文件名推艺术家（只在原值完全为空/纯占位时用）。
inline std::string qm_guess_artist_from_filename(const std::string& path) {
    std::string s = path;
    const size_t slash = s.find_last_of("/\\");
    s = (slash == std::string::npos) ? s : s.substr(slash + 1);
    const std::string ext = lower_ext(s);
    if (!ext.empty()) s = s.substr(0, s.size() - ext.size());
    s = qm_trim(qm_strip_trackno(qm_trim(s)));
    const size_t cut = s.find(" - ");
    if (cut == std::string::npos || cut == 0) return std::string();
    const std::string head = qm_trim(s.substr(0, cut));
    if (head.empty() || head.find('?') != std::string::npos) return std::string();
    // 「（…）- 」这种是音质标注，不是艺人
    if (head[0] == '(' || head[0] == '[' || head.compare(0, 3, "\xEF\xBC\x88") == 0) return std::string();
    if (qm_placeholder_artist_word(head)) return std::string();     // "未知艺术家 - 音轨01"
    if (qm_track_placeholder_title(qm_trim(s.substr(cut + 3)))) return std::string();
    return qm_usable_guess(head) ? head : std::string();
}

// 日志（261026-02 #4 第 4 条：所有推导都要留痕）。格式固定，便于 grep / 事后回溯：
//   TAGGUESS file=<路径> field=title from=filename value=<新值> old=<原值>
// 走 stderr（与 lib_probe_one 的回退日志同一路），并且**不在探针路径里任何地方抛异常**。
inline void qm_log_guess(const std::string& file, const char* field, const char* from,
                         const std::string& value, const std::string& old) {
    std::fprintf(stderr, "TAGGUESS file=%s field=%s from=%s value=%s old=%s\n",
                 file.c_str(), field, from, value.c_str(), old.c_str());
}

} // namespace detail

// A literal INFO '?' accounts for exactly one non-ASCII Unicode scalar. Require
// agreement on every surviving byte, including punctuation, spaces and numbers.
inline bool wav_info_matches_unicode(const std::string& info, const std::string& unicode) {
    if (!detail::qm_has_q_run(info) || !rta::meta::cue_utf8_valid(unicode)) return false;
    size_t p = 0, filled = 0;
    for (size_t i = 0; i < unicode.size();) {
        const unsigned char c = (unsigned char)unicode[i];
        if (p == info.size() || info[p++] != (c < 128 ? (char)c : '?')) return false;
        if (c >= 128) ++filled;
        i += detail::qm_cp_size(c);
    }
    return p == info.size() && filled >= 2 && unicode.find("\xEF\xBF\xBD") == std::string::npos;
}

inline bool wav_text_suspect(const std::string& s) {
    return detail::qm_has_q_run(s) || s.find("\xEF\xBF\xBD") != std::string::npos ||
           !rta::meta::cue_utf8_valid(s);
}

// RIFF CSET (four WORDs) supplies the actual code page. Japanese text is never
// selected from system locale, folder spelling, or a successful CP932 trial.
inline std::string wav_declared_text(const std::string& raw, unsigned page) {
    if (raw.empty() || page <= 3 || page > 65535) return {};
    const int n = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, raw.data(), (int)raw.size(), nullptr, 0);
    if (!n) return {};
    std::wstring w((size_t)n, L'\0');
    if (!MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, raw.data(), (int)raw.size(), w.data(), n)) return {};
    return rta::platform::wide_to_utf8(w);
}

// ffprobe can print a LIST and ID3 text field under the exact same JSON key.
// Repair from the two original RIFF sources, never a filename or a web query.
// The native parser already knows ordinary Unicode fields; fallback readers may
// have stripped invalid bytes, so they must inspect even an empty output field.
inline void recover_wav_text_from_reader(const detail::ByteStreamReader& reader, const std::string& ext,
                                         std::string& title, std::string& artist,
                                         std::string& album, std::string& genre, bool inspectAll = false,
                                         bool embeddedValues = false) {
    if (ext != ".wav" && ext != ".wave") return;
    if (!reader.ok()) return;
    if (!inspectAll && !wav_text_suspect(title) && !wav_text_suspect(artist) &&
        !wav_text_suspect(album) && !wav_text_suspect(genre)) return;
    detail::TagValues info, id3;
    bool hasInfo, hasId3;
    std::string wi, wd;
    unsigned page = 0;
    if (!detail::dump_wav_sources(reader, info, hasInfo, id3, hasId3, wi, wd, &page) || !hasInfo) return;
    auto field = [&](std::string& value, const std::string& raw, const std::string& unicode) {
        if (raw.empty() || (value == unicode && !value.empty())) return;
        const bool intactId3 = hasId3 && !unicode.empty() && rta::meta::cue_utf8_valid(unicode) &&
            !wav_text_suspect(unicode);
        const bool validInfo = rta::meta::cue_utf8_valid(raw);
        // ffprobe can discard or replace different byte sequences than the
        // Windows converter. For known embedded fields, use the intact ID3
        // text if the competing RIFF bytes have no declared or valid encoding.
        if (embeddedValues && !page && !validInfo && intactId3) { value = unicode; return; }
        if (value == raw && guess_enabled() && fill_enabled() && wav_info_matches_unicode(raw, unicode)) {
            value = unicode;
            return;
        }
        if (validInfo) {
            if (page && value == raw && std::any_of(raw.begin(), raw.end(), [](unsigned char c) { return c >= 0x80; })) {
                const auto decoded = wav_declared_text(raw, page);
                if (!decoded.empty()) value = decoded;
            }
            return;
        }
        // A damaged ffprobe JSON value may be empty or contain only surviving
        // ASCII. Protect independently valid metadata and user edits.
        const std::string replacement = rta::platform::wide_to_utf8(rta::platform::utf8_to_wide(raw));
        std::string stripped = replacement;
        const std::string marker = "\xEF\xBF\xBD";
        for (size_t at = stripped.find(marker); at != std::string::npos; at = stripped.find(marker, at))
            stripped.erase(at, marker.size());
        if (value != raw && value != replacement && value != stripped) return;
        if (intactId3) { value = unicode; return; }
        // RIFF defaults to printable ISO-8859-1 when CSET is absent. Its C1
        // range is undefined; those bytes frequently occur in unmarked DBCS.
        const bool printableLatin1 = std::none_of(raw.begin(), raw.end(), [](unsigned char c) { return c >= 0x80 && c < 0xA0; });
        const auto decoded = wav_declared_text(raw, page == 0 && printableLatin1 ? 28591 : page);
        // An undeclared legacy string may be Japanese, Chinese or Western.
        // Expose encoding loss as U+FFFD and always emit valid UTF-8.
        value = decoded.empty() ? replacement : decoded;
    };
    field(title, info.title, id3.title);
    field(artist, info.artist, id3.artist);
    field(album, info.album, id3.album);
    field(genre, info.genre, id3.genre);
}

inline void recover_wav_text(const std::string& path, std::string& title, std::string& artist,
                             std::string& album, std::string& genre, bool inspectAll = false,
                             bool embeddedValues = false) {
    const std::string ext = detail::lower_ext(path);
    if (ext != ".wav" && ext != ".wave") return;
    if (!inspectAll && !wav_text_suspect(title) && !wav_text_suspect(artist) &&
        !wav_text_suspect(album) && !wav_text_suspect(genre)) return;
    detail::FileReader reader;
    if (!reader.open(path)) return;
    recover_wav_text_from_reader(reader, ext, title, artist, album, genre, inspectAll, embeddedValues);
}

namespace detail {

inline bool probe_reader_core(const ByteStreamReader& r, const std::string& path, const std::string& ext,
                              TagInfo* out, std::string* why, bool allowOnlineHoleRepair) {
    qm_current_file() = path;      // 审计日志用（见 qm_current_file 的注释）
    TagInfo t;
    std::string my;
    bool ok = false;
    if (ext == ".flac") ok = parse_flac(r, t, my);
    else if (ext == ".wav" || ext == ".wave") ok = parse_wav(r, t, my);
    else if (ext == ".mp3") ok = parse_mp3(r, t, my);
    else ok = parse_ogg(r, t, my);
    if (!ok) {
        if (why) *why = my.empty() ? std::string("解析失败") : my;
        return false;
    }
    if (ext == ".wav" || ext == ".wave")
        recover_wav_text_from_reader(r, ext, t.title, t.artist, t.album, t.genre, t.wavHasCharset);
    // ---- 261026-02 #4 规则 3：文件名兜底（**只对残缺值生效**，四类容器通用）----
    // 为什么不再只限 WAV：发布后在**任何曲库**里都可能遇到"标签被写坏、文件名还是对的"，
    // 规则本身与容器无关（只看"这个字段是不是残缺值"），所以不按扩展名设限。
    // 总开关：RLPLAYER_TAG_GUESS=0/off/false/no ⟹ 整条规则（含跨块择优）关闭，行为回到 261025-02。
    if (guess_enabled()) {
        if (tag_is_corrupt(t.title)) {
            const std::string g = qm_guess_title_from_filename(path, t.artist, t.albumArtist);
            if (!g.empty()) {
                qm_log_guess(path, "title", "filename", g, t.title);
                t.title = g;
            }
        }
        // 艺术家：只比标题更保守 —— 只有**完全为空或纯占位**（不含混合占位）时才用文件名里的「艺人 - 」。
        if (tag_is_placeholder(t.artist)) {
            const std::string g = qm_guess_artist_from_filename(path);
            if (!g.empty()) {
                qm_log_guess(path, "artist", "filename", g, t.artist);
                t.artist = g;
            }
        }
        // 专辑：**不做文件名推导**（文件名里从来不写专辑名，推必错）。混合占位的专辑留给日志可见性：
        // 若同目录能确认专辑目录，交由 library.h 的 lib_fill_album_disc_from_dir（它只填空字段）。
    }
    // ---- 261027-01 阶段 2/3：仍然含「连续 '?'」的残值 ----
    // 触发面比上面窄得多：只认**连续 >= 2 个 ASCII '?'**（全角 '？' 一律不动，见 qm_has_q_run）。
    // 上面 R1/R1b/R3 已经处理过的值到这里时要么没有 '?'，要么是「文件名也推不出」的，
    // 所以这一段只做「外部源」与「文件名模式匹配」两件**新**事，且各有独立判据。
    // ⚠️ RLPLAYER_TAG_FILL=0 ⟹ 整段不执行（回归基线）。
    if (guess_enabled() && fill_enabled()) {
        // 阶段 2：外部源（QQ / 网易云 / iTunes / dizzylab）。没有安装发现者时**什么都不做**。
        auto try_online = [&](const char* field, std::string& val) {
            if (!qm_has_q_run(val)) return;
            if (!online_enabled()) return;
            OnlineFinder fn = online_finder();
            if (!fn) return;
            OnlineQuery q;
            q.file = path;
            q.artist = t.artist; q.albumArtist = t.albumArtist; q.album = t.album;
            q.title = (std::strcmp(field, "title") == 0) ? val : t.title;
            q.trackNo = t.trackNo;
            std::vector<OnlineCandidate> cands;
            if (!fn(online_finder_user_slot().load(), q, &cands) || cands.empty()) return;
            std::string best, bestSrc;
            double bestCov = -1.0;
            for (const OnlineCandidate& c : cands) {
                const std::string& cv = (std::strcmp(field, "title") == 0) ? c.title
                                     : (std::strcmp(field, "album") == 0 ? c.album : c.artist);
                if (cv.empty() || cv.find('?') != std::string::npos) continue;
                double cov = 0.0;
                bool ok = qm_hole_pattern_match(val, cv, 0.7, 12, &cov);
                // 整段丢失（纯占位 "??????"）时字面段为空、覆盖率无从谈起：
                // 这时只认「候选的艺术家与已知艺术家一致」这一条身份证据（不看长度、不看相似度）。
                if (!ok && tag_is_placeholder(val) && !c.artist.empty() && !t.artist.empty() &&
                    qm_lower_ascii(qm_trim(c.artist)) ==
                        qm_lower_ascii(qm_trim(t.artist))) {
                    ok = true; cov = 0.0;
                }
                if (!ok) continue;
                if (cov > bestCov) { bestCov = cov; best = cv; bestSrc = c.source; }
            }
            if (best.empty()) return;
            const std::string from = bestSrc.empty() ? std::string("online") : bestSrc;
            qm_log_guess(path, field, from.c_str(), best, val);
            val = best;
        };
        if (allowOnlineHoleRepair) {
            try_online("title", t.title);
            try_online("artist", t.artist);
            try_online("album", t.album);
        }
        // 阶段 3：文件名（**保守** —— 必须模式匹配通过，否则不猜）。
        // 为什么不能无条件用文件名："解析 - 雪琥珀.wav" 的文件名里只有 3 个字，
        // 拿它去替换 "??? -snow amber- (Remix)" 会丢掉 "-snow amber- (Remix)" 这段真信息。
        // 只有当文件名**就是这句话的同一形态**（字面段覆盖率 >= 0.7）时才采用。
        if (qm_has_q_run(t.title)) {
            const std::string g = qm_guess_title_from_filename(path, t.artist, t.albumArtist);
            double cov = 0.0;
            if (!g.empty() && qm_hole_pattern_match(t.title, g, 0.7, 12, &cov)) {
                qm_log_guess(path, "title", "filename-pattern", g, t.title);
                t.title = g;
            }
        }
    }
    // 第 4 条：留痕 —— 修前/修后逐条可回溯（跨块覆盖的细节在 TagMerger 里已经打过）。
    if (tag_is_corrupt(t.title))
        std::fprintf(stderr, "TAGGUESS file=%s field=title from=none value= old=%s why=unrepaired\n",
                     path.c_str(), t.title.c_str());
    if (tag_is_corrupt(t.album))
        std::fprintf(stderr, "TAGGUESS file=%s field=album from=none value= old=%s why=unrepaired\n",
                     path.c_str(), t.album.c_str());
    if (tag_is_corrupt(t.artist))
        std::fprintf(stderr, "TAGGUESS file=%s field=artist from=none value= old=%s why=unrepaired\n",
                     path.c_str(), t.artist.c_str());
    t.year = std::atoi(t.date.c_str());
    *out = std::move(t);
    return true;
}

} // namespace detail

// ---------------------------------------------------------------------------
// 对外入口：解析一个字节流或本地文件。
// ---------------------------------------------------------------------------
inline bool probe_reader(const detail::ByteStreamReader& r, const std::string& pathHint,
                         TagInfo* out, std::string* why = nullptr, bool allowOnlineHoleRepair = false) {
    if (!out) return false;
    *out = TagInfo();
    if (why) why->clear();
    const std::string ext = detail::lower_ext(pathHint);
    if (ext != ".flac" && ext != ".wav" && ext != ".wave" && ext != ".mp3" && ext != ".ogg") {
        if (why) *why = "扩展名不在原生通道覆盖范围";
        return false;
    }
    if (!r.ok() || r.size() <= 0) {
        if (why) *why = "流打不开/为空";
        return false;
    }
    return detail::probe_reader_core(r, pathHint, ext, out, why, allowOnlineHoleRepair);
}

// ---------------------------------------------------------------------------
// 对外入口：解析一个文件。
//   返回 true  ⟹ out 里的字段**就是** ffprobe 会给的那一份（可直接入库）。
//   返回 false ⟹ 调用方必须回退 ffprobe（why 给出人话原因，仅供测试/日志）。
// year 在这里已经按 ffprobe 路径的老规矩算好（atoi(date)），bits 未做 16 兜底（由调用方与旧路径同样处理）。
// ---------------------------------------------------------------------------
inline bool probe_file(const std::string& path, TagInfo* out, std::string* why) {
    if (!out) return false;
    *out = TagInfo();
    if (why) why->clear();
    stats().attempted.fetch_add(1, std::memory_order_relaxed);
    const std::string ext = detail::lower_ext(path);
    if (ext != ".flac" && ext != ".wav" && ext != ".wave" && ext != ".mp3" && ext != ".ogg") {
        if (why) *why = "扩展名不在原生通道覆盖范围";
        stats().fellBack.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    detail::FileReader r;
    if (!r.open(path)) {
        if (why) *why = "文件打不开/为空";
        stats().fellBack.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (!detail::probe_reader_core(r, path, ext, out, why, true)) {
        stats().fellBack.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    stats().parsed.fetch_add(1, std::memory_order_relaxed);
    return true;
}

} // namespace rta::meta::native
