// Actual cover-chain boundary with controlled HTTP transport: no player/device,
// credentials, files or external network in the default regression run.
#include "meta/artwork.h"
#include <cstdio>
#include <future>
#include <mutex>
#include <string>
#include <vector>

using namespace rta::meta;
static int checks=0, failures=0;
static void ck(bool ok,const char* what){++checks;if(!ok)++failures;std::printf("%s %s\n",ok?"PASS":"FAIL",what);}
static rta::net::HttpResponse response(int status,const std::string& body={}) {
    rta::net::HttpResponse r;r.status=status;r.ok=status==200;r.body.assign(body.begin(),body.end());return r;
}
static ArtworkOpts only(std::initializer_list<const char*> ids) {
    ArtworkOpts o;o.useCache=false;o.totalBudgetMs=1800;o.perSourceMs=1200;o.downloadMs=1500;o.minBytes=32;
    for(const auto& p:provider_registry())o.srcOn[p.id]=false;
    for(const auto* id:{"bgm","anilist","apple"})o.srcOn[id]=false;
    for(const auto* id:ids)o.srcOn[id]=true;
    return o;
}
static const unsigned char png[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,64,0,0,0,64,8,2,0,0,0,37,11,230,137,0,0,0,128,73,68,65,84,120,156,213,206,65,17,0,32,12,192,176,82,67,40,194,18,154,17,177,7,215,40,200,218,231,82,38,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,39,113,18,231,239,192,212,3,103,252,1,154,224,45,105,76,0,0,0,0,73,69,78,68,174,66,96,130};
static const std::string image(reinterpret_cast<const char*>(png),sizeof(png));
static const char* qq=R"({"req_1":{"data":{"body":{"song":{"list":[{"title":"Song","singer":[{"name":"Artist"}],"album":{"name":"Album","mid":"a"}},{"title":"Song","singer":[{"name":"Artist"}],"album":{"name":"Album","mid":"b"}},{"title":"Song","singer":[{"name":"Artist"}],"album":{"name":"Album","mid":"c"}}]}}}}})";
static const char* netease=R"({"result":{"songs":[{"name":"Song","artists":[{"name":"Artist"}],"album":{"name":"Album","id":2,"picUrl":"https://images.example/owned.png"}}]}})";
static const char* mbid="76df3287-6cda-33eb-8e9a-044b5e15ffdd";
// Minimized from the real public 200/code200 search response captured on
// 2026-11-10: matching album18915 rows have picId, but no album.picUrl.
static const char* neMissingPicture=R"({"code":200,"result":{"songs":[{"name":"爱在西元前","artists":[{"name":"周杰伦"}],"album":{"name":"范特西","id":18915,"picId":109951165606034156}},{"name":"安静","artists":[{"name":"周杰伦"}],"album":{"name":"范特西","id":18915,"picId":109951165606034156}}]}})";
static std::string neAlbum(const std::string& id="18915",const std::string& album="范特西",const std::string& artist="周杰伦") {
    return "{\"code\":200,\"album\":{\"id\":"+id+",\"name\":\""+album+"\",\"artists\":[{\"name\":\""+artist+"\"}],\"picUrl\":\"https://images.example/netease.png\"}}";
}
static const char* dizzyCard=R"(<form action="/albums/search" id="search-field"></form><h4 class="text-warning">作品</h4><a href="/d/GKSL-003"><div class="card"><div class="card-body"><img src="https://cdn.dizzylab.net/media/cover/GKSL-003.jpg!cover"><h1>2 Pixels</h1><h3>月華社</h3></div></div></a>)";
static std::string mbRelease(const std::string& album="Album",const std::string& artist="Artist",const std::string& id=mbid) {
    return "{\"releases\":[{\"id\":\""+id+"\",\"title\":\""+album+"\",\"artist-credit\":[{\"name\":\""+artist+"\",\"artist\":{\"name\":\""+artist+"\"}}]}]}";
}
static constexpr auto doorsArtist = "The Doors - 1967 - The Doors (Rhino.2011)";
static constexpr auto doorsExpanded = "THE DOORS - The Doors (Expanded) [40th Anniversary Mixes]";
static constexpr auto doorsSACD = "The Doors - The Doors (1967) [SACD] (2013 AP Remaster ISO)";
static constexpr auto wangSACD = "王菲 - 十万个为什么 Hundred Thousand Whys 1993 (港版) 新艺宝2003 (9815657)";

