// provider.h — 元数据 provider:五源(dizzylab / QQ / 网易 / iTunes / lrclib)
//
// 对应 docs/元数据补全调研与规划.md §3 的 ② providers(P1 首项)。
// 端点与字段名来自 2026-10-21 的 node 真实探活(build/synchk/probe_providers.js,
// 每端点 ≤2 次请求、间隔 ≥700ms、UA 如实),字段名以探活输出为准:
//   * QQ 搜索  POST u.y.qq.com/cgi-bin/musicu.fcg  DoSearchForQQMusicDesktop — ✅
//       req_1.data.body.song.list[]:title / singer[].name / album.name / album.mid /
//       mid(歌曲级,如 0039MnYb0qxYhV) / file.media_mid(另一个 ID,勿混) /
//       interval(秒) / time_public("2003-07-31",歌曲级;专辑级也可能有)
//   * QQ 歌词  POST musicu.fcg GetPlayLyricInfo — ✅ 已验证(2026-10-21 晚,
//       build/synchk/probe_qq_lyric.js,真实请求 ×1):
//       param {"songMID":<歌曲级 mid>} 匿名可取到完整歌词 —— data.lyric 为 base64 的
//       LRC(实测「晴天」3400 字符 base64 → 1388 字符 UTF-8 LRC,[ti:晴天]
//       [ar:周杰伦]…),data.trans 为 base64 翻译。⚠️ 关键:必须用歌曲级 mid,
//       file.media_mid 是另一个 ID、取词为空(早间探活假阴性的根因,见 parse_qq_search)。
//   * 网易搜索 POST music.163.com/api/search/get — ✅
//       result.songs[]:name / artists[].name / album.{id,name,picUrl} / id / duration(毫秒)。
//       注意:探活样本里 album 可以没有 picUrl 字段(coverUrl 留空,不猜 URL)。
//   * 网易歌词 GET music.163.com/api/song/lyric?id=&lv=-1&kv=-1&tv=-1 — ✅
//       lrc.lyric(LRC 文本)/ tlyric.lyric(翻译,可为空)
//   * iTunes   GET itunes.apple.com/search — ✅
//       results[]:trackName / artistName(单串,已合并) / collectionName / primaryGenreName /
//       releaseDate(ISO) / trackId / collectionId / trackTimeMillis / artworkUrl100;
//       封面把 "100x100bb" 换 "1200x1200bb"(2026-10-21 smoke:1200 是可用上限)。
//   * lrclib   GET /api/get、/api/search — ✅(21 日早间调研时全天 503,21 日晚间探活 200;
//       503 重试+search 回退逻辑按调研文档 §5.1 保留)
//
// 设计要点(风格对齐 src/meta/llm.h):
//   * 头文件库全部 inline;namespace rta::meta;不用异常;无第三方依赖
//   * JSON 解析只用 net/json.h;JSON 写出用 ostringstream + 自带 pv_jesc(同 store.h meta_jesc 风格)
//   * HTTP 只用 net/http_client.h。双重编码坑:http_get/post 会把 URL path(含查询串)再过一遍
//     percent_encode_path(只编 <=0x20 / >=0x7F 与 " < > # \ ^ |;已编码的 % 不再编),
//     所以查询值先经 percent_enc_utf8 全量编码、再拼查询串 —— 不会二次编码(有专测)
//   * POST body 不经 percent_encode_path(http_client 只处理 path),网易表单体的编码由
//     percent_enc_utf8 自己完成
//   * 网络函数单次调用;唯一例外是 lrclib 对 503 重试 1 次(调研文档明文要求);
//     限频/熔断/代理归上层(调研文档 §3「网络纪律」)
//   * 搜索约定:err 为空 = 成功(0 条命中也是合法空结果);err 非空 = 失败
//   * 构造与解析全为纯函数,tests/test_metaproviders.cpp 离线喂写死报文(铁律 3);
//     网络函数本身不做联网测试
//
// P1.5 注册表化(2026-10-22):ProviderDesc + provider_registry() 在文件尾。
// enrich/设置页遍历注册表驱动;新增数据源 = 注册一个描述符 + 实现函数,零接线。
// 现有 search_qq/search_netease/search_itunes/lyric_* 函数原样保留(注册表指向它们/
// 薄包装 lyric_*_entry),对外兼容。
//
// dizzylab(2026-10-22,同人曲目第一优先源):站点是服务端渲染,纯 GET + HTML 提取;
// 详细实测依据、搜索策略与降级边界见「dizzylab」大节的头注(文件中部)。它排注册表第一位,
// 但 canLyric=false(无歌词接口,如实标注),采纳门槛一行未改。
#pragma once
// （原 WIN32_LEAN_AND_MEAN / NOMINMAX 前导已删：http_client.h -> platform/http.h 会在
//   windows.h 之前自己定义，行为不变。）
#include "net/http_client.h"
#include "net/json.h"
#include "meta/match.h"          // Candidate 的唯一定义(评分与 provider 共用,2026-10-21 统一)
#include "meta/parse.h"          // parse_track_metadata / parse_strip_artist_note
#include "meta/year.h"           // E-14：年份清洗统一由此头提供
#include "version.h"
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace rta::meta {

// ---------------------------------------------------------------------------
// 数据结构
// ---------------------------------------------------------------------------

// Candidate 由 meta/match.h 统一定义(2026-10-21 统一:原 provider 侧重复定义删除,
// 字段并回 match.h 的唯一形态 —— enrich.h 同时用评分与溯源字段,两处定义会同名冲突)。

struct SrcErr { std::string msg; };     // 失败经出参带回,不抛异常(供上层错误词汇复用)

struct LyricResult {
    bool ok = false;
    std::string lrc, translation, source, err;
};

// 歌词统一入口的请求(P1.5 注册表化):元数据四件套 + 源内句柄。
// cands = enrich 侧按匹配分从高到低排好的候选 —— 有句柄的源(qq/netease)直接取用,
// 免去重复搜索;句柄挑选用 pv_lyric_song_id(纯函数,离线可测)。
struct LyricRequest {
    std::string title, artist, album;
    int durationSec = 0;
    std::vector<Candidate> cands;    // 源内句柄(有则用,免重复搜索)
};

// 数据源描述符(P1.5):新增数据源 = 往 provider_registry() 注册一项 + 实现函数,零接线。
//   id       设置键后缀与溯源名("qq"/"netease"/"itunes"/"lrclib";lrclib 仅歌词)
//   name     设置页显示名("QQ音乐"/"网易云"/"iTunes"/"lrclib 歌词")
//   canSearch 参与标签/封面搜索(true 才会被搜索链调用,search 才非空)
//   canLyric  参与歌词链(true 才会被歌词链调用,lyric 才非空)
//   search   std::vector<Candidate> (*)(const std::string& query, std::string& err)
//   lyric    LyricResult (*)(const LyricRequest&, std::string& err) —— 统一歌词入口
// 搜索扩展查询请求（E-17: 允许可选传入 album / circle / dirName 上下文）
struct ProviderQuery {
    std::string query;      // 基础查询串，默认 artist + " " + title
    std::string title;
    std::string artist;
    std::string album;
    std::string circle;
    std::string dirName;    // 父目录名（如「专辑名 @ 社团」）
    std::vector<std::string> altQueries; // 补充查询变体（简繁转换 / 去版本词等）
};

// ---------------------------------------------------------------------------
// 能力矩阵(2026-10-27,用户 261026-05/06、261025-02)：「谁能干什么」由数据源
// **真实支持的接口**声明,不再由「某人当初实现了哪个函数」硬编码。
//
// 用户原话：「我们的所有接入的数据源，应该是通用于封面、头像、歌词、艺术家等等所有
// 内容收集，不存在某个源只提供一种信息的情况。」⟹ 这里把 5 类内容 + 搜索做成能力位,
// 每一类候选列表(封面/头像/歌词/简介)都由本矩阵**派生**(artwork.h 的 art_*_sources),
// 以后新增一个源只改 provider_registry() 一处。
//
// 每一项的填写依据(真实接口 + 实测,证据见各行注释与 docs/261027-01-全信源调度.md):
//   * Cover       专辑封面 URL(可直接 GET)
//   * ArtistImage 艺人/社团头像(不是专辑封面顶替 —— 用户 2026-10-25 钦定「取不到就留空」)
//   * Lyrics      歌词文本
//   * ArtistBio   艺人简介正文
//   * ArtistLink  艺人外链(可点开的艺人页)
//   * TrackMeta   曲目元数据(标题/艺人/专辑/时长/流派/年份 —— 搜索链产出)
//   * Search      参与 enrich 的曲目搜索链(search 指针非空)
// ---------------------------------------------------------------------------
enum class ArtCap : unsigned {
    None        = 0u,
    Cover       = 1u << 0,
    ArtistImage = 1u << 1,
    Lyrics      = 1u << 2,
    ArtistBio   = 1u << 3,
    ArtistLink  = 1u << 4,
    TrackMeta   = 1u << 5,
    Search      = 1u << 6,
};

// ArtCap 的枚举值**本身就是位**(1u<<0 … 1u<<6)，这里只做类型转换。
// ⚠️ 千万别写成 1u << (unsigned)c —— 那会把 ArtistImage(0x02) 再左移成 0x04，
//    整张矩阵会静默错位(2026-10-27 自查踩到过:值看着像模像样，能力却全串了)。
inline constexpr unsigned pv_cap_bit(ArtCap c) { return (unsigned)c; }

// 可变参版本: pv_caps(ArtCap::Cover, ArtCap::Search) —— 常量表达式,注册表里直接可读。
template <class... Cs>
inline constexpr unsigned pv_caps(Cs... cs) {
    unsigned m = 0u;
    ((m |= (unsigned)cs), ...);
    return m;
}

inline constexpr bool pv_has_cap(unsigned m, ArtCap c) { return (m & pv_cap_bit(c)) != 0u; }

// 数据源描述符(P1.5 / E-17 / 能力矩阵 2026-10-27): 新增数据源 = 往
// provider_registry() 注册一项 + 实现函数,零接线。
//   id          设置键后缀与溯源名("qq"/"netease"/"itunes"/"lrclib"/"dizzylab")
//   name        设置页显示名("QQ音乐"/"网易云"/"iTunes"/"lrclib 歌词"/"dizzylab")
//   caps        能力矩阵 —— **唯一事实源**(见上面的 ArtCap)
//   search      传统单字符串签名 std::vector<Candidate> (*)(const std::string& query, std::string& err)
//   lyric       LyricResult (*)(const LyricRequest&, std::string& err) —— 统一歌词入口
//   searchQuery 支持扩展上下文的可选签名（E-17，若非空优先调用，其它源保持 nullptr）
//   canSearch / canLyric  由 caps **派生**的只读视图,保留是因为 enrich.h 与 rtaweb.cpp
//                         已经有 6 处读它们;构造时一致,不存在第二份事实源
//                         (tests/test_metaproviders.cpp 有「caps ⇔ 指针 ⇔ 派生位」一致性断言)。
struct ProviderDesc {
    const char* id;
    const char* name;
    unsigned    caps;
    std::vector<Candidate> (*search)(const std::string&, std::string&);
    LyricResult (*lyric)(const LyricRequest&, std::string& err);
    std::vector<Candidate> (*searchQuery)(const ProviderQuery&, std::string&);
    bool canSearch;
    bool canLyric;

    constexpr ProviderDesc(const char* i, const char* n, unsigned c,
                           std::vector<Candidate> (*s)(const std::string&, std::string&),
                           LyricResult (*l)(const LyricRequest&, std::string&),
                           std::vector<Candidate> (*sq)(const ProviderQuery&, std::string&) = nullptr)
        : id(i), name(n), caps(c), search(s), lyric(l), searchQuery(sq),
          canSearch(pv_has_cap(c, ArtCap::Search) && s != nullptr),
          canLyric(pv_has_cap(c, ArtCap::Lyrics) && l != nullptr) {}
};

// ---------------------------------------------------------------------------
// 小工具(pv_ = provider detail)
// ---------------------------------------------------------------------------

// 如实 UA(lrclib 要求标识客户端;网络纪律「UA 如实」)
inline const char* pv_user_agent() { return "RLPlayer/" RLPLAYER_VERSION " (metadata; https://rlplayer.rainlain.com)"; }

// JSON 字符串转义:\ " \n \r \t 与 <0x20 → \u00xx;>=0x80 字节(中文)原样透传。
// 与 store.h meta_jesc 同风格;本文件独立实现,不拉 store.h(避免带入文件系统依赖)。
inline std::string pv_jesc(const std::string& s) {
    std::string o; o.reserve(s.size() + 8);
    char b[8];
    for (unsigned char c : s) {
        switch (c) {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n";  break;
            case '\r': o += "\\r";  break;
            case '\t': o += "\\t";  break;
            default:
                if (c < 0x20) { std::snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
                else o += (char)c;
        }
    }
    return o;
}

// RFC 3986 百分号编码(UTF-8 字节串):只保留 unreserved(A-Za-z0-9-_.~),
// 其余一律 %XX 大写。用于网易 POST 表单体的值与各家 GET 查询串的值。
// 输出只含 unreserved + '%',而 http_client 的 percent_encode_path 不会再编 '%',
// 因此「先 self-encode 再拼 URL」不会双重编码(见 tests:双重编码守卫)。
inline std::string percent_enc_utf8(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o; o.reserve(s.size() * 3);
    for (unsigned char c : s) {
        const bool unres = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                           (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
        if (unres) { o += (char)c; continue; }
        o += '%'; o += hex[c >> 4]; o += hex[c & 0x0F];
    }
    return o;
}

// E-14：pv_year4 统一定义并实现在 meta/year.h（由上文 include 引入）

// base64 解码(256 项查表,启动时构建一次):
//   * '='(表值 -2)结束数据段 —— 标准 padding;
//   * 其余表值 -1 的字节(空白/非法字符)宽松跳过 —— 真实载荷常带换行;
//   * 输出原始字节(QQ 歌词的 base64 解出来就是 UTF-8 的 LRC 文本)。
inline std::string pv_b64_decode(const std::string& in) {
    struct Tab {
        signed char v[256];
        Tab() {
            for (int i = 0; i < 256; ++i) v[i] = -1;
            static const char* a =
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            for (int i = 0; a[i]; ++i) v[(unsigned char)a[i]] = (signed char)i;
            v[(unsigned char)'='] = -2;   // padding
        }
    };
    static const Tab T;
    std::string out;
    unsigned buf = 0;
    int bits = 0;
    for (unsigned char c : in) {
        const signed char t = T.v[c];
        if (t == -2) break;             // '=' → 数据段结束
        if (t < 0) continue;            // 非法字符/空白:宽松跳过
        buf = (buf << 6) | (unsigned)t;
        bits += 6;
        if (bits >= 8) { bits -= 8; out += (char)((buf >> bits) & 0xFF); }
    }
    return out;
}

// singer[] / artists[](各项含 "name")→ " / " 连接(任务 spec:多人 join 约定)
inline std::string pv_join_names(const rta::net::Json& arr) {
    std::string out;
    for (size_t i = 0; i < arr.size(); ++i) {
        const std::string n = arr.at(i)["name"].s();
        if (n.empty()) continue;
        if (!out.empty()) out += " / ";
        out += n;
    }
    return out;
}

// artworkUrl100 → 1200x1200bb(2026-10-21 smoke:#7 1200x1200bb 可用、100000x100000bb 已 400)。
// 找不到 "100x100bb" 标记时原样返回(不猜其它尺寸)。
inline std::string pv_artwork_1200(const std::string& url) {
    static const std::string from = "100x100bb";
    const size_t p = url.find(from);
    if (p == std::string::npos) return url;
    std::string o = url;
    o.replace(p, from.size(), "1200x1200bb");
    return o;
}

// GET + 503 单次重试(lrclib 当日过载场景,调研文档 §5.1:sleep 1500ms 后重试 1 次)。
// 其它状态码不重试,原样返回交调用方判断。
inline rta::net::HttpResponse pv_http_get_retry503(const std::string& url,
                                                   const std::vector<std::string>& headers) {
    rta::net::HttpResponse resp = rta::net::http_get(url, headers, 15000);
    if (resp.status == 503) {
        if (!rta::net::http_budget_sleep(std::chrono::milliseconds(1500))) {
            resp = {}; resp.error = "HTTP_BUDGET_EXCEEDED"; return resp;
        }
        resp = rta::net::http_get(url, headers, 15000);
    }
    return resp;
}

inline std::string pv_cover_host_url(const std::string& url) {
    const char* value = std::getenv("RLPLAYER_COVER_HOST");
    if (!value || !*value) return url;
    std::string host = value;
    while (!host.empty() && host.back() == '/') host.pop_back();
    const size_t scheme = url.find("://");
    const size_t path = scheme == std::string::npos ? std::string::npos : url.find('/', scheme + 3);
    return host + (path == std::string::npos ? std::string() : url.substr(path));
}

// ---------------------------------------------------------------------------
// QQ 搜索
// ---------------------------------------------------------------------------

// 搜索信封(实测:不要顶层 comm;键名 req_1 是惯例,与 module 无关)。
// 探活 ✅ 2026-10-21:HTTP 200,「周杰伦 晴天」精确命中《叶惠美》。
inline std::string qq_build_search_body(const std::string& query) {
    std::ostringstream o;
    o << "{\"req_1\":{\"method\":\"DoSearchForQQMusicDesktop\","
         "\"module\":\"music.search.SearchCgiService\","
         "\"param\":{\"search_type\":0,\"query\":\"" << pv_jesc(query) <<
         "\",\"page_num\":1,\"num_per_page\":8}}}";
    return o.str();
}

// 纯函数:解析 musicu.fcg 搜索回包。字段映射(探活实测键名):
//   title; singer[].name(" / " join);album.name / album.mid(→ albumId);
//   mid(歌曲级,→ songId,歌词接口用这个;缺失退 file.media_mid);
//   interval(秒 → durationMs);time_public(歌曲级优先,空则 album.time_public;取 4 位年份);
//   封面 = "https://y.gtimg.cn/music/photo_new/T002R800x800M000" + album.mid + ".jpg"(直接拼,不请求)。
// genre 字段响应里虽存在,但其取值形状未探活确认,不盲映射 → 留空。
// 上限 8 条;list 存在但为空 = 合法空结果(err 为空)。
inline std::vector<Candidate> parse_qq_search(const std::string& text, std::string& err) {
    err.clear();
    const rta::net::Json j = rta::net::json_parse(text);
    if (j.type != rta::net::Json::Obj) { err = "qq search: 响应不是合法 JSON"; return {}; }
    const rta::net::Json& list = j["req_1"]["data"]["body"]["song"]["list"];
    if (list.type != rta::net::Json::Arr) { err = "qq search: 响应缺少 req_1.data.body.song.list"; return {}; }
    std::vector<Candidate> out;
    for (size_t i = 0; i < list.size() && out.size() < 8; ++i) {
        const rta::net::Json& c = list.at(i);
        Candidate d;
        d.source  = "qq";
        d.title   = c["title"].s();
        d.artist  = pv_join_names(c["singer"]);
        d.album   = c["album"]["name"].s();
        d.albumId = c["album"]["mid"].s();
        d.songId  = c["mid"].s();
        if (d.songId.empty()) d.songId = c["file"]["media_mid"].s();
        d.year    = pv_year4(c["time_public"].s());
        if (d.year.empty()) d.year = pv_year4(c["album"]["time_public"].s());
        const double interval = c["interval"].n();
        d.durationMs = interval > 0.0 ? (int)(interval * 1000.0) : 0;
        if (!d.albumId.empty())
            d.coverUrl = "https://y.gtimg.cn/music/photo_new/T002R800x800M000" + d.albumId + ".jpg";
        out.push_back(std::move(d));
    }
    return out;
}

inline std::vector<Candidate> parse_qq_smartbox_songs(const std::string& text) {
    std::vector<Candidate> out;
    const rta::net::Json j = rta::net::json_parse(text);
    if (j.type != rta::net::Json::Obj) return out;
    const rta::net::Json& list = j["data"]["song"]["itemlist"];
    if (list.type != rta::net::Json::Arr) return out;
    for (size_t i = 0; i < list.size() && out.size() < 8; ++i) {
        const rta::net::Json& c = list.at(i);
        Candidate d;
        d.source = "qq";
        d.title = c["name"].s();
        d.artist = c["singer"].s();
        d.songId = c["mid"].s();
        if (!d.title.empty() && !d.songId.empty()) out.push_back(std::move(d));
    }
    return out;
}

// 批查 QQ 单曲详情补全 album.mid / coverUrl / durationMs（smartbox 回退条目没有专辑与时长字段）。
inline void pv_hydrate_qq_songs(std::vector<Candidate>& out) {
    if (out.empty() || rta::net::http_budget_expired()) return;
    std::string mids;
    for (const Candidate& c : out) {
        if (c.songId.empty()) continue;
        if (!c.coverUrl.empty() && c.durationMs > 0) continue;
        if (!mids.empty()) mids += ",";
        mids += c.songId;
    }
    if (mids.empty()) return;
    const std::string url = pv_cover_host_url("https://c.y.qq.com/v8/fcg-bin/fcg_play_single_song.fcg") +
        "?songmid=" + percent_enc_utf8(mids) + "&tpl=yqq_song_detail&format=json";
    const rta::net::HttpResponse dr = rta::net::http_get(
        url, { "Referer: https://y.qq.com/", "User-Agent: Mozilla/5.0" }, 4000);
    if (dr.status < 200 || dr.status >= 300) return;
    const rta::net::Json dj = rta::net::json_parse(std::string(dr.body.begin(), dr.body.end()));
    const rta::net::Json& data = dj["data"];
    if (data.type != rta::net::Json::Arr) return;
    for (size_t i = 0; i < data.size(); ++i) {
        const rta::net::Json& s = data.at(i);
        const std::string mid = s["mid"].s();
        if (mid.empty()) continue;
        const std::string t = !s["title"].s().empty() ? s["title"].s() : s["name"].s();
        const std::string ar = pv_join_names(s["singer"]);
        const std::string al = s["album"]["name"].s();
        const std::string alMid = s["album"]["mid"].s();
        const double interval = s["interval"].n();
        const int durMs = interval > 0.0 ? (int)(interval * 1000.0) : 0;
        const std::string yr = pv_year4(!s["time_public"].s().empty() ? s["time_public"].s() : s["album"]["time_public"].s());
        for (Candidate& c : out) {
            if (c.songId != mid) continue;
            if (!t.empty()) c.title = t;
            if (!ar.empty()) c.artist = ar;
            if (c.album.empty() && !al.empty()) c.album = al;
            if (c.albumId.empty() && !alMid.empty()) c.albumId = alMid;
            if (c.coverUrl.empty() && !alMid.empty())
                c.coverUrl = "https://y.gtimg.cn/music/photo_new/T002R800x800M000" + alMid + ".jpg";
            if (c.durationMs <= 0 && durMs > 0) c.durationMs = durMs;
            if (c.year.empty() && !yr.empty()) c.year = yr;
        }
    }
}

// POST https://u.y.qq.com/cgi-bin/musicu.fcg(头 Referer: https://y.qq.com/;body 已是 JSON,
// 中文原样 UTF-8,与探活一致)。主查询空或被拒时回落 smartbox_new.fcg 并批量补全专辑与时长。err 为空 = 成功。
inline std::vector<Candidate> search_qq(const std::string& query, std::string& err) {
    err.clear();
    std::vector<Candidate> out;
    const rta::net::HttpResponse resp = rta::net::http_post(
        pv_cover_host_url("https://u.y.qq.com/cgi-bin/musicu.fcg"), qq_build_search_body(query),
        { "Referer: https://y.qq.com/", "User-Agent: Mozilla/5.0" },
        "application/json", 15000);
    if (resp.status == 0) {
        err = "qq search: 网络请求失败: " + resp.error;
    } else if (resp.status < 200 || resp.status >= 300) {
        err = "qq search: HTTP " + std::to_string(resp.status);
    } else {
        const std::string text(resp.body.begin(), resp.body.end());
        out = parse_qq_search(text, err);
    }
    if (out.empty() && !rta::net::http_budget_expired()) {
        const std::string sbUrl = pv_cover_host_url("https://c.y.qq.com/splcloud/fcgi-bin/smartbox_new.fcg") +
            "?is_xml=0&format=json&key=" + percent_enc_utf8(query);
        const rta::net::HttpResponse sb = rta::net::http_get(
            sbUrl, { "Referer: https://y.qq.com/", "User-Agent: Mozilla/5.0" }, 4000);
        if (sb.status >= 200 && sb.status < 300) {
            auto sbOut = parse_qq_smartbox_songs(std::string(sb.body.begin(), sb.body.end()));
            if (!sbOut.empty()) {
                pv_hydrate_qq_songs(sbOut);
                out = std::move(sbOut);
                err.clear();
            }
        }
    }
    return out;
}

inline std::string pv_upgrade_qq_pic(std::string url, const char* targetSize = "R500x500") {
    if (url.rfind("http://", 0) == 0) url = "https://" + url.substr(7);
    for (const char* sz : { "R150x150", "R180x180", "R300x300" }) {
        const size_t p = url.find(sz);
        if (p != std::string::npos) {
            url.replace(p, std::strlen(sz), targetSize);
            break;
        }
    }
    return url;
}

// Parse QQ album/song results from smartbox_new.fcg, client_search_cp, or DoSearchForQQMusicDesktop album/song responses.
inline std::vector<Candidate> parse_qq_fallback_albums(const std::string& text, std::string& err) {
    err.clear();
    const rta::net::Json j = rta::net::json_parse(text);
    if (j.type != rta::net::Json::Obj) { err = "qq fallback: invalid json"; return {}; }
    std::vector<Candidate> out;

    const rta::net::Json& sbAlbums = j["data"]["album"]["itemlist"];
    if (sbAlbums.type == rta::net::Json::Arr) {
        for (size_t i = 0; i < sbAlbums.size() && out.size() < 12; ++i) {
            const auto& c = sbAlbums.at(i);
            Candidate d;
            d.source = "qq";
            d.album = c["name"].s();
            d.title = d.album;
            d.artist = c["singer"].s();
            d.albumId = c["mid"].s();
            d.coverUrl = pv_upgrade_qq_pic(c["pic"].s(), "R500x500");
            if (d.coverUrl.empty() && !d.albumId.empty())
                d.coverUrl = "https://y.gtimg.cn/music/photo_new/T002R500x500M000" + d.albumId + ".jpg";
            if (!d.album.empty() && !d.coverUrl.empty()) out.push_back(std::move(d));
        }
    }
    const rta::net::Json& deskAlbums = j["req_1"]["data"]["body"]["album"]["list"];
    if (deskAlbums.type == rta::net::Json::Arr) {
        for (size_t i = 0; i < deskAlbums.size() && out.size() < 20; ++i) {
            const auto& c = deskAlbums.at(i);
            Candidate d;
            d.source = "qq";
            d.album = !c["albumName"].s().empty() ? c["albumName"].s() : c["album_name"].s();
            if (d.album.empty()) d.album = c["name"].s();
            d.title = d.album;
            d.albumId = !c["albumMID"].s().empty() ? c["albumMID"].s() : c["album_mid"].s();
            if (d.albumId.empty()) d.albumId = c["mid"].s();
            d.artist = !c["singerName"].s().empty() ? c["singerName"].s() : c["singer_name"].s();
            if (d.artist.empty()) d.artist = pv_join_names(c["singer_list"]);
            if (d.artist.empty()) d.artist = pv_join_names(c["singer"]);
            d.year = pv_year4(!c["publicTime"].s().empty() ? c["publicTime"].s() : c["pub_time"].s());
            d.coverUrl = pv_upgrade_qq_pic(c["albumPic"].s(), "R500x500");
            if (d.coverUrl.empty() && !d.albumId.empty())
                d.coverUrl = "https://y.gtimg.cn/music/photo_new/T002R500x500M000" + d.albumId + ".jpg";
            if (!d.album.empty() && !d.coverUrl.empty()) out.push_back(std::move(d));
        }
    }
    const rta::net::Json& cpSongs = j["data"]["song"]["list"];
    if (cpSongs.type == rta::net::Json::Arr) {
        for (size_t i = 0; i < cpSongs.size() && out.size() < 20; ++i) {
            const auto& c = cpSongs.at(i);
            Candidate d;
            d.source = "qq";
            d.title = c["songname"].s();
            if (d.title.empty()) d.title = c["name"].s();
            d.artist = pv_join_names(c["singer"]);
            d.album = c["albumname"].s();
            d.albumId = c["albummid"].s();
            d.songId = c["songmid"].s();
            const double interval = c["interval"].n();
            d.durationMs = interval > 0.0 ? (int)(interval * 1000.0) : 0;
            if (!d.albumId.empty())
                d.coverUrl = "https://y.gtimg.cn/music/photo_new/T002R500x500M000" + d.albumId + ".jpg";
            if (!d.album.empty() && !d.coverUrl.empty()) out.push_back(std::move(d));
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// 网易云搜索
// ---------------------------------------------------------------------------

// 表单体(UTF-8 百分号编码自己做;body 不经 http_client 的 path 编码,无双重编码问题)。
inline std::string netease_build_search_body(const std::string& query) {
    return "s=" + percent_enc_utf8(query) + "&type=1&limit=8&offset=0";
}

// 纯函数:解析 /api/search/get 回包。字段映射(探活实测键名):
//   name(→ title);artists[].name(" / " join);album.name / album.id(→ albumId);
//   id(→ songId,数值转十进制串);duration(毫秒);album.picUrl(→ coverUrl,
//   可能整字段缺失,探活实证 —— 缺失即留空,不猜 URL)。genre/year 该接口没有 → 留空。
inline std::vector<Candidate> parse_netease_search(const std::string& text, std::string& err) {
    err.clear();
    const rta::net::Json j = rta::net::json_parse(text);
    if (j.type != rta::net::Json::Obj) { err = "netease search: 响应不是合法 JSON"; return {}; }
    const rta::net::Json& list = j["result"]["songs"];
    if (list.type != rta::net::Json::Arr) { err = "netease search: 响应缺少 result.songs"; return {}; }
    std::vector<Candidate> out;
    for (size_t i = 0; i < list.size() && out.size() < 8; ++i) {
        const rta::net::Json& c = list.at(i);
        Candidate d;
        d.source     = "netease";
        d.title      = c["name"].s();
        d.artist     = pv_join_names(c["artists"]);
        d.album      = c["album"]["name"].s();
        d.songId     = c["id"].s();
        d.albumId    = c["album"]["id"].s();
        d.coverUrl   = c["album"]["picUrl"].s();
        d.durationMs = (int)c["duration"].n();
        out.push_back(std::move(d));
    }
    return out;
}

// 网易 /api/search/get 现常把 album.picUrl 留空；按 songId 批量请求 /api/song/detail/?ids=[...]
// 在一次往返内补齐 album.picUrl / albumId / duration / year（失败静默保底，不丢既有候选）。
inline void pv_hydrate_netease_covers(std::vector<Candidate>& out) {
    if (out.empty() || rta::net::http_budget_expired()) return;
    std::vector<std::string> ids;
    for (const Candidate& c : out) {
        if (!c.coverUrl.empty() || c.songId.empty()) continue;
        if (c.songId.find_first_not_of("0123456789") != std::string::npos) continue;
        if (std::find(ids.begin(), ids.end(), c.songId) == ids.end()) ids.push_back(c.songId);
    }
    if (ids.empty()) return;
    std::string idList = "[";
    for (size_t i = 0; i < ids.size(); ++i) {
        if (i) idList += ",";
        idList += ids[i];
    }
    idList += "]";
    const std::string url = pv_cover_host_url("https://music.163.com/api/song/detail/") +
                            "?ids=" + percent_enc_utf8(idList);
    const rta::net::HttpResponse dr = rta::net::http_get(
        url, { "User-Agent: Mozilla/5.0", "Referer: https://music.163.com/" }, 4000);
    if (dr.status < 200 || dr.status >= 300) return;
    const rta::net::Json dj = rta::net::json_parse(std::string(dr.body.begin(), dr.body.end()));
    const rta::net::Json& songs = dj["songs"];
    if (songs.type != rta::net::Json::Arr) return;
    for (size_t i = 0; i < songs.size(); ++i) {
        const rta::net::Json& s = songs.at(i);
        const std::string sid = s["id"].s();
        if (sid.empty()) continue;
        std::string pic = s["album"]["picUrl"].s();
        if (pic.rfind("http://", 0) == 0 && pic.find(".music.126.net/") != std::string::npos) {
            pic = "https://" + pic.substr(7);
        }
        const std::string albId = s["album"]["id"].s();
        const int dur = (int)s["duration"].n();
        const long long pubMs = (long long)s["album"]["publishTime"].n();
        for (Candidate& c : out) {
            if (c.songId != sid) continue;
            if (c.coverUrl.empty() && !pic.empty()) c.coverUrl = pic;
            if (c.albumId.empty() && !albId.empty()) c.albumId = albId;
            if (c.durationMs <= 0 && dur > 0) c.durationMs = dur;
            if (c.year.empty() && pubMs > 0) {
                const std::time_t tt = (std::time_t)(pubMs / 1000LL);
                std::tm tm{};
#ifdef _WIN32
                gmtime_s(&tm, &tt);
#else
                gmtime_r(&tt, &tm);
#endif
                if (tm.tm_year + 1900 >= 1900 && tm.tm_year + 1900 <= 2100)
                    c.year = std::to_string(tm.tm_year + 1900);
            }
        }
    }
}

// POST https://music.163.com/api/search/get,UA "Mozilla/5.0"(接口要求),
// Content-Type application/x-www-form-urlencoded。err 为空 = 成功。
inline std::vector<Candidate> search_netease(const std::string& query, std::string& err) {
    err.clear();
    const rta::net::HttpResponse resp = rta::net::http_post(
        pv_cover_host_url("https://music.163.com/api/search/get"), netease_build_search_body(query),
        { "User-Agent: Mozilla/5.0" },
        "application/x-www-form-urlencoded", 15000);
    if (resp.status == 0) { err = "netease search: 网络请求失败: " + resp.error; return {}; }
    if (resp.status < 200 || resp.status >= 300) { err = "netease search: HTTP " + std::to_string(resp.status); return {}; }
    const std::string text(resp.body.begin(), resp.body.end());
    std::vector<Candidate> out = parse_netease_search(text, err);
    if (err.empty() && !out.empty()) pv_hydrate_netease_covers(out);
    return out;
}

// ---------------------------------------------------------------------------
// iTunes 搜索
// ---------------------------------------------------------------------------

// GET 查询 URL:term 全量百分号编码后拼串 —— 输出只含 unreserved + '%',
// http_client 的 percent_encode_path 不会再编(双重编码守卫见测试)。
inline std::string itunes_build_search_url(const std::string& query) {
    return "https://itunes.apple.com/search?term=" + percent_enc_utf8(query) +
           "&media=music&entity=song&country=TW&limit=8";
}

// 纯函数:解析 /search 回包。字段映射(探活实测键名):
//   trackName / artistName(单串,iTunes 已合并多人)/ collectionName /
//   primaryGenreName(→ genre)/ releaseDate(ISO,取 4 位年份)/
//   trackId(→ songId)/ collectionId(→ albumId)/ trackTimeMillis(→ durationMs)/
//   artworkUrl100(→ coverUrl,"100x100bb"→"1200x1200bb")。
inline std::vector<Candidate> parse_itunes_search(const std::string& text, std::string& err) {
    err.clear();
    const rta::net::Json j = rta::net::json_parse(text);
    if (j.type != rta::net::Json::Obj) { err = "itunes search: 响应不是合法 JSON"; return {}; }
    const rta::net::Json& list = j["results"];
    if (list.type != rta::net::Json::Arr) { err = "itunes search: 响应缺少 results"; return {}; }
    std::vector<Candidate> out;
    for (size_t i = 0; i < list.size() && out.size() < 8; ++i) {
        const rta::net::Json& c = list.at(i);
        Candidate d;
        d.source     = "itunes";
        d.title      = c["trackName"].s();
        d.artist     = c["artistName"].s();
        d.album      = c["collectionName"].s();
        d.genre      = c["primaryGenreName"].s();
        d.year       = pv_year4(c["releaseDate"].s());
        d.songId     = c["trackId"].s();
        d.albumId    = c["collectionId"].s();
        d.durationMs = (int)c["trackTimeMillis"].n();
        d.coverUrl   = pv_artwork_1200(c["artworkUrl100"].s());
        out.push_back(std::move(d));
    }
    return out;
}

inline bool pv_has_kana(const std::string& s) {
    for (size_t i = 0; i + 2 < s.size(); ++i) {
        const unsigned char b0 = (unsigned char)s[i], b1 = (unsigned char)s[i + 1];
        if (b0 == 0xE3 && (b1 >= 0x81 && b1 <= 0x83)) return true;
    }
    return false;
}

// GET https://itunes.apple.com/search?...&country=TW&limit=8。日文含假名且 TW 无合适命中时补查 JP 店。
inline std::vector<Candidate> search_itunes(const std::string& query, std::string& err) {
    err.clear();
    const rta::net::HttpResponse resp = rta::net::http_get(itunes_build_search_url(query), {}, 15000);
    if (resp.status == 0) { err = "itunes search: 网络请求失败: " + resp.error; return {}; }
    if (resp.status < 200 || resp.status >= 300) { err = "itunes search: HTTP " + std::to_string(resp.status); return {}; }
    const std::string text(resp.body.begin(), resp.body.end());
    std::vector<Candidate> out = parse_itunes_search(text, err);
    if (err.empty() && out.empty() && pv_has_kana(query) && !rta::net::http_budget_expired()) {
        const std::string jpUrl = "https://itunes.apple.com/search?term=" + percent_enc_utf8(query) +
            "&media=music&entity=song&country=JP&limit=8";
        const rta::net::HttpResponse rjp = rta::net::http_get(jpUrl, {}, 5000);
        if (rjp.status >= 200 && rjp.status < 300) {
            std::string jpErr;
            auto jpOut = parse_itunes_search(std::string(rjp.body.begin(), rjp.body.end()), jpErr);
            if (jpErr.empty() && !jpOut.empty()) out = std::move(jpOut);
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// dizzylab(同人曲目第一优先元数据源)
// ---------------------------------------------------------------------------
// 为什么排第一:曲库(MUSIC,653 首,同人 555)的目录名是「专辑 @ 社团」形态,而
// QQ/网易/iTunes 对同人社团的发行基本没有条目 —— P1.5 复核里 6 首「正确拒采」的曲目
// 有 4 首在 dizzylab 上有完整曲目表(见 build/p16_sample_report.txt 与本轮验收报告)。
// dizzylab 是这类发行的一手目录(作品 = 专辑,含曲名/艺术家/时长),故注册表把它排在
// 四源之前。采纳门槛不因排序变化 —— enrich_adopt 一行未动(宁缺毋错)。
//
// 站点实测(2026-10-22,只读 GET、未登录;主管探活 + 本轮逐页复核):
//   * GET /search/?s=<关键词> → 服务端渲染。参数名必须是 s(?q= 也回 200 但零结果 ——
//     当初正是踩此坑误判成 SPA)。结果按 <h4 class="text-warning">社团/作品/用户</h4> 分段;
//     作品段卡片:<a href="/d/<catalog>"> 内含 <h1>作品名</h1> + <h3>社团名</h3>
//     + <img src="https://cdn.dizzylab.net/media/cover/<catalog>.jpg!cover"> + 一段 scoped <style>
//   * GET /d/<catalog> → 服务端渲染,含完整曲目表:
//       <li style="font-size:12px" data-id="0" data-audio="https://streaming.dizzylab.net/...">
//         <span class="t-title">1. intro - Rockflos123 (01:32)</span>
//     另含 <h1 style='margin-top:18px'>作品名</h1>、社团 <h1 class="p-1"><a href='/l/社团名'>、
//     封面 https://cdn.dizzylab.net/media/cover/<catalog>.jpg(实测 200:GKSL-003 35KB / NE-06 684KB)
//   * data-audio 只是串流地址。红线「绝不下载音频」:代码只读它所在 li 的兄弟结构,
//     全文件没有任何 http_get 指向 streaming.dizzylab.net。
//
// 搜索策略(这条是想清楚才写的):enrich 传给 provider 的只有 artist+" "+title 一个串,
// 不含专辑/社团;而 dizzylab 全文检索是按全词 AND —— 实测 "Pixel Library" 命中、
// "Khrisma Pixel Library" 零命中(曲名前的艺人词把结果掐死)。所以本源做「后缀放宽阶梯」:
// 全串 → 末 3 词 → 末 2 词 → 末 1 词(去重,最多 3 次请求),取第一个有卡片的变体。
// 同人曲的曲名通常落在末段,末 2 词正好是 "Pick me!" / "Pixel Library" / "Retro Shoujo"。
//
// 曲目表 → 候选:抓到专辑页后按「轨名规范化后与查询串互为子串」筛轨(命中就只回这几轨,
// 时长随候选带出);若作品名本身与查询互为子串(用户直接拿专辑名搜),退回整张曲目表;
// 都不沾则本专辑不出候选 —— 错误专辑不该往 match 里灌噪声(宁缺毋错)。
//
// 降级(本文件最硬的要求):provider 挂在播放线程链路上(meta_on_play → enrich_track),
// 这里抛异常 = 整进程死。全部解析都是「找不到就返回空/跳过该字段」,不抛、不崩、不猜;
// 结构缺失(半个卡片、没有曲目表、HTML 截断)一律优雅降级为空候选 + err 说明。
//
// ⚠️ 已知边界(铁律 4):
//   * Candidate 没有 url 字段(match.h 是唯一定义,不归本任务改),作品 URL 由 albumId
//     (catalog)结构性可导出:dizzylab_build_album_url(albumId)。
//   * 曲目行的「曲名 - 艺术家」按最后一个 " - " 切分:标题里带 " - " 时正确,艺术家名里
//     带 " - " 时会切错(实测样本 37 轨无此形态,记录备查)。
//   * 专辑页没有发售日期字段(实测 4 张专辑页无 YYYY-MM-DD),year 留空;
//     tags 链接可当 genre,但语义未核实,不猜 → genre 留空。
//   * durationMs 填得对(单测覆盖)。**2026-10-22 已修**:此前 probe_media 不取时长导致
//     enrich 侧 fileSec 恒 0、match 的「时长差 ±3s」从 P1 起一直是中性分;现在 ffprobe 带
//     format=duration(media_info.h),fileSec 有真值,该信号端到端生效(test_media_duration 覆盖)。

namespace dl_detail {

// ASCII 空白(曲目行/标题里只认这些;全角空格在 dizzylab 文本里未出现)
inline bool dl_ws(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

inline std::string dl_trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && dl_ws(s[a])) ++a;
    while (b > a && dl_ws(s[b - 1])) --b;
    return s.substr(a, b - a);
}

// 追加一个码点为 UTF-8(实体反转义要用;非法码点返回 false,调用方保持原文)
inline bool dl_put_cp(std::string& o, unsigned long cp) {
    if (cp == 0 || cp > 0x10FFFFul) return false;
    if (cp < 0x80ul) { o += (char)cp; }
    else if (cp < 0x800ul) {
        o += (char)(0xC0ul | (cp >> 6));
        o += (char)(0x80ul | (cp & 0x3Ful));
    } else if (cp < 0x10000ul) {
        o += (char)(0xE0ul | (cp >> 12));
        o += (char)(0x80ul | ((cp >> 6) & 0x3Ful));
        o += (char)(0x80ul | (cp & 0x3Ful));
    } else {
        o += (char)(0xF0ul | (cp >> 18));
        o += (char)(0x80ul | ((cp >> 12) & 0x3Ful));
        o += (char)(0x80ul | ((cp >> 6) & 0x3Ful));
        o += (char)(0x80ul | (cp & 0x3Ful));
    }
    return true;
}

inline int dl_hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// 标签名匹配:s[i] == '<',可带 '/' 与空白,名后必须是 '>' 或空白(避免 <h1x 误判)
inline bool dl_tag_is(const std::string& s, size_t i, const char* name) {
    if (i >= s.size() || s[i] != '<') return false;
    ++i;
    if (i < s.size() && s[i] == '/') ++i;
    for (const char* p = name; *p; ++p, ++i) {
        if (i >= s.size()) return false;
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != *p) return false;
    }
    if (i >= s.size()) return false;
    return s[i] == '>' || dl_ws(s[i]);
}

} // namespace dl_detail

// HTML 实体反转义(&amp; &quot; &#39; &lt; &gt; &nbsp; + 数字实体 &#NNN; &#xHH;)。
// 为什么必须做:dizzylab 的社团简介/曲目名里实测有 &amp; (MhT-TH21 的
// "Composed &amp; Arranged")与 &#39;(NE-06 的 "Alice&#39;s Adventures");不反转义
// 就把 &amp; 这种脏数据写进 MetaBase 再写回文件标签。
// 未知实体(&foo;)与不合法数字实体原样保留 —— 不猜、不丢数据。
inline std::string pv_html_unescape(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] != '&') { o += s[i]; ++i; continue; }
        const size_t semi = s.find(';', i + 1);
        if (semi == std::string::npos || semi - i > 12) { o += s[i]; ++i; continue; }
        const std::string ent = s.substr(i + 1, semi - i - 1);
        bool ok = true;
        std::string rep;
        if      (ent == "amp")  rep = "&";
        else if (ent == "lt")   rep = "<";
        else if (ent == "gt")   rep = ">";
        else if (ent == "quot") rep = "\"";
        else if (ent == "apos") rep = "'";
        else if (ent == "nbsp") rep = " ";          // NBSP → 普通空格(match 的 norm 本也丢弃)
        else if (ent.size() >= 2 && ent[0] == '#') {
            const bool hex = (ent[1] == 'x' || ent[1] == 'X');
            size_t k = hex ? 2 : 1;
            unsigned long cp = 0;
            bool any = false;
            for (; k < ent.size(); ++k) {
                const int d = hex ? dl_detail::dl_hexval(ent[k])
                                  : ((ent[k] >= '0' && ent[k] <= '9') ? ent[k] - '0' : -1);
                if (d < 0) { ok = false; break; }
                cp = cp * (hex ? 16ul : 10ul) + (unsigned long)d;
                any = true;
                if (cp > 0x10FFFFul) { ok = false; break; }
            }
            if (!any) ok = false;
            if (ok && !dl_detail::dl_put_cp(rep, cp)) ok = false;
        } else ok = false;
        if (!ok) { o += s[i]; ++i; continue; }     // 未知/非法实体:原样保留
        o += rep;
        i = semi + 1;
    }
    return o;
}

// HTML 片段 → 纯文本:先整段丢弃 <style>/<script>(卡片里 h1/h3 之后紧跟一段 scoped
// style,CSS 文本会污染标题),再丢其余标签(边界补空格防 "a</b>c" 粘成 "ac"),
// 然后实体反转义、折叠空白、trim。
inline std::string pv_html_text(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] != '<') { o += s[i]; ++i; continue; }
        if (dl_detail::dl_tag_is(s, i, "style") || dl_detail::dl_tag_is(s, i, "script")) {
            const char* close = dl_detail::dl_tag_is(s, i, "style") ? "</style>" : "</script>";
            const size_t e = s.find(close, i);
            i = (e == std::string::npos) ? s.size() : e + std::string(close).size();
            o += ' ';
            continue;
        }
        const size_t e = s.find('>', i);
        if (e == std::string::npos) { i = s.size(); break; }   // 标签未闭合:停(截断页降级)
        i = e + 1;
        o += ' ';
    }
    const std::string un = pv_html_unescape(o);
    std::string t;
    t.reserve(un.size());
    bool prevWs = true;                                       // 前导空白直接吃掉
    for (const char c : un) {
        if (dl_detail::dl_ws(c)) {
            if (!prevWs) { t += ' '; prevWs = true; }
            continue;
        }
        t += c;
        prevWs = false;
    }
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t;
}

// ---------------------------------------------------------------------------
// dizzylab:URL 构造(纯函数,测试整串精确匹配)
// ---------------------------------------------------------------------------

// 查询值走既有 percent_enc_utf8(中文/空格/标点全量编码);输出只含 unreserved + '%',
// http_client 的 percent_encode_path 不会再编 —— 无双重编码(与四源同一条守卫)。
inline std::string dizzylab_build_search_url(const std::string& query) {
    return "https://www.dizzylab.net/search/?s=" + percent_enc_utf8(query);
}

// catalog 只允许 [A-Za-z0-9_-](实测 GKSL-003 / MhT-TH21 / SSP1 / NE-06 全符合):
// 非法 catalog 一律不拼 URL —— 防把卡片里的怪字符带进请求路径。
inline bool dizzylab_catalog_ok(const std::string& catalog) {
    if (catalog.empty() || catalog.size() > 40) return false;
    for (const char c : catalog) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) return false;
    }
    return true;
}

