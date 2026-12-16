#pragma once
// Pure path, folder, and filename identity parser for cloud-drive audio tracks.
// Keeps zero platform/Win32 headers so unit tests and core modules share one implementation.

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace rta::meta::cloud_path {

struct CloudPathIdentity {
    std::string artist;       // Clean release/album artist when determinable, else track artist or empty
    std::string albumArtist;  // Clean album-level artist (e.g. "Various Artists" on VA compilations)
    std::string album;        // Library album card name (peels disc/format subfolders)
    std::string cleanAlbum;   // Clean album title without leading artist prefix or rip/catalog noise
    std::string title;        // Clean extension-stripped filename or parsed track title
    std::string trackArtist;  // Parsed per-track artist if distinct or present in filename
    std::string trackTitle;   // Parsed per-track song title without track number/artist prefix
    std::string year;         // 4-digit year if reliably parsed from path/folder
    int discNo = 0;           // Parsed disc number from Disc N / CD N folder or album suffix
    int trackNo = 0;          // Parsed track number from leading NN filename prefix
    bool inferredFromFilename = false;
    bool genericCollection = false;
};

namespace detail {

inline size_t utf8_char_len(unsigned char c) {
    if (c < 0x80) return 1;
    if (c >= 0xF0) return 4;
    if (c >= 0xE0) return 3;
    if (c >= 0xC0) return 2;
    return 1;
}

inline unsigned long decode_cp(std::string_view s, size_t& i) {
    if (i >= s.size()) return 0;
    const unsigned char c = static_cast<unsigned char>(s[i]);
    const size_t n = utf8_char_len(c);
    if (n == 1 || i + n > s.size()) {
        ++i;
        return c;
    }
    unsigned long cp = (n == 2) ? (c & 0x1Fu) : (n == 3) ? (c & 0x0Fu) : (c & 0x07u);
    for (size_t k = 1; k < n; ++k) {
        const unsigned char cc = static_cast<unsigned char>(s[i + k]);
        if ((cc & 0xC0u) != 0x80u) {
            ++i;
            return c;
        }
        cp = (cp << 6) | (cc & 0x3Fu);
    }
    i += n;
    return cp;
}

inline void append_cp(std::string& out, unsigned long cp) {
    if (cp < 0x80u) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800u) {
        out += static_cast<char>(0xC0u | (cp >> 6));
        out += static_cast<char>(0x80u | (cp & 0x3Fu));
    } else if (cp < 0x10000u) {
        out += static_cast<char>(0xE0u | (cp >> 12));
        out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
        out += static_cast<char>(0x80u | (cp & 0x3Fu));
    } else {
        out += static_cast<char>(0xF0u | (cp >> 18));
        out += static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
        out += static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
        out += static_cast<char>(0x80u | (cp & 0x3Fu));
    }
}

inline std::string trim(std::string_view sv) {
    size_t b = 0, e = sv.size();
    while (b < e) {
        if (static_cast<unsigned char>(sv[b]) <= 0x20) { ++b; continue; }
        if (b + 3 <= e && sv.substr(b, 3) == "\xE3\x80\x80") { b += 3; continue; }
        if (b + 2 <= e && sv.substr(b, 2) == "\xC2\xA0") { b += 2; continue; }
        break;
    }
    while (e > b) {
        if (static_cast<unsigned char>(sv[e - 1]) <= 0x20) { --e; continue; }
        if (e >= b + 3 && sv.substr(e - 3, 3) == "\xE3\x80\x80") { e -= 3; continue; }
        if (e >= b + 2 && sv.substr(e - 2, 2) == "\xC2\xA0") { e -= 2; continue; }
        break;
    }
    return std::string(sv.substr(b, e - b));
}

inline std::string ascii_lower(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

inline unsigned long fold_cyrillic_in_latin(unsigned long cp) {
    switch (cp) {
        case 0x0410u: return 'A';
        case 0x0430u: return 'a';
        case 0x0412u: return 'B';
        case 0x0421u: return 'C';
        case 0x0441u: return 'c';
        case 0x0415u: return 'E';
        case 0x0435u: return 'e';
        case 0x041Du: return 'H';
        case 0x0406u: return 'I';
        case 0x0456u: return 'i';
        case 0x041Au: return 'K';
        case 0x043Au: return 'k';
        case 0x041Cu: return 'M';
        case 0x041Eu: return 'O';
        case 0x043Eu: return 'o';
        case 0x0420u: return 'P';
        case 0x0440u: return 'p';
        case 0x0422u: return 'T';
        case 0x0425u: return 'X';
        case 0x0445u: return 'x';
        case 0x0443u: return 'y';
        default: return cp;
    }
}

inline unsigned long compose_kana_dakuten(unsigned long base, unsigned long mark) {
    if (mark == 0x3099u) {
        if (base == 0x3046u) return 0x3094u;
        if (base == 0x30A6u) return 0x30F4u;
        const bool hiragana = (base >= 0x304Bu && base <= 0x307Bu);
        const bool katakana = (base >= 0x30ABu && base <= 0x30DBu);
        if (!hiragana && !katakana) return 0;
        const unsigned long b = hiragana ? base : (base - 0x60u);
        if ((b >= 0x304Bu && b <= 0x3061u && (b & 1u) == 1u) ||
            b == 0x3064u || b == 0x3066u || b == 0x3068u ||
            b == 0x306Fu || b == 0x3072u || b == 0x3075u || b == 0x3078u || b == 0x307Bu) {
            return base + 1u;
        }
    } else if (mark == 0x309Au) {
        if (base == 0x306Fu || base == 0x3072u || base == 0x3075u || base == 0x3078u || base == 0x307Bu ||
            base == 0x30CFu || base == 0x30D2u || base == 0x30D5u || base == 0x30D8u || base == 0x30DBu) {
            return base + 2u;
        }
    }
    return 0;
}

inline std::string fold_confusables(std::string_view sv) {
    bool hasLatin = false;
    for (unsigned char c : sv) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            hasLatin = true;
            break;
        }
    }
    std::vector<unsigned long> cps;
    cps.reserve(sv.size());
    for (size_t i = 0; i < sv.size();) {
        unsigned long cp = decode_cp(sv, i);
        if (cp == 0x2018u || cp == 0x2019u || cp == 0x02BCu || cp == 0xFF07u) cp = '\'';
        else if (cp == 0x201Cu || cp == 0x201Du) cp = '"';
        else if (cp == 0x2013u || cp == 0x2014u) cp = '-';
        else if (cp == 0x3000u || cp == 0x00A0u || (cp >= 0xF020u && cp <= 0xF029u)) cp = ' ';
        else if (hasLatin) cp = fold_cyrillic_in_latin(cp);
        if ((cp == 0x3099u || cp == 0x309Au) && !cps.empty()) {
            const unsigned long combined = compose_kana_dakuten(cps.back(), cp);
            if (combined != 0) {
                cps.back() = combined;
                continue;
            }
        }
        cps.push_back(cp);
    }
    std::string out;
    out.reserve(sv.size());
    for (unsigned long cp : cps) append_cp(out, cp);
    return trim(out);
}