static int liveAlbumsAndPortraits() {
    auto opts = only({"netease"});
    opts.minBytes = 1024;
    opts.totalBudgetMs = 8000;
    opts.perSourceMs = 5000;
    opts.downloadMs = 3500;
    struct Sample { const char* label; const char* name; const char* artist; const char* sourceId; bool avatar; };
    const Sample samples[] = {
        {"doors-expanded", doorsExpanded, doorsArtist, "2018911", false},
        {"doors-base", "The Doors", "The Doors", "2018898", false},
        {"doors-wrong-edition", "The Doors [80th Anniversary Mixes]", "The Doors", "", false},
        {"wang-base", "十万个为什么", "王菲", "29785", false},
        {"wang-wrong-artist", "十万个为什么", "周杰伦", "", false},
        {"jay-fantasy", "范特西", "周杰伦", "18915", false},
        {"beatles-base", "Abbey Road", "The Beatles", "*", false},
        {"doors-portrait", "01 The Doors - The Doors (1967) [SACD] (2013 AP Remaster ISO)", "", "101987", true},
        {"wang-portrait", "王菲", "", "9621", true},
        {"jay-portrait", "周杰伦", "", "6452", true}
    };
    for (const auto& sample : samples) {
        const auto start = std::chrono::steady_clock::now();
        auto sampleOpts = opts;
        if (std::string_view(sample.label) == "beatles-base") sampleOpts.srcOn["itunes"] = true;
        const auto result = art_multi_source_image(sample.avatar, sample.name, sample.artist, sampleOpts);
        const std::string id = sample.avatar ? result.artistId : result.releaseId;
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        std::printf("LIVE %s id=%s mime=%s bytes=%zu elapsed=%lld proof=%s artist=%s album=%s year=%s reason=%s content=%s\n",
                    sample.label, id.c_str(), result.mime.c_str(), result.bytes.size(), (long long)elapsed,
                    result.evidence.c_str(), result.matchedArtist.c_str(), result.matchedAlbum.c_str(), result.matchedYear.c_str(),
                    result.reason.c_str(), art_fnv_hex(result.bytes).c_str());
        if (!*sample.sourceId)
            ck(!result.ok && !result.tried.empty() &&
                std::none_of(result.tried.begin(), result.tried.end(), [](const auto& t){ return t.transient; }), sample.label);
        else
            ck(result.ok && !result.mime.empty() && result.bytes.size() < 750 * 1024 &&
                (id == sample.sourceId || (*sample.sourceId=='*' && !id.empty())), sample.label);
    }
    return failures ? 1 : 0;
}