inline std::string dizzylab_build_album_url(const std::string& catalog) {
    return "https://www.dizzylab.net/d/" + catalog;
}

// 封面实测两种变体都 200:裸 .jpg(GKSL-003 35KB / NE-06 684KB)与 .jpg!cover(16KB 缩略)。
// 取裸图(清晰度更高);enrich 的封面门是 >2KB,两种都能过。
inline std::string dizzylab_cover_url(const std::string& catalog) {
    return "https://cdn.dizzylab.net/media/cover/" + catalog + ".jpg";
}

// ---------------------------------------------------------------------------
// dizzylab:搜索结果页解析(纯函数)
// ---------------------------------------------------------------------------

// 作品卡片(搜索页粒度 = 专辑)。标题/社团名/封面都来自卡片内第一个 h1/h3/img。
struct DlWorkCard {
    std::string catalog;      // /d/ 后的编号(→ Candidate.albumId)
    std::string album;        // 作品名(卡片第一个 <h1>)
    std::string circle;       // 社团名(卡片第一个 <h3>;缺则空 → 降级)
};

// 「作品」段的起止:标题字面量 >作品</h4> 之后 → 下一个 <h4 之前。
// 找不到该标题(含搜索零结果页)= 空串区间;社团段/用户段的卡片一律不取。
inline bool dl_work_section(const std::string& html, size_t& begin, size_t& end) {
    static const std::string kMark = ">作品</h4>";
    const size_t p = html.find(kMark);
    if (p == std::string::npos) return false;
    begin = p + kMark.size();
    const size_t n = html.find("<h4", begin);
    end = (n == std::string::npos) ? html.size() : n;
    return begin < end;
}