inline std::string compact_key(std::string_view sv) {
    const std::string folded = fold_confusables(sv);
    std::string out;
    out.reserve(folded.size());
    for (size_t i = 0; i < folded.size();) {
        const unsigned char c = static_cast<unsigned char>(folded[i]);
        if (c < 0x80) {
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += static_cast<char>(c);
            else if (c >= 'A' && c <= 'Z') out += static_cast<char>(c - 'A' + 'a');
            ++i;
            continue;
        }
        const unsigned long cp = decode_cp(folded, i);
        if (cp >= 0xFF01u && cp <= 0xFF5Eu) {
            const char asc = static_cast<char>(cp - 0xFEE0u);
            if (std::isalnum(static_cast<unsigned char>(asc)))
                out += static_cast<char>(std::tolower(static_cast<unsigned char>(asc)));
            continue;
        }
        // Skip common fullwidth/CJK brackets & dashes in lookup keys
        if (cp == 0xFF08u || cp == 0xFF09u || cp == 0x3010u || cp == 0x3011u ||
            cp == 0x300Cu || cp == 0x300Du || cp == 0x300Eu || cp == 0x300Fu ||
            cp == 0x300Au || cp == 0x300Bu || cp == 0x3001u || cp == 0xFF0Cu ||
            cp == 0xFF1Au || cp == 0xFF06u || cp == 0x00B7u || cp == 0x30FBu) {
            continue;
        }
        append_cp(out, cp);
    }
    return out;
}

inline bool is_digits(std::string_view sv) {
    if (sv.empty()) return false;
    for (char c : sv) if (c < '0' || c > '9') return false;
    return true;
}

inline bool is_year4(std::string_view sv) {
    if (sv.size() != 4 || !is_digits(sv)) return false;
    const int y = (sv[0] - '0') * 1000 + (sv[1] - '0') * 100 + (sv[2] - '0') * 10 + (sv[3] - '0');
    return y >= 1800 && y <= 2100;
}

inline std::vector<std::string> split_dash_parts(std::string_view text) {
    std::vector<std::string> parts;
    size_t from = 0;
    for (;;) {
        const size_t pos = text.find(" - ", from);
        if (pos == std::string_view::npos) {
            parts.push_back(trim(text.substr(from)));
            break;
        }
        parts.push_back(trim(text.substr(from, pos - from)));
        from = pos + 3;
    }
    return parts;
}

inline std::string strip_audio_ext(std::string_view name) {
    const size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0) return std::string(name);
    const std::string ext = ascii_lower(name.substr(dot));
    static constexpr const char* kAudioExts[] = {
        ".dff", ".dsf", ".flac", ".wav", ".wave", ".mp3", ".m4a", ".mp4",
        ".alac", ".aac", ".ogg", ".opus", ".wv", ".ape", ".aiff", ".aif",
        ".wma", ".iso", ".cue"
    };
    for (const char* e : kAudioExts) {
        if (ext == e) return std::string(name.substr(0, dot));
    }
    return std::string(name);
}

inline bool parse_disc_folder(std::string_view seg, int& discOut) {
    discOut = 0;
    const std::string low = ascii_lower(fold_confusables(trim(seg)));
    const std::string key = compact_key(seg);
    if (low.empty()) return false;
    if (key == "dsf分轨" || key == "dff分轨" || key == "dsd分轨" || key == "flac分轨" ||
        key == "wav分轨" || key == "分轨" || key == "sacd" || key == "dsd" ||
        key == "flac" || key == "wav" || key == "dsf" || key == "dff" ||
        key == "ape" || key == "alac" || key == "mqa" || key == "hi-res" ||
        key == "hires" || key == "iso" || key == "extras" || key == "bonus" ||
        key == "24bit" || key == "2496" || key == "24192") {
        return true;
    }
    if (low.rfind("碟", 0) == 0 && low.size() <= 8) {
        const auto rest = trim(std::string_view(low).substr(3));
        if (is_digits(rest)) {
            discOut = std::atoi(rest.c_str());
            return discOut > 0 && discOut < 100;
        }
    }
    for (const char* prefix : { "disc", "cd", "disk", "sacd", "dvd" }) {
        const size_t plen = std::strlen(prefix);
        if (low.rfind(prefix, 0) != 0) continue;
        std::string rest = trim(std::string_view(low).substr(plen));
        if (!rest.empty() && (rest.front() == '-' || rest.front() == '_' || rest.front() == '#'))
            rest = trim(std::string_view(rest).substr(1));
        if (rest.empty()) return false;
        size_t d = 0;
        while (d < rest.size() && rest[d] >= '0' && rest[d] <= '9') ++d;
        if (d == 0 || d > 2) continue;
        const int num = std::atoi(std::string(rest.substr(0, d)).c_str());
        if (num <= 0 || num >= 100) continue;
        const std::string tail = trim(rest.substr(d));
        if (tail.empty() || tail.rfind("of ", 0) == 0 || tail.rfind("/", 0) == 0 || tail.rfind("of", 0) == 0) {
            discOut = num;
            return true;
        }
    }
    return false;
}

inline bool is_leading_rip_bracket(std::string_view rawInside) {
    const std::string inside = ascii_lower(trim(rawInside));
    if (inside.empty()) return false;
    if (is_digits(inside)) return true;
    // Dotted or dashed release dates like 2013.03.27 or 2022-05-23
    bool dateLike = true, hasSep = false, hasDigit = false;
    for (char c : inside) {
        if (c >= '0' && c <= '9') { hasDigit = true; continue; }
        if (c == '.' || c == '-') { hasSep = true; continue; }
        dateLike = false;
        break;
    }
    if (dateLike && hasSep && hasDigit) return true;
    // Event/catalog tags like c105, c104, m3-52, bacd-0001, lacm-4887
    if (inside.size() >= 3 && inside.size() <= 16) {
        if (inside[0] == 'c' && is_digits(std::string_view(inside).substr(1))) return true;
        if (inside.rfind("m3-", 0) == 0 && is_digits(std::string_view(inside).substr(3))) return true;
        const size_t dash = inside.find('-');
        if (dash >= 2 && dash <= 6 && dash + 2 <= inside.size() &&
            is_digits(std::string_view(inside).substr(dash + 1))) {
            bool alphaPrefix = true;
            for (size_t i = 0; i < dash; ++i) {
                if (inside[i] < 'a' || inside[i] > 'z') { alphaPrefix = false; break; }
            }
            if (alphaPrefix) return true;
        }
    }
    for (const char* sub : {
            "hi-res", "hires", "hi\xE3\x83\xBBres", "sacd", "bdmv", "decca",
            "mora", "qobuz", "flac", "wav", "dsd", "dsf", "lossless", "ototoy", "自购", " single"
        }) {
        if (inside.find(sub) != std::string::npos) return true;
    }
    for (const char* exact : { "eac", "web", "iso", "cd", "album", "single", "sense", "asl", "天使动漫", "纸片人", "百度网盘" }) {
        if (inside == exact) return true;
    }
    return false;
}