int main(int argc,char** argv) {
    // Opt-in public samples only, never part of CTest. Uses production WinHTTP,
    // TLS validation and proxy behavior with no transport hook or credentials.
    if (argc > 1 && std::string(argv[1]) == "--live-3613") return liveAlbumsAndPortraits();
    if (argc > 1 && std::string(argv[1]).rfind("--live-",0)==0) {
        const std::string source=std::string(argv[1]).substr(7);auto o=only({});o.minBytes=1024;o.totalBudgetMs=6000;o.perSourceMs=2000;o.downloadMs=3000;
        const auto start=std::chrono::steady_clock::now();std::string bytes;bool ok=false;
        if(source=="caa") {
            rta::net::HttpBudgetScope budget(3000);
            const std::string url=std::string("https://coverartarchive.org/release/")+mbid+"/front-1200";
            const auto r=art_download_image(url,{std::string("User-Agent: ")+pv_user_agent()},o,3000);ok=r.ok;bytes=r.bytes;
            std::printf("LIVE caa url=%s ok=%d bytes=%zu reason=%s\n",url.c_str(),ok,bytes.size(),r.reason.c_str());
        } else if(source=="musicbrainz") {
            const auto r=art_cover_search_source("musicbrainz","Kind of Blue Miles Davis","Kind of Blue","Miles Davis",o,6000);
            std::printf("LIVE musicbrainz candidates=%d urls=%zu transient=%d reason=%s\n",r.cands,r.urls.size(),r.transient,r.why.c_str());
            ok=!r.urls.empty(); // Only the search sample; CAA has a separate one-request probe.
        } else if(source=="discogs") {
            o=only({"discogs"});o.minBytes=1024;o.totalBudgetMs=12000;o.perSourceMs=2500;o.downloadMs=2500;
            const auto r=art_multi_source_image(false,"Kind of Blue","Miles Davis",o);ok=r.ok;bytes=r.bytes;
            std::printf("LIVE %s release=%s\n",r.summary().c_str(),r.releaseId.c_str());
        } else return 3;
        if(ok&&!bytes.empty()&&argc>2)art_write_file(argv[2],bytes);
        std::printf("LIVE elapsed_ms=%lld budget_ms=%d tls_validation=production credentials=none\n",(long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count(),source=="caa"?3000:o.totalBudgetMs);
        return ok?0:2;
    }
    {
        const auto expanded = art_music_identity(doorsExpanded, doorsArtist);
        ck(expanded.artist == "The Doors" && expanded.searchTitle == "The Doors" &&
            expanded.editions.count("40thanniversarymixes") && expanded.editions.count("expanded"),
            "duplicate catalog fields yield the real artist and album while retaining both edition markers");
        ck(!art_release_matches(expanded, "The Doors (8/19/66 Vocal)") &&
            !art_release_matches(expanded, "The Doors (50th Anniversary Deluxe Edition)") &&
            art_album_graphic_base(expanded).empty(), "vocal, other anniversary and mixes cannot supply expanded-cover fallback");
        ck(!art_release_matches(art_music_identity("The Doors","The Doors"), "The Doors (8/19/66 Vocal)"),
            "a literal unknown vocal qualifier cannot collapse into the unqualified album");
        const auto sacd = art_music_identity(doorsSACD, "The Doors");
        ck(art_album_graphic_base(sacd) == "The Doors" && !art_release_matches(sacd, "The Doors"),
            "ordinary remaster exposes a possible original query that still needs recording proof");
        ck(art_music_identity({}, "01 The Doors - The Doors (1967) [SACD] (2013 AP Remaster ISO)").artist == "The Doors" &&
            art_music_identity({}, "Band - name").artist == "Band - name",
            "safely extract indexed SACD folder artist while preserving literal dash in another name");
        const auto wang = art_music_identity(wangSACD, "华语SACD");
        ck(wang.artist == "王菲" && wang.searchTitle == "十万个为什么" && wang.catalog == "9815657" &&
            !art_release_matches(wang, "十万个为什么？") && art_album_graphic_base(wang) == "十万个为什么",
            "keep Wang Faye catalog number tied to the Chinese title and require recording proof for a digital edition");
        ck(art_release_matches(art_music_identity("十万个为什么", "王菲"), "十万个为什么？"),
            "album title punctuation does not interfere with Chinese catalog spelling");
    }
    {
        ArtSourceTry miss;
        miss.source = "netease";
        miss.reason = "明确无候选";
        const auto old = art_neg_parse("ts=100\nsrc=netease kind=miss reason=legacy\n", 604800, 101);
        const auto current = art_neg_parse(art_neg_render(100, {miss}), 604800, 101);
        ck(old.present && !old.fresh && current.fresh && current.revision == art_artist_neg_revision(),
            "legacy avatar misses remain on disk and new artwork lookups ignore them");
        ck(art_netease_art_size("http://p1.music.126.net/example/a.jpg") == "https://p1.music.126.net/example/a.jpg?param=640y640" &&
            art_netease_art_size("https://p1.music.126.net/example/a.jpg?param=300y300#end",400) ==
                "https://p1.music.126.net/example/a.jpg?param=400y400#end" &&
            art_netease_art_size("https://images.example/custom") == "https://images.example/custom",
            "use small variants only from the known image CDN");
    }
    {
        static const auto albums = R"json({"code":200,"result":{"albums":[
            {"id":91,"name":"The Doors [40th Anniversary Mixes]","artists":[{"name":"Other Artist"}],"size":18,"picUrl":"https://images.example/wrong-artist"},
            {"id":92,"name":"The Doors (50th Anniversary Deluxe Edition)","artists":[{"name":"The Doors"}],"size":30,"picUrl":"https://images.example/wrong-edition"},
            {"id":93,"name":"The Doors [40th Anniversary Mixes]","artists":[{"name":"The Doors"}],"size":14,"picUrl":"https://images.example/expanded"},
            {"id":94,"name":"The Doors","artists":[{"name":"The Doors"}],"size":11,"picUrl":"https://images.example/original"}]}})json";
        std::vector<std::string> images;
        set_artwork_http_for_test([&](const ArtHttpRequest& q){
            if (q.url.find("/api/search/get") != std::string::npos)
                return q.body.find("type=10") != std::string::npos ? response(200,albums) : response(400);
            images.push_back(q.url);
            return response(200,image);
        });
        const auto expanded = art_multi_source_image(false, doorsExpanded, doorsArtist, only({"netease"}));
        ck(expanded.ok && expanded.releaseId == "93" && images == std::vector<std::string>{"https://images.example/expanded"} &&
            expanded.evidence == "numbered-anniversary-mix+expanded-track-count",
            "typed album search verifies numbered mix and expanded track count without touching earlier wrong images");
        images.clear();
        const auto standard = art_multi_source_image(false, "The Doors", "The Doors", only({"netease"}));
        ck(standard.ok && standard.releaseId == "94" && images == std::vector<std::string>{"https://images.example/original"},
            "unqualified album uses its standard issue");
    }
    {
        std::string fetched;
        bool dominant = true;
        set_artwork_http_for_test([&](const ArtHttpRequest& q){
            if (q.url.find("/api/search/get") != std::string::npos)
                return response(200, std::string(R"({"code":200,"result":{"artists":[
                    {"id":1,"name":"王菲","musicSize":50,"picUrl":"https://images.example/first"},
                    {"id":2,"name":"王菲","musicSize":)") + (dominant ? "900" : "60") +
                    R"(,"picUrl":"https://images.example/second"}]}})");
            fetched = q.url;
            return response(200,image);
        });
        const auto chosen = art_multi_source_image(true, "王菲", "", only({"netease"}));
        ck(chosen.ok && chosen.artistId == "2" && fetched == "https://images.example/second",
            "an exact-name portrait needs catalog evidence to outrank another exact-name artist");
        dominant = false;
        fetched.clear();
        const auto unresolved = art_multi_source_image(true, "王菲", "", only({"netease"}));
        ck(!unresolved.ok && fetched.empty(), "equivalent same-name portrait candidates stay unresolved");
        set_artwork_http_for_test([](const ArtHttpRequest&){ return response(200,R"({"code":-462})"); });
        const auto refused = art_multi_source_image(true, "王菲", "", only({"netease"}));
        ck(!refused.ok && !refused.tried.empty() && refused.tried.back().transient,
            "HTTP success with provider refusal cannot establish a missing portrait");
    }
    {
        const std::string verifiedId = "d6cd8274-dc75-3232-869f-efc980535922";
        bool exact = true;
        int images = 0;
        set_artwork_http_for_test([&](const ArtHttpRequest& q){
            if (q.url.find("musicbrainz.org/ws/2/") == std::string::npos) { ++images; return response(200,image); }
            if (q.url.find("9815657") == std::string::npos) return response(400);
            return response(200, R"({"releases":[{"id":")" + verifiedId +
                R"(","title":"十萬個為什麼？","date":"2004-09-09","artist-credit":[{"name":"王菲"}],"label-info":[{"catalog-number":")" +
                (exact ? "9815657" : "9815658") + "\"}]}]}");
        });
        const auto exactRelease = art_multi_source_image(false, wangSACD, "华语SACD", only({"musicbrainz"}));
        ck(exactRelease.ok && exactRelease.releaseId == verifiedId && exactRelease.matchedYear == "2004" &&
            exactRelease.evidence == "catalog+title+artist" && images == 1,
            "traditional Chinese release title and exact catalog ID bind the separate SACD art identity");
        exact = false;
        const auto otherRelease = art_multi_source_image(false, wangSACD, "华语SACD", only({"musicbrainz"}));
        ck(!otherRelease.ok && images == 1, "same-name SACD with another catalog number cannot supply the artwork");
    }
    {
        auto opts = only({"qq"});
        opts.qqHost = "http://127.0.0.1:12345";
        ProviderQuery query;
        query.artist = "Artist";
        query.title = "Song";
        std::string fetched;
        bool multiple = false;
        set_artwork_http_for_test([&](const ArtHttpRequest& q){
            if (q.url.find("musicu.fcg") != std::string::npos) {
                return response(200, std::string(R"({"req_1":{"data":{"body":{"song":{"list":[
                    {"mid":"song01","title":"Song","interval":180,"singer":[{"name":"Other Artist"}],"album":{"name":"Album","mid":"wrong"}},
                    {"mid":"song02","title":"Song","interval":180,"singer":[{"name":"Artist"}],"album":{"name":"Album","mid":"right"}})") +
                    (multiple ? R"(,{"mid":"song03","title":"Song","interval":180,"singer":[{"name":"Artist"}],"album":{"name":"Different Album","mid":"other"}})" : "") +
                    "]}}}}}");
            }
            fetched = q.url;
            return response(200,image);
        });
        const auto result = art_recording_cover_search(query, opts, 180);
        ck(result.ok && result.recordingId == "song02" && result.releaseId == "right" &&
            fetched.starts_with(opts.qqHost) && fetched.ends_with("right.jpg"),
            "identified recording and duration select both exact artist and release through the injected provider");
        multiple = true;
        fetched.clear();
        const auto ambiguous = art_recording_cover_search(query, opts, 180);
        ck(!ambiguous.ok && fetched.empty(), "same recording shared by disparate releases does not guess one cover");
    }
    {
        std::vector<ArtHttpRequest> calls;
        set_artwork_http_for_test([&](const ArtHttpRequest&q){calls.push_back(q);return response(401,"{\"message\":\"Authentication required\"}");});
        const auto r=art_multi_source_image(false,"Album","Artist",only({"discogs"}));
        ck(!calls.empty()&&calls[0].url.find("api.discogs.com/database/search")!=std::string::npos,"enabled registered Discogs Cover source is actually called");
        ck(!r.ok&&!r.tried.empty()&&r.tried[0].source=="discogs"&&r.tried[0].reason.find("401")!=std::string::npos,"Discogs authentication failure is explicit and cannot claim a hit");
    }
    {
        std::vector<ArtHttpRequest> calls;
        set_artwork_http_for_test([&](const ArtHttpRequest&q){
            calls.push_back(q);
            if(q.url.find("musicu.fcg")!=std::string::npos)return response(200,qq);
            if(q.url.find("y.gtimg.cn")!=std::string::npos)return response(404);
            if(q.url.find("music.163.com/api/search")!=std::string::npos)return response(200,netease);
            if(q.url=="https://images.example/owned.png")return response(200,image);
            return response(500);
        });
        const auto r=art_multi_source_image(false,"Album","Artist",only({"qq","netease"}));
        ck(r.ok&&r.source=="netease"&&r.matchedAlbum=="Album"&&r.matchedArtist=="Artist","fast image failures preserve elapsed budget for the next successful source");
        int qqImages=0,neSearch=0;for(const auto&q:calls){qqImages+=q.url.find("y.gtimg.cn")!=std::string::npos;neSearch+=q.url.find("music.163.com/api/search")!=std::string::npos;}
        ck(qqImages==3&&neSearch==1,"all eligible first-source images fail before the real next-source attempt");
    }
    {
        int timeout=0;
        set_artwork_http_for_test([&](const ArtHttpRequest&q){timeout=q.timeoutMs;return response(404);});
        art_download_image("https://images.example/missing.png",{},only({}),17);
        ck(timeout>0&&timeout<=17,"a small remaining budget is not raised to the old 500ms timeout floor");
    }
    {
        bool registered=false;for(const auto&p:provider_registry())if(std::string(p.id)=="musicbrainz")registered=pv_has_cap(p.caps,ArtCap::Cover)&&!p.canSearch&&!p.canLyric;
        ck(registered,"MusicBrainz is an explicit cover provider without claiming song search or lyrics");
        std::vector<ArtHttpRequest> calls;
        set_artwork_http_for_test([&](const ArtHttpRequest&q){calls.push_back(q);return q.url.find("musicbrainz.org/ws/2/")!=std::string::npos?response(200,mbRelease()):response(200,image);});
        const auto r=art_multi_source_image(false,"Album","Artist",only({"musicbrainz"}));
        ck(r.ok&&r.source=="musicbrainz"&&r.releaseId==mbid&&r.matchedAlbum=="Album"&&r.matchedArtist=="Artist","verified MusicBrainz release ID binds the actual CAA front image");
        ck(calls.size()==2&&calls[1].url==std::string("https://coverartarchive.org/release/")+mbid+"/front-1200","CAA image is fetched from the exact matched release MBID");
        bool ua=false;for(const auto&q:calls)for(const auto&h:q.headers)if(h.find("User-Agent: RLPlayer/")==0&&h.find("https://rlplayer.rainlain.com")!=std::string::npos)ua=true;
        ck(ua,"cover requests identify the real app with a meaningful contact URL");
        calls.clear();auto off=only({});const auto absent=art_multi_source_image(false,"Album","Artist",off);
        ck(!absent.ok&&calls.empty(),"disabled registry sources including MusicBrainz issue zero requests");
    }
    for (int status : {503,429}) {
        set_artwork_http_for_test([&](const ArtHttpRequest&q){return q.url.find("musicbrainz.org/ws/2/")!=std::string::npos?response(200,mbRelease()):response(status);});
        const auto r=art_multi_source_image(false,"Album","Artist",only({"musicbrainz"}));
        ck(!r.ok&&!r.tried.empty()&&r.tried.back().transient,"CAA service failure/rate limit is transient rather than an album miss");
        const auto neg=art_neg_render(100,r.tried);
        ck(neg.find("src=musicbrainz kind=fail")!=std::string::npos&&neg.find("kind=miss")==std::string::npos,"transient CAA failure cannot produce a permanent negative-cache entry");
    }
    {
        set_artwork_http_for_test([&](const ArtHttpRequest&){return response(401);});
        const auto r=art_multi_source_image(false,"Album","Artist",only({"discogs"}));
        ck(!r.ok&&!r.tried.empty()&&r.tried.back().transient,"an authentication failure is not cached as authoritative no-artwork");
    }
    {
        int calls=0;set_artwork_http_for_test([&](const ArtHttpRequest&){++calls;return response(404);});
        const auto r=art_multi_source_image(false,"Unmatched directory","",only({"musicbrainz","discogs"}));
        ck(!r.ok&&calls==0,"a directory grouping without a trusted artist never initiates album artwork search");
    }
    {
        int images=0;set_artwork_http_for_test([&](const ArtHttpRequest&q){
            if(q.url.find("/database/search?")!=std::string::npos)return response(200,R"({"results":[{"id":123}]})");
            if(q.url.find("/releases/123")!=std::string::npos)return response(200,R"({"id":999,"title":"Album","artists":[{"name":"Artist"}],"images":[{"type":"primary","uri":"https://images.example/wrong-release.png"}]})");
            ++images;return response(200,image);
        });
        const auto r=art_multi_source_image(false,"Album","Artist",only({"discogs"}));
        ck(!r.ok&&images==0,"Discogs detail response cannot forge the release ID selected by search");
    }
    {
        auto o=only({"qq"});o.qqHost="http://127.0.0.1:12345";std::vector<ArtHttpRequest> calls;
        set_artwork_http_for_test([&](const ArtHttpRequest&q){calls.push_back(q);if(q.url.find(o.qqHost)!=0)return response(500);return q.url.find("/cgi-bin/musicu.fcg")!=std::string::npos?response(200,qq):response(200,image);});
        const auto r=art_multi_source_image(false,"Album","Artist",o);
        ck(r.ok&&calls.size()==2&&calls[0].url.find(o.qqHost)==0&&calls[1].url.find(o.qqHost)==0,"explicit QQ fixture host bounds both actual search and generated CDN requests");
    }
    for(const std::string kind : {"album","artist","id"}) {
        int imageCalls=0;set_artwork_http_for_test([&](const ArtHttpRequest&q){
            if(q.url.find("musicbrainz.org/ws/2/")!=std::string::npos)return response(200,mbRelease(kind=="album"?"Album (Live)":"Album",kind=="artist"?"Artist & Guest":"Artist",kind=="id"?"../../wrong-release":mbid));
            ++imageCalls;return response(200,image);
        });
        const auto r=art_multi_source_image(false,"Album","Artist",only({"musicbrainz"}));
        ck(!r.ok&&imageCalls==0,kind=="album"?"a different album edition cannot supply artwork":kind=="artist"?"partial artist credit cannot supply another collaboration's artwork":"invalid MBID cannot become an image path");
    }
    {
        std::vector<std::chrono::steady_clock::time_point> starts;std::mutex mutex;
        set_artwork_http_for_test([&](const ArtHttpRequest&q){
            if(q.url.find("musicbrainz.org/ws/2/")!=std::string::npos){std::lock_guard<std::mutex> lock(mutex);starts.push_back(std::chrono::steady_clock::now());return response(200,mbRelease());}
            return response(200,image);
        });
        auto request=[](){auto o=only({"musicbrainz"});o.totalBudgetMs=4000;return art_multi_source_image(false,"Album","Artist",o);};
        auto a=std::async(std::launch::async,request),b=std::async(std::launch::async,request);const auto ra=a.get(),rb=b.get();
        long long gap=starts.size()==2?std::chrono::duration_cast<std::chrono::milliseconds>(starts[1]-starts[0]).count():0;
        std::printf("MusicBrainz concurrent request gap=%lldms\n",gap);
        ck(ra.ok&&rb.ok&&starts.size()==2&&gap>=1000,"MusicBrainz global rate gate spaces requests from separate workers by one second");
    }
    {
        dl_gate_reset_for_test();int requests=0;
        set_artwork_http_for_test([&](const ArtHttpRequest&){++requests;return response(404);});
        auto o=only({"dizzylab","qq","netease","itunes","discogs","musicbrainz"});o.totalBudgetMs=15000;
        const auto r=art_multi_source_image(false,"Album","Artist",o);std::string order;
        for(const auto&t:r.tried){if(!order.empty())order+=',';order+=t.source;}
        ck(!r.ok&&requests==6&&order=="dizzylab,qq,netease,itunes,discogs,musicbrainz","every enabled Cover registry entry has a real request and ordered failure trail");
    }
    {
        int imageCalls=0;
        set_artwork_http_for_test([&](const ArtHttpRequest&q){
            if(q.url.find("/database/search?")!=std::string::npos)return response(200,R"({"results":[{"id":123}]})");
            if(q.url.find("/releases/123")!=std::string::npos)return response(200,R"({"id":123,"title":"Album","artists":[{"name":"Artist"}],"images":[{"type":"primary","uri":"https://images.example/owned.png"}]})");
            ++imageCalls;return response(200,image);
        });
        const auto r=art_multi_source_image(false,"Album","Artist",only({"discogs"}));
        ck(r.ok&&imageCalls==1&&r.source=="discogs"&&r.releaseId=="123"&&r.matchedAlbum=="Album"&&r.matchedArtist=="Artist","Discogs matching release detail contributes its own verified image and provenance");
    }
    {
        const std::string second="76df3287-6cda-33eb-8e9a-044b5e15ffde";int images=0;
        set_artwork_http_for_test([&](const ArtHttpRequest&q){
            if(q.url.find("musicbrainz.org/ws/2/")!=std::string::npos)return response(200,"{\"releases\":[{\"id\":\""+std::string(mbid)+"\",\"title\":\"Album\",\"artist-credit\":[{\"name\":\"Artist\"}]},{\"id\":\""+second+"\",\"title\":\"Album\",\"artist-credit\":[{\"name\":\"Artist\"}]}]}");
            ++images;return q.url.find(second)!=std::string::npos?response(200,image):response(404);
        });
        const auto r=art_multi_source_image(false,"Album","Artist",only({"musicbrainz"}));
        ck(r.ok&&images==2&&r.releaseId==second,"CAA404 advances to the next independently verified release instead of losing the album");
    }
    {
        int requests=0;set_artwork_http_for_test([&](const ArtHttpRequest&){++requests;return response(503);});
        const auto r=art_multi_source_image(false,"Album","Artist",only({"musicbrainz"}));
        ck(!r.ok&&requests==1&&!r.tried.empty()&&r.tried.back().transient,"MusicBrainz503 keeps a transient trail without query-variant retry bursts");
    }
    {
        int details=0,images=0;set_artwork_http_for_test([&](const ArtHttpRequest&q){
            if(q.url.find("/api/search/get")!=std::string::npos)return response(200,neMissingPicture);
            if(q.url.find("/api/album/18915")!=std::string::npos){++details;return response(200,neAlbum());}
            ++images;return response(200,image);
        });
        const auto r=art_multi_source_image(false,"范特西","周杰伦",only({"netease"}));
        ck(r.ok&&details==1&&images==1&&r.releaseId=="18915"&&r.matchedAlbum=="范特西"&&r.matchedArtist=="周杰伦","real NetEase search without picUrl resolves one verified album detail before downloading");
    }
    for(const std::string mismatch : {"id","album","artist"}) {
        int details=0,images=0;set_artwork_http_for_test([&](const ArtHttpRequest&q){
            if(q.url.find("/api/search/get")!=std::string::npos)return response(200,neMissingPicture);
            if(q.url.find("/api/album/18915")!=std::string::npos){++details;return response(200,neAlbum(mismatch=="id"?"18916":"18915",mismatch=="album"?"范特西 (Live)":"范特西",mismatch=="artist"?"其他艺人":"周杰伦"));}
            ++images;return response(200,image);
        });
        const auto r=art_multi_source_image(false,"范特西","周杰伦",only({"netease"}));
        ck(!r.ok&&details==1&&images==0,"NetEase detail wrong ID edition or complete artist is rejected before image download");
    }
    for(int status : {503,429}) {
        int details=0;set_artwork_http_for_test([&](const ArtHttpRequest&q){if(q.url.find("/api/search/get")!=std::string::npos)return response(200,neMissingPicture);++details;return response(status);});
        const auto r=art_multi_source_image(false,"范特西","周杰伦",only({"netease"}));
        ck(!r.ok&&details==1&&!r.tried.empty()&&r.tried.back().transient,"NetEase detail service failure is transient and duplicate album rows do not retry it");
    }
    {
        dl_gate_reset_for_test();int images=0;set_artwork_http_for_test([&](const ArtHttpRequest&q){
            if(q.url.find("/search/?")!=std::string::npos)return response(200,q.url.find(percent_enc_utf8("月華社"))==std::string::npos?dizzyCard:R"(<form action="/albums/search" id="search-field"></form>)");
            ++images;return response(200,image);
        });
        const auto r=art_multi_source_image(false,"2 Pixels","月華社",only({"dizzylab"}));
        ck(r.ok&&images==1&&r.releaseId=="GKSL-003"&&r.matchedArtist=="月華社","real dizzylab title-keyword search avoids a combined-phrase miss while preserving identity checks");
        images=0;const auto other=art_multi_source_image(false,"2 Pixels","其他社团",only({"dizzylab"}));
        ck(!other.ok&&images==0,"dizzylab album-only query still rejects the same title credited to a different artist");
    }
    {
        int searchTimeout=0,detailTimeout=0,imageTimeout=0;
        set_artwork_http_for_test([&](const ArtHttpRequest&q){
            if(q.url.find("/api/search/get")!=std::string::npos){searchTimeout=q.timeoutMs;std::this_thread::sleep_for(std::chrono::milliseconds(130));return response(200,neMissingPicture);}
            if(q.url.find("/api/album/18915")!=std::string::npos){detailTimeout=q.timeoutMs;return response(200,neAlbum());}
            imageTimeout=q.timeoutMs;return response(200,image);
        });
        auto o=only({"netease"});o.totalBudgetMs=750;o.perSourceMs=750;o.downloadMs=750;
        art_multi_source_image(false,"范特西","周杰伦",o);
        ck(detailTimeout>0&&detailTimeout<=searchTimeout-120&&imageTimeout<=detailTimeout,"NetEase detail and image timeouts share elapsed search budget without a timeout floor");
        int calls=0;o.srcOn["netease"]=false;set_artwork_http_for_test([&](const ArtHttpRequest&){++calls;return response(200);});
        art_multi_source_image(false,"范特西","周杰伦",o);
        ck(calls==0,"disabled NetEase performs neither search album detail nor image requests");
    }
    {
        set_artwork_http_for_test(nullptr);art_discogs_last()={};
        std::vector<std::chrono::steady_clock::time_point> starts;
        for(int n=0;n<3;++n){art_discogs_throttle();starts.push_back(std::chrono::steady_clock::now());}
        const auto a=std::chrono::duration_cast<std::chrono::milliseconds>(starts[1]-starts[0]).count();
        const auto b=std::chrono::duration_cast<std::chrono::milliseconds>(starts[2]-starts[1]).count();
        std::printf("Discogs real non-network throttle gaps=%lld,%lldms\n",(long long)a,(long long)b);
        ck(a>=2500&&b>=2500,"Discogs records actual admission time so a third call cannot burst after a wait");
    }
    set_artwork_http_for_test(nullptr);
    std::printf("%d checks, %d failures\n",checks,failures);return failures?1:0;
}