// 从 [pos,end) 里取第一个 <tag ...>…</tag> 的纯文本;找不到返回空串(降级,不报错)
inline std::string dl_first_tag_text(const std::string& s, const size_t pos, const size_t end,
                                    const char* tag) {
    size_t i = pos;
    while (i < end) {
        if (dl_detail::dl_tag_is(s, i, tag)) break;
        ++i;
    }
    if (i >= end) return "";
    const size_t gt = s.find('>', i);
    if (gt == std::string::npos || gt >= end) return "";
    const std::string close = std::string("</") + tag + ">";
    const size_t ce = s.find(close, gt + 1);
    if (ce == std::string::npos || ce > end) return "";
    return pv_html_text(s.substr(gt + 1, ce - gt - 1));
}

// 解析作品段里全部 /d/<catalog> 卡片。返回 0 条 = 搜索无结果(合法),err 保持空。
inline std::vector<DlWorkCard> dl_parse_work_cards(const std::string& html) {
    std::vector<DlWorkCard> out;
    size_t begin = 0, end = 0;
    if (!dl_work_section(html, begin, end)) return out;

    size_t i = begin;
    while (i < end) {
        // 卡片起点:href="/d/xxx" 或 href='/d/xxx'(站点两种引号都出现过)。
        // 前缀 "href=" + 引号 + "/d/" 共 9 字节;引号字符记下来用于找闭合引号。
        size_t a = std::string::npos;
        char quote = '"';
        {
            const size_t q1 = html.find("href=\"/d/", i);
            const size_t q2 = html.find("href='/d/", i);
            if (q1 != std::string::npos && q1 < end) { a = q1; quote = '"'; }
            if (q2 != std::string::npos && q2 < end && (a == std::string::npos || q2 < a)) {
                a = q2; quote = '\'';
            }
        }
        if (a == std::string::npos) break;
        const size_t catStart = a + 9;                      // "href=" + quote + "/d/"
        const size_t catEnd = html.find(quote, catStart);
        if (catEnd == std::string::npos || catEnd > end) break;
        DlWorkCard c;
        c.catalog = html.substr(catStart, catEnd - catStart);

        // 卡片终点:下一个 </a>;防御式上限 = 下一个 <a (卡片之间锚点不嵌套,实测)
        size_t close = html.find("</a>", catEnd);
        if (close == std::string::npos || close > end) close = end;
        const size_t nextA = html.find("<a ", catEnd);
        if (nextA != std::string::npos && nextA < close) close = nextA;

        if (dizzylab_catalog_ok(c.catalog)) {
            c.album = dl_first_tag_text(html, catEnd, close, "h1");
            c.circle = dl_first_tag_text(html, catEnd, close, "h3");
            if (!c.album.empty()) out.push_back(std::move(c));   // 没作品名的卡片不要(降级)
        }
        i = (close > i) ? close : i + 1;
    }
    return out;
}