inline bool is_date_prefix_token(std::string_view sv) {
    if (is_year4(sv)) return true;
    // Strip optional enclosing parentheses like "(2018)"
    if (sv.size() == 6 && sv.front() == '(' && sv.back() == ')' && is_year4(sv.substr(1, 4))) return true;
    // Match "YYYY.MM.DD", "YYYY-MM-DD", "YYYY.MM", "YY.MM.DD"
    if (sv.size() >= 6 && sv.size() <= 10 && is_year4(sv.substr(0, 4)) &&
        (sv[4] == '.' || sv[4] == '-')) {
        for (size_t i = 5; i < sv.size(); ++i) {
            const char c = sv[i];
            if (!((c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
        }
        return true;
    }
    return false;
}

inline std::string strip_leading_tags_and_index(std::string s, bool stripDigits = true) {
    s = trim(fold_confusables(s));
    for (;;) {
        bool changed = false;
        if (s.rfind("【", 0) == 0) {
            const size_t close = s.find("】");
            if (close != std::string::npos && close + 3 < s.size()) {
                s = trim(std::string_view(s).substr(close + 3));
                changed = true;
            }
        } else if (!s.empty() && s.front() == '[') {
            const size_t close = s.find(']');
            if (close != std::string::npos && close + 1 < s.size() &&
                is_leading_rip_bracket(std::string_view(s).substr(1, close - 1))) {
                s = trim(std::string_view(s).substr(close + 1));
                changed = true;
            }
        } else if (!s.empty() && s.front() == '(') {
            const size_t close = s.find(')');
            if (close != std::string::npos && close + 1 < s.size() &&
                is_leading_rip_bracket(std::string_view(s).substr(1, close - 1))) {
                const auto rest = trim(std::string_view(s).substr(close + 1));
                if (!rest.empty() && rest.front() != '-') {
                    s = rest;
                    changed = true;
                }
            }
        }
        if (!changed) break;
    }
    if (stripDigits && s.size() >= 4) {
        size_t i = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
        if (i >= 1 && i <= 2 && i < s.size() && (s[i] == ' ' || s[i] == '.')) {
            const auto rest = trim(std::string_view(s).substr(i + 1));
            if (!rest.empty() && static_cast<unsigned char>(rest.front()) >= 0x41) {
                s = rest;
            }
        }
    }
    return trim(s);
}

inline std::string strip_leading_catalog_before_artist(std::string s) {
    s = strip_leading_tags_and_index(std::move(s), true);
    const size_t dash = s.find(" - ");
    if (dash == std::string::npos) return s;
    std::string left = trim(std::string_view(s).substr(0, dash));
    // Skip trailing role markers from consideration when detecting catalog codes
    size_t consumed = 0;
    auto skip_token = [&](size_t pos) -> size_t {
        size_t end = pos;
        while (end < left.size() && left[end] != ' ') ++end;
        return end;
    };
    size_t p = 0;
    int tokens = 0;
    while (p < left.size() && tokens < 2) {
        while (p < left.size() && left[p] == ' ') ++p;
        const size_t end = skip_token(p);
        if (end <= p) break;
        const std::string_view tok(left.data() + p, end - p);
        bool hasDigit = false, allCatalogChars = true, allUpperOrDigit = true;
        for (char c : tok) {
            const unsigned char uc = static_cast<unsigned char>(c);
            if (uc >= '0' && uc <= '9') hasDigit = true;
            if (!(std::isalnum(uc) || c == '-' || c == '.')) { allCatalogChars = false; break; }
            if (uc >= 'a' && uc <= 'z') allUpperOrDigit = false;
        }
        // Avoid eating artist names with digits like "015" unless uppercase/dash catalog OR pure >=5 digits
        const bool isCatalogTok = allCatalogChars && hasDigit && !is_year4(tok) &&
            ((tok.find('-') != std::string_view::npos) ||
             (allUpperOrDigit && tok.size() >= 2) ||
             (is_digits(tok) && (tok.size() >= 3 || tokens == 1)));
        if (!isCatalogTok) break;
        consumed = end;
        p = end;
        ++tokens;
    }
    if (consumed > 0 && consumed < left.size()) {
        const std::string rem = trim(std::string_view(left).substr(consumed));
        if (!rem.empty()) return rem + s.substr(dash);
    }
    return s;
}

inline bool is_generic_category(std::string_view seg) {
    const std::string s = trim(fold_confusables(seg));
    if (s.empty()) return true;
    std::string cleaned = s;
    for (const char* marker : { "（禁止外流）", "(禁止外流)" }) {
        const size_t p = cleaned.find(marker);
        if (p != std::string::npos) cleaned = trim(cleaned.substr(0, p));
    }
    const std::string key = compact_key(cleaned);
    if (key.empty()) return true;
    static constexpr const char* kExact[] = {
        "hifi", "hifi音乐固件软件", "acg", "acghiresamp", "acghiressacd", "hdhall",
        "个人演奏会录音", "古典cd抓轨", "华语sacd", "欧美sacd", "日韩sacd", "港台sacd",
        "摇滚sacd", "新世纪sacd", "古典sacd", "歌剧sacd", "民谣sacd", "爵士sacd",
        "电影原声sacd", "演唱会bd", "试听", "晶振pk", "小提琴", "大提琴", "钢琴",
        "sacd", "dsd", "hires", "music", "无损", "无损音乐", "精选", "合集",
        "va", "various", "variousartists", "群星", "未知艺人", "未知艺术家",
        "unknownartist", "unknownalbum", "未知专辑",
        "roon", "roonmusic", "ost", "ost1", "ost2", "arranges", "arrangealbums",
        "arrangeetc", "animesong", "偷来的歌", "整数作", "新作", "艾利和抓轨机音源",
        "01ost", "02evolution", "03arrangeetc", "singles", "misc", "旧作",
        "支援特典", "东方官作bgm", "学战都市"
    };
    for (const char* k : kExact) if (key == k) return true;
    if (key.rfind("roon", 0) == 0 && key.size() <= 8 && is_digits(std::string_view(key).substr(4))) return true;
    if (!s.empty() && s.front() == '!') return true;
    if (s.find("音乐合集") != std::string::npos || s.find("歌曲专辑") != std::string::npos ||
        s.find("角色歌") != std::string::npos || s.find("试听截至") != std::string::npos) return true;
    if (s.size() >= 3 && (s.rfind("『", 0) == 0 || s.rfind("「", 0) == 0)) return true;
    if (s.size() >= 6 && s.front() == '(' && s.back() == ')' && is_year4(std::string_view(s).substr(1, s.size() - 2))) return true;
    if (s.find(" - ") == std::string::npos && key.size() <= 24) {
        if (key.ends_with("sacd") || key.ends_with("hires") || key.ends_with("dsd")) return true;
    }
    if (s.size() >= 7 && is_year4(std::string_view(s).substr(0, 4)) &&
        s.substr(4) == "年") return true;
    return false;
}

inline bool is_various_artists(std::string_view credit) {
    const std::string k = compact_key(credit);
    return k == "va" || k == "various" || k == "variousartists" || k == "群星" || k == "合辑";
}

inline std::string strip_release_tail_noise(std::string title, std::string* yearOut = nullptr) {
    title = fold_confusables(trim(title));
    auto capture_year = [&](std::string_view piece) {
        if (!yearOut) return;
        for (size_t i = 0; i + 4 <= piece.size(); ++i) {
            if (is_year4(piece.substr(i, 4)) &&
                (i == 0 || !std::isdigit(static_cast<unsigned char>(piece[i - 1]))) &&
                (i + 4 == piece.size() || !std::isdigit(static_cast<unsigned char>(piece[i + 4])))) {
                const std::string cand(piece.substr(i, 4));
                if (yearOut->empty() || cand < *yearOut) *yearOut = cand;
            }
        }
    };
    auto has_year4_token = [&](std::string_view piece) -> bool {
        for (size_t i = 0; i + 4 <= piece.size(); ++i) {
            if (is_year4(piece.substr(i, 4)) &&
                (i == 0 || !std::isdigit(static_cast<unsigned char>(piece[i - 1]))) &&
                (i + 4 == piece.size() || !std::isdigit(static_cast<unsigned char>(piece[i + 4])))) {
                return true;
            }
        }
        return false;
    };
    auto is_year_range = [&](std::string_view sv) -> bool {
        return sv.size() == 9 && is_year4(sv.substr(0, 4)) && sv[4] == '-' && is_year4(sv.substr(5, 4));
    };
    auto looks_like_catalog_code = [&](std::string_view piece) -> bool {
        if (piece.empty() || piece.size() > 36) return false;
        size_t pos = 0;
        while (pos < piece.size()) {
            while (pos < piece.size() && (piece[pos] == ' ' || piece[pos] == ',')) ++pos;
            size_t end = pos;
            while (end < piece.size() && piece[end] != ' ' && piece[end] != ',') ++end;
            if (end > pos) {
                const auto tok = piece.substr(pos, end - pos);
                bool hasDigit = false, hasDotOrDash = false, allUpper = true, hasUpper = false;
                for (char c : tok) {
                    const unsigned char uc = static_cast<unsigned char>(c);
                    if (uc >= '0' && uc <= '9') hasDigit = true;
                    if (c == '.' || c == '-') hasDotOrDash = true;
                    if (uc >= 'A' && uc <= 'Z') hasUpper = true;
                    if (uc >= 'a' && uc <= 'z') allUpper = false;
                }
                if (is_digits(tok) && tok.size() >= 4) return true;
                if (hasDigit && (hasDotOrDash || (allUpper && hasUpper && tok.size() >= 3))) return true;
            }
            pos = end;
        }
        return false;
    };
    // Strip leading bracket tags / "YYYY." / "YYYY 港版 " in album segment when followed by content
    for (;;) {
        bool strippedHead = false;
        while (!title.empty() && (title.front() == '[' || title.rfind("【", 0) == 0 || title.front() == '(')) {
            size_t close = std::string::npos;
            size_t closeLen = 1;
            if (title.front() == '[') close = title.find(']');
            else if (title.front() == '(') close = title.find(')');
            else { close = title.find("】"); closeLen = 3; }
            if (close == std::string::npos || close + closeLen >= title.size()) break;
            const std::string inside = trim(std::string_view(title).substr(title.front() == '[' || title.front() == '(' ? 1 : 3,
                close - (title.front() == '[' || title.front() == '(' ? 1 : 3)));
            const std::string low = ascii_lower(inside);
            const bool metaTag = is_year4(inside) || is_year_range(inside) || is_digits(inside) ||
                low.find("sacd") != std::string::npos || low.find("dsd") != std::string::npos ||
                low.find("hi-res") != std::string::npos || low.find("flac") != std::string::npos ||
                low.find("iso") != std::string::npos || low.find("decca") != std::string::npos ||
                low.find("k2hd") != std::string::npos || low.find("xrcd") != std::string::npos;
            if (!metaTag) break;
            title = trim(title.substr(close + closeLen));
            capture_year(inside);
            strippedHead = true;
        }
        if (title.size() >= 6 && is_year4(std::string_view(title).substr(0, 4)) && title[4] == '.') {
            capture_year(std::string_view(title).substr(0, 4));
            title = trim(title.substr(5));
            strippedHead = true;
        } else if (title.size() >= 6 && is_year4(std::string_view(title).substr(0, 4)) && title[4] == ' ') {
            const std::string after = trim(std::string_view(title).substr(5));
            if (after.rfind("港版 ", 0) == 0 || after.rfind("日版 ", 0) == 0 ||
                after.rfind("台版 ", 0) == 0 || after.rfind("美版 ", 0) == 0 ||
                after.rfind("德版 ", 0) == 0 || after.rfind("欧版 ", 0) == 0 ||
                after.rfind("SACD ", 0) == 0 || after.rfind("sacd ", 0) == 0) {
                capture_year(std::string_view(title).substr(0, 4));
                title = trim(std::string_view(after).substr(after.find(' ') + 1));
                strippedHead = true;
            }
        }
        if (!strippedHead) break;
    }
    // Strip trailing release/edition/rip/catalog/year tokens repeatedly
    for (;;) {
        bool stripped = false;
        while (!title.empty() && (title.back() == ')' || title.back() == ']' || title.ends_with("】") || title.ends_with("）"))) {
            size_t open = std::string::npos;
            size_t closeLen = 1;
            if (title.back() == ')') open = title.find_last_of('(');
            else if (title.back() == ']') open = title.find_last_of('[');
            else if (title.ends_with("】")) { open = title.rfind("【"); closeLen = 3; }
            else if (title.ends_with("）")) { open = title.rfind("（"); closeLen = 3; }
            if (open == std::string::npos || open == 0) break;
            const size_t openLen = (title[open] == '(' || title[open] == '[') ? 1 : 3;
            const std::string inside = trim(std::string_view(title).substr(open + openLen, title.size() - open - openLen - closeLen));
            const std::string low = ascii_lower(inside);
            capture_year(inside);
            const bool isEditionOrMeta =
                is_year4(inside) || is_year_range(inside) || is_digits(inside) ||
                low.find("remaster") != std::string::npos || low.find("sacd") != std::string::npos ||
                low.find("dsd") != std::string::npos || low.find("dsf") != std::string::npos ||
                low.find("dff") != std::string::npos || low.find("iso") != std::string::npos ||
                low.find("shm") != std::string::npos || low.find("mfsl") != std::string::npos ||
                low.find("mofi") != std::string::npos || low.find("flac") != std::string::npos ||
                low.find("wav") != std::string::npos || low.find("ape") != std::string::npos ||
                low.find("mqa") != std::string::npos || low.find("k2hd") != std::string::npos ||
                low.find("xrcd") != std::string::npos || low.find("hqcd") != std::string::npos ||
                low.find("hi-res") != std::string::npos || low.find("hires") != std::string::npos ||
                low.find("hi\xE3\x83\xBBres") != std::string::npos ||
                low.find("mora") != std::string::npos || low.find("qobuz") != std::string::npos ||
                low.find("khz") != std::string::npos || low.find("bit") != std::string::npos ||
                low.find("expanded") != std::string::npos || low.find("deluxe") != std::string::npos ||
                low.find("anniversary") != std::string::npos || low.find("edition") != std::string::npos ||
                low.find("mixes") != std::string::npos || low.find("hybrid") != std::string::npos ||
                low.find("studio album") != std::string::npos || low.find("studi album") != std::string::npos ||
                low.find("box set") != std::string::npos || low.find("boxset") != std::string::npos ||
                low.find("disc") != std::string::npos || low.find("cd") != std::string::npos ||
                low.find("声道") != std::string::npos || low.find("港版") != std::string::npos ||
                low.find("日版") != std::string::npos || low.find("德版") != std::string::npos ||
                low.find("台版") != std::string::npos || low.find("美版") != std::string::npos ||
                low.find("欧版") != std::string::npos || low.find("限量") != std::string::npos ||
                low.find("首版") != std::string::npos || low.find("复刻") != std::string::npos ||
                low.find("再版") != std::string::npos || low.find("珍藏") != std::string::npos ||
                low.find("ver.") != std::string::npos || has_year4_token(inside) ||
                looks_like_catalog_code(inside);
            if (!isEditionOrMeta) break;
            if (low == "live" || low == "live!") break;
            title = trim(title.substr(0, open));
            stripped = true;
        }
        static constexpr const char* kSuffixWords[] = {
            "DSD_DISC", "DSD DFF", "DSD DSF", "DSD", "SACD", "2xSACD", "2xDisc", "3xDisc", "6xDisc", "7xDisc",
            "16xSACD", "SHM-CD", "SHM", "MFSL", "XRCD24", "XRCD", "K2HD", "HQCD", "MQA",
            "24bit 96KHz", "24bit", "96KHz", "192KHz", "24-96", "24-192", "ISO"
        };
        for (const char* tok : kSuffixWords) {
            const size_t tlen = std::strlen(tok);
            if (title.size() > tlen + 1 &&
                ascii_lower(std::string_view(title).substr(title.size() - tlen)) == ascii_lower(tok)) {
                const char prev = title[title.size() - tlen - 1];
                const bool afterBookClose = title.size() >= tlen + 3 &&
                    title.substr(title.size() - tlen - 3, 3) == "》";
                if (prev == ' ' || prev == ')' || prev == '.' || prev == ']' || afterBookClose) {
                    title = trim(title.substr(0, title.size() - tlen));
                    if (!title.empty() && title.back() == '.') title = trim(title.substr(0, title.size() - 1));
                    stripped = true;
                    break;
                }
            }
        }
        // Strip trailing label/year/region words without parens: "... 1993 港版 新艺宝2003" or "... 1976-1987"
        const size_t sp = title.rfind(' ');
        if (sp != std::string::npos && sp > 0) {
            const std::string last = trim(std::string_view(title).substr(sp + 1));
            const std::string lowLast = ascii_lower(last);
            bool stripTailWord = is_year4(last) || is_year_range(last) ||
                (lowLast.size() > 5 && is_year4(std::string_view(last).substr(last.size() - 4)) &&
                 (last[last.size() - 5] == '.' || static_cast<unsigned char>(last[last.size() - 5]) >= 0x80)) ||
                lowLast == "华纳限量版" || lowLast == "华纳" || lowLast == "新艺宝" ||
                lowLast == "限量版" || lowLast == "绝版sacd" || lowLast == "2碟" ||
                lowLast == "港版" || lowLast == "日版" || lowLast == "台版" ||
                lowLast == "sacd天碟系列";
            if (stripTailWord) {
                capture_year(last);
                title = trim(title.substr(0, sp));
                stripped = true;
            }
        }
        if (!stripped) break;
    }
    return trim(title);
}

inline bool is_pure_kana(std::string_view sv) {
    if (sv.empty()) return false;
    size_t count = 0;
    for (size_t i = 0; i < sv.size();) {
        const unsigned long cp = decode_cp(sv, i);
        if (cp == 0x30FCu || cp == 0x30FBu) continue;
        if ((cp >= 0x3041u && cp <= 0x309Fu) || (cp >= 0x30A1u && cp <= 0x30FFu)) {
            ++count;
            continue;
        }
        return false;
    }
    return count > 0;
}

inline bool is_ascii_stage_name(std::string_view sv) {
    if (sv.size() < 2) return false;
    size_t alpha = 0;
    for (unsigned char c : sv) {
        if (c >= 0x80) return false;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) ++alpha;
    }
    return alpha >= 2;
}

inline std::string clean_artist_credit(std::string s) {
    s = strip_leading_catalog_before_artist(std::move(s));
    s = strip_release_tail_noise(std::move(s));
    if (is_generic_category(s)) return {};
    int discTmp = 0;
    if (parse_disc_folder(s, discTmp)) return {};
    if (s.size() >= 7 && s.rfind("《", 0) == 0 && s.ends_with("》")) {
        s = trim(std::string_view(s).substr(3, s.size() - 6));
    }
    if (s.size() >= 3 && s.front() == '(' && s.back() == ')' && s.find('(', 1) == std::string::npos) {
        s = trim(std::string_view(s).substr(1, s.size() - 2));
    }
    // Strip trailing fullwidth/CJK collection markers glued onto artist folder names
    for (const char* marker : {
            "  Infinite BoxSet", " Infinite BoxSet", " BoxSet", " Box Set", "(BoxSet)", "(Box Set)",
            " Catalog Box Set", " Studi Albums", " Studio Albums", "(Studi Albums)", "(Studio Albums)",
            " 合集", " 交响曲全集", "：交響曲全集", "：交响曲全集", "：全集",
            "全专辑", "全集", "合集"
        }) {
        const size_t p = s.find(marker);
        if (p != std::string::npos && p > 0) {
            s = trim(s.substr(0, p));
            break;
        }
    }
    // Strip trailing bracketed alias like "KOKIA  [吉田亚纪子]" or "Namie Amuro  [安室奈美惠]"
    if (!s.empty() && s.back() == ']') {
        const size_t open = s.rfind('[');
        if (open != std::string::npos && open > 0) {
            const std::string prefix = trim(std::string_view(s).substr(0, open));
            if (!prefix.empty()) s = prefix;
        }
    }
    // Fold bilingual "STAGE_NAME カタカナ" or "カタカナ STAGE_NAME" (e.g. "YOASOBI ヨアソビ" -> "YOASOBI")
    if (const size_t sp = s.find(' '); sp != std::string::npos && sp > 0 && sp + 1 < s.size()) {
        const std::string left = trim(std::string_view(s).substr(0, sp));
        const std::string right = trim(std::string_view(s).substr(sp + 1));
        if (is_ascii_stage_name(left) && is_pure_kana(right)) s = left;
        else if (is_ascii_stage_name(right) && is_pure_kana(left)) s = right;
    }
    // Strip classical role annotations after comma: "Anna Moffo, soprano" -> "Anna Moffo"
    if (const size_t comma = s.find(','); comma != std::string::npos && comma + 1 < s.size()) {
        const std::string role = ascii_lower(trim(std::string_view(s).substr(comma + 1)));
        if (role == "soprano" || role == "tenor" || role == "baritone" || role == "bass" ||
            role == "mezzo-soprano" || role == "conductor" || role == "violin" || role == "piano" ||
            role == "cello" || role == "flute") {
            s = trim(s.substr(0, comma));
        }
    }
    if (is_generic_category(s) || is_date_prefix_token(s)) return {};
    bool hasRealLetter = false;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x80) {
            hasRealLetter = true;
            break;
        }
    }
    if (!hasRealLetter) return {};
    return trim(s);
}

