// Unit tests for cloud-drive path/folder/filename identity inference and multi-disc normalization.
#include "meta/cloud_path_identity.h"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

int g_failures = 0;

void check_eq(const char* name, const std::string& got, const std::string& want) {
    if (got != want) {
        std::cerr << "[FAIL] " << name << ": got='" << got << "' want='" << want << "'\n";
        ++g_failures;
    }
}

void check_int_eq(const char* name, int got, int want) {
    if (got != want) {
        std::cerr << "[FAIL] " << name << ": got=" << got << " want=" << want << "\n";
        ++g_failures;
    }
}

void check_true(const char* name, bool ok, const std::string& got = {}) {
    if (!ok) {
        std::cerr << "[FAIL] " << name << ": got='" << got << "'\n";
        ++g_failures;
    }
}

} // namespace

int main() {
    using namespace rta::meta::cloud_path;

    // 1. Existing test contract: ALBUM_A in test_cloud_online_artwork.py
    {
        const auto id = infer_cloud_path_identity(
            "The Doors/01 The Doors - The Doors (1967) [SACD]/The Doors - The Doors/01 Break On Through.dsf");
        check_eq("doors_contract.artist", id.artist, "The Doors");
        check_eq("doors_contract.album", id.album, "The Doors - The Doors");
        check_eq("doors_contract.cleanAlbum", id.cleanAlbum, "The Doors");
        check_int_eq("doors_contract.trackNo", id.trackNo, 1);
        check_eq("doors_contract.trackTitle", id.trackTitle, "Break On Through");
    }

    // 2. Real user cloud pattern: AP Remaster ISO without extra inner folder
    {
        const auto id = infer_cloud_path_identity(
            "欧美SACD/The Doors/01 The Doors - The Doors (1967) [SACD] (2013 AP Remaster ISO)/01. Break On Through.dff");
        check_eq("doors_real.artist", id.artist, "The Doors");
        check_eq("doors_real.cleanAlbum", id.cleanAlbum, "The Doors");
        check_eq("doors_real.year", id.year, "1967");
        check_eq("doors_real.trackTitle", id.trackTitle, "Break On Through");
    }

    // 3. Real cloud pattern: Morrison Hotel 40th Anniversary Mixes
    {
        const auto id = infer_cloud_path_identity(
            "欧美SACD/The Doors/05 The Doors - Morrison Hotel (1970) [SACD] (40th Anniversary Mixes)/01. Roadhouse Blues.dff");
        check_eq("morrison.artist", id.artist, "The Doors");
        check_eq("morrison.cleanAlbum", id.cleanAlbum, "Morrison Hotel");
    }

    // 4. Faye Wong catalog code & bilingual release noise under generic category
    {
        const auto d1 = infer_cloud_path_identity("华语SACD/王菲 - Di-Dar (9815657)/01. 暧昧.dff");
        check_eq("didar.artist", d1.artist, "王菲");
        check_eq("didar.cleanAlbum", d1.cleanAlbum, "Di-Dar");

        const auto d2 = infer_cloud_path_identity("华语SACD/王菲 - 1993 港版 执迷不悔 新艺宝2003/01. 执迷不悔.dff");
        check_eq("zmbh.artist", d2.artist, "王菲");
        check_eq("zmbh.cleanAlbum", d2.cleanAlbum, "执迷不悔");

        const auto d3 = infer_cloud_path_identity("华语SACD/王菲 - 1994.天空.K2HD/01. 天空.dff");
        check_eq("sky.artist", d3.artist, "王菲");
        check_eq("sky.cleanAlbum", d3.cleanAlbum, "天空");
    }

    // 5. Multi-disc folder peeling & directory key normalization (David Bowie, Elton John, Takashi)
    {
        const auto d1 = infer_cloud_path_identity(
            "欧美SACD/David Bowie - 2002 - Heathen (Columbia.2002)/disc 1/01 Sunday.dsf");
        const auto d2 = infer_cloud_path_identity(
            "欧美SACD/David Bowie - 2002 - Heathen (Columbia.2002)/disc 2/01 Everyone Says 'Hi'.dsf");
        check_eq("heathen.artist", d1.artist, "David Bowie");
        check_eq("heathen.album", d1.album, "David Bowie - 2002 - Heathen (Columbia.2002)");
        check_eq("heathen.cleanAlbum", d1.cleanAlbum, "Heathen");
        check_eq("heathen.year", d1.year, "2002");
        check_int_eq("heathen.disc1", d1.discNo, 1);
        check_int_eq("heathen.disc2", d2.discNo, 2);

        const std::string k1 = strip_disc_subfolders_from_dir("@baidu/acc/欧美SACD/David Bowie - 2002 - Heathen (Columbia.2002)/disc 1");
        const std::string k2 = strip_disc_subfolders_from_dir("@baidu/acc/欧美SACD/David Bowie - 2002 - Heathen (Columbia.2002)/disc 2");
        check_eq("heathen.dirKey", k1, k2);
    }

    // 6. Cyrillic 'о' lookalike + year-prefixed folder under boxset
    {
        // "\xD0\xBE" is Cyrillic small letter o (U+043E) inside Latin words
        const auto id = infer_cloud_path_identity(
            "欧美SACD/The Alan Parsons Project/Alan Parsons Pr\xD0\xBEject (Studi\xD0\xBE Albums) 1976-1987/1979 - Eve/01. Lucifer.dsf");
        check_eq("eve.artist", id.artist, "Alan Parsons Project");
        check_eq("eve.cleanAlbum", id.cleanAlbum, "Eve");
        check_eq("eve.year", id.year, "1979");
    }

    // 7. Curly apostrophe folding & catalog strip in boxset
    {
        const auto id = infer_cloud_path_identity(
            "欧美SACD/Bob Dylan/Bob Dylan - Catalog Box Set (2013)/1963 - The Freewheelin\xE2\x80\x99 Bob Dylan (CH 90321 2003 Remaster)/01. Blowin' in the Wind.dsf");
        check_eq("dylan.artist", id.artist, "Bob Dylan");
        check_eq("dylan.cleanAlbum", id.cleanAlbum, "The Freewheelin' Bob Dylan");
        check_eq("dylan.year", id.year, "1963");
    }

    // 8. The Police trailing year + label.year
    {
        const auto id = infer_cloud_path_identity(
            "欧美SACD/The Police - Outlandos d'Amour 1978 (A&M.2003)/01 Next to You.dsf");
        check_eq("police.artist", id.artist, "The Police");
        check_eq("police.cleanAlbum", id.cleanAlbum, "Outlandos d'Amour");
        check_eq("police.year", id.year, "1978");
    }

    // 9. Elton John disc 2, Takuma Dan multi-CD, Fish Leong format subfolder
    {
        const auto elton = infer_cloud_path_identity(
            "欧美SACD/Elton John/Elton John - Goodbye Yellow Brick Road (2003 SACD)/disc 2/01. Funeral for a Friend.dff");
        check_eq("elton.artist", elton.artist, "Elton John");
        check_eq("elton.cleanAlbum", elton.cleanAlbum, "Goodbye Yellow Brick Road");
        check_int_eq("elton.disc", elton.discNo, 2);

        const auto dan = infer_cloud_path_identity("古典CD抓轨/團伊玖磨：交響曲全集/CD3/01. 第一乐章.wav");
        check_eq("dan.artist", dan.artist, "團伊玖磨");
        check_eq("dan.album", dan.album, "團伊玖磨：交響曲全集");
        check_int_eq("dan.disc", dan.discNo, 3);

        const auto fish = infer_cloud_path_identity("华语SACD/梁静茹 - 崇拜/dsf分轨/01. 崇拜.dsf");
        check_eq("fish.artist", fish.artist, "梁静茹");
        check_eq("fish.cleanAlbum", fish.cleanAlbum, "崇拜");
    }

    // 10. test_cloud_library_views.py contract
    {
        const auto id = infer_cloud_path_identity("@local/bind1/藏品/第二张 & Live/同名.wav");
        check_eq("views.artist", id.artist, "藏品");
        check_eq("views.album", id.album, "第二张 & Live");
        check_eq("views.title", id.title, "同名");
    }

    // 11. VA compilation preservation & subtitle protection
    {
        const auto va = infer_cloud_path_identity("VA/2008 Audiophile Sampler/01. Rebecca Pidgeon - Spanish Harlem.flac");
        check_eq("va.albumArtist", va.albumArtist, "Various Artists");

        const auto sub = infer_cloud_path_identity("古典CD抓轨/Dvorak - Symphony No. 9 (From the New World)/01. Adagio.dsf");
        check_eq("subtitle.cleanAlbum", sub.cleanAlbum, "Symphony No. 9 (From the New World)");
    }

    // 12. clean_avatar_label & URI helpers
    {
        check_eq("avatar.disc", clean_avatar_label("disc 2"), "");
        check_eq("avatar.cat", clean_avatar_label("华语SACD"), "");
        check_eq("avatar.year", clean_avatar_label("1979 - Eve"), "");
        check_eq("avatar.doors", clean_avatar_label("01 The Doors - The Doors (1967) [SACD]"), "The Doors");
        check_eq("avatar.alan", clean_avatar_label("Alan Parsons Pr\xD0\xBEject (Studi\xD0\xBE Albums) 1976-1987"),
                 "Alan Parsons Project");
        check_eq("avatar.hyphenBand", clean_avatar_label("Band - name"), "Band - name");

        check_eq("uri.rel", cloud_relative_from_uri("@baidu/acc123/欧美SACD/a.dff"), "欧美SACD/a.dff");
        check_eq("dir.noRootPeel", strip_disc_subfolders_from_dir("@baidu/CD1"), "@baidu/cd1");
    }

    // 13. Real /ROON 30k library patterns: Anime/Hi-Res tags, 《Album》, 全专辑, NFD dakuten, trailing ／Artist
    {
        const auto aimer = infer_cloud_path_identity(
            "ROON/ROON #1/【Hi-Res】Aimer/2025 Aimer《太陽が昇らない世界 - A World Where the Sun Never Rises》[MORA] [24-48]/01.flac");
        check_eq("roon.aimer.artist", aimer.artist, "Aimer");
        check_eq("roon.aimer.cleanAlbum", aimer.cleanAlbum, "太陽が昇らない世界 - A World Where the Sun Never Rises");
        check_eq("roon.aimer.year", aimer.year, "2025");

        const auto ego = infer_cloud_path_identity(
            "ROON/ROON #1/[20200413][mora][Hi\xE3\x83\xBBRes]EGOIST - 最後の花弁 (The meaning of love)[96kHz／24bit]/01.flac");
        check_eq("roon.ego.artist", ego.artist, "EGOIST");
        check_eq("roon.ego.cleanAlbum", ego.cleanAlbum, "最後の花弁 (The meaning of love)");

        const auto yoasobi = infer_cloud_path_identity(
            "ROON/ROON #1/【Hi-Res】《YOASOBI ヨアソビ》/2021 YOASOBI《RGB》/01.flac");
        check_eq("roon.yoasobi.artist", yoasobi.artist, "YOASOBI");
        check_eq("roon.yoasobi.cleanAlbum", yoasobi.cleanAlbum, "RGB");
        check_eq("roon.yoasobi.year", yoasobi.year, "2021");

        const auto sawano = infer_cloud_path_identity(
            "ROON/ROON #1/WAV/09.TV動画「罪悪王冠」SPCD4「SOUNDTRACK ANOTHER SIDE 03」／澤野弘之/01.wav");
        check_eq("roon.sawano.artist", sawano.artist, "澤野弘之");
        check_eq("roon.sawano.cleanAlbum", sawano.cleanAlbum, "SOUNDTRACK ANOTHER SIDE 03");

        const auto kokiaNfd = infer_cloud_path_identity(
            "ROON/ROON #2/KOKIA  [吉田亚纪子]/KOKIA - 歌か\xE3\x82\x99チカラ (2004 K2HD 2015 mora) [96-24]/01.flac");
        check_eq("roon.kokia.artist", kokiaNfd.artist, "KOKIA");
        check_eq("roon.kokia.cleanAlbum", kokiaNfd.cleanAlbum, "歌がチカラ");

        const auto egoCol = infer_cloud_path_identity(
            "ROON/ROON #1/EGOIST全专辑/11.リローデッド/01.リローデッド.flac");
        check_eq("roon.egoCol.artist", egoCol.artist, "EGOIST");
        check_eq("roon.egoCol.cleanAlbum", egoCol.cleanAlbum, "リローデッド");

        check_eq("avatar.kokiaDate", clean_avatar_label("[2013.03.27] KOKIA"), "KOKIA");
        check_eq("avatar.kokiaAlbum", clean_avatar_label("[Album]KOKIA"), "KOKIA");
        check_eq("avatar.yoasobi", clean_avatar_label("《YOASOBI ヨアソビ》"), "YOASOBI");
        check_eq("avatar.egoist", clean_avatar_label("EGOIST全专辑"), "EGOIST");
        check_eq("avatar.bucket", clean_avatar_label("VANILLAWARE Ltd香草社音乐合集"), "");
        check_eq("avatar.singles", clean_avatar_label("!Singles"), "");

        const auto kiseki = infer_cloud_path_identity(
            "ROON/ROON #2/Kiseki Series轨迹系列音乐合集/2011.02.18 - Zero no Kiseki Super Arrange Version/01.flac");
        check_eq("roon.kiseki.year", kiseki.year, "2011");
        check_eq("roon.kiseki.cleanAlbum", kiseki.cleanAlbum, "Zero no Kiseki Super Arrange Version");
        check_eq("roon.kiseki.artist", kiseki.artist, "未知艺人");

        const auto xeno = infer_cloud_path_identity(
            "ROON/ROON #5/OST(1)/Xenoblade2 Original Soundtrack/(2018) - ゼノブレイド2 オリジナル・サウンドトラック [Disc 1] [FLAC]/01.flac");
        check_eq("roon.xeno.year", xeno.year, "2018");
        check_eq("roon.xeno.cleanAlbum", xeno.cleanAlbum, "ゼノブレイド2 オリジナル・サウンドトラック");

        check_eq("avatar.mmdd", clean_avatar_label("02.18"), "");
        check_eq("avatar.c105paren", clean_avatar_label("(C105) 帝国交響楽団"), "帝国交響楽団");

        const auto sharpLove = infer_cloud_path_identity(
            "ROON/ROON #3/# ROON MUSIC/#Love - supercell,Ann,gaku.flac");
        check_eq("roon.sharpLove.artist", sharpLove.artist, "supercell,Ann,gaku");

        const auto ilc = infer_cloud_path_identity(
            "ROON/ROON #4/I Love Cinemas - Premium Edition- Limited Edition/01.flac");
        check_eq("roon.ilc.artist", ilc.artist, "未知艺人");
        check_eq("roon.ilc.cleanAlbum", ilc.cleanAlbum, "I Love Cinemas - Premium Edition- Limited Edition");

        check_eq("avatar.unbalancedFate", clean_avatar_label("stay night [Heaven's Feel]」コンサート"), "");

        const auto haruna = infer_cloud_path_identity(
            "ROON/ROON #8/anime song/[草莓自购][Hi-Res][170503] 春奈るな「ステラブリーズ」[96kHz／24bit FLAC] rar5/1-ステラブリーズ.flac");
        check_true("roon.haruna.artist_not_flac", haruna.artist != "24bit FLAC] rar5", haruna.artist);

        const auto remains = infer_cloud_path_identity(
            "ROON/ROON #8/『少女☆歌剧 Revue Starlight』歌曲专辑/[240703]少女☆歌劇 レヴュースタァライト シークフェルト音楽学院中等部 舞台 3rdシングル「Remains／夢のプレリュード」[Hi-Res]/01.Remains.flac");
        check_eq("roon.remains.artist", remains.artist, "未知艺人");

        const auto falcom = infer_cloud_path_identity(
            "ROON/ROON #2/ys伊苏音乐合集/Falcom Special Box 2004 Ys VI OST and The Legend of Xanadu OST)/DISC3-4 オリジナル·サウンドトラック イースVI/DISC 4/CDImage.ape");
        check_eq("roon.falcom.artist", falcom.artist, "未知艺人");

        const auto hope = infer_cloud_path_identity(
            "ROON/ROON #1/HOPE , WISH/HOPE , WISH disc1/01 タカラモノ.flac");
        check_eq("roon.hope.artist", hope.artist, "未知艺人");

        const auto clannad = infer_cloud_path_identity(
            "ROON/ROON #1/CLANNAD - Original Soundtrack1/01 Illusions II.wav");
        check_eq("roon.clannad.artist", clannad.artist, "未知艺人");
    }

    if (g_failures != 0) {
        std::cerr << g_failures << " cloud_path_identity test check(s) FAILED.\n";
        return 1;
    }
    std::cout << "ALL cloud_path_identity checks PASSED.\n";
    return 0;
}