// 搜索页 → 候选(卡片粒度:title=作品名, artist=社团名, album=作品名, albumId=编号,
// coverUrl=按编号拼的封面)。供 search_dizzylab 选专辑用,同时也是离线单测的入口。
// err 非空 = 页面不像 dizzylab 搜索页(h4 段缺失);空 = 合法(含 0 条命中)。
inline std::vector<Candidate> parse_dizzylab_search(const std::string& text, std::string& err) {
    err.clear();
    std::vector<Candidate> out;
    const std::vector<DlWorkCard> cards = dl_parse_work_cards(text);
    if (cards.empty()) {
        // 「空」的三种成因必须分开(判据错了会把改版静默当成无结果,或把无结果当成故障):
        //   ① 不是 dizzylab 搜索页(网关错误页/空响应/被劫持)→ err,如实报错;
        //   ② 是搜索页但这次真没命中 → err 保持空(合法空结果,上层继续试其它源)。
        // ⚠️ 实测依据(2026-10-22,GET /search/?s=zzzqqq不存在):**真实零结果页一个
        //   <h4 class="text-warning"> 段都没有**(社团/作品/用户三段全不渲染),只剩搜索表单。
        //   所以「没有作品段」不能当作结构变化的证据 —— 页面身份靠搜索表单识别。
        //   代价:站点大改版且恰好保留表单时,会退化成「无结果」而不是报错。这是有意的取舍
        //   (报错会让 6 首同人曲的 note 被噪声填满,而改版本身有离线 fixture 先红来提醒)。
        const bool looksDizzylab = text.find("action=\"/albums/search\"") != std::string::npos ||
                                   text.find("id=\"search-field\"") != std::string::npos ||
                                   text.find("text-warning\">作品</h4>") != std::string::npos ||
                                   text.find("dizzylab") != std::string::npos;
        if (!looksDizzylab) { err = "dizzylab search: 响应不像 dizzylab 搜索页"; return out; }
        return out;                                        // 合法空结果
    }
    for (const DlWorkCard& c : cards) {
        Candidate d;
        d.source   = "dizzylab";
        d.title    = c.album;
        d.artist   = c.circle;
        d.album    = c.album;
        d.albumId  = c.catalog;
        d.coverUrl = dizzylab_cover_url(c.catalog);
        out.push_back(std::move(d));
    }
    return out;
}

// ---------------------------------------------------------------------------
// dizzylab:专辑页解析(纯函数)—— 曲目行格式实测「序号. 曲名 - 艺术家 (MM:SS)」
// ---------------------------------------------------------------------------

struct DlTrack {
    std::string title, artist;
    int durationMs = 0;          // 0 = 该行没带时长(评分侧按中性处理)
};

// 一行曲目文本 → (曲名, 艺术家, 时长)。任何一段缺失都不算错,只是该字段为空。
// 「曲名 - 艺术家」按最后一个 " - " 切:标题里带 " - " 时切法正确(艺术家带 " - " 时
// 会切错,实测样本无此形态 —— 见头注已知边界)。
inline bool dl_parse_track_line(const std::string& raw, DlTrack& t) {
    t = DlTrack{};                       // 出参先清空:复用同一 DlTrack 时不能让上一条的时长残留
    std::string s = pv_html_text(raw);
    if (s.empty()) return false;

    // ① 尾时长 "(MM:SS)" / "(H:MM:SS)":取最后一个 '(' 到行尾的 ')' 之间
    const size_t lp = s.rfind('(');
    if (lp != std::string::npos && !s.empty() && s.back() == ')') {
        const std::string in = s.substr(lp + 1, s.size() - lp - 2);
        size_t colons = 0;
        bool digitsOk = true;
        int parts[3] = { 0, 0, 0 }, n = 0;
        for (const char c : in) {
            if (c == ':') { ++colons; if (n < 2) ++n; continue; }
            if (c < '0' || c > '9') { digitsOk = false; break; }
            if (n < 3) parts[n] = parts[n] * 10 + (c - '0');
        }
        if (digitsOk && colons >= 1 && colons <= 2) {
            int sec = 0;
            if (colons == 1)      sec = parts[0] * 60 + parts[1];
            else                  sec = parts[0] * 3600 + parts[1] * 60 + parts[2];
            if (sec > 0 && sec < 36000) t.durationMs = sec * 1000;
            s = dl_detail::dl_trim(s.substr(0, lp));        // 时长从文本里剥掉
        }
    }
    if (s.empty()) return false;

    // ② 前导序号 "12. "
    size_t p = 0;
    while (p < s.size() && s[p] >= '0' && s[p] <= '9') ++p;
    if (p > 0 && p < s.size() && s[p] == '.') {
        ++p;
        while (p < s.size() && dl_detail::dl_ws(s[p])) ++p;
        s = s.substr(p);
    }
    if (s.empty()) return false;

    // ③ "曲名 - 艺术家"(最后一个 " - ")
    const size_t dash = s.rfind(" - ");
    if (dash != std::string::npos) {
        t.title  = dl_detail::dl_trim(s.substr(0, dash));
        t.artist = dl_detail::dl_trim(s.substr(dash + 3));
    } else {
        t.title  = dl_detail::dl_trim(s);
        t.artist.clear();
    }
    return !t.title.empty();
}

// 专辑页 → 候选(轨粒度:title/artist/album + durationMs + coverUrl)。
// 曲目表 = 全部 <span class="t-title">…</span>(实测 NE-06 11 轨 / GKSL-003 2 轨 /
// SSP1 14 轨 / MhT-TH21 10 轨);解析失败的行跳过,不猜。
// err 非空 = 页面里找不到曲目表(结构变化/被拦截)—— 调用方据此把该专辑当一个失败。
inline std::vector<Candidate> dl_parse_album_ex(const std::string& text, const std::string& catalog,
                                             std::string& err, std::string* outCircle) {
    err.clear();
    std::vector<Candidate> out;
    if (outCircle) outCircle->clear();
    if (!dizzylab_catalog_ok(catalog)) { err = "dizzylab album: 编号非法"; return out; }

    // 作品名 = 页面第一个 <h1>(实测 <h1 style='margin-top:18px'>作品名</h1>);
    // 社团名 = 社团那个 h1 里的 /l/ 链接文本(实测 <h1 class="p-1"...><a href='/l/社团'>)
    std::string albumTitle = dl_first_tag_text(text, 0, text.size(), "h1");
    std::string circle;
    {
        size_t i = 0;
        while (i < text.size()) {
            if (dl_detail::dl_tag_is(text, i, "h1")) {
                const size_t gt = text.find('>', i);
                if (gt == std::string::npos) break;
                const size_t ce = text.find("</h1>", gt + 1);
                if (ce == std::string::npos) break;
                const std::string seg = text.substr(gt + 1, ce - gt - 1);
                const size_t l = seg.find("/l/");
                if (l != std::string::npos) {
                    const size_t q = seg.find_first_of("\"'", l);
                    if (q != std::string::npos) {
                        const char quote = seg[q];
                        const size_t q2 = seg.find(quote, q + 1);
                        if (q2 != std::string::npos) {
                            const size_t n1 = seg.find('>', q2);
                            if (n1 != std::string::npos) {
                                const size_t n2 = seg.find("</a>", n1 + 1);
                                if (n2 != std::string::npos) {
                                    circle = pv_html_text(seg.substr(n1 + 1, n2 - n1 - 1));
                                    if (!circle.empty()) break;
                                }
                            }
                        }
                    }
                }
                i = ce + 5;
                continue;
            }
            ++i;
        }
    }
    if (circle.empty()) {
        // 退路:<meta name="description" content='来自<社团>的<作品>:…'>(实测两页都成立)
        const size_t d = text.find("name=\"description\"");
        if (d != std::string::npos) {
            const size_t c0 = text.find("content=", d);
            if (c0 != std::string::npos) {
                const size_t q0 = text.find_first_of("\"'", c0);
                if (q0 != std::string::npos) {
                    const char quote = text[q0];
                    const size_t q1 = text.find(quote, q0 + 1);
                    if (q1 != std::string::npos) {
                        std::string desc = pv_html_unescape(text.substr(q0 + 1, q1 - q0 - 1));
                        const size_t p1 = desc.find("\u6765\u81ea");   // 来自
                        if (p1 != std::string::npos) {
                            const std::string rest = desc.substr(p1 + 6);   // 6 = "来自" UTF-8 字节数
                            const size_t p2 = rest.find("\u7684");         // 的
                            if (p2 != std::string::npos) circle = rest.substr(0, p2);
                        }
                    }
                }
            }
        }
    }
    if (albumTitle.empty()) albumTitle = catalog;      // 极端降级:用编号当专辑名(至少可溯源)

    static const std::string kSpan = "<span class=\"t-title\">";
    size_t i = 0;
    while ((i = text.find(kSpan, i)) != std::string::npos) {
        const size_t b = i + kSpan.size();
        const size_t e = text.find("</span>", b);
        if (e == std::string::npos) break;
        DlTrack t;
        if (dl_parse_track_line(text.substr(b, e - b), t)) {
            Candidate d;
            d.source     = "dizzylab";
            d.title      = t.title;
            d.artist     = t.artist;
            d.album      = albumTitle;
            d.albumId    = catalog;
            d.durationMs = t.durationMs;
            d.coverUrl   = dizzylab_cover_url(catalog);
            out.push_back(std::move(d));
        }
        i = e + 7;
    }
    if (out.empty()) err = "dizzylab album: 未找到曲目表(页面结构变化或该作品无试听轨)";
    if (outCircle) *outCircle = circle;
    return out;
}