struct ParsedFolderRelease {
    std::string artist;
    std::string album;
    std::string year;
    bool isVarious = false;
    bool isBoxset = false;
    bool isYearPrefixed = false; // "1979 - Eve" or "1963 - The Freewheelin'..."
};

inline ParsedFolderRelease parse_folder_segment(std::string_view raw) {
    ParsedFolderRelease out;
    std::string seg = strip_leading_catalog_before_artist(std::string(raw));
    if (seg.empty()) return out;
    // Normalize sanitized filename " Feat_ " back to " Feat. "
    for (const char* pat : { " Feat_ ", " feat_ ", " FEAT_ " }) {
        for (size_t pos = 0; (pos = seg.find(pat, pos)) != std::string::npos; pos += 7) {
            seg.replace(pos, 7, " Feat. ");
        }
    }
    const std::string lowSeg = ascii_lower(seg);
    out.isBoxset = lowSeg.find("boxset") != std::string::npos || lowSeg.find("box set") != std::string::npos ||
                   lowSeg.find("studi albums") != std::string::npos || lowSeg.find("studio albums") != std::string::npos ||
                   seg.find("合集") != std::string::npos || seg.find("全集") != std::string::npos ||
                   seg.find("全专辑") != std::string::npos;

    // Handle trailing fullwidth slash "Title／Artist" (e.g. "TVドラマ...「ビューティーMYジンセイ！」／樋口楓")
    // Only split on a fullwidth slash at bracket depth 0 so "[96kHz／24bit]" or "「A／B」" is never split!
    {
        std::string tailClean = strip_release_tail_noise(seg, &out.year);
        size_t fslash = std::string::npos;
        {
            int depth = 0;
            for (size_t i = 0; i < tailClean.size();) {
                const size_t pos = i;
                const unsigned long cp = decode_cp(tailClean, i);
                if (cp == '[' || cp == '(' || cp == 0x300Cu || cp == 0x300Eu || cp == 0x3010u || cp == 0x300Au) {
                    ++depth;
                } else if (cp == ']' || cp == ')' || cp == 0x300Du || cp == 0x300Fu || cp == 0x3011u || cp == 0x300Bu) {
                    if (depth > 0) --depth;
                } else if (cp == 0xFF0Fu && depth == 0) {
                    fslash = pos;
                }
            }
        }
        if (fslash != std::string::npos && fslash > 0 && fslash + 3 < tailClean.size()) {
            const std::string left = trim(std::string_view(tailClean).substr(0, fslash));
            const std::string right = trim(std::string_view(tailClean).substr(fslash + 3));
            const bool endsWithClose = left.ends_with("」") || left.ends_with("』") ||
                left.ends_with("》") || left.back() == ')' || left.back() == ']';
            const bool hasCue = endsWithClose || left.find("「") != std::string::npos ||
                left.find("『") != std::string::npos || left.find("OST") != std::string::npos ||
                left.find("OP") != std::string::npos || left.find("ED") != std::string::npos;
            const std::string candArt = hasCue && !is_digits(right) ? clean_artist_credit(right) : std::string();
            if (!candArt.empty()) {
                out.artist = candArt;
                std::string extractedAlbum = left;
                const size_t qClose = left.rfind("」");
                const size_t qOpen = qClose != std::string::npos ? left.rfind("「", qClose) : std::string::npos;
                if (qOpen != std::string::npos && qClose > qOpen + 3 &&
                    (left.find("OP") != std::string::npos || left.find("ED") != std::string::npos ||
                     left.find("SPCD") != std::string::npos || left.find("テーマ") != std::string::npos ||
                     left.find("主題歌") != std::string::npos || left.find("専輯") != std::string::npos ||
                     left.find("アルバム") != std::string::npos)) {
                    const std::string quoted = trim(std::string_view(left).substr(qOpen + 3, qClose - qOpen - 3));
                    if (!quoted.empty() && quoted.find("／") == std::string::npos) extractedAlbum = quoted;
                }
                out.album = strip_release_tail_noise(std::move(extractedAlbum), &out.year);
                if (!out.album.empty()) return out;
            }
        }
    }

    // Handle "[YYYY ]Artist《Album》" before splitting on " - " (protects hyphens inside 《...》)
    {
        std::string tailClean = strip_release_tail_noise(seg, &out.year);
        if (tailClean.ends_with("》") && tailClean.find("「") == std::string::npos) {
            const size_t open = tailClean.rfind("《");
            if (open != std::string::npos && open > 0 && open + 3 < tailClean.size() - 3) {
                std::string prefix = trim(std::string_view(tailClean).substr(0, open));
                if (prefix.size() >= 6 && is_year4(std::string_view(prefix).substr(0, 4)) && prefix[4] == ' ') {
                    if (out.year.empty()) out.year = prefix.substr(0, 4);
                    prefix = trim(std::string_view(prefix).substr(5));
                }
                const std::string candArtist = clean_artist_credit(prefix);
                const std::string inner = trim(std::string_view(tailClean).substr(open + 3, tailClean.size() - open - 6));
                if (!candArtist.empty() && !inner.empty()) {
                    out.artist = candArtist;
                    out.album = inner;
                    return out;
                }
            }
        }
    }

    const auto parts = split_dash_parts(seg);
    if (parts.size() >= 3 && is_year4(parts[1])) {
        // "Artist - 2002 - Album (Label.2002)"
        out.artist = clean_artist_credit(parts[0]);
        out.year = parts[1];
        std::string rest = parts[2];
        for (size_t i = 3; i < parts.size(); ++i) rest += " - " + parts[i];
        out.album = strip_release_tail_noise(std::move(rest), &out.year);
    } else if (parts.size() >= 2 && is_date_prefix_token(parts[0])) {
        // "1979 - Eve", "2011.02.18 - Zero no Kiseki...", "(2018) - ゼノブレイド2..."
        out.isYearPrefixed = true;
        out.year = (parts[0].size() == 6 && parts[0].front() == '(')
            ? parts[0].substr(1, 4)
            : parts[0].substr(0, 4);
        std::string rest = parts[1];
        for (size_t i = 2; i < parts.size(); ++i) rest += " - " + parts[i];
        out.album = strip_release_tail_noise(std::move(rest), &out.year);
    } else if (parts.size() == 2) {
        const std::string left = clean_artist_credit(parts[0]);
        std::string yearHint = out.year;
        const std::string rightClean = strip_release_tail_noise(parts[1], &yearHint);
        out.year = yearHint;
        if (is_various_artists(left)) {
            out.isVarious = true;
            out.artist = "Various Artists";
            out.album = rightClean.empty() ? parts[1] : rightClean;
        } else if (!left.empty()) {
            out.artist = left;
            out.album = rightClean.empty() ? parts[1] : rightClean;
        } else {
            out.album = strip_release_tail_noise(seg, &out.year);
        }
    } else if (parts.size() >= 3) {
        const std::string left = clean_artist_credit(parts[0]);
        if (is_various_artists(left)) {
            out.isVarious = true;
            out.artist = "Various Artists";
            std::string rest = parts[1];
            for (size_t i = 2; i < parts.size(); ++i) rest += " - " + parts[i];
            out.album = strip_release_tail_noise(std::move(rest), &out.year);
        } else {
            out.artist = left;
            std::string rest = parts[1];
            for (size_t i = 2; i < parts.size(); ++i) rest += " - " + parts[i];
            out.album = strip_release_tail_noise(std::move(rest), &out.year);
        }
    } else {
        // Check boxset without " - ": "The Doors  Infinite BoxSet..." or "【纸片人】宫崎骏 合集 12CD"
        if (out.isBoxset) {
            out.artist = clean_artist_credit(seg);
        } else {
            out.album = strip_release_tail_noise(seg, &out.year);
        }
    }
    return out;
}

