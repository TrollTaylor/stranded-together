// Round 48 (M14 G124): the mod's words in the player's language, the pure part. No game memory, no Windows: unit-tested in
// tests/loc_rules_tests.cpp. The game side: native_ui.cpp (reads the game's written language), notice_rules.hpp (the info-log
// lines take their format strings from here), partner_voice.cpp (the partner's name before their subtitle), overlay_font.cpp
// (the game's own CJK / Hangul / Arabic fonts merged into the name tag's font when a name needs them).
//
// * The language: the game's ELanguage (RTTI enum at 0x14485F340; its text-language manager [0x14577D3F0] keeps the written
//   language at +0xB0, the getter 0x1435882E0 -> vtable +0xB0 = 0x141A12F50 "mov eax, [rcx+0xB0]; ret").
// * The table: English, and Japanese where a line has a translation (every format below). Any other language reads English
//   (the table is the place to add one: each translation must keep the English line's conversions in the same order, which
//   the unit test checks).
// * The subtitle prefix: the game's LocalizedTextResource bytes are UTF-8 (its text read 0x141DEBD70 decodes them with
//   0x141918FF0, whose per-character step 0x141919200 is a UTF-8 decoder; run 20261206-145621 showed a "0x01 lo hi" name as
//   boxes). EncodeLocText writes a name as clean UTF-8 (controls and invalid bytes dropped).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::loc {

// ---------------------------------------------------------------- the game's languages (ELanguage values)
enum Lang : int {
    kUnknown = 0, kEnglish = 1, kFrench = 2, kSpanish = 3, kGerman = 4, kItalian = 5, kDutch = 6, kPortuguese = 7,
    kChineseTraditional = 8, kKorean = 9, kRussian = 10, kPolish = 11, kDanish = 12, kFinnish = 13, kNorwegian = 14,
    kSwedish = 15, kJapanese = 16, kLatamSpanish = 17, kLatamPortuguese = 18, kTurkish = 19, kArabic = 20,
    kChineseSimplified = 21, kEnglishUk = 22, kGreek = 23, kCzech = 24, kHungarian = 25,
};
inline constexpr int kLangCount = 26;
inline const char* LangName(int l) noexcept {
    static const char* const k[kLangCount] = {"Unknown", "English", "French", "Spanish", "German", "Italian", "Dutch", "Portuguese",
                                              "Chinese (Traditional)", "Korean", "Russian", "Polish", "Danish", "Finnish", "Norwegian",
                                              "Swedish", "Japanese", "Spanish (Latin America)", "Portuguese (Brazil)", "Turkish", "Arabic",
                                              "Chinese (Simplified)", "English (UK)", "Greek", "Czech", "Hungarian"};
    return l >= 0 && l < kLangCount ? k[l] : "?";
}
// session.ini notice_language: "auto" (the game's), else a code; -1 = auto. Unknown text: `keep`.
inline int ParseNoticeLanguage(const char* s, int keep) noexcept {
    if (!s) return keep;
    if (!std::strcmp(s, "auto") || !s[0]) return -1;
    if (!std::strcmp(s, "en") || !std::strcmp(s, "english")) return kEnglish;
    if (!std::strcmp(s, "ja") || !std::strcmp(s, "japanese")) return kJapanese;
    return keep;
}

// The language the notices use (set by the game side at run time; English until then). Game thread.
inline int& CurrentLang() noexcept {
    static int lang = kEnglish;
    return lang;
}
inline void SetLang(int l) noexcept { CurrentLang() = (l > 0 && l < kLangCount) ? l : kEnglish; }

