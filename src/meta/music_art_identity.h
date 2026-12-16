#pragma once
// Included by artwork.h after the UTF-8 name comparison helpers.

struct ArtMusicIdentity {
    std::string artist, album, searchTitle;
    std::string catalog;
    std::set<std::string> editions;
};

inline bool art_release_year(const std::string& value) {
    return value.size() == 4 && value.find_first_not_of("0123456789") == std::string::npos &&
        value >= "1800" && value <= "2100";
}

inline bool art_generic_credit(const std::string& name) {
    const auto key = art_name_key(name);
    static const std::set<std::string> headings{
        "华语sacd", "欧美sacd", "日韩sacd", "港台sacd", "古典sacd", "摇滚sacd", "新世纪sacd",
        "爵士sacd", "歌剧sacd", "民谣sacd", "电影原声sacd", "古典cd抓轨", "演唱会bd",
        "acg", "acghiresamp", "acghiressacd", "hdhall", "hifi", "hires", "music",
        "sacd", "dsd", "无损", "无损音乐", "精选", "合集", "试听",
        "未知艺人", "未知艺术家", "unknownartist", "variousartists", "various", "va", "群星"
    };
    return key.empty() || headings.count(key) != 0;
}

inline std::vector<std::string> art_dash_parts(const std::string& text) {
    std::vector<std::string> parts;
    size_t from = 0;
    for (size_t end = text.find(" - "); end != std::string::npos; end = text.find(" - ", from)) {
        parts.push_back(art_trim_name(text.substr(from, end - from)));
        from = end + 3;
    }
    parts.push_back(art_trim_name(text.substr(from)));
    return parts;
}

inline bool art_has_han(const std::string& text) {
    for (size_t pos = 0; pos < text.size();) {
        const auto cp = match_detail::mf_decode(text, pos);
        if (cp >= 0x3400 && cp <= 0x9fff) return true;
    }
    return false;
}

inline std::string art_release_key(const std::string& raw) {
    auto title = art_norm_name(raw);
    while (!title.empty() && (title.back() == '?' || title.back() == '!')) title.pop_back();
    std::replace_if(title.begin(), title.end(), [](char c) {
        return c == '(' || c == ')' || c == '[' || c == ']';
    }, ' ');
    return art_name_key(title);
}