// 专辑页 → 候选(公开形态:不带社团名出参;单测与外部调用用这个)
inline std::vector<Candidate> parse_dizzylab_album(const std::string& text, const std::string& catalog,
                                                   std::string& err) {
    return dl_parse_album_ex(text, catalog, err, nullptr);
}

// ---------------------------------------------------------------------------
// dizzylab:搜索关键词「后缀放宽阶梯」(纯函数)
// ---------------------------------------------------------------------------

// 全串 → 末 3 词 → 末 2 词 → 末 1 词;去重保序;最多 kMax 次(每次 1 个请求,礼节)。
// 为什么要放宽:实测 dizzylab 检索是全词 AND,"Khrisma Pixel Library" 零命中而
// "Pixel Library" 命中(见头注)。
// 搜索重试阶梯上限（E-17: 增加目录名/专辑+社团前导变体，上限由 3 提升到 6，保留现有关键词放宽兜底）
inline constexpr size_t kDizzylabMaxSearchAttempts = 6;

// 单查询串基础阶梯（纯函数）：全串 → 末 3 词 → 末 2 词 → 末 1 词；去重保序
inline std::vector<std::string> pv_dl_query_ladder(const std::string& query) {
    // ① 切词:ASCII 空白 + 全角空格 U+3000(E3 80 80)都当分隔。
    //    为什么不直接把原串当第一个变体:全角空格发到表单里会被编成 %E3%80%80,
    //    dizzylab 不把它当分隔 —— 归一成一个普通空格才有意义(测试覆盖该形态)。
    std::vector<std::string> toks;
    std::string cur;
    size_t i = 0;
    while (i < query.size()) {
        if (query.compare(i, 3, "\xE3\x80\x80") == 0) {       // 全角空格
            if (!cur.empty()) { toks.push_back(cur); cur.clear(); }
            i += 3;
            continue;
        }
        const char c = query[i];
        if (dl_detail::dl_ws(c)) {
            if (!cur.empty()) { toks.push_back(cur); cur.clear(); }
        } else {
            cur += c;
        }
        ++i;
    }
    if (!cur.empty()) toks.push_back(cur);

    // ② 组装变体:全串 → 末 3 → 末 2 → 末 1(去重保序,最多 kMax 个)
    std::vector<std::string> out;
    auto joinFrom = [&](const size_t from) {
        std::string v;
        for (size_t k = from; k < toks.size(); ++k) {
            if (!v.empty()) v += ' ';
            v += toks[k];
        }
        return v;
    };
    auto push = [&](const std::string& v) {
        if (v.size() < 2) return;                       // 过短关键词太宽,不发
        for (const std::string& x : out) if (x == v) return;   // 去重
        out.push_back(v);
    };
    if (!toks.empty()) push(joinFrom(0));                // 全串(空白已归一)
    for (const size_t n : { (size_t)3, (size_t)2, (size_t)1 }) {
        if (toks.size() <= n) continue;                  // 与全串相同时跳过(去重已覆盖)
        push(joinFrom(toks.size() - n));
        if (out.size() >= kDizzylabMaxSearchAttempts) break;
    }
    if (out.size() > kDizzylabMaxSearchAttempts) out.resize(kDizzylabMaxSearchAttempts);
    return out;
}

// 关键词扩展阶梯（E-17 纯函数）：
// 优先：目录名 / 专辑+社团（「专辑名 社团名」） → artist+title → 后缀放宽阶梯
inline std::vector<std::string> pv_dl_query_ladder(const ProviderQuery& q) {
    std::vector<std::string> out;
    auto push = [&](const std::string& v) {
        std::string trimmed = dl_detail::dl_trim(v);
        if (trimmed.size() < 2) return;
        for (const std::string& x : out) if (x == trimmed) return;
        out.push_back(trimmed);
    };

    // ① 优先用「目录名 / 专辑+社团」
    if (!q.dirName.empty()) {
        push(q.dirName);
        const size_t at = q.dirName.find(" @ ");
        if (at != std::string::npos) {
            const std::string da = dl_detail::dl_trim(q.dirName.substr(0, at));
            const std::string dc = dl_detail::dl_trim(q.dirName.substr(at + 3));
            if (!da.empty() && !dc.empty()) {
                push(da + " " + dc);
            }
        }
    }
    if (!q.album.empty() && !q.circle.empty()) {
        push(q.album + " " + q.circle);
    }

    // ② 兜底阶梯：artist + title 以及后缀放宽变体
    if (!q.query.empty()) {
        const std::vector<std::string> baseLadder = pv_dl_query_ladder(q.query);
        for (const auto& item : baseLadder) {
            push(item);
        }
    }

    if (out.size() > kDizzylabMaxSearchAttempts) out.resize(kDizzylabMaxSearchAttempts);
    return out;
}

// ---------------------------------------------------------------------------
// dizzylab:限频 + 失败熔断(网络礼节)
// ---------------------------------------------------------------------------
// 为什么需要熔断:dizzylab 是独立小站(非 CDN 大厂),播放链路会在每首歌触发一次
// meta_on_play;若站点挂了/被限流,不能每首歌都重试四次把它砸穿。规则照抄「上次失败
// 就停手」的通用做法(项目既有源只做单次调用,熔断由本源自带 —— 全文件唯一的连续
// 失败计数):
//   * 相邻两次请求间隔 ≥ kDizzylabMinIntervalMs(1 req/s);
//   * 连续 kDizzylabFailLimit 次失败(网络失败 / 非 2xx / 解析异常)→ 冷却
//     kDizzylabCooldownSec 秒,期内任何调用直接返回空 + err(不发请求);
//   * 任一次成功 → 失败计数清零。
// 计数是进程级静态量(不落盘):重启即重试,符合「小站恢复后自动可用」。
inline constexpr int  kDizzylabMinIntervalMs = 1000;
inline constexpr int  kDizzylabFailLimit      = 3;
inline constexpr int  kDizzylabCooldownSec    = 120;
inline constexpr int  kDizzylabTimeoutMs      = 15000;   // 与四源同(15s)

// E-18：测试专用可注入 transport 与时钟钩子（默认 nullptr，走真实网络与真实时钟）
using DlHttpTransportHook = std::function<rta::net::HttpResponse(
    const std::string& url,
    const std::vector<std::string>& headers,
    int timeoutMs)>;

using DlClockHook = std::function<std::chrono::steady_clock::time_point()>;

inline DlHttpTransportHook& dl_transport_hook() {
    static DlHttpTransportHook hook = nullptr;
    return hook;
}

inline DlClockHook& dl_clock_hook() {
    static DlClockHook hook = nullptr;
    return hook;
}

inline void set_dizzylab_transport_for_test(DlHttpTransportHook hook) {
    dl_transport_hook() = std::move(hook);
}

inline void set_dizzylab_clock_for_test(DlClockHook hook) {
    dl_clock_hook() = std::move(hook);
}

inline std::chrono::steady_clock::time_point dl_now() {
    auto& h = dl_clock_hook();
    if (h) return h();
    return std::chrono::steady_clock::now();
}

struct DlGate {
    std::chrono::steady_clock::time_point lastCall{};   // 上次请求发出时刻
    int  fails = 0;                                      // 连续失败次数
    std::chrono::steady_clock::time_point coolUntil{};   // 冷却截止
};
inline DlGate& dl_gate() { static DlGate g; return g; }
inline std::mutex& dl_gate_mtx() { static std::mutex m; return m; }

inline void dl_gate_reset_for_test() {
    std::lock_guard<std::mutex> lk(dl_gate_mtx());
    dl_gate() = DlGate{};
}

// 取到「可以发请求」的许可:限频 sleep + 熔断判定都在锁内做(临界区最多 1s 的 sleep,
// 但 dizzylab 只有这一条调用路径,且 enrich 侧本来就是串行,阻塞可接受)。
// 返回 false = 熔断中,调用方直接返回空候选(不重试、不抛)。
inline bool dl_gate_acquire(std::string& err) {
    std::unique_lock<std::mutex> lk(dl_gate_mtx(), std::defer_lock);
    if (!rta::net::http_budget_lock(lk)) { err = "HTTP_BUDGET_EXCEEDED"; return false; }
    DlGate& g = dl_gate();
    const auto now = dl_now();
    if (now < g.coolUntil) {
        const long long left = (long long)std::chrono::duration_cast<std::chrono::seconds>(
                                   g.coolUntil - now).count() + 1;
        err = "dizzylab: 连续失败熔断中,剩 " + std::to_string(left) + "s 不发起请求";
        return false;
    }
    if (g.lastCall.time_since_epoch().count() != 0) {
        const auto wait = std::chrono::milliseconds(kDizzylabMinIntervalMs) - (now - g.lastCall);
        // 若注入了测试时钟，由时钟控制时间推进，不在此做真实线程 sleep
        if (wait.count() > 0 && !dl_clock_hook() && !rta::net::http_budget_sleep(wait)) {
            err = "HTTP_BUDGET_EXCEEDED"; return false;
        }
    }
    g.lastCall = now;
    return true;
}

inline void dl_gate_success() {
    std::unique_lock<std::mutex> lk(dl_gate_mtx(), std::defer_lock);
    if (!rta::net::http_budget_lock(lk)) return;
    dl_gate().fails = 0;
}

// 记一次失败;达阈值 → 开冷却窗(冷却结束自动恢复,失败计数清零)
inline void dl_gate_fail() {
    std::unique_lock<std::mutex> lk(dl_gate_mtx(), std::defer_lock);
    if (!rta::net::http_budget_lock(lk)) return;
    DlGate& g = dl_gate();
    if (++g.fails >= kDizzylabFailLimit) {
        g.coolUntil = dl_now() +
                      std::chrono::seconds(kDizzylabCooldownSec);
        g.fails = 0;
    }
}

// 单次 GET(带 UA + 限频 + 熔断记账)。返回空 body 表示失败,err 已写明原因。
inline std::string dl_http_get(const std::string& url, std::string& err) {
    if (!dl_gate_acquire(err)) return "";
    const int timeoutMs = rta::net::http_budget_timeout(kDizzylabTimeoutMs);
    if (rta::net::http_budget_expired() || timeoutMs <= 0) { err = "HTTP_BUDGET_EXCEEDED"; return ""; }
    const auto& hook = dl_transport_hook();
    const rta::net::HttpResponse resp = hook
        ? hook(url, { std::string("User-Agent: ") + pv_user_agent() }, timeoutMs)
        : rta::net::http_get(
            url, { std::string("User-Agent: ") + pv_user_agent() }, timeoutMs);
    if (resp.status == 0) {
        dl_gate_fail();
        err = "请求失败: " + resp.error;
        return "";
    }
    if (resp.status < 200 || resp.status >= 300) {
        dl_gate_fail();
        err = "HTTP " + std::to_string(resp.status);
        return "";
    }
    dl_gate_success();
    return std::string(resp.body.begin(), resp.body.end());
}

// ---------------------------------------------------------------------------
// dizzylab:搜索(网络函数)—— 搜索页阶梯 → 选专辑 → 专辑页拿曲目表
// ---------------------------------------------------------------------------

// 一条曲目的「是否与查询沾边」:双方规范化后互为子串(用 match 侧的 norm,全半角/大小写/
// 标点全部折叠,同人曲名里的 !/・/全角括号差异不会导致漏筛)。
inline bool dl_text_hit(const std::string& qNorm, const std::string& cand) {
    const std::string c = match_norm(cand);
    if (qNorm.empty() || c.empty()) return false;
    return qNorm.find(c) != std::string::npos || c.find(qNorm) != std::string::npos;
}

// 搜索候选数上限(与四源一致:各源 ≤8 条)。专辑页按排序后的前 kDizzylabMaxAlbums 张抓,
// 每张 1 次请求 —— 礼节上限:最多 kDizzylabMaxSearchAttempts(搜索) + 2(专辑)= 5 次/次调用。
inline constexpr size_t kDizzylabMaxAlbums = 2;

// 搜索（E-17 支持 ProviderQuery 扩展）: GET /search/?s=…(阶梯) → 作品卡片按相关性排序 →
// 取前 2 张专辑页 → 每张专辑按轨筛候选。err 空 = 成功(0 条也是合法空结果)。
inline std::vector<Candidate> search_dizzylab(const ProviderQuery& pq, std::string& err) {
    err.clear();
    const std::vector<std::string> ladder = pv_dl_query_ladder(pq);
    if (ladder.empty()) { err = "dizzylab search: 查询串过短"; return {}; }
    const std::string qNorm = match_norm(pq.query);
    const std::string titleNorm = match_norm(pq.title);
    const std::string albumNorm = match_norm(pq.album);

    // ① 搜索页阶梯:第一个拿到作品卡片的变体就算命中
    std::vector<Candidate> cards;
    std::vector<std::string> tried;
    for (const std::string& variant : ladder) {
        tried.push_back(variant);
        std::string herr;
        const std::string html = dl_http_get(dizzylab_build_search_url(variant), herr);
        if (html.empty()) {
            // 熔断中/网络失败:不再往下试(继续试只是更礼貌地失败)
            err = herr;
            return {};
        }
        std::string perr;
        cards = parse_dizzylab_search(html, perr);
        if (!perr.empty()) { err = perr; return {}; }
        if (!cards.empty()) break;
    }
    if (cards.empty()) {
        // 合法空结果:不是错误(让上层继续试其它源)。note 里带上试过的关键词供排查。
        err.clear();
        return {};
    }

    // ② 选专辑:作品名/社团名与查询串/专辑/标题沾边优先,其余按原序补位(最多 2 张)
    std::vector<size_t> order;
    for (size_t i = 0; i < cards.size(); ++i) {
        const bool hit = (!qNorm.empty() && (dl_text_hit(qNorm, cards[i].album) || dl_text_hit(qNorm, cards[i].artist))) ||
                         (!albumNorm.empty() && dl_text_hit(albumNorm, cards[i].album)) ||
                         (!titleNorm.empty() && dl_text_hit(titleNorm, cards[i].album));
        if (hit) order.push_back(i);
    }
    for (size_t i = 0; i < cards.size() && order.size() < kDizzylabMaxAlbums; ++i) {
        bool dup = false;
        for (const size_t k : order) if (k == i) dup = true;
        if (!dup) order.push_back(i);
    }
    if (order.size() > kDizzylabMaxAlbums) order.resize(kDizzylabMaxAlbums);

    // ③ 逐张专辑页拿曲目表,按轨筛(见头注「曲目表 → 候选」)
    std::vector<Candidate> out;
    std::string lastErr;
    for (const size_t ci : order) {
        if (out.size() >= 8) break;
        const Candidate& card = cards[ci];
        std::string herr;
        const std::string ahtml = dl_http_get(dizzylab_build_album_url(card.albumId), herr);
        if (ahtml.empty()) { lastErr = herr; continue; }     // 网络失败/熔断:交给上层记 note
        std::string aerr, circle;
        std::vector<Candidate> tracks = dl_parse_album_ex(ahtml, card.albumId, aerr, &circle);
        if (tracks.empty()) { if (!aerr.empty()) lastErr = aerr; continue; }

        // 作品名是否本身就是用户在找的东西(拿专辑名搜):命中则整张都给
        const bool albumItselfHit = (!qNorm.empty() && dl_text_hit(qNorm, card.album)) ||
                                    (!albumNorm.empty() && dl_text_hit(albumNorm, card.album));
        for (Candidate& t : tracks) {
            if (out.size() >= 8) break;
            const bool titleHit = (!titleNorm.empty() && dl_text_hit(titleNorm, t.title)) ||
                                  (!qNorm.empty() && dl_text_hit(qNorm, t.title));
            if (!albumItselfHit && !titleHit) continue;
            // 艺术家优先取【曲目行自带的那一轨】(实测 "1. Pixel Library - Khrisma"),
            // 它才是真实艺人;卡片 h3 / 专辑页 /l/ 是社团名,仅在一轨没写艺术家时兜底。
            // 用社团名当 artist 会让 artist_score 归零(0/1.0 之差直接决定过不过采纳门槛)。
            if (t.artist.empty()) t.artist = !card.artist.empty() ? card.artist : circle;
            out.push_back(std::move(t));
        }
    }
    if (out.empty() && !lastErr.empty()) err = lastErr;    // 有专辑但一条轨都没筛出来:如实报
    return out;
}