// ---------------------------------------------------------------- the table
enum class Msg : std::uint8_t {
    the_host, The_host, your_partner, Your_partner,
    cut_held_max, cut_held, cut_kept, cut_plain, cut_end,
    g_link_lost, g_host_title, g_story_wait, g_story_countdown, g_follow_wait, g_retry, g_other_save, g_late_join, link_back,
    h_send_failed, h_joining, h_first_save, h_follow_save, h_follow_next, h_in_world, h_connected,
    version, session_stopped, session_off,
    room,
    act_pause_menu, act_system_pause, act_map, act_terminal, act_cargo, act_photo, act_busy,
    diff_mismatch, diff_very_easy, diff_easy, diff_normal, diff_hard, diff_very_hard,  // round 48 (M14 G126, settings_rules.hpp)
    cut_dead_wait, cut_dead_quit,  // round 18 (B1): the dead-copy escape (cut_follow.cpp, notice_rules.hpp CutDeadText)
    sub_lang_note,  // round 18 (B3b): the host's language differs (settings_match.cpp, settings_rules.hpp LangNoteText)
    count
};
inline constexpr int kMsgCount = static_cast<int>(Msg::count);

struct Row {
    const char* en;
    const char* ja;  // nullptr: English
};
inline const Row& RowOf(Msg m) noexcept {
    // clang-format off
    static const Row k[kMsgCount] = {
        {"the host", "ホスト"},
        {"The host", "ホスト"},
        {"your partner", "パートナー"},
        {"Your partner", "パートナー"},
        {"%s is in a cutscene: you wait until it ends (at most %d s)", "%sはカットシーン中です。終わるまで待ちます（最大%d秒）"},
        {"%s is in a cutscene: you wait until it ends", "%sはカットシーン中です。終わるまで待ちます"},
        {"%s is in a cutscene: you keep playing", "%sはカットシーン中です。プレイを続けます"},
        {"%s is in a cutscene", "%sはカットシーン中です"},
        {"%s's cutscene is over: you go on", "%sのカットシーンが終わりました。再開します"},
        {"Connection to %s lost: reconnecting", "%sとの接続が切れました。再接続しています"},
        {"%s is at the title screen", "%sはタイトル画面にいます"},
        {"Syncing story with %s: their save loads when you are clear", "%sとストーリーを同期中：安全な状態になるとセーブを読み込みます"},
        {"Syncing story with %s: their save loads in %d s", "%sとストーリーを同期中：%d秒後にセーブを読み込みます"},
        {"Waiting for %s to save: you follow their story then", "%sのセーブを待っています：その後ストーリーに合流します"},
        {"%s retried from a checkpoint: you rejoin them", "%sがチェックポイントからやり直しました：合流します"},
        {"%s loaded another save: you follow them", "%sが別のセーブを読み込みました：合流します"},
        {"You joined while %s was playing: hold F or the pad's X to teleport to them",
         "%sのプレイ中に参加しました：FキーかパッドのXボタンを長押しするとそばへテレポートします"},
        {"Connection to %s is back", "%sとの接続が戻りました"},
        {"Your save could not be sent to %s: %s", "%sにセーブを送れませんでした：%s"},
        {"%s is joining: sending your save", "%sが参加しています：セーブを送信中"},
        {"Your partner joins at your first save", "パートナーは最初のセーブで参加します"},
        {"Saving so %s follows your story", "%sがストーリーに合流できるようにセーブしています"},
        {"%s follows your story at your next save", "%sは次のセーブでストーリーに合流します"},
        {"%s is in your world", "%sがあなたの世界にいます"},
        {"%s connected: they join when you start the game", "%sが接続しました：ゲームを始めると参加します"},
        {"Game versions differ: %s vs %s. Update both games.", "ゲームのバージョンが違います：%s と %s。両方を更新してください。"},
        {"Co-op save session stopped: %s", "協力プレイのセーブセッションが停止しました：%s"},
        {"Co-op save session off: %s", "協力プレイのセーブセッションはオフです：%s"},
        {"%s is in the private room", "%sはプライベートルームにいます"},
        {"%s is in the pause menu", "%sはポーズメニューを開いています"},
        {"%s is paused", "%sは一時停止しています"},
        {"%s is in the map", "%sはマップを見ています"},
        {"%s is at a terminal", "%sは端末を操作しています"},
        {"%s is in the cargo menu", "%sは荷物メニューを開いています"},
        {"%s is in photo mode", "%sはフォトモード中です"},
        {"%s is busy", "%sは操作中です"},
        {"Difficulty differs: you play on %s, %s on %s. Shared fights use each game's own setting.",
         "難易度が違います：あなたは%s、%sは%sです。共有の戦闘はそれぞれのゲームの設定で行われます。"},
        {"Very Easy", "ベリーイージー"},
        {"Easy", "イージー"},
        {"Normal", "ノーマル"},
        {"Hard", "ハード"},
        {"Very Hard", "ベリーハード"},
        {"Your copy of %s's cutscene could not play here: you wait until it ends", "%sのカットシーンはここで再生できませんでした。終わるまで待ちます"},
        {"Your copy of %s's cutscene could not play here: you went back to the title and joined again",
         "%sのカットシーンはここで再生できませんでした。タイトルに戻って再参加しました"},
        {"%s's game is in %s: the subtitles of their cutscenes reach you in their language",
         "%sのゲームは%sです。相手のカットシーンの字幕は相手の言語で表示されます"},
    };
    // clang-format on
    const int i = static_cast<int>(m);
    return k[i >= 0 && i < kMsgCount ? i : 0];
}
// The format for `m` in `lang` (English when the language has no translation of it).
inline const char* Text(Msg m, int lang) noexcept {
    const Row& r = RowOf(m);
    if (lang == kJapanese && r.ja) return r.ja;
    return r.en;
}
inline const char* Text(Msg m) noexcept { return Text(m, CurrentLang()); }
// The conversions of a format in order ("sd" for "%s ... %d"; "%%" skipped). The unit test compares each translation's.
inline void Conversions(const char* fmt, char* out, std::size_t cap) noexcept {
    std::size_t n = 0;
    for (const char* p = fmt; p && *p; ++p) {
        if (*p != '%') continue;
        ++p;
        if (*p == '%') continue;
        while (*p && !(*p == 's' || *p == 'd' || *p == 'u' || *p == 'f' || *p == 'x' || *p == 'X')) ++p;
        if (!*p) break;
        if (n + 1 < cap) out[n++] = *p;
    }
    if (cap) out[n < cap ? n : cap - 1] = 0;
}