inline bool art_release_credit_matches(const std::string& expected, const std::string& candidate) {
    const auto stripVoiceOrInstrumentRole = [](std::string name) {
        const auto comma = name.rfind(',');
        if (comma == std::string::npos || comma == 0) return name;
        const auto role = art_norm_name(name.substr(comma + 1));
        for (const char* suffix : {
            "soprano", "mezzo-soprano", "contralto", "alto", "tenor", "baritone", "bass",
            "violin", "viola", "cello", "piano", "harpsichord", "organ", "flute",
            "oboe", "clarinet", "trumpet", "horn", "conductor", "guitar"
        }) {
            if (role == suffix) return art_trim_name(name.substr(0, comma));
        }
        return name;
    };
    const auto creditKey = [&](const std::string& name) {
        const auto trimmed = art_norm_name(stripVoiceOrInstrumentRole(name));
        if (trimmed.starts_with("the ") && trimmed.find(' ', 4) != std::string::npos)
            return art_release_key(trimmed.substr(4));
        return art_release_key(trimmed);
    };
    const auto stripParenAlias = [](const std::string& name) -> std::string {
        const auto p = name.find_last_of('(');
        if (p != std::string::npos && p > 0 && name.back() == ')') {
            return art_trim_name(name.substr(0, p));
        }
        return {};
    };
    const auto wanted = creditKey(expected);
    if (wanted.empty()) return false;
    auto checkSingle = [&](const std::string& token) {
        const auto t = art_trim_name(token);
        if (t.empty()) return false;
        if (wanted == creditKey(t)) return true;
        const auto alt = stripParenAlias(t);
        return !alt.empty() && wanted == creditKey(alt);
    };
    if (checkSingle(candidate)) return true;
    for (size_t start = 0; start < candidate.size();) {
        const size_t sep = candidate.find_first_of("/;", start);
        const auto piece = sep == std::string::npos ? candidate.substr(start) : candidate.substr(start, sep - start);
        if (checkSingle(piece)) return true;
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    return false;
}

inline std::string art_album_edition(std::string value) {
    auto key = art_name_key(value);
    if (key == "expandededition") return "expanded";
    if (key == "deluxeedition") return "deluxe";
    static constexpr const char* markers[]{
        "anniversary", "remaster", "remix", "mixes", "expanded", "deluxe",
        "mono", "stereo", "live", "atmos", "soundtrack", "港版", "日版", "复刻"
    };
    for (const auto* marker : markers) if (key.find(marker) != std::string::npos) return key;
    return {};
}

inline void art_parse_release_title(ArtMusicIdentity& identity) {
    auto title = identity.album;
    while (!title.empty() && (title.back() == ')' || title.back() == ']')) {
        const char open = title.back() == ')' ? '(' : '[';
        const auto pos = title.find_last_of(open);
        if (pos == std::string::npos || pos == 0) break;
        const auto value = art_trim_name(title.substr(pos + 1, title.size() - pos - 2));
        const auto number = value.size() >= 6 && value.size() <= 13 &&
                            value.find_first_not_of("0123456789") == std::string::npos;
        if (number && identity.catalog.empty()) identity.catalog = value;
        else if (const auto edition = art_album_edition(value); !edition.empty()) identity.editions.insert(edition);
        else {
            const auto key = art_name_key(value);
            if (key != "sacd" && key != "iso" && key != "dsd" && key != "flac" &&
                key != "dsf" && key != "dff" && !art_release_year(value)) break;
            if (!art_release_year(value)) identity.editions.insert(key);
        }
        title = art_trim_name(title.substr(0, pos));
    }
    if (!identity.catalog.empty() && art_has_han(title)) {
        // Bilingual catalog filenames often append a Latin translation,
        // original year, region and label. A catalog number is still required
        // to verify that exact release after using the native short title.
        size_t end = 0;
        while (end < title.size() && static_cast<unsigned char>(title[end]) >= 0x80) ++end;
        if (end > 0 && end < title.size() && title[end] == ' ') title.resize(end);
    }
    identity.searchTitle = title.empty() ? identity.album : title;
}

inline ArtMusicIdentity art_music_identity(const std::string& rawAlbum, const std::string& rawArtist) {
    ArtMusicIdentity identity;
    identity.artist = art_trim_name(rawArtist);
    identity.album = art_trim_name(rawAlbum);
    const auto albumParts = art_dash_parts(identity.album);
    const auto artistParts = art_dash_parts(identity.artist);
    if (identity.album.empty() && artistParts.size() == 2) {
        const auto separator = artistParts[0].find(' ');
        const auto edition = art_release_key(artistParts[1]);
        if (separator != std::string::npos && separator >= 1 && separator <= 3 &&
            artistParts[0].substr(0, separator).find_first_not_of("0123456789") == std::string::npos &&
            edition.find("sacd") != std::string::npos) {
            const auto dateStart = artistParts[1].find("(");
            if (dateStart != std::string::npos && dateStart + 5 < artistParts[1].size() &&
                artistParts[1][dateStart + 5] == ')' && art_release_year(artistParts[1].substr(dateStart + 1, 4))) {
                identity.artist = art_trim_name(artistParts[0].substr(separator + 1));
            }
        }
    }
    if (artistParts.size() == 3 && art_release_year(artistParts[1]) &&
        albumParts.size() > 1 && art_name_same_loose(artistParts[0], albumParts[0])) {
        const auto sourceAlbum = art_name_key(artistParts[2]);
        const auto actualAlbum = art_name_key(albumParts[1]);
        if (!actualAlbum.empty() && (sourceAlbum.starts_with(actualAlbum) || actualAlbum.starts_with(sourceAlbum)))
            identity.artist = artistParts[0];
        else {
            const auto stem = artistParts[2].find(" (");
            if (stem != std::string::npos &&
                actualAlbum.starts_with(art_name_key(artistParts[2].substr(0, stem))))
                identity.artist = artistParts[0];
        }
    }
    if (artistParts.size() == 2 && albumParts.size() == 3 &&
        art_release_year(artistParts[0]) && artistParts[0] == albumParts[1] &&
        art_release_key(artistParts[1]) == art_release_key(albumParts[2]) && !art_generic_credit(albumParts[0])) {
        identity.artist = albumParts[0];
        identity.album = albumParts[2];
    }
    if (artistParts.size() == 2 && albumParts.size() == 2 && art_release_credit_matches(artistParts[0], albumParts[0])) {
        const auto sourceTitle = art_norm_name(artistParts[1]);
        const auto albumTitle = art_norm_name(albumParts[1]);
        if (sourceTitle.starts_with(albumTitle + " ") && sourceTitle.size() >= albumTitle.size() + 8) {
            const auto tail = sourceTitle.substr(albumTitle.size() + 1);
            if (art_release_year(tail.substr(0, 4)) && tail.substr(4).starts_with(" (") && tail.ends_with(')'))
                identity.artist = albumParts[0];
        }
    }
    if (albumParts.size() > 1 && !art_generic_credit(albumParts[0])) {
        const bool sameCredit = art_name_same_loose(albumParts[0], identity.artist);
        const bool yearPrefix = albumParts[0].size() == 4 &&
            albumParts[0].find_first_not_of("0123456789") == std::string::npos;
        const bool splitCatalog = !identity.artist.empty() && art_generic_credit(identity.artist) && !yearPrefix &&
            ((art_has_han(albumParts[0]) && !albumParts[1].empty()) ||
             art_has_han(albumParts[1]));
        if (sameCredit || splitCatalog) {
            identity.artist = sameCredit ? identity.artist : albumParts[0];
            identity.album = identity.album.substr(identity.album.find(" - ") + 3);
        }
    }
    if (art_generic_credit(identity.artist)) identity.artist.clear();
    art_parse_release_title(identity);
    return identity;
}

inline bool art_release_matches(const ArtMusicIdentity& wanted, const std::string& candidate) {
    ArtMusicIdentity found;
    found.album = art_trim_name(candidate);
    art_parse_release_title(found);
    if (!wanted.catalog.empty() || !found.catalog.empty()) return wanted.catalog == found.catalog &&
        art_release_key(wanted.searchTitle) == art_release_key(found.searchTitle);
    return wanted.editions == found.editions && art_release_key(wanted.searchTitle) == art_release_key(found.searchTitle);
}

inline bool art_original_mastering(const std::string& tag) {
    return tag.find("remaster") != std::string::npos && tag.find("remix") == std::string::npos &&
        tag.find("mixes") == std::string::npos && tag.find("live") == std::string::npos &&
        tag.find("anniversary") == std::string::npos && tag.find("deluxe") == std::string::npos &&
        tag.find("expanded") == std::string::npos && tag.find("version") == std::string::npos &&
        tag.find("alternate") == std::string::npos && tag.find("demo") == std::string::npos;
}

// Only describes a possible original-album query. Callers must verify the
// release group with recording evidence before using its picture.
inline std::string art_album_graphic_base(const ArtMusicIdentity& identity) {
    if (identity.catalog.empty() && identity.editions.empty()) return {};
    for (const auto& tag : identity.editions) {
        if (tag == "sacd" || tag == "iso" || tag == "dsd" || tag == "flac" ||
            tag == "dsf" || tag == "dff" || tag == "港版" || tag == "日版") continue;
        if (!art_original_mastering(tag)) return {};
    }
    return identity.searchTitle;
}

inline bool art_recording_mastering_alias(const ArtMusicIdentity& wanted, const std::string& candidateAlbum) {
    if (wanted.album.empty() || !wanted.catalog.empty() || !wanted.editions.empty()) return false;
    const auto release = art_music_identity(candidateAlbum, wanted.artist);
    const auto title = art_album_graphic_base(release);
    return !title.empty() && release.catalog.empty() &&
        art_release_key(wanted.searchTitle) == art_release_key(title);
}

inline std::string art_recording_without_mastering(const std::string& title) {
    const auto hyphen = title.rfind(" - ");
    if (hyphen != std::string::npos && art_original_mastering(art_release_key(title.substr(hyphen + 3))))
        return art_trim_name(title.substr(0, hyphen));
    if (!title.empty() && (title.back() == ')' || title.back() == ']')) {
        const auto marker = title.rfind(title.back() == ')' ? '(' : '[');
        if (marker != std::string::npos && marker > 0 &&
                art_original_mastering(art_release_key(title.substr(marker + 1, title.size() - marker - 2))))
            return art_trim_name(title.substr(0, marker));
    }
    return title;
}

// Cloud master/studio cover match (enabled only when opts.allowCloudMasterFallback is true):
// accepts canonical studio artwork when a cloud rip carries edition/region suffixes, "&"/"and" spelling,
// or classical "Composer: Work Title" prefixes not present in the other catalog's formatting.
inline bool art_cloud_release_matches(const ArtMusicIdentity& wanted, const std::string& candidate) {
    if (art_release_matches(wanted, candidate)) return true;
    if (!wanted.catalog.empty()) return false;
    ArtMusicIdentity found;
    found.album = art_trim_name(candidate);
    art_parse_release_title(found);
    if (!found.catalog.empty()) return false;
    auto ampAndKey = [](std::string text) {
        for (size_t pos = 0; (pos = text.find('&', pos)) != std::string::npos;) {
            text.replace(pos, 1, " and ");
            pos += 5;
        }
        return art_release_key(text);
    };
    auto stripComposerColon = [](const std::string& text) -> std::string {
        const size_t asciiColon = text.find(':');
        const size_t fullColon = text.find("：");
        const size_t colon = std::min(asciiColon == std::string::npos ? text.size() : asciiColon,
                                      fullColon == std::string::npos ? text.size() : fullColon);
        if (colon == 0 || colon >= text.size()) return {};
        const size_t step = (colon == fullColon) ? 3 : 1;
        return art_trim_name(text.substr(colon + step));
    };
    const auto wantedKey = ampAndKey(wanted.searchTitle);
    if (wantedKey.empty()) return false;
    auto matchesCandidate = [&](const std::string& rawTitle) {
        if (rawTitle.empty()) return false;
        const auto key = ampAndKey(rawTitle);
        if (key == wantedKey) return true;
        const size_t dash = wanted.searchTitle.find(" - ");
        if (dash != std::string::npos && dash > 0 && ampAndKey(wanted.searchTitle.substr(0, dash)) == key)
            return true;
        return false;
    };
    if (matchesCandidate(found.searchTitle)) return true;
    const auto foundAfterColon = stripComposerColon(found.searchTitle);
    if (!foundAfterColon.empty() && matchesCandidate(foundAfterColon)) return true;
    const auto base = art_album_graphic_base(found);
    if (!base.empty() && matchesCandidate(base)) return true;
    return false;
}