inline void parse_filename_track(std::string_view filename, std::string_view artistHint,
                                 int& trackNoOut, std::string& trackArtistOut, std::string& trackTitleOut) {
    trackNoOut = 0;
    trackArtistOut.clear();
    trackTitleOut.clear();
    std::string stem = trim(fold_confusables(strip_audio_ext(filename)));
    if (stem.empty()) return;
    // Strip leading [Hi-res] etc.
    stem = strip_leading_tags_and_index(std::move(stem), false);
    // Strip optional disc-track prefix "1-01 " or "00 01 "
    if (stem.size() >= 5 && std::isdigit(static_cast<unsigned char>(stem[0])) && stem[1] == '-' &&
        std::isdigit(static_cast<unsigned char>(stem[2]))) {
        size_t i = 2;
        while (i < stem.size() && std::isdigit(static_cast<unsigned char>(stem[i]))) ++i;
        if (i < stem.size() && (stem[i] == ' ' || stem[i] == '.')) {
            trackNoOut = std::atoi(stem.substr(2, i - 2).c_str());
            stem = trim(std::string_view(stem).substr(i + 1));
        }
    } else {
        size_t i = 0;
        while (i < stem.size() && std::isdigit(static_cast<unsigned char>(stem[i]))) ++i;
        if (i >= 1 && i <= 3 && i < stem.size()) {
            const std::string_view after(stem.data() + i, stem.size() - i);
            if (after.rfind(" - ", 0) == 0) {
                trackNoOut = std::atoi(stem.substr(0, i).c_str());
                stem = trim(after.substr(3));
            } else if (after.rfind("-", 0) == 0 && after.size() > 1 && after[1] != '-') {
                trackNoOut = std::atoi(stem.substr(0, i).c_str());
                stem = trim(after.substr(1));
            } else if (after.rfind(". ", 0) == 0 || after.rfind(" ", 0) == 0 ||
                       (after[0] == '.' && after.size() > 1)) {
                const int maybe = std::atoi(stem.substr(0, i).c_str());
                // Avoid eating years/song numbers unless followed by non-digit or "00 01 ..."
                if (i <= 2 && maybe >= 0) {
                    trackNoOut = maybe;
                    stem = trim(after.substr(after[0] == '.' ? 1 : 0));
                }
            }
        }
    }
    if (!stem.empty() && stem.rfind("- ", 0) == 0) stem = trim(stem.substr(2));
    trackTitleOut = stem;

    const auto parts = split_dash_parts(stem);
    if (parts.size() >= 2) {
        const std::string leftKey = compact_key(parts[0]);
        const std::string rightKey = compact_key(parts.back());
        const std::string hintKey = compact_key(artistHint);
        if (!hintKey.empty() && leftKey == hintKey) {
            trackArtistOut = clean_artist_credit(parts[0]);
            std::string t = parts[1];
            for (size_t i = 2; i < parts.size(); ++i) t += " - " + parts[i];
            trackTitleOut = trim(t);
        } else if (!hintKey.empty() && parts.size() == 2 && rightKey == hintKey) {
            // "01 - The Mass - ERA"
            trackArtistOut = clean_artist_credit(parts[1]);
            trackTitleOut = trim(parts[0]);
        } else if (parts.size() == 2) {
            const std::string p0 = clean_artist_credit(parts[0]);
            const std::string p0Low = ascii_lower(p0);
            if (!p0.empty() && p0.front() == '#' &&
                (p0.size() == 1 || !std::isdigit(static_cast<unsigned char>(p0[1])))) {
                // Track formatted as "#Title - Artist1,Artist2" (e.g. "#Love - supercell,Ann,gaku")
                trackTitleOut = p0;
                const std::string p1 = clean_artist_credit(parts[1]);
                if (!p1.empty()) trackArtistOut = p1;
            } else if (!p0.empty() && p0Low != "unknown artist" && p0 != "未知艺人" &&
                p0Low.find("allegro") == std::string::npos && p0Low.find("adagio") == std::string::npos &&
                p0Low.find("andante") == std::string::npos && p0Low.find("presto") == std::string::npos &&
                p0Low.find("largo") == std::string::npos && p0Low.find("concerto") == std::string::npos &&
                p0Low.find("symphony") == std::string::npos) {
                trackArtistOut = p0;
                trackTitleOut = trim(parts[1]);
            }
        } else if (parts.size() >= 3 && is_year4(parts[1])) {
            trackArtistOut = clean_artist_credit(parts[0]);
            std::string t = parts[2];
            for (size_t i = 3; i < parts.size(); ++i) t += " - " + parts[i];
            trackTitleOut = trim(t);
        }
    }
}