// ---------------------------------------------------------------- the subtitle prefix (the game's text bytes)
// One code point of UTF-8 at s (n bytes left): its value and length, or false (invalid; the caller skips a byte).
inline bool NextUtf8(const unsigned char* s, std::size_t n, std::uint32_t* cp, std::size_t* len) noexcept {
    if (!n) return false;
    const unsigned char c = s[0];
    if (c < 0x80) return *cp = c, *len = 1, true;
    std::size_t k = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (!k || k > n) return false;
    std::uint32_t v = c & (k == 2 ? 0x1F : k == 3 ? 0x0F : 0x07);
    for (std::size_t i = 1; i < k; ++i) {
        if ((s[i] & 0xC0) != 0x80) return false;
        v = (v << 6) | (s[i] & 0x3F);
    }
    if ((k == 2 && v < 0x80) || (k == 3 && v < 0x800) || (k == 4 && (v < 0x10000 || v > 0x10FFFF))) return false;
    if (v >= 0xD800 && v <= 0xDFFF) return false;
    return *cp = v, *len = k, true;
}
// UTF-8 -> the game's text bytes (UTF-8: controls and invalid bytes dropped). Never cuts a character: stops before one that
// does not fit. Returns the bytes written.
inline std::size_t EncodeLocText(const char* utf8, std::uint8_t* out, std::size_t cap) noexcept {
    std::size_t o = 0;
    if (!utf8 || !out) return 0;
    const unsigned char* s = reinterpret_cast<const unsigned char*>(utf8);
    std::size_t n = std::strlen(utf8);
    while (n) {
        std::uint32_t cp = 0;
        std::size_t len = 0;
        if (!NextUtf8(s, n, &cp, &len)) {
            ++s, --n;
            continue;
        }
        const unsigned char* c = s;
        s += len, n -= len;
        if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp < 0xA0)) continue;
        if (o + len > cap) break;
        std::memcpy(out + o, c, len);
        o += len;
    }
    return o;
}
// The game's text bytes cut to at most cap at a character boundary (a UTF-8 sequence is never split). Returns the length kept.
inline std::size_t CutLocText(const std::uint8_t* b, std::size_t n, std::size_t cap) noexcept {
    std::size_t i = 0;
    while (i < n && b[i]) {
        const std::uint8_t c = b[i];
        const std::size_t k = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : c < 0xF8 ? 4 : 1;
        if (i + k > n || i + k > cap) break;
        i += k;
    }
    return i;
}
// "<name>: <text>" in the game's text bytes: the name (UTF-8, encoded), ": ", then the line's own bytes, all cut to cap at a
// character boundary. No name (empty after encoding): the line alone. Returns the length.
inline std::size_t PrefixLocText(const char* name_utf8, const std::uint8_t* text, std::size_t text_len, std::uint8_t* out,
                                 std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    std::size_t o = EncodeLocText(name_utf8, out, cap > 2 ? cap - 2 : 0);
    if (o) {
        out[o++] = ':';
        out[o++] = ' ';
    }
    if (text && text_len) {
        const std::size_t k = CutLocText(text, text_len, cap - o);
        std::memcpy(out + o, text, k);
        o += k;
    }
    return o;
}