// 传统单字符串查询接口（向前兼容既有调用点与单测）
inline std::vector<Candidate> search_dizzylab(const std::string& query, std::string& err) {
    ProviderQuery pq;
    pq.query = query;
    return search_dizzylab(pq, err);
}

// ProviderDesc searchQuery 签名封装
inline std::vector<Candidate> search_dizzylab_query(const ProviderQuery& pq, std::string& err) {
    return search_dizzylab(pq, err);
}

// ---------------------------------------------------------------------------
// 歌词:URL / body 构造(纯函数)
// ---------------------------------------------------------------------------

// GET https://lrclib.net/api/get?track_name=&artist_name=&album_name=&duration=(秒)
inline std::string lrclib_build_get_url(const std::string& title, const std::string& artist,
                                        const std::string& album, int durationSec) {
    return pv_cover_host_url("https://lrclib.net/api/get") + "?track_name=" + percent_enc_utf8(title) +
           "&artist_name=" + percent_enc_utf8(artist) +
           "&album_name=" + percent_enc_utf8(album) +
           "&duration=" + std::to_string(durationSec < 0 ? 0 : durationSec);
}

// GET https://lrclib.net/api/search?track_name=&artist_name=
inline std::string lrclib_build_search_url(const std::string& title, const std::string& artist) {
    return pv_cover_host_url("https://lrclib.net/api/search") + "?track_name=" + percent_enc_utf8(title) +
           "&artist_name=" + percent_enc_utf8(artist);
}

// GET https://music.163.com/api/song/lyric?id=<id>&lv=-1&kv=-1&tv=-1
inline std::string netease_build_lyric_url(long long songId) {
    return pv_cover_host_url("https://music.163.com/api/song/lyric") + "?id=" + std::to_string(songId) + "&lv=-1&kv=-1&tv=-1";
}

// QQ 歌词信封。✅ 已验证(2026-10-21 晚,probe_qq_lyric.js):param {"songMID":<歌曲级 mid>}
// 2026-12-16 实测增补:withTrans=true 时附带 "trans":1,"roma":1,"crypt":0，QQ 才会回传中文翻译 data.trans
// （不传 trans=1 时部分歌曲 data.trans 返回空串；默认 false 保持旧纯函数构造签名兼容）。
inline std::string qq_build_lyric_body(const std::string& songMid, bool withTrans = false) {
    std::ostringstream o;
    o << "{\"req_1\":{\"method\":\"GetPlayLyricInfo\","
         "\"module\":\"music.musichallSong.PlayLyricInfo\","
         "\"param\":{\"songMID\":\"" << pv_jesc(songMid) << "\"";
    if (withTrans) o << ",\"trans\":1,\"roma\":1,\"crypt\":0";
    o << "}}}";
    return o.str();
}

// 解析单行 LRC 时间标签（[mm:ss] / [mm:ss.x] / [mm:ss.xx] / [mm:ss.xxx] / [mm:ss:xx]）与正文并合并译文。
namespace pv_lyric_detail {
struct TimedRow {
    double t = 0.0;
    std::string stamp;
    std::string text;
    bool used = false;
};

inline std::string pl_trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

inline bool pl_is_trans_filler(const std::string& s) {
    if (s.empty() || s == "//") return true;
    if (s.find("文曲大模型") != std::string::npos || s.find("以下歌词翻译由") != std::string::npos) return true;
    return false;
}

inline bool pl_is_credit_line(const std::string& s) {
    const size_t c1 = s.find(':'), c2 = s.find("\xef\xbc\x9a");
    const size_t pos = std::min(c1, c2);
    if (pos == std::string::npos || pos > 24) return false;
    std::string k = pl_trim(s.substr(0, pos));
    for (char& ch : k) if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
    return k == "作词" || k == "作曲" || k == "词曲" || k == "词" || k == "曲" ||
           k == "编曲" || k == "製作" || k == "制作" || k == "制作人" ||
           k == "演唱" || k == "歌手" || k == "混音" || k == "录音" ||
           k == "lyricist" || k == "composer" || k == "arranger" || k == "artist";
}

inline void pl_parse_rows(const std::string& raw,
                          std::vector<std::string>* headers,
                          std::vector<TimedRow>& timed) {
    std::istringstream iss(raw);
    std::string line;
    double offsetSec = 0.0;
    std::vector<std::string> bodyLines;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("\xef\xbb\xbf", 0) == 0) line.erase(0, 3);
        bodyLines.push_back(line);
        const std::string tr = pl_trim(line);
        if (tr.size() > 9 && (tr.rfind("[offset:", 0) == 0 || tr.rfind("[OFFSET:", 0) == 0)) {
            const size_t cl = tr.find(']', 8);
            if (cl != std::string::npos) offsetSec = std::atof(tr.substr(8, cl - 8).c_str()) / 1000.0;
        }
    }
    for (const std::string& row : bodyLines) {
        std::vector<std::pair<double, std::string>> stamps;
        size_t p = 0;
        while (p < row.size() && row[p] == '[') {
            const size_t close = row.find(']', p + 1);
            if (close == std::string::npos) break;
            const std::string tag = row.substr(p + 1, close - p - 1);
            const size_t colon = tag.find(':');
            if (colon == std::string::npos) break;
            const std::string mmS = tag.substr(0, colon);
            if (mmS.empty() || mmS.find_first_not_of("0123456789") != std::string::npos) break;
            const std::string rest = tag.substr(colon + 1);
            size_t dot = rest.find('.');
            if (dot == std::string::npos) dot = rest.find(':');
            const std::string ssS = (dot == std::string::npos) ? rest : rest.substr(0, dot);
            const std::string msS = (dot == std::string::npos) ? std::string() : rest.substr(dot + 1);
            if (ssS.empty() || ssS.find_first_not_of("0123456789") != std::string::npos) break;
            if (!msS.empty() && msS.find_first_not_of("0123456789") != std::string::npos) break;
            const int mm = std::atoi(mmS.c_str());
            const int ss = std::atoi(ssS.c_str());
            int ms = 0;
            if (msS.size() == 1) ms = std::atoi(msS.c_str()) * 100;
            else if (msS.size() == 2) ms = std::atoi(msS.c_str()) * 10;
            else if (msS.size() >= 3) ms = std::atoi(msS.substr(0, 3).c_str());
            const double tSec = std::max(0.0, mm * 60.0 + ss + ms / 1000.0 - offsetSec);
            stamps.push_back({ tSec, row.substr(p, close - p + 1) });
            p = close + 1;
        }
        if (stamps.empty()) {
            const std::string tr = pl_trim(row);
            if (headers && !tr.empty() && tr.front() == '[' &&
                tr.rfind("[kana:", 0) != 0 && tr.rfind("[offset:", 0) != 0 && tr.rfind("[OFFSET:", 0) != 0) {
                headers->push_back(tr);
            }
            continue;
        }
        const std::string txt = pl_trim(row.substr(p));
        if (txt.empty()) continue;
        for (const auto& st : stamps) {
            TimedRow r; r.t = st.first; r.stamp = st.second; r.text = txt;
            timed.push_back(std::move(r));
        }
    }
    std::stable_sort(timed.begin(), timed.end(), [](const TimedRow& a, const TimedRow& b) {
        return a.t < b.t;
    });
}
} // namespace pv_lyric_detail

// 将带时间轴的外文歌词与中文译文（如网易 tlyric / QQ data.trans）按时间对齐合并为标准双语 LRC
// （同一时间轴紧跟译文行：[mm:ss.xx]原文\n[mm:ss.xx]译文），保持原文本身无改动且可由 parseLrc 直接拆出。
inline std::string pv_merge_lrc_translation(const std::string& lrc, const std::string& translation) {
    if (lrc.empty() || translation.empty()) return lrc;
    std::vector<std::string> headers;
    std::vector<pv_lyric_detail::TimedRow> orig, trans;
    pv_lyric_detail::pl_parse_rows(lrc, &headers, orig);
    pv_lyric_detail::pl_parse_rows(translation, nullptr, trans);
    if (orig.empty() || trans.empty()) return lrc;

    bool anyTrans = false;
    for (const auto& tr : trans) {
        if (!pv_lyric_detail::pl_is_trans_filler(tr.text)) { anyTrans = true; break; }
    }
    if (!anyTrans) return lrc;

    std::ostringstream out;
    bool first = true;
    auto emitLine = [&](const std::string& s) {
        if (!first) out << '\n';
        first = false;
        out << s;
    };
    for (const std::string& h : headers) emitLine(h);
    for (size_t i = 0; i < orig.size(); ++i) {
        const auto& o = orig[i];
        emitLine(o.stamp + o.text);
        if (pv_lyric_detail::pl_is_credit_line(o.text)) continue;
        // 若原 LRC 本身已存在同一时间戳的下一行，不再重复追加
        if (i + 1 < orig.size() && std::fabs(orig[i + 1].t - o.t) < 0.02) continue;
        size_t bestIdx = (size_t)-1;
        double bestDiff = 0.45;
        for (size_t j = 0; j < trans.size(); ++j) {
            if (trans[j].used || pv_lyric_detail::pl_is_trans_filler(trans[j].text)) continue;
            const double d = std::fabs(trans[j].t - o.t);
            if (d <= bestDiff) { bestDiff = d; bestIdx = j; }
            else if (trans[j].t > o.t + bestDiff) break;
        }
        if (bestIdx != (size_t)-1) {
            trans[bestIdx].used = true;
            if (trans[bestIdx].text != o.text && !pv_lyric_detail::pl_is_credit_line(trans[bestIdx].text)) {
                emitLine(o.stamp + trans[bestIdx].text);
            }
        }
    }
    return out.str();
}

// ---------------------------------------------------------------------------
// 歌词:响应解析(纯函数)
// ---------------------------------------------------------------------------

// lrclib 单对象:get 的响应对象 / search 命中项共用。syncedLyrics 优先,空则 plainLyrics;
// 两者都空 → ok=false。
inline LyricResult pv_lrclib_obj(const rta::net::Json& j) {
    LyricResult r;
    r.source = "lrclib";
    const std::string synced = j["syncedLyrics"].s();
    if (!synced.empty()) { r.lrc = synced; r.ok = true; return r; }
    const std::string plain = j["plainLyrics"].s();
    if (!plain.empty()) { r.lrc = plain; r.ok = true; return r; }
    r.err = "lrclib: 无歌词字段";
    return r;
}

// /api/get 响应(单 JSON 对象)
inline LyricResult parse_lrclib_get(const std::string& text) {
    const rta::net::Json j = rta::net::json_parse(text);
    if (j.type != rta::net::Json::Obj) {
        LyricResult r; r.source = "lrclib";
        r.err = "lrclib: 响应不是合法 JSON";
        return r;
    }
    return pv_lrclib_obj(j);
}

// /api/search 响应(JSON 数组)→ 取第一条(synced 优先,空则 plain;与 get 同口径)
inline LyricResult parse_lrclib_search_first(const std::string& text) {
    LyricResult r;
    r.source = "lrclib";
    const rta::net::Json j = rta::net::json_parse(text);
    if (j.type != rta::net::Json::Arr) { r.err = "lrclib search: 响应不是 JSON 数组"; return r; }
    if (j.size() == 0) { r.err = "lrclib search: 无结果"; return r; }
    return pv_lrclib_obj(j.at(0));
}

// 网易歌词:lrc.lyric(LRC 文本)+ tlyric.lyric(翻译,可为空)。探活 ✅。
inline LyricResult parse_netease_lyric(const std::string& text) {
    LyricResult r;
    r.source = "netease";
    const rta::net::Json j = rta::net::json_parse(text);
    if (j.type != rta::net::Json::Obj) { r.err = "netease lyric: 响应不是合法 JSON"; return r; }
    r.lrc        = j["lrc"]["lyric"].s();
    r.translation = j["tlyric"]["lyric"].s();
    if (r.lrc.empty()) { r.err = "netease lyric: 响应缺少 lrc.lyric 或歌词为空"; return r; }
    r.ok = true;
    return r;
}

// QQ 歌词:req_1.data.lyric 是 base64 的 LRC → pv_b64_decode;data.trans(可为空)是
// base64 的翻译。端到端已验证(2026-10-21,见头注与 qq_build_lyric_body);
// 解析逻辑另由写死报文测试覆盖(tests/test_metaproviders.cpp)。
inline LyricResult parse_qq_lyric(const std::string& text) {
    LyricResult r;
    r.source = "qq";
    const rta::net::Json j = rta::net::json_parse(text);
    if (j.type != rta::net::Json::Obj) { r.err = "qq lyric: 响应不是合法 JSON"; return r; }
    const std::string b64 = j["req_1"]["data"]["lyric"].s();
    if (b64.empty()) { r.err = "qq lyric: 响应缺少 req_1.data.lyric 或歌词为空"; return r; }
    r.lrc = pv_b64_decode(b64);
    if (r.lrc.empty()) { r.err = "qq lyric: base64 解码结果为空(lyric 内容异常)"; return r; }
    const std::string tb64 = j["req_1"]["data"]["trans"].s();
    if (!tb64.empty()) r.translation = pv_b64_decode(tb64);
    r.ok = true;
    return r;
}

// ---------------------------------------------------------------------------
// 歌词:网络函数
// ---------------------------------------------------------------------------

// lrclib:GET /api/get → syncedLyrics(空则 plainLyrics);
// 404/无果 → 回退 GET /api/search 取第一条;
// 503(当日过载)→ pv_http_get_retry503 内重试 1 次(sleep 1500ms),仍 503 则如实填 err 放弃。
inline LyricResult lyric_lrclib(const std::string& title, const std::string& artist,
                                int durationSec, const std::string& album) {
    LyricResult r;
    r.source = "lrclib";
    const std::vector<std::string> headers = { std::string("User-Agent: ") + pv_user_agent() };

    rta::net::HttpResponse resp =
        pv_http_get_retry503(lrclib_build_get_url(title, artist, album, durationSec), headers);
    if (resp.status == 0) { r.err = "lrclib: 网络请求失败: " + resp.error; return r; }
    if (resp.status == 503) {
        r.err = "lrclib: /api/get HTTP 503(服务过载,重试 1 次后仍 503)";
        return r;
    }
    if (resp.status == 200) {
        const std::string text(resp.body.begin(), resp.body.end());
        r = parse_lrclib_get(text);
        if (r.ok) return r;             // 拿到词,直接用
    } else if (resp.status != 404) {    // 404 → 走 search 回退;其它错误如实报
        r.err = "lrclib: /api/get HTTP " + std::to_string(resp.status);
        return r;
    }

    // ② 回退 /api/search,取第一条
    resp = pv_http_get_retry503(lrclib_build_search_url(title, artist), headers);
    if (resp.status == 0) { r = LyricResult{}; r.source = "lrclib"; r.err = "lrclib: search 回退网络请求失败: " + resp.error; return r; }
    if (resp.status == 503) { r = LyricResult{}; r.source = "lrclib"; r.err = "lrclib: /api/search HTTP 503(服务过载,重试 1 次后仍 503)"; return r; }
    if (resp.status != 200) {
        r = LyricResult{}; r.source = "lrclib";
        r.err = "lrclib: /api/search HTTP " + std::to_string(resp.status);
        return r;
    }
    const std::string text(resp.body.begin(), resp.body.end());
    return parse_lrclib_search_first(text);
}