inline bool has_unbalanced_cjk_closing(std::string_view seg) {
    int depthCorner = 0, depthDouble = 0, depthParen = 0, depthBracket = 0;
    for (size_t i = 0; i < seg.size();) {
        const unsigned long cp = decode_cp(seg, i);
        if (cp == 0x300Cu) ++depthCorner;
        else if (cp == 0x300Du) { if (--depthCorner < 0) return true; }
        else if (cp == 0x300Eu) ++depthDouble;
        else if (cp == 0x300Fu) { if (--depthDouble < 0) return true; }
        else if (cp == '(' || cp == 0xFF08u) ++depthParen;
        else if (cp == ')' || cp == 0xFF09u) { if (--depthParen < 0) return true; }
        else if (cp == '[') ++depthBracket;
        else if (cp == ']') { if (--depthBracket < 0) return true; }
    }
    return false;
}

inline bool is_edition_only_segment(std::string_view seg) {
    const std::string k = compact_key(seg);
    if (k.empty()) return false;
    static constexpr const char* kEditions[] = {
        "limitededition", "premiumedition", "deluxeedition", "specialedition",
        "expandededition", "collectorsedition", "anniversaryedition", "completeedition",
        "standardedition", "remasterededition", "japaneseedition", "firstpresslimitededition",
        "premiumeditionlimitededition", "limitededitionpremiumedition",
        "premiereditionsoundtrack", "premieredition", "collectorseditionsoundtrack",
        "originalsoundtrack", "originalsoundtrack1", "originalsoundtrack2", "originalsoundtrack3",
        "originalmotionpicturesoundtrack", "completesoundtrack", "completecollection"
    };
    for (const char* e : kEditions) {
        if (k == e) return true;
    }
    return k.starts_with("musicfrom") || k.starts_with("aselectionof");
}