// ---------------------------------------------------------------- the name tag's fonts
// The game's own per-language fonts (interface/fonts/ds/<name>.core, each one FontResource) a name needs beyond the menu font
// and Segoe UI: kana -> Japanese; Han -> Japanese, then Simplified and Traditional Chinese (merged in that order: the first
// that has the glyph draws it); Hangul -> Korean; Arabic -> Arabic.
enum FontBits : unsigned { kFontJp = 1, kFontSc = 2, kFontTc = 4, kFontKr = 8, kFontAr = 16 };
inline constexpr unsigned kFontAll = kFontJp | kFontSc | kFontTc | kFontKr | kFontAr;
inline const char* FontPath(unsigned bit) noexcept {
    switch (bit) {
        case kFontJp: return "interface/fonts/ds/sstjpproregular.core";
        case kFontSc: return "interface/fonts/ds/mxiangheheiscprobook.core";
        case kFontTc: return "interface/fonts/ds/mxiangheheitcbook.core";
        case kFontKr: return "interface/fonts/ds/seolsansbook.core";
        case kFontAr: return "interface/fonts/ds/sstarabic.core";
        default: return nullptr;
    }
}
inline const char* FontLabel(unsigned bit) noexcept {
    switch (bit) {
        case kFontJp: return "Japanese";
        case kFontSc: return "Chinese (Simplified)";
        case kFontTc: return "Chinese (Traditional)";
        case kFontKr: return "Korean";
        case kFontAr: return "Arabic";
        default: return "?";
    }
}
inline unsigned FontsForCodePoint(std::uint32_t c) noexcept {
    if ((c >= 0x3040 && c <= 0x30FF) || (c >= 0x31F0 && c <= 0x31FF) || (c >= 0xFF66 && c <= 0xFF9F)) return kFontJp;
    if ((c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0x3000 && c <= 0x303F) ||
        (c >= 0xFF01 && c <= 0xFF60))
        return kFontJp | kFontSc | kFontTc;
    if ((c >= 0xAC00 && c <= 0xD7AF) || (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F)) return kFontKr;
    if ((c >= 0x0600 && c <= 0x06FF) || (c >= 0x0750 && c <= 0x077F) || (c >= 0xFB50 && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF))
        return kFontAr;
    return 0;
}
inline unsigned FontsFor(const char* utf8) noexcept {
    unsigned m = 0;
    if (!utf8) return 0;
    const unsigned char* s = reinterpret_cast<const unsigned char*>(utf8);
    std::size_t n = std::strlen(utf8);
    while (n) {
        std::uint32_t cp = 0;
        std::size_t len = 0;
        if (!NextUtf8(s, n, &cp, &len)) {
            ++s, --n;
            continue;
        }
        s += len, n -= len;
        m |= FontsForCodePoint(cp);
    }
    return m;
}

}  // namespace st::loc