// 网易歌词:GET /api/song/lyric?id=&lv=-1&kv=-1&tv=-1,UA "Mozilla/5.0"。探活 ✅。
inline LyricResult lyric_netease(long long songId) {
    const rta::net::HttpResponse resp = rta::net::http_get(
        netease_build_lyric_url(songId), { "User-Agent: Mozilla/5.0" }, 15000);
    if (resp.status == 0) {
        LyricResult r; r.source = "netease";
        r.err = "netease lyric: 网络请求失败: " + resp.error;
        return r;
    }
    if (resp.status < 200 || resp.status >= 300) {
        LyricResult r; r.source = "netease";
        r.err = "netease lyric: HTTP " + std::to_string(resp.status);
        return r;
    }
    const std::string text(resp.body.begin(), resp.body.end());
    return parse_netease_lyric(text);
}

// QQ 歌词:POST musicu.fcg GetPlayLyricInfo。
// ✅ 端到端已验证(2026-10-21 晚,build/synchk/probe_qq_lyric.js,真实请求 ×1):
// 歌曲级 mid 匿名取到完整 base64 LRC(「晴天」解码 1388 字符,[ti:晴天][ar:周杰伦])。
// 前提:songMid 必须是歌曲级 mid;喂 file.media_mid 会得到空 lyric(往期「未验证」
// 标注的根因,已于本日修正并把标注升级为已验证事实 —— 铁律 4 留痕)。
inline LyricResult lyric_qq(const std::string& songMid) {
    const rta::net::HttpResponse resp = rta::net::http_post(
        pv_cover_host_url("https://u.y.qq.com/cgi-bin/musicu.fcg"), qq_build_lyric_body(songMid, true),
        { "Referer: https://y.qq.com/", "User-Agent: Mozilla/5.0" },
        "application/json", 15000);
    if (resp.status == 0) {
        LyricResult r; r.source = "qq";
        r.err = "qq lyric: 网络请求失败: " + resp.error;
        return r;
    }
    if (resp.status < 200 || resp.status >= 300) {
        LyricResult r; r.source = "qq";
        r.err = "qq lyric: HTTP " + std::to_string(resp.status);
        return r;
    }
    const std::string text(resp.body.begin(), resp.body.end());
    LyricResult r = parse_qq_lyric(text);
    if (!r.ok && r.err.find("缺少 req_1.data.lyric") != std::string::npos) {
        r.err += "(可能传了 file.media_mid 而非歌曲级 mid,或该曲确无歌词)";
    }
    return r;
}

// ---------------------------------------------------------------------------
// 注册表(P1.5):歌词统一入口(薄包装,内部复用上面的现有函数)+ 静态注册表
// ---------------------------------------------------------------------------

// 歌词句柄挑选(纯函数,离线可测):按候选数组顺序找第一个来自 source 且 songId 非空的
// 候选,返回其 songId。调用方(enrich)传入的 cands 已按匹配分从高到低排好,
// 所以「第一个」=「分数最高」,与 P1 的 ed_lyric_song_id 语义一致。
inline std::string pv_lyric_song_id(const std::vector<Candidate>& cands, const char* source) {
    for (const Candidate& c : cands)
        if (c.source == source && !c.songId.empty()) return c.songId;
    return "";
}

inline bool pv_lyric_is_placeholder(const std::string& lrc);

// QQ 歌词入口:从 cands 按顺序最多试 3 个歌曲级 mid → lyric_qq。跳过空/占位词结果，找不到句柄 = 不参与。
inline LyricResult lyric_qq_entry(const LyricRequest& rq, std::string& err) {
    err.clear();
    LyricResult r; r.source = "qq";
    int tried = 0;
    for (const Candidate& c : rq.cands) {
        if (c.source != "qq" || c.songId.empty()) continue;
        if (++tried > 3) break;
        LyricResult cur = lyric_qq(c.songId);
        if (!cur.err.empty()) err = cur.err;
        if (!cur.lrc.empty() && !pv_lyric_is_placeholder(cur.lrc)) return cur;
    }
    if (tried == 0) err.clear();
    return r;
}

// 网易歌词入口:从 cands 按顺序最多试 3 个数字 id → lyric_netease。跳过空/占位词结果，优先带译文候选。
inline LyricResult lyric_netease_entry(const LyricRequest& rq, std::string& err) {
    err.clear();
    LyricResult r; r.source = "netease";
    LyricResult firstHit;
    int tried = 0;
    for (const Candidate& c : rq.cands) {
        if (c.source != "netease" || c.songId.empty()) continue;
        const long long id = std::strtoll(c.songId.c_str(), nullptr, 10);
        if (id <= 0) continue;
        if (++tried > 3) break;
        LyricResult cur = lyric_netease(id);
        if (!cur.err.empty()) err = cur.err;
        if (!cur.lrc.empty() && !pv_lyric_is_placeholder(cur.lrc)) {
            if (!cur.translation.empty()) return cur;
            if (!firstHit.ok) firstHit = std::move(cur);
        }
    }
    if (firstHit.ok) return firstHit;
    if (tried == 0) err.clear();
    return r;
}

// lrclib 歌词入口:直接用元数据四件套走 get → search 回退(本源无句柄概念)。
inline LyricResult lyric_lrclib_entry(const LyricRequest& rq, std::string& err) {
    err.clear();
    const LyricResult r = lyric_lrclib(rq.title, rq.artist, rq.durationSec, rq.album);
    err = r.err;
    return r;
}

// ---------------------------------------------------------------------------
// 多源歌词链(P1,2026-10-27;用户 261027-05 E8:
//   「歌词最少也应该有网易云和 QQ 音乐两个重要源,如果你漏了 QQ 音乐,必须补上」)
//
// 为什么需要它:注册表里 qq 的 canLyric=true(lyric_qq 早已端到端验证),但没有任何调用方
// 按「多源一起比」的方式用它 —— 唯一的消费者 enrich.h 走 art_lyric_sources() 的
// 【逆序】(lrclib → netease → qq)且【见第一个成功就停】,于是 netease 一命中,QQ 永远
// 排不到。实测某曲 bestSource=netease 就是这个原因,不是 QQ 接口没接。
//
// 本链的语义(与用户钦定的优先级一致):
//   顺序 netease → qq → lrclib(LyricChainOpts::order 可覆盖);
//   每源自己解决句柄(搜索 songmid / 数字 id),句柄质量用 match.h 的 titleScore 门槛挡;
//   单源失败/404/解析异常只记录不中断(某个源 404 不能把整链打断);
//   全部源都没时间轴时,退而用第一个非空结果(纯文本也比没有强,界面会提示无时间轴);
//   任一带时间轴的命中立刻采纳(时间轴优先 —— 只有它能让歌词跟唱高亮)。
// ---------------------------------------------------------------------------

// LRC 是否带时间轴:至少一行 ^[mm:ss(.xx|:xx)]。窗口内外的脏标签不算。
inline bool pv_lrc_is_timed(const std::string& lrc) {
    for (size_t i = 0; i + 6 <= lrc.size(); ++i) {
        if (lrc[i] != '[') continue;
        size_t k = i + 1;
        int digits = 0;
        while (k < lrc.size() && lrc[k] >= '0' && lrc[k] <= '9' && digits < 3) { ++k; ++digits; }
        if (digits == 0 || k >= lrc.size() || lrc[k] != ':') continue;
        ++k;
        int sdig = 0;
        while (k < lrc.size() && lrc[k] >= '0' && lrc[k] <= '9' && sdig < 2) { ++k; ++sdig; }
        if (sdig != 2) continue;
        if (k >= lrc.size()) continue;
        if (lrc[k] == '.' || lrc[k] == ':') {
            ++k;
            int fdig = 0;
            while (k < lrc.size() && lrc[k] >= '0' && lrc[k] <= '9' && fdig < 3) { ++k; ++fdig; }
            if (fdig == 0) continue;
        }
        if (k < lrc.size() && lrc[k] == ']') return true;
    }
    return false;
}

// 2026-11-02（用户 261102-01 #2）：源站对"没有填词"的器乐曲会返回一句占位词，
//   各家措辞不同（「纯音乐，请欣赏」「此歌曲为没有填词的纯音乐，请您欣赏」「暂无歌词」…）。
//   旧逻辑只按"时间轴行数 1~3"猜，于是把占位词当歌词回给界面 —— 用户看到的就是
//   一首歌下面孤零零一行「纯音乐，请欣赏」，另一首（别的源给了真歌词）却正常。
//   判据改成**看内容**：命中任一占位特征且正文很短（< 60 字）才算占位词。
//   「很短」这个约束是必要的 —— 真歌词里出现"纯音乐"三个字（比如歌名/歌词内容）不能被误杀。
inline bool pv_lyric_is_placeholder(const std::string& lrc) {
    if (lrc.empty()) return true;
    std::string body;                       // 去掉 [mm:ss.xx] 时间标签后的正文
    body.reserve(lrc.size());
    for (size_t i = 0; i < lrc.size(); ) {
        if (lrc[i] == '[') {
            const size_t e = lrc.find(']', i);
            if (e != std::string::npos && e > i + 3 &&
                lrc.substr(i + 1, e - i - 1).find(':') != std::string::npos) {
                i = e + 1;
                continue;
            }
        }
        body.push_back(lrc[i]);
        ++i;
    }
    std::string t;                          // 压掉空白/标点，只留汉字与字母数字
    for (unsigned char c : body) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if ((c & 0xC0) == 0x80) { t.push_back((char)c); continue; }   // UTF-8 续字节原样留
        t.push_back((char)c);
    }
    // 长度/行数双闸：占位词永远是"一两行、且很短"。
    //   单看长度会误杀 —— 实测一段 6 行、共 72 个汉字、内含"纯音乐"三个字的真歌词
    //   正文只有 216 字节，光靠 240 字节阈值会被判成占位（这一条是单元测试逼出来的）。
    int lines = 0;
    for (char c : body) if (c == '\n') ++lines;
    lines += 1;
    if (t.size() > 90 || lines > 3) return false;
    // 直接写 UTF-8 字面量：用 \x 转义时 "\xE9" 后面紧跟 'F' 会被解析成 \xE9F（越界），极容易踩坑。
    static const char* kMarkers[] = {
        "纯音乐", "純音樂", "请欣赏", "没有填词", "无填词", "暂无歌词", "没有歌词", "此歌曲",
        "instrumental", "Instrumental", "INSTRUMENTAL",
        "インスト", "オフボーカル",
    };
    for (const char* m : kMarkers) if (t.find(m) != std::string::npos) return true;
    return false;
}

// 时间轴行数(统计用;与 pv_lrc_is_timed 同口径)
inline int pv_lrc_timed_lines(const std::string& lrc) {
    int n = 0;
    for (size_t p = 0; (p = lrc.find('[', p)) != std::string::npos; ) {
        const size_t e = lrc.find(']', p);
        if (e == std::string::npos || e <= p + 3) { ++p; continue; }
        const std::string tag = lrc.substr(p + 1, e - p - 1);
        if (tag.find(':') != std::string::npos &&
            tag.find_first_not_of("0123456789:.") == std::string::npos) ++n;
        p = e + 1;
    }
    return n;
}

// 该源是否必须先有源内句柄(歌曲级 mid / 数字 id)才能取词。
// lrclib 用元数据四件套直查,不需要句柄;新增的「只需要歌名」的源按 false 处理。
inline bool pv_lyric_needs_handle(const std::string& id) {
    return id == "qq" || id == "netease";
}

struct LyricSrcStat {
    std::string id;             // 源 id("netease"/"qq"/"lrclib")
    int  searched = 0;          // 是否为本源发过搜索
    int  calls    = 0;          // 歌词接口调用次数(同源多候选会计多次)
    int  hit      = 0;          // 拿到非空歌词(含无时间轴)
    int  hitTimed = 0;          // 其中带时间轴
    int  fail     = 0;          // 网络/HTTP/解析失败
    int  miss     = 0;          // 接口正常但无词(或无合格句柄)
    long long ms  = 0;          // 本源总耗时
    std::string err;            // 最后一条错误(短句,供诊断)
};

struct LyricChainOpts {
    std::vector<std::string> order;                      // 空 = 默认 {netease, qq, lrclib}(用户钦定)
    std::vector<std::string> altQueries;                 // 回退查询词变体（简繁转换 / 去版本 / feat 组合）
    const std::map<std::string, bool>* srcOn = nullptr;  // 设置页逐源开关(缺省 true)
    int    maxCandPerSource = 2;                         // 每源最多试几个候选(第一个词为空时继续)
    double minTitleScore    = 0.80;                      // 标题匹配门槛(match.h titleScore)
    // 带时间轴但只有 1-3 行的,通常是「此歌曲为没有填词的纯音乐,请您欣赏」这类占位词
    // (实测 QQ 对器乐曲就返回这一行)。这种命中不短路整链 —— 记下来当兜底,继续问后面的源,
    // 免得「前一个源给了占位词、后面源有真歌词」时永远拿占位词。
    int    minGoodLines     = 4;
};

struct LyricChainResult {
    bool ok = false;                 // 拿到非空歌词
    bool timed = false;              // 该歌词带时间轴
    int  timedLines = 0;
    LyricResult best;                // lrc / translation / source
    std::string err;                 // 汇总错误(空 = 各源都「合法无词」)
    std::string trace;               // "netease:timed qq:untimed lrclib:miss"
    std::vector<LyricSrcStat> stats; // 每源一次(顺序 = 尝试顺序)
};

// 前置声明:注册表定义在本文件更后面(它是「唯一事实源」,顺序=搜索优先级,
// 不好为了歌词链把它挪到前面),链里按 id 查描述符只借用它的声明。
inline const std::vector<ProviderDesc>& provider_registry();

// 单源:用已排好的候选调统一歌词入口。
inline LyricResult pv_chain_call(const ProviderDesc& pd, const LyricRequest& rq, std::string& err) {
    err.clear();
    LyricResult r = pd.lyric(rq, err);
    if (r.lrc.empty()) { r.ok = false; if (r.err.empty()) r.err = err; }
    if (r.source.empty()) r.source = pd.id;
    return r;
}