inline bool is_soundtrack_or_box_container(std::string_view seg) {
    const std::string k = compact_key(seg);
    if (k.empty()) return false;
    if (k.find("soundtrack") != std::string::npos || k.find("specialbox") != std::string::npos ||
        k.find("thelosslesscollection") != std::string::npos || k.find("specialcontents") != std::string::npos ||
        k.find("originalsoundtrack") != std::string::npos || k.find("animesong") != std::string::npos) {
        return true;
    }
    const std::string low = ascii_lower(seg);
    return (low.find(" ost") != std::string::npos || low.ends_with("ost)") || low.ends_with("ost")) &&
           (low.find("box") != std::string::npos || low.find("special") != std::string::npos ||
            low.find("collection") != std::string::npos || low.find("and ") != std::string::npos);
}

} // namespace detail

inline CloudPathIdentity infer_cloud_path_identity(std::string_view relativePath) {
    CloudPathIdentity id;
    if (relativePath.rfind("@local/", 0) == 0) {
        const size_t sep = relativePath.find('/', 7);
        relativePath = sep == std::string_view::npos ? std::string_view{} : relativePath.substr(sep + 1);
    }
    std::vector<std::string> parts;
    for (size_t pos = 0; pos <= relativePath.size();) {
        const size_t slash = relativePath.find('/', pos);
        const auto part = detail::trim(slash == std::string_view::npos
            ? relativePath.substr(pos)
            : relativePath.substr(pos, slash - pos));
        if (!part.empty()) parts.push_back(part);
        if (slash == std::string_view::npos) break;
        pos = slash + 1;
    }
    if (parts.empty()) return id;

    const std::string filename = parts.back();
    parts.pop_back();
    id.title = detail::strip_audio_ext(filename);

    // Peel trailing disc / format folders (Disc 1, CD2, dsf分轨, etc.)
    while (parts.size() >= 2) {
        int disc = 0;
        if (!detail::parse_disc_folder(parts.back(), disc)) break;
        if (disc > 0 && id.discNo == 0) id.discNo = disc;
        parts.pop_back();
    }

    if (parts.empty()) {
        detail::parse_filename_track(filename, {}, id.trackNo, id.trackArtist, id.trackTitle);
        id.artist = id.trackArtist.empty() ? std::string("未知艺人") : id.trackArtist;
        id.album = "未知专辑";
        return id;
    }

    // Immediate album folder (after peeling Disc N / dsf分轨)
    const std::string leafDir = parts.back();
    id.album = leafDir;
    const auto leafParsed = detail::parse_folder_segment(leafDir);
    if (!leafParsed.year.empty()) id.year = leafParsed.year;

    // Strip generic/disc ancestors ABOVE leafDir when looking for artist / release context
    std::vector<std::string> ancestors;
    bool sawVariousAncestor = false;
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        int ignoredDisc = 0;
        if (detail::parse_disc_folder(parts[i], ignoredDisc)) {
            if (ignoredDisc > 0 && id.discNo == 0) id.discNo = ignoredDisc;
            continue;
        }
        if (detail::is_various_artists(parts[i])) {
            sawVariousAncestor = true;
            continue;
        }
        if (detail::is_generic_category(parts[i]) || detail::has_unbalanced_cjk_closing(parts[i]) ||
            detail::is_soundtrack_or_box_container(parts[i])) continue;
        // Skip parent folder if leaf album folder starts with the parent folder name ("HOPE , WISH" -> "HOPE , WISH disc1")
        const std::string ancK = detail::compact_key(parts[i]);
        const std::string leafK = detail::compact_key(leafDir);
        if (!ancK.empty() && leafK.size() > ancK.size() && leafK.starts_with(ancK)) continue;
        ancestors.push_back(parts[i]);
    }

    // Check if leafDir was explicitly "Artist - Album" vs reversed "Album - Artist" vs single name
    std::string chosenArtist = leafParsed.artist;
    std::string chosenAlbumArtist;
    std::string chosenCleanAlbum = leafParsed.album.empty() ? leafDir : leafParsed.album;
    if (!chosenArtist.empty() && detail::is_edition_only_segment(chosenCleanAlbum)) {
        chosenArtist.clear();
        chosenCleanAlbum = leafDir;
    }
    if (!chosenArtist.empty() && detail::has_unbalanced_cjk_closing(chosenArtist)) {
        chosenArtist.clear();
    }
    if (leafParsed.isVarious || sawVariousAncestor) chosenAlbumArtist = "Various Artists";

    // Inspect nearest non-generic ancestors from bottom up (release dir, boxset dir)
    for (auto it = ancestors.rbegin(); it != ancestors.rend(); ++it) {
        const auto ancParsed = detail::parse_folder_segment(*it);
        if (id.year.empty() && !ancParsed.year.empty()) id.year = ancParsed.year;
        if (!ancParsed.artist.empty()) {
            const std::string ancKey = detail::compact_key(ancParsed.artist);
            // Detect reversed "Album - Artist" leaf dir: "Violator - Depeche Mode" under "Depeche Mode - 1990 - Violator"
            const auto leafParts = detail::split_dash_parts(detail::strip_leading_catalog_before_artist(leafDir));
            if (leafParts.size() == 2 && detail::compact_key(leafParts[1]) == ancKey &&
                detail::compact_key(leafParts[0]) != ancKey) {
                chosenArtist = ancParsed.artist;
                chosenCleanAlbum = detail::strip_release_tail_noise(leafParts[0]);
                break;
            }
            if (chosenArtist.empty() || (!ancParsed.isYearPrefixed && ancParsed.isBoxset &&
                detail::compact_key(chosenArtist) == ancKey)) {
                chosenArtist = ancParsed.artist;
                break;
            }
            if (!ancParsed.isBoxset && !ancParsed.isYearPrefixed && chosenArtist.empty()) {
                chosenArtist = ancParsed.artist;
                break;
            }
        }
    }

    // Fallback when leaf folder has only 1 part (no " - ") and nearest non-generic ancestor is an artist folder
    // (preserves "藏品/第二张 & Live/同名.wav" -> artist="藏品", album="第二张 & Live")
    if (chosenArtist.empty() && !ancestors.empty()) {
        const auto& nearest = ancestors.back();
        const auto nearestParsed = detail::parse_folder_segment(nearest);
        if (!nearestParsed.artist.empty()) {
            chosenArtist = nearestParsed.artist;
        } else if (!nearestParsed.isYearPrefixed && !nearestParsed.isBoxset &&
                   detail::split_dash_parts(nearest).size() == 1 && !detail::is_generic_category(nearest)) {
            chosenArtist = detail::clean_artist_credit(nearest);
        }
    }

    // Extract track-level hints and recover artist from track filename if still missing
    detail::parse_filename_track(filename, chosenArtist, id.trackNo, id.trackArtist, id.trackTitle);
    if (chosenArtist.empty() && !id.trackArtist.empty() && !detail::is_various_artists(id.trackArtist)) {
        chosenArtist = id.trackArtist;
        id.inferredFromFilename = true;
    }

    if (chosenAlbumArtist.empty()) chosenAlbumArtist = chosenArtist;
    if (chosenArtist.empty()) {
        id.genericCollection = leafParsed.isVarious || sawVariousAncestor || detail::is_generic_category(leafDir);
        chosenArtist = id.genericCollection ? std::string("Various Artists") : std::string("未知艺人");
    }

    id.artist = chosenArtist;
    id.albumArtist = chosenAlbumArtist.empty() ? chosenArtist : chosenAlbumArtist;
    id.cleanAlbum = chosenCleanAlbum;
    return id;
}