inline LyricChainResult lyric_chain(const std::string& title, const std::string& artist,
                                    const std::string& album, int durationSec,
                                    const std::vector<Candidate>& candsIn,
                                    const LyricChainOpts& opts) {
    LyricChainResult out;
    const std::vector<ProviderDesc>& reg = provider_registry();
    auto findDesc = [&reg](const std::string& id) -> const ProviderDesc* {
        for (const ProviderDesc& pd : reg) if (id == pd.id) return &pd;
        return nullptr;
    };
    std::vector<std::string> order = opts.order;
    if (order.empty()) order = { "netease", "qq", "lrclib" };

    const ParsedName pn = parse_track_metadata(artist, title);
    const std::string cleanArtist = parse_strip_artist_note(pn.artist);
    const std::string cleanTitle = pn.title.empty() ? title : pn.title;
    std::vector<std::string> queryVariants;
    auto pushQuery = [&](const std::string& qv) {
        if (!qv.empty() && std::find(queryVariants.begin(), queryVariants.end(), qv) == queryVariants.end())
            queryVariants.push_back(qv);
    };
    pushQuery(artist.empty() ? title : (artist + " " + title));
    pushQuery(cleanArtist.empty() ? cleanTitle : (cleanArtist + " " + cleanTitle));
    for (const std::string& aq : opts.altQueries) pushQuery(aq);
    if (!pn.feat.empty()) pushQuery(cleanTitle + " " + pn.feat);
    pushQuery(cleanTitle);

    LyricResult firstUntimed;                  // 兜底:有词但无时间轴
    bool haveUntimed = false;
    std::string firstUntimedSrc;
    LyricResult thinTimed;                     // 兜底:带时间轴但行数过少(占位词)
    int thinTimedLines = 0;
    std::string thinTimedSrc;
    LyricResult timedNoTrans;                  // 备选:带时间轴但无翻译，继续看后续源是否有双语译文
    bool haveTimedNoTrans = false;
    int timedNoTransLines = 0;

    for (const std::string& id : order) {
        if (rta::net::http_budget_expired()) break;
        const ProviderDesc* pd = findDesc(id);
        if (!pd || !pd->lyric) {
            if (!out.trace.empty()) out.trace += " ";
            out.trace += id + ":noimpl";
            continue;
        }
        const bool on = !opts.srcOn || opts.srcOn->count(id) == 0 || opts.srcOn->at(id);
        if (!on) {
            if (!out.trace.empty()) out.trace += " ";
            out.trace += id + ":off";
            continue;
        }
        LyricSrcStat st;
        st.id = id;
        const auto t0 = std::chrono::steady_clock::now();

        std::vector<Candidate> usable;
        const bool needHandle = pv_lyric_needs_handle(id);
        std::vector<Candidate> pool;
        if (needHandle) {
            for (const Candidate& c : candsIn)
                if (c.source == id && !c.songId.empty()) pool.push_back(c);
            auto filterUsable = [&](const std::vector<Candidate>& cpool) {
                std::vector<Candidate> normalized = cpool;
                for (Candidate& nc : normalized) {
                    std::string ncCore, ncFeat, ncVer;
                    parse_split_title_parts(nc.title, ncCore, ncFeat, ncVer);
                    if (!ncCore.empty()) {
                        nc.title = ncVer.empty() ? ncCore : (ncCore + " (" + ncVer + ")");
                    }
                }
                const std::vector<Scored> scored =
                    match_score_all(normalized, cleanTitle, cleanArtist, pn.feat, durationSec, pn.version);
                const int cap = opts.maxCandPerSource < 1 ? 1 : opts.maxCandPerSource;
                for (const Scored& s : scored) {
                    if ((int)usable.size() >= cap) break;
                    if (s.titleScore < opts.minTitleScore) break;
                    usable.push_back(cpool[s.idx]);
                }
            };
            if (!pool.empty()) filterUsable(pool);
            if (usable.empty() && pd->search) {
                for (const std::string& qTry : queryVariants) {
                    if (rta::net::http_budget_expired()) break;
                    std::string serr;
                    st.searched = 1;
                    std::vector<Candidate> gotPool = pd->search(qTry, serr);
                    if (!serr.empty()) st.err = serr;
                    if (!gotPool.empty()) {
                        for (auto& gc : gotPool) pool.push_back(gc);
                        filterUsable(gotPool);
                        if (!usable.empty()) break;
                    }
                }
            }
            if (usable.empty()) {
                st.miss = 1;
                if (st.err.empty())
                    st.err = pool.empty() ? "搜索无结果" : "候选标题不匹配(低于门槛,不烧歌词接口)";
                st.ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0).count();
                out.stats.push_back(st);
                if (!out.trace.empty()) out.trace += " ";
                out.trace += id + ":nohandle";
                continue;
            }
        }

        // 逐候选取词:优先带翻译的带轴歌词，无翻译的带轴歌词保留备选并继续问后面源。
        LyricResult got;
        const int tries = needHandle ? (int)usable.size() : 1;
        for (int i = 0; i < tries; ++i) {
            LyricRequest rq;
            rq.title = title; rq.artist = artist; rq.album = album; rq.durationSec = durationSec;
            if (needHandle) rq.cands.push_back(usable[(size_t)i]);
            std::string cerr;
            ++st.calls;
            const LyricResult r = pv_chain_call(*pd, rq, cerr);
            if (!r.lrc.empty()) {
                if (pv_lyric_is_placeholder(r.lrc)) {
                    ++st.miss;
                    continue;
                }
                if (got.lrc.empty() || (got.translation.empty() && !r.translation.empty())) {
                    got = r;
                }
                if (!got.translation.empty()) break;
            } else {
                if (!r.err.empty()) { st.err = r.err; ++st.fail; }
                else ++st.miss;
            }
        }
        st.ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - t0).count();

        // 占位词（「纯音乐，请欣赏」这类）不算命中：它会让界面以为"有歌词"，
        // 实际只显示一句"请欣赏"。丢掉它，让链路继续问后面的源，全链都只有占位词时
        // 如实回报"无歌词"，界面才会走自己的空态（2026-11-02 用户 261102-01 #2）。
        if (!got.lrc.empty() && pv_lyric_is_placeholder(got.lrc)) {
            st.miss = 1;
            if (!out.trace.empty()) out.trace += " ";
            out.trace += id + ":placeholder";
            out.stats.push_back(st);
            continue;
        }
        const bool timed = !got.lrc.empty() && pv_lrc_is_timed(got.lrc);
        const int gotLines = timed ? pv_lrc_timed_lines(got.lrc) : 0;
        if (!got.lrc.empty()) {
            st.hit = 1;
            if (timed) st.hitTimed = 1;
            if (!out.trace.empty()) out.trace += " ";
            out.trace += id + (timed ? (":timed" + std::to_string(gotLines)) : std::string(":untimed"));
            if (!got.translation.empty()) out.trace += "+tr";
            out.stats.push_back(st);
            const int need = opts.minGoodLines < 1 ? 1 : opts.minGoodLines;
            if (timed && gotLines >= need) {
                if (!got.translation.empty()) {
                    out.ok = true; out.timed = true;
                    out.timedLines = gotLines;
                    out.best = got;
                    return out;
                }
                if (!haveTimedNoTrans) {
                    haveTimedNoTrans = true;
                    timedNoTrans = got;
                    timedNoTransLines = gotLines;
                }
                continue;
            }
            if (timed) {                       // 占位词:记下来,继续问后面的源
                if (gotLines > thinTimedLines) {
                    thinTimed = got;
                    thinTimedLines = gotLines;
                    thinTimedSrc = id;
                }
                continue;
            }
            if (!haveUntimed) {
                firstUntimed = got;
                firstUntimedSrc = id;
                haveUntimed = true;
            }
            continue;                          // 无时间轴:继续问后面的源
        }
        if (st.miss == 0 && st.fail == 0) st.miss = 1;
        out.stats.push_back(st);
        if (!out.trace.empty()) out.trace += " ";
        out.trace += id + (st.fail > 0 ? ":fail" : ":miss");
    }

    if (haveTimedNoTrans) {
        out.ok = true;
        out.timed = true;
        out.best = timedNoTrans;
        out.timedLines = timedNoTransLines;
    } else if (thinTimedLines > 0) {                  // 只有占位词:用行数最多的那份兜底
        out.ok = true;
        out.timed = true;
        out.best = thinTimed;
        out.timedLines = thinTimedLines;
        out.trace += " => placeholder(" + thinTimedSrc + " " +
                     std::to_string(thinTimedLines) + "行)";
    } else if (haveUntimed) {                  // 全链无时间轴:用第一个非空结果兜底
        out.ok = true;
        out.timed = false;
        out.best = firstUntimed;
        out.timedLines = 0;
        out.trace += " => untimed(" + firstUntimedSrc + ")";
    } else {
        for (const LyricSrcStat& s : out.stats) {
            if (s.err.empty()) continue;
            if (!out.err.empty()) out.err += "; ";
            out.err += s.id + ": " + s.err;
        }
        if (out.err.empty()) out.err = "各源均无歌词";
        if (out.trace.find(":placeholder") != std::string::npos && out.err.find("各源均无歌词") != std::string::npos)
            out.err = "各源只有「纯音乐/暂无歌词」占位词（按无歌词处理）";
    }
    return out;
}

// 便捷重载:不带候选(纯元数据驱动;链内自己搜索取句柄)。
inline LyricChainResult lyric_chain(const std::string& title, const std::string& artist,
                                    const std::string& album, int durationSec,
                                    const LyricChainOpts& opts) {
    return lyric_chain(title, artist, album, durationSec, std::vector<Candidate>(), opts);
}

// 单源统计 → 一行 JSON(成功率由调用方按 calls/tried 自己算;这里给原始计数)
inline std::string lyric_src_stat_json(const LyricSrcStat& s) {
    std::ostringstream o;
    o << "{\"id\":\"" << pv_jesc(s.id) << "\""
      << ",\"searched\":" << s.searched
      << ",\"calls\":" << s.calls
      << ",\"hit\":" << s.hit
      << ",\"hitTimed\":" << s.hitTimed
      << ",\"fail\":" << s.fail
      << ",\"miss\":" << s.miss
      << ",\"ms\":" << s.ms
      << ",\"err\":\"" << pv_jesc(s.err) << "\"}";
    return o.str();
}

// 静态注册表(唯一事实源):顺序 = 搜索优先级。
//   dizzylab → qq → netease → itunes   (搜索链按正向遍历)
//   lrclib → netease → qq              (歌词链按【逆序】+ canLyric 过滤)
//
// dizzylab 排第一的理由(2026-10-22,见本源头注):曲库是同人为主(555/653),
// 目录名=「专辑 @ 社团」,而 QQ/网易/iTunes 对同人社团发行基本无条目 —— 它是这类
// 曲目的正解。⚠️ 排第一【不改变采纳门槛】:enrich_adopt 仍要求
// confident ‖ LLM pick≥0 ‖ top≥0.80,宁可拒采也不写错(宁缺毋错,§1.6.A P1.5 验收)。
//
// lrclib 挪到表尾后歌词链逆序仍是 lrclib→netease→qq(dizzylab canLyric=false 自动跳过),
// 与 P1 的固定歌词顺序完全一致 —— tests/test_metaproviders.cpp 有该顺序断言。
inline const std::vector<ProviderDesc>& provider_registry() {
    // 能力位(第三列)每一项都有实测依据,写在条目上方的注释里;填 false 的一律注明
    // 「未找到公开接口/实测无该字段」—— 不许拍脑袋填 true(用户 2026-10-27 要求核查)。
    static const std::vector<ProviderDesc> reg = {
        // ---- dizzylab(同人第一优先)----
        //   Cover ✅ cdn.dizzylab.net/media/cover/<catalog>.jpg!cover(本文件 616 行拼 URL)
        //   ArtistImage ✅ 2026-10-27 实测:GET /search/?s=<艺人> 的「用户」段卡片直接给
        //       cdn.dizzylab.net/media/avatars/<file>!cover(Khrisma → 68,713 B;AnnyJuly/熊青嵐/
        //       异象聚合 同样精确命中)。⚠️ 必须精确名匹配:炒饭→「铁棍山药炒饭」、
        //       MhT→「MHTWSNBB666」、洛天依→「超绝可爱洛天依」都是别人/粉丝号。
        //   ArtistBio ✅ 同一张卡片里的简介(实测 Khrisma:「月華社所属。东方/编曲/音游/…」)
        //   ArtistLink ✅ https://dizzylab.net/u/<id>
        //   Lyrics ❌ 站点无歌词接口(本文件头注已如实标注)
        //   TrackMeta ✅ 曲目表 title/artist/duration(parse_dizzylab_album)
        { "dizzylab", "dizzylab",
          pv_caps(ArtCap::Search, ArtCap::Cover, ArtCap::ArtistImage, ArtCap::ArtistBio,
                  ArtCap::ArtistLink, ArtCap::TrackMeta),
          search_dizzylab, nullptr, search_dizzylab_query },

        // ---- QQ 音乐 ----
        //   Cover ✅ y.gtimg.cn/music/photo_new/T002R800x800M000<album.mid>.jpg(281 行)
        //   ArtistImage ✅ 2026-10-27 实测:POST musicu.fcg search_type=1 歌手搜索 →
        //       singerMID + singerPic(蔡琴 17,197 B / TAMUSIC 49,625 B / 初音未来 23,951 B);
        //       singerPic 是 T001R150x150,换成 T001R300x300 同 id 可取更大图(实测 200)
        //   Lyrics ✅ GetPlayLyricInfo(已端到端验证,见 lyric_qq 上方注释)
        //   ArtistBio ❌ 无公开简介接口(歌手页只有 HTML,不含结构化简介)
        //   ArtistLink ✅ https://y.qq.com/n/ryqq/singer/<singerMID>
        { "qq", "QQ音乐",
          pv_caps(ArtCap::Search, ArtCap::Cover, ArtCap::ArtistImage, ArtCap::Lyrics,
                  ArtCap::ArtistLink, ArtCap::TrackMeta),
          search_qq, lyric_qq_entry, nullptr },

        // ---- 网易云 ----
        //   Cover ✅ album.picUrl(330 行)
        //   ArtistImage ✅ POST /api/search/get type=100 → artists[].picUrl(2026-10-27 实测:
        //       蔡琴 → p1.music.126.net/...jpg)。⚠️ 首个结果可能是粉丝号(「周杰伦.」有
        //       accountId),必须按名字精确匹配后再取图。
        //   Lyrics ✅ /api/song/lyric
        //   ArtistBio ❌ /api/artist/{id} 的 briefDesc 字段实测为空(周杰伦 id=6452 → "")，
        //       正文要 weapi 加密登录态 ⟹ 未找到公开接口,如实填 false
        //   ArtistLink ✅ https://music.163.com/#/artist?id=<id>
        { "netease", "网易云",
          pv_caps(ArtCap::Search, ArtCap::Cover, ArtCap::ArtistImage, ArtCap::Lyrics,
                  ArtCap::ArtistLink, ArtCap::TrackMeta),
          search_netease, lyric_netease_entry, nullptr },

        // ---- iTunes ----
        //   Cover ✅ artworkUrl100 → 1200x1200bb(386 行)
        //   ArtistImage ❌ 2026-10-27 实测 entity=musicArtist 的结果只有 artistName/
        //       artistLinkUrl/artistId/primaryGenreName,**没有 artwork 字段** ⟹ 填 false
        //   Lyrics ❌ 无歌词接口
        //   ArtistBio ❌ 无简介字段
        //   ArtistLink ✅ artistLinkUrl(实测 https://music.apple.com/us/artist/...)
        { "itunes", "iTunes",
          pv_caps(ArtCap::Search, ArtCap::Cover, ArtCap::ArtistLink, ArtCap::TrackMeta),
          search_itunes, nullptr, nullptr },

        // ---- lrclib ----
        //   只有歌词:无封面/无艺人图/无简介/无外链/无曲目搜索(不参与 Search 链)
        { "lrclib", "lrclib 歌词", pv_caps(ArtCap::Lyrics),
          nullptr, lyric_lrclib_entry, nullptr },

        // 2026-10-26（用户指出「元数据不是应该有 6 个数据库么」）：
        // Discogs 一直在元数据补全链里干活（enrich.h §6.5，genre 的 backfill 来源），
        // 但它**没有注册进本表** ⟹ 设置页看不到、/api/providers 不返回、用户也关不掉。
        // 2026-10-27 补全能力位(全部匿名实测):
        //   Cover ✅ GET /releases/{id} → images[].uri
        //   ArtistImage ✅ GET /artists/{id} → images[0].uri(蔡琴 600x600 / Liz Mitchell)
        //   ArtistBio ✅ 同一响应里的 profile(蔡琴:「Tsai Chin (Pinyin: Cài Qín) is a pop…」)
        //   ArtistLink ✅ uri(https://www.discogs.com/artist/<id>-<name>)
        //   TrackMeta ✅ release 的 title/year/label/format/genre/style
        //   Lyrics ❌；Search ❌(不做曲目搜索;/database/search 只在 discogs_versions 内部用)
        //   ⚠️ 匿名限频约 25 req/min ⟹ artwork.h 对 Discogs 单列节流,排在头像链最后
        { "discogs", "Discogs",
          pv_caps(ArtCap::Cover, ArtCap::ArtistImage, ArtCap::ArtistBio, ArtCap::ArtistLink,
                  ArtCap::TrackMeta),
          nullptr, nullptr, nullptr },

        // Official public MusicBrainz release search + Cover Art Archive front.
        // This is album artwork, not a song/lyrics/artist-image search adapter.
        { "musicbrainz", "MusicBrainz / Cover Art Archive", pv_caps(ArtCap::Cover),
          nullptr, nullptr, nullptr },
    };
    return reg;
}

} // namespace rta::meta