// Extract the drive-relative path from cloud URIs ("rlcloud://<sourceId>/rel", "@baidu/acc/rel", "@local/bind/rel").
inline std::string cloud_relative_from_uri(std::string_view uri) {
    if (uri.empty()) return {};
    if (uri.rfind("rlcloud://", 0) == 0) {
        const size_t slash = uri.find('/', 10);
        if (slash == std::string_view::npos) return {};
        return std::string(uri.substr(slash + 1));
    }
    if (uri.front() == '@') {
        const size_t firstSlash = uri.find('/');
        if (firstSlash == std::string_view::npos) return {};
        const size_t secondSlash = uri.find('/', firstSlash + 1);
        if (secondSlash == std::string_view::npos) return {};
        return std::string(uri.substr(secondSlash + 1));
    }
    return std::string(uri);
}

// Normalize a cloud directory path so trailing disc/format subfolders (Disc 1, CD2, dsf分轨) merge under the parent album key.
inline std::string strip_disc_subfolders_from_dir(std::string_view dir) {
    std::string out(dir);
    while (!out.empty() && (out.back() == '/' || out.back() == '\\')) out.pop_back();
    for (;;) {
        const size_t slash = out.find_last_of("/\\");
        if (slash == std::string::npos || slash == 0) break;
        const std::string_view leaf(out.data() + slash + 1, out.size() - slash - 1);
        // Never peel the "rlcloud://<sourceId>" or "@driver/account" prefix itself
        if (out.rfind("rlcloud://", 0) == 0 && out.find('/', 10) == slash) break;
        if (out.front() == '@' && out.find('/', 1) == slash) break;
        int discTmp = 0;
        if (!detail::parse_disc_folder(leaf, discTmp)) break;
        out.resize(slash);
        while (!out.empty() && (out.back() == '/' || out.back() == '\\')) out.pop_back();
    }
    return detail::ascii_lower(out);
}

// Sanitize a raw artist/avatar label (e.g. from directory names or legacy cloud-library.json) without breaking "Band - name".
inline std::string clean_avatar_label(std::string_view raw) {
    const std::string folded = detail::fold_confusables(raw);
    if (folded.empty() || detail::is_generic_category(folded) || detail::is_various_artists(folded) ||
        detail::is_year4(folded) || detail::has_unbalanced_cjk_closing(folded) ||
        detail::is_soundtrack_or_box_container(folded)) {
        return {};
    }
    int discTmp = 0;
    if (detail::parse_disc_folder(folded, discTmp)) return {};

    const auto parsed = detail::parse_folder_segment(folded);
    if (parsed.isYearPrefixed) return {};
    const std::string strippedCatalog = detail::strip_leading_catalog_before_artist(folded);
    const std::string strippedTail = detail::strip_release_tail_noise(folded);
    const auto parts = detail::split_dash_parts(strippedCatalog);
    const bool hasReleaseCue = (strippedCatalog != folded) || (strippedTail != folded) ||
        parsed.isBoxset || (parts.size() >= 3 && detail::is_year4(parts[1])) ||
        folded.find('[') != std::string_view::npos || folded.find('(') != std::string_view::npos;
    if (hasReleaseCue && !parsed.artist.empty()) {
        return parsed.artist;
    }
    if (parts.size() == 1) {
        return detail::clean_artist_credit(folded);
    }
    return detail::trim(folded);
}

} // namespace rta::meta::cloud_path
