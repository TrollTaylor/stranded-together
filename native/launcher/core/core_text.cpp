// Stranded Together launcher core: session text (see core_text.hpp).
// The secret, SteamID, INI and redaction helpers are adapted from Diamond Dogs
// Together's core_text.cpp; session.ini and the status view are new.
#include "core_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "body_table.hpp"   // native/mod, pure data: the character list shared with the mod
#include "core_util.hpp"
#include "fun_table.hpp"      // native/mod, pure: the Fun modes, their options and ranges
#include "redact_rules.hpp"     // native/mod, pure: the mod log's redaction (round 48), used for public addresses anywhere
#include "net_stats_rules.hpp"   // native/mod, pure: the link's reject text and the connecting-too-long rule (round 49)
#include "self_voice_setting.hpp"   // native/mod, pure: the self_voice values the mod understands
#include "split_rules.hpp"          // native/mod, pure: the split_ keys

namespace st::core {
namespace {

bool InAlphabet(char c) { return c != 0 && std::strchr(kAlphabet, c) != nullptr; }

// session.ini textures_dir: an absolute drive path ("C:" then a slash), no control characters, at most 1024 bytes.
bool TexturesDirValid(const std::string& v) {
    if (v.size() < 4 || v.size() > 1024 || v[1] != ':' || (v[2] != '/' && v[2] != 92)) return false;
    for (char c : v)
        if (static_cast<unsigned char>(c) < 32) return false;
    return true;
}

bool IsWordChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsBlank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }
bool IsAlnumAscii(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || IsDigit(c); }

bool ParseIntStrict(const std::string& text, int lo, int hi, int& out) {
    if (text.empty() || text.size() > 9) return false;
    long v = 0;
    for (char c : text) {
        if (!IsDigit(c)) return false;
        v = v * 10 + (c - '0');
    }
    if (v < lo || v > hi) return false;
    out = static_cast<int>(v);
    return true;
}

bool ParseDoubleStrict(const std::string& text, double lo, double hi, double& out) {
    if (text.empty() || text.size() > 16) return false;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (!end || *end != '\0' || !(v >= lo && v <= hi)) return false;
    out = v;
    return true;
}

// Short decimal text for a double: "2", "1.5", "0.25".
std::string ShortDecimal(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    std::string s(buf);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s.empty() ? std::string("0") : s;
}

bool IniBool(const std::string& v) { return v == "1" || v == "true" || v == "yes" || v == "on"; }

}  // namespace

int ParseFunctionKey(const std::string& text) {
    const std::string t = Trim(text);
    if (t.size() < 2 || t.size() > 3 || (t[0] != 'F' && t[0] != 'f')) return 0;
    int n = 0;
    for (std::size_t i = 1; i < t.size(); ++i) {
        if (!IsDigit(t[i])) return 0;
        n = n * 10 + (t[i] - '0');
    }
    if (t[1] == '0') return 0;
    return n >= 1 && n <= 12 ? n : 0;
}

std::string FunctionKeyName(int key) { return key >= 1 && key <= 12 ? "F" + std::to_string(key) : std::string(); }

// ---- Secrets, Steam IDs -------------------------------------------------------
bool IsHostSaveGuestSandbox(const std::string& name) {
    return name == kCoopGuestSandbox || name == kLocalTestGuestSandbox || name == kLocalTestGuest2Sandbox ||
           name == kSplitGuestSandbox;
}

bool IsCanonicalSecret(const std::string& secret) {
    if (secret.size() != 20) return false;
    for (char c : secret)
        if (!InAlphabet(c)) return false;
    return true;
}

std::string NewSecret() {
    std::uint8_t bytes[20]{};
    if (!RandomBytes(bytes, sizeof(bytes))) return {};
    std::string out;
    for (std::uint8_t b : bytes) out.push_back(kAlphabet[b & 31]);
    return out;
}

bool IsIndividualSteamId64(const std::string& text) {
    if (text.size() != 17 || text[0] < '1' || text[0] > '9') return false;
    std::uint64_t id = 0;
    for (char c : text) {
        if (!IsDigit(c)) return false;
        id = id * 10 + static_cast<std::uint64_t>(c - '0');
    }
    return (id >> 32) == 0x01100001ull && (id & 0xFFFFFFFFull) != 0;
}

std::string VisitEpisodeProblem(int visit_ep_max) {
    if (visit_ep_max >= 1 && visit_ep_max <= 15) return "";
    return "Choose under Hosts up to the latest episode you have reached first, so no host further on spoils your story.";
}

bool NormalizeVisitBlockList(const std::string& typed, std::string& out) {
    std::string result, cur;
    int n = 0;
    bool ok = true;
    auto flush = [&] {
        if (cur.empty()) return;
        if (!IsIndividualSteamId64(cur) || ++n > 32) ok = false;
        else result += (result.empty() ? "" : ",") + cur;
        cur.clear();
    };
    for (char c : typed) {
        if (c == ',' || c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ';') flush();
        else cur += c;
    }
    flush();
    if (!ok) return false;
    out = result;
    return true;
}

bool VisitBlockListValid(const std::string& text) {
    std::string canon;
    return NormalizeVisitBlockList(text, canon) && canon == text;
}

std::string SteamId64FromAccount(std::uint32_t account) {
    if (account == 0) return {};
    return Decimal(kSteamIdBase + account);
}

bool IsCanonicalIPv4(const std::string& text) {
    int parts = 0;
    std::size_t i = 0;
    while (parts < 4) {
        const std::size_t start = i;
        int octet = 0;
        while (i < text.size() && IsDigit(text[i]) && i - start < 3) octet = octet * 10 + (text[i++] - '0');
        if (i == start || octet > 255 || (i - start > 1 && text[start] == '0')) return false;
        ++parts;
        if (parts < 4) {
            if (i >= text.size() || text[i] != '.') return false;
            ++i;
        }
    }
    return i == text.size();
}

bool IsValidPlayerName(const std::string& name) {
    if (name.empty() || name.size() > 32) return false;
    if (name.front() == ' ' || name.back() == ' ') return false;
    for (char c : name) {
        if (c < 0x20 || c > 0x7E) return false;
        if (c == '#' || c == ';' || c == '=' || c == '"' || c == '\'') return false;
    }
    return true;
}

// ---- Characters ------------------------------------------------------------------
std::vector<CharacterChoice> OfferedCharacters() {
    std::vector<CharacterChoice> out;
    for (std::size_t i = 0; i < bodies::OfferedCount(); ++i) {
        const bodies::Body& b = bodies::OfferedAt(i);
        out.push_back({b.key, b.label, (b.flags & bodies::kRecommended) != 0});
    }
    return out;
}

bool IsOfferedCharacter(const std::string& key) {
    for (std::size_t i = 0; i < bodies::OfferedCount(); ++i)
        if (key == bodies::OfferedAt(i).key) return true;
    return false;
}

std::string CharacterKeyOrSam(const std::string& key) {
    // FindByKey ignores case, like the mod reading session.ini; the table's own spelling is kept.
    const bodies::Body* b = bodies::FindByKey(key.c_str());
    return b && b->offered ? std::string(b->key) : std::string(kHostCharacter);
}

std::string CharacterLabel(const std::string& key) {
    const bodies::Body* b = bodies::FindByKey(CharacterKeyOrSam(key).c_str());
    return b ? std::string(b->label) : std::string("Sam");
}

bool IsBasicCharacter(const std::string& key) { return key == kHostCharacter || key == kGuestCharacter; }

std::string CharacterPickOrDefault(const std::string& key, const std::string& fallback) {
    const bodies::Body* b = bodies::FindByKey(key.c_str());
    return b && b->offered ? std::string(b->key) : fallback;
}

bool IsRecommendedCharacter(const std::string& key) {
    const bodies::Body* b = bodies::FindByKey(key.c_str());
    return b && b->offered && (b->flags & bodies::kRecommended) && key == b->key;
}

std::string PickCharacter(const std::string& key, const std::string& fallback) { return CharacterPickOrDefault(key, fallback); }

std::vector<CharacterChoice> CharacterChoices() {
    // Recommended: Sam, Fragile (porter suit), the porter, in this order (the user's decision 2026-12-08)
    static const char* const kTop[] = {kHostCharacter, kGuestCharacter, "porter"};
    std::vector<CharacterChoice> all = OfferedCharacters(), out, rest;
    for (const char* k : kTop)
        for (const CharacterChoice& c : all)
            if (c.key == k && c.recommended) out.push_back(c);
    for (const CharacterChoice& c : all) {
        bool top = false;
        for (const CharacterChoice& t : out) top |= t.key == c.key;
        if (!top) rest.push_back(CharacterChoice{c.key, c.label, false});
    }
    std::stable_sort(rest.begin(), rest.end(), [](const CharacterChoice& a, const CharacterChoice& b) { return a.label < b.label; });
    out.insert(out.end(), rest.begin(), rest.end());
    return out;
}

// ---- session.ini ----------------------------------------------------------------
namespace {

// The fun_ lines of a file: "" when they are fine, else the reason.
std::string FunProblem(const SessionIni& s) {
    if (!s.fun.empty() && s.role != "host") return "the fun_ keys are for a host only";
    if (s.fun_expected) {
        if (s.fun_expected < 0 || (static_cast<unsigned>(s.fun_expected) & ~fun::kAllModes)) return "fun_expected has a mode that does not exist";
        if (s.role != "guest" || s.visit) return "fun_expected is for a guest only, and a visit has no Fun modes";
    }
    std::uint32_t on = 0;
    for (const auto& kv : s.fun) {
        const fun::Option* option = nullptr;
        const fun::Mode* mode = fun::FindByKey(kv.first, &option);
        if (!mode) return kv.first + " is not a fun_ key";
        if (option ? fun::ClampOption(*option, kv.second) != kv.second : kv.second != 1) return kv.first + " has a value outside its range";
        if (option && !s.fun.count(mode->key)) return kv.first + " needs " + mode->key + "=1";
        if (s.max_players < mode->min_players || s.max_players > mode->max_players) return std::string(mode->key) + " does not go with this number of players";
        on |= fun::Mask(mode->bit);
    }
    for (unsigned bit = 0; bit < fun::kBitCount; ++bit) {
        const fun::Mode* mode = fun::FindByBit(bit);
        if (mode && (on & fun::Mask(bit)) && (on & mode->excludes)) return std::string(mode->key) + " cannot be on together with another mode that is on";
    }
    return {};
}

// The split_ lines of a file: "" when they are fine, else the reason.
std::string SplitProblem(const SessionIni& s) {
    if (s.split_player == 0) {
        if (!s.split_rect.empty() || !s.split_input.empty() || !s.split_pad.empty() || !s.split_control.empty() || s.split_settings || s.split_volume != 100 ||
            !s.split_audio.empty() || !s.split_audio_peer.empty())
            return "the split_ keys need split_player";
        return {};
    }
    const bool host = s.role == "host", guest = s.role == "guest";
    split::Raw raw;
    raw.player = s.split_player;
    raw.rect = s.split_rect;
    raw.input = s.split_input;
    raw.pad = s.split_pad;
    raw.control = s.split_control;
    raw.volume = s.split_volume;
    raw.audio = s.split_audio;
    raw.audio_peer = s.split_audio_peer;
    raw.settings = s.split_settings;
    raw.host = host;
    raw.guest = guest;
    raw.sandbox = !s.sandbox_saves.empty();
    raw.second_instance = s.second_instance;
    split::SplitConfig checked;
    const char* why = nullptr;
    const bool ok = split::Check(raw, &checked, &why);
    if (!ok || why) return why ? why : "the split_ keys are not valid";
    if (s.split_control.empty()) return "split_control is missing";
    if (s.split_player != (host ? 1 : 2)) return "split screen is player 1 as the host and player 2 as the guest";
    if (s.transport != "udp" || s.udp_peer != "127.0.0.1" || !s.host_save) return "split screen is two games on this PC (udp to 127.0.0.1) with host_save=1";
    if (!s.local_input.empty() || !s.local_window.empty()) return "split screen does not go with local_input or local_window";
    if (guest && (!s.second_instance || !s.appdir_settings)) return "split screen's guest needs second_instance=1 and appdir_settings=1";
    return {};
}

}  // namespace

bool MakeSessionIniText(const SessionIni& s, std::string& text, std::string& error) {
    text.clear();
    const bool host = s.role == "host", guest = s.role == "guest", echo = s.role == "echo", solo = s.role == "solo";
    if (!host && !guest && !echo && !solo) {
        error = "role must be host, guest, echo or solo";
        return false;
    }
    if (!s.boots_look.empty() && s.boots_look != "own" && s.boots_look != "prop") {
        error = "boots_look must be own or prop";
        return false;
    }
    if (!s.room_outfit.empty() && s.room_outfit != "black" && s.room_outfit != "suit") {
        error = "room_outfit must be black or suit";
        return false;
    }
    if (!s.textures_dir.empty() && !TexturesDirValid(s.textures_dir)) {
        error = "textures_dir must be a full folder path";
        return false;
    }
    if (solo && !s.secret.empty()) {
        error = "a solo (debug tools only) session has no secret";
        return false;
    }
    if (FunctionKeyName(s.debug_menu_key).empty()) {
        error = "debug_menu_key must be F1 to F12";
        return false;
    }
    const bool udp = s.transport == "udp";
    if (!udp && s.transport != "steam") {
        error = "transport must be steam or udp";
        return false;
    }
    // Friendly visits: a visitor boots without a host or a code (the visit hands one over); any secret given must still be canonical.
    const bool visitor_no_code = guest && s.visit && s.secret.empty();
    if ((host || guest) && !visitor_no_code && !IsCanonicalSecret(s.secret)) {
        error = "the secret must be 20 canonical Crockford base32 characters";
        return false;
    }
    if (echo && !s.secret.empty() && !IsCanonicalSecret(s.secret)) {
        error = "the secret must be 20 canonical Crockford base32 characters";
        return false;
    }
    if (guest && !udp && !s.visit && !IsIndividualSteamId64(s.peer_steamid)) {
        error = "a Steam guest needs the host's SteamID64";
        return false;
    }
    if (!s.peer_steamid.empty() && !IsIndividualSteamId64(s.peer_steamid)) {
        error = "peer_steamid is not an individual SteamID64";
        return false;
    }
    if (udp) {
        if (!IsCanonicalIPv4(s.udp_peer)) {
            error = "udp_peer must be an IPv4 address such as 192.168.1.20";
            return false;
        }
        if (s.udp_port_local < 1 || s.udp_port_local > 65535 || s.udp_port_peer < 1 || s.udp_port_peer > 65535) {
            error = "UDP ports must be 1 to 65535";
            return false;
        }
    }
    if (s.send_hz < 1 || s.send_hz > 120) {
        error = "send_hz must be 1 to 120";
        return false;
    }
    if (s.interp_delay_ms < 0 || s.interp_delay_ms > 1000) {
        error = "interp_delay_ms must be 0 to 1000";
        return false;
    }
    if (!(s.echo_delay_s >= 0.0 && s.echo_delay_s <= kMaxEchoDelayS) || !(s.echo_offset_m >= 0.0 && s.echo_offset_m <= kMaxEchoOffsetM)) {
        error = "echo_delay_s must be 0 to 10 and echo_offset_m 0 to 20";
        return false;
    }
    if (!s.sandbox_saves.empty()) {
        bool name_ok = s.sandbox_saves.size() <= 40;
        for (char c : s.sandbox_saves)
            name_ok = name_ok && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-');
        if (!name_ok) {
            error = "sandbox_saves must be a folder name of letters, digits, '_' and '-'";
            return false;
        }
    } else if (s.sandbox_foreign_saves || s.appdir_settings || s.second_instance) {
        error = "sandbox_foreign_saves, appdir_settings and second_instance need sandbox_saves";
        return false;
    }
    if (s.host_save && !host && !guest) {
        error = "host_save is only for a host or a guest";
        return false;
    }
    if (s.max_players < 2 || s.max_players > kMaxSessionPlayers || (s.max_players > 2 && !host)) {
        error = "max_players is 2 to " + std::to_string(kMaxSessionPlayers) + ", and above 2 only for a host";
        return false;
    }
    if (s.instance_number != 0 && (s.instance_number != 3 || !s.second_instance)) {
        error = "instance_number is 3 (the third game on this PC), with second_instance";
        return false;
    }
    // The one rule of the host-held save: a guest never runs it on its own saves. The private folder's keys come with
    // host_save, or nothing is written.
    if (guest && s.host_save && (!IsHostSaveGuestSandbox(s.sandbox_saves) || !s.sandbox_foreign_saves)) {
        error = std::string("a host_save guest needs sandbox_saves=") + kCoopGuestSandbox + " (or " + kLocalTestGuestSandbox +
                " in the local test) and sandbox_foreign_saves=1 (it never runs on its own saves)";
        return false;
    }
    // Friendly visits (docs/coop-session.md "Friendly visits").
    if (s.visits && (!host || !s.host_save)) {
        error = "visits=1 (Allow friendly visitors) is for a host with host_save=1 only";
        return false;
    }
    if (s.visits && (s.visit_len_s < 30 || s.visit_len_s > 7200)) {
        error = "visit_len_s must be 30 to 7200";
        return false;
    }
    if (s.visit && (!guest || !s.host_save || !IsHostSaveGuestSandbox(s.sandbox_saves) || !s.sandbox_foreign_saves)) {
        error = std::string("visit=1 (Visit someone) is for a guest on the coop-guest redirect only: host_save=1, sandbox_saves=") +
                kCoopGuestSandbox + " and sandbox_foreign_saves=1 (a visit never runs on the visitor's own saves)";
        return false;
    }
    if (s.visit_ep_max < 0 || s.visit_ep_max > 15 || (s.visit_ep_max && !s.visit)) {
        error = "visit_ep_max is 0 to 15, and only with visit=1";
        return false;
    }
    if ((s.visit_lobby || !s.visit_blocked.empty()) && !s.visits && !s.visit) {
        error = "visit_lobby and visit_blocked need visits=1 or visit=1";
        return false;
    }
    if (!VisitBlockListValid(s.visit_blocked)) {
        error = "visit_blocked is SteamID64s separated by commas";
        return false;
    }
    if (s.story_guest_lock < 0 || s.story_guest_lock > 3) {
        error = "story_guest_lock must be 0..3";
        return false;
    }
    if (s.strip_order_cargo < 0 || s.strip_order_cargo > 2) {
        error = "strip_order_cargo must be 0..2";
        return false;
    }
    if (s.guest_kit < 0 || s.guest_kit > 2) {
        error = "guest_kit must be 0..2";
        return false;
    }
    if (s.resource_ledger < 0 || s.resource_ledger > 1) {
        error = "resource_ledger must be 0..1";
        return false;
    }
    if (!s.local_input.empty() && s.local_input != "host" && s.local_input != "host_pad" && s.local_input != "guest") {
        error = "local_input must be host, host_pad or guest";
        return false;
    }
    if (!s.local_window.empty() && s.local_window != "left" && s.local_window != "right") {
        error = "local_window must be left or right";
        return false;
    }
    if (s.frame_cap != 0 && (s.frame_cap < 15 || s.frame_cap > 240)) {
        error = "frame_cap must be 0 or 15 to 240";
        return false;
    }
    // Only offered bodies: a body nobody has seen work in game is never sent to a partner.
    if (!s.my_character.empty() && !IsOfferedCharacter(s.my_character)) {
        std::string keys;
        for (const CharacterChoice& c : OfferedCharacters()) keys += (keys.empty() ? "" : ", ") + c.key;
        error = "my_character must be one of the offered characters (" + keys + ")";
        return false;
    }
    if (!s.partner_body.empty() && s.partner_body != "real" && s.partner_body != "holo") {
        error = "partner_body must be real or holo";
        return false;
    }
    if (!s.self_voice.empty() && !selfvoice::ParseMode(s.self_voice, nullptr)) {
        error = "self_voice must be auto, sam or mute";
        return false;
    }
    if (s.partner_volume < 0 || s.partner_volume > 100) {
        error = "partner_volume must be 0..100";
        return false;
    }
    if (!s.name.empty() && !IsValidPlayerName(s.name)) {
        error = "the name may only use plain letters, digits, spaces and simple punctuation (32 characters at most)";
        return false;
    }
    error = FunProblem(s);
    if (!error.empty()) return false;
    error = SplitProblem(s);
    if (!error.empty()) return false;
    std::string t;
    t += kHeader;
    t += s.one_shot ? ". The mod renames it to session.last.ini once read; without this file the game runs unmodded.\n"
                    : ". Deleted after the game exits; without this file the game runs unmodded.\n";
    t += "role=" + s.role + "\n";
    t += "transport=" + s.transport + "\n";
    if (!s.peer_steamid.empty()) t += "peer_steamid=" + s.peer_steamid + "\n";
    if (!s.secret.empty()) t += "secret=" + s.secret + "\n";
    if (udp) {
        t += "udp_peer=" + s.udp_peer + "\n";
        t += "udp_port_local=" + std::to_string(s.udp_port_local) + "\n";
        t += "udp_port_peer=" + std::to_string(s.udp_port_peer) + "\n";
    }
    t += "send_hz=" + std::to_string(s.send_hz) + "\n";
    t += "interp_delay_ms=" + std::to_string(s.interp_delay_ms) + "\n";
    t += "echo_delay_s=" + ShortDecimal(s.echo_delay_s) + "\n";
    t += "echo_offset_m=" + ShortDecimal(s.echo_offset_m) + "\n";
    t += std::string("partner_activate=") + (s.partner_activate ? "1" : "0") + "\n";
    t += std::string("verbose=") + (s.verbose ? "1" : "0") + "\n";
    t += std::string("debug_menu=") + (s.debug_menu ? "1" : "0") + "\n";
    t += "debug_menu_key=" + FunctionKeyName(s.debug_menu_key) + "\n";
    if (s.dev_tools) t += "dev_tools=1\n";
    t += std::string("one_shot=") + (s.one_shot ? "1" : "0") + "\n";
    if (!s.name.empty()) t += "name=" + s.name + "\n";
    if (!s.sandbox_saves.empty()) {
        t += "sandbox_saves=" + s.sandbox_saves + "\n";
        if (s.sandbox_foreign_saves) t += "sandbox_foreign_saves=1\n";
        if (s.appdir_settings) t += "appdir_settings=1\n";
        if (s.second_instance) t += "second_instance=1\n";
        if (s.second_instance && s.instance_number == 3) t += "instance_number=3\n";
    }
    // Round 33: the mod takes a guest ini without host_save for host_save=1 (the guest never has a save), so a guest without
    // it (the local test's old mode, on its own redirected folder) says host_save=0.
    if (s.host_save) t += "host_save=1\n";
    else if (guest) t += "host_save=0\n";
    if (host && s.max_players > 2) t += "max_players=" + std::to_string(s.max_players) + "\n";
    if (s.visits) t += "visits=1\nvisit_len_s=" + std::to_string(s.visit_len_s) + "\n";   // friendly visits (only when on)
    if (s.visit) t += "visit=1\n";
    if (s.visit_ep_max) t += "visit_ep_max=" + std::to_string(s.visit_ep_max) + "\n";
    if (s.visit_lobby) t += "visit_lobby=1\n";
    if (!s.visit_blocked.empty()) t += "visit_blocked=" + s.visit_blocked + "\n";
    if (!s.local_input.empty()) t += "local_input=" + s.local_input + "\n";
    if (s.frame_cap) t += "frame_cap=" + std::to_string(s.frame_cap) + "\n";
    if (!s.local_window.empty()) t += "local_window=" + s.local_window + "\n";
    if (s.mouse_lock) t += "mouse_lock=1\n";
    if (!s.textures_dir.empty()) t += "textures_dir=" + s.textures_dir + "\n";
    if (!s.boots_look.empty()) t += "boots_look=" + s.boots_look + "\n";
    if (!s.room_outfit.empty()) t += "room_outfit=" + s.room_outfit + "\n";
    if (!s.textures_defaults) t += "textures_defaults=0\n";
    if (s.world_sync) t += "world_sync=1\n";
    else if (s.host_save) t += "world_sync=0\n";  // the mod's default is on with host_save=1 (W3): a session says which
    // Round 39 (G41): the guest lock, for every host_save guest (her game is the one that refuses).
    if (guest && s.host_save) t += "story_guest_lock=" + std::to_string(s.story_guest_lock) + "\n";
    // Round 40 (G50): her copy of his order cargo after each load, for every host_save guest (her game is the one that strips).
    if (guest && s.host_save) t += "strip_order_cargo=" + std::to_string(s.strip_order_cargo) + "\n";
    // Round 42 (G62): her own kit across loads of his save, for every host_save guest (her game is the one that restores).
    if (guest && s.host_save) t += "guest_kit=" + std::to_string(s.guest_kit) + "\n";
    // Round 42 (G63): the host pays for what the guest spends, for every host_save host and guest (both games take part).
    if ((host || guest) && s.host_save) t += "resource_ledger=" + std::to_string(s.resource_ledger) + "\n";
    // Round 39 (G42): the host's follow save, for every host_save host (his game is the one that saves).
    if (host && s.host_save) t += std::string("story_follow_quicksave=") + (s.story_follow_quicksave ? "1" : "0") + "\n";
    // Each player's pick, host and guest alike (both may pick the same). Written for every host (sam
    // when nothing was picked), so his character is plain in the file; another role only when set.
    if (host || !s.my_character.empty()) t += "my_character=" + (s.my_character.empty() ? std::string("sam") : s.my_character) + "\n";
    if (!s.partner_body.empty()) t += "partner_body=" + s.partner_body + "\n";
    // Self view: any role whose character is not Sam needs it (Sam is the game's own body).
    if (s.self_character && !s.my_character.empty() && s.my_character != "sam") t += "self_character=1\n";
    if (!s.self_voice.empty()) t += "self_voice=" + s.self_voice + "\n";
    if (s.voice_sync) t += "voice_sync=1\n";
    if (s.voice_subtitles) t += "voice_subtitles=1\n";
    if (s.sound_sync) t += "sound_sync=1\n";
    if (s.sound_sync && s.partner_volume < 100) t += "partner_volume=" + std::to_string(s.partner_volume) + "\n";
    if (!s.name_tags) t += "name_tags=0\n";
    if (!s.partner_collision) t += "partner_collision=0\n";
    if (!s.partner_vehicle_damage) t += "partner_vehicle_damage=0\n";
    if (!s.shots_sync) t += "shots_sync=0\n";
    // Friendly fire: the host's rule only (the guest's game follows it over the link and ignores a key of its own).
    if (host && s.friendly_fire) t += "friendly_fire=1\n";
    // The Fun modes, split screen and player 2's statistics come last and only when set: every file without them is the same,
    // byte for byte, as before they existed.
    if (!s.guest_stats) t += "guest_stats=0\n";
    std::size_t modes = 0;
    const fun::Mode* mode = fun::Modes(&modes);
    for (std::size_t i = 0; i < modes; ++i) {
        const auto line = [&](const char* key) {
            const auto at = s.fun.find(key);
            if (at != s.fun.end()) t += at->first + "=" + std::to_string(at->second) + "\n";
        };
        line(mode[i].key);
        for (int o = 0; o < mode[i].option_count; ++o) line(mode[i].options[o].key);
    }
    if (s.fun_expected) t += "fun_expected=" + std::to_string(s.fun_expected) + "\n";
    if (s.split_player) {
        t += "split_player=" + std::to_string(s.split_player) + "\n";
        t += "split_rect=" + s.split_rect + "\n";
        t += "split_input=" + s.split_input + "\n";
        t += "split_pad=" + (s.split_pad.empty() ? std::string("none") : s.split_pad) + "\n";
        t += "split_volume=" + std::to_string(s.split_volume) + "\n";
        if (!s.split_audio.empty()) t += "split_audio=" + s.split_audio + "\n";
        if (!s.split_audio_peer.empty()) t += "split_audio_peer=" + s.split_audio_peer + "\n";
        t += "split_control=" + s.split_control + "\n";
        if (s.split_settings) t += "split_settings=1\n";
    }
    text = std::move(t);
    return true;
}

namespace {
// One fun_, split_ or guest_stats line. False: malformed. An unknown fun_ or split_ key is ignored like any unknown key.
bool ParseNewKey(const std::string& k, const std::string& v, SessionIni& out) {
    const auto flag = [&](bool& to) { return (v == "0" || v == "1") && (to = v == "1", true); };
    if (k == "guest_stats") return flag(out.guest_stats);
    if (k == "fun_expected") return ParseIntStrict(v, 0, static_cast<int>(fun::kAllModes), out.fun_expected);
    if (k == "split_player") return ParseIntStrict(v, 0, 2, out.split_player);
    if (k == "split_rect") return split::ParseRect(v, nullptr) && (out.split_rect = v, true);
    if (k == "split_input") return split::ParseInput(v, nullptr) && (out.split_input = v, true);
    if (k == "split_pad") return split::ParsePad(v, nullptr) && (out.split_pad = v, true);
    if (k == "split_volume") return ParseIntStrict(v, 0, 100, out.split_volume);
    if (k == "split_audio") return split::AudioIdOk(v) && (out.split_audio = v, true);
    if (k == "split_audio_peer") return split::AudioIdOk(v) && (out.split_audio_peer = v, true);
    if (k == "split_control") return split::ControlOk(v) && (out.split_control = v, true);
    if (k == "split_settings") return flag(out.split_settings);
    const fun::Option* option = nullptr;
    const fun::Mode* mode = fun::FindByKey(k, &option);
    if (!mode) return true;
    int n = 0;
    if (!ParseIntStrict(v, option ? option->min : 0, option ? option->max : 1, n)) return false;
    if (option || n) out.fun[k] = n;
    else out.fun.erase(k);
    return true;
}
}  // namespace

bool ParseSessionIniText(const std::string& text, SessionIni& out, std::string& error) {
    out = SessionIni{};
    out.transport = "steam";
    out.one_shot = false;   // absent = a persistent (hand-written) file
    out.self_voice.clear(); // absent = not written (the mod keeps Sam's voice)
    for (const auto& kv : ParseIni(text)) {
        const std::string& k = kv.first;
        const std::string& v = kv.second;
        bool ok = true;
        // The newer keys, outside the else-if chain below (it is as long as the compiler takes: C1061)
        if (StartsWith(k, "fun_") || StartsWith(k, "split_") || k == "guest_stats") {
            if (!ParseNewKey(k, v, out)) {
                error = "session.ini: " + k + " is malformed";
                return false;
            }
            continue;
        }
        if (k == "role") out.role = v;
        else if (k == "transport") out.transport = v;
        else if (k == "peer_steamid") out.peer_steamid = v;
        else if (k == "secret") out.secret = v;
        else if (k == "udp_peer") out.udp_peer = v;
        else if (k == "udp_port_local") ok = ParseIntStrict(v, 1, 65535, out.udp_port_local);
        else if (k == "udp_port_peer") ok = ParseIntStrict(v, 1, 65535, out.udp_port_peer);
        else if (k == "send_hz") ok = ParseIntStrict(v, 1, 120, out.send_hz);
        else if (k == "interp_delay_ms") ok = ParseIntStrict(v, 0, 1000, out.interp_delay_ms);
        else if (k == "echo_delay_s") ok = ParseDoubleStrict(v, 0.0, kMaxEchoDelayS, out.echo_delay_s);
        else if (k == "echo_offset_m") ok = ParseDoubleStrict(v, 0.0, kMaxEchoOffsetM, out.echo_offset_m);
        else if (k == "verbose") out.verbose = IniBool(v);
        else if (k == "partner_activate") out.partner_activate = IniBool(v);
        else if (k == "debug_menu") out.debug_menu = IniBool(v);
        else if (k == "dev_tools") out.dev_tools = IniBool(v);
        else if (k == "one_shot") out.one_shot = IniBool(v);
        else if (k == "debug_menu_key") ok = (out.debug_menu_key = ParseFunctionKey(v)) != 0;
        else if (k == "name") out.name = v;
        else if (k == "sandbox_saves") out.sandbox_saves = v;
        else if (k == "sandbox_foreign_saves") out.sandbox_foreign_saves = IniBool(v);
        else if (k == "appdir_settings") out.appdir_settings = IniBool(v);
        else if (k == "second_instance") out.second_instance = IniBool(v);
        else if (k == "instance_number") ok = ParseIntStrict(v, 2, 3, out.instance_number);
        else if (k == "max_players") ok = ParseIntStrict(v, 2, kMaxSessionPlayers, out.max_players);
        else if (k == "visits") ok = (v == "0" || v == "1") && (out.visits = v == "1", true);
        else if (k == "visit") ok = (v == "0" || v == "1") && (out.visit = v == "1", true);
        else if (k == "visit_lobby") ok = (v == "0" || v == "1") && (out.visit_lobby = v == "1", true);
        else if (k == "visit_len_s") ok = ParseIntStrict(v, 30, 7200, out.visit_len_s);
        else if (k == "visit_ep_max") ok = ParseIntStrict(v, 0, 15, out.visit_ep_max);
        else if (k == "visit_blocked") ok = VisitBlockListValid(v) && (out.visit_blocked = v, true);
        else if (k == "host_save") out.host_save = IniBool(v);
        else if (k == "local_input") out.local_input = v;
        else if (k == "frame_cap") ok = ParseIntStrict(v, 0, 240, out.frame_cap);
        else if (k == "local_window") out.local_window = v;
        else if (k == "mouse_lock") ok = (v == "0" || v == "1") && (out.mouse_lock = v == "1", true);
        else if (k == "textures_dir") ok = TexturesDirValid(v) && (out.textures_dir = v, true);
        else if (k == "boots_look") ok = (v == "own" || v == "prop") && (out.boots_look = v, true);
        else if (k == "room_outfit") ok = (v == "black" || v == "suit") && (out.room_outfit = v, true);
        else if (k == "textures_defaults") ok = (v == "0" || v == "1") && (out.textures_defaults = v == "1", true);
        else if (k == "world_sync") ok = (v == "0" || v == "1") && (out.world_sync = v == "1", true);
        else if (k == "story_guest_lock") ok = ParseIntStrict(v, 0, 3, out.story_guest_lock);
        else if (k == "strip_order_cargo") ok = ParseIntStrict(v, 0, 2, out.strip_order_cargo);
        else if (k == "guest_kit") ok = ParseIntStrict(v, 0, 2, out.guest_kit);
        else if (k == "resource_ledger") ok = ParseIntStrict(v, 0, 1, out.resource_ledger);
        else if (k == "story_follow_quicksave") ok = (v == "0" || v == "1") && (out.story_follow_quicksave = v == "1", true);
        else if (k == "my_character") out.my_character = v;
        else if (k == "partner_body") out.partner_body = v;
        else if (k == "self_character") out.self_character = IniBool(v);
        else if (k == "self_voice") ok = selfvoice::ParseMode(v, nullptr) && (out.self_voice = v, true);
        else if (k == "voice_sync") out.voice_sync = IniBool(v);
        else if (k == "voice_subtitles") out.voice_subtitles = IniBool(v);
        else if (k == "sound_sync") out.sound_sync = IniBool(v);
        else if (k == "partner_volume") ok = ParseIntStrict(v, 0, 100, out.partner_volume);
        else if (k == "name_tags") out.name_tags = IniBool(v);
        else if (k == "partner_collision") out.partner_collision = IniBool(v);
        else if (k == "partner_vehicle_damage") out.partner_vehicle_damage = IniBool(v);
        else if (k == "shots_sync") out.shots_sync = IniBool(v);
        else if (k == "friendly_fire") ok = (v == "0" || v == "1") && (out.friendly_fire = v == "1", true);
        if (!ok) {
            error = "session.ini: " + k + " is malformed";
            return false;
        }
    }
    if (out.role != "host" && out.role != "guest" && out.role != "echo" && out.role != "solo") {
        error = "session.ini: no valid role";
        return false;
    }
    return true;
}

bool IsGeneratedIniText(const std::string& text) {
    std::string t = text;
    if (t.size() >= 3 && static_cast<unsigned char>(t[0]) == 0xEF && static_cast<unsigned char>(t[1]) == 0xBB &&
        static_cast<unsigned char>(t[2]) == 0xBF)
        t = t.substr(3);
    return StartsWith(t, kHeader);
}

std::vector<std::pair<std::string, std::string>> ParseIni(const std::string& text) {
    std::vector<std::pair<std::string, std::string>> out;
    std::string body = text;
    if (body.size() >= 3 && static_cast<unsigned char>(body[0]) == 0xEF && static_cast<unsigned char>(body[1]) == 0xBB &&
        static_cast<unsigned char>(body[2]) == 0xBF)
        body = body.substr(3);
    for (const std::string& raw : SplitLines(body)) {
        const std::string line = Trim(raw);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos || eq < 1) continue;
        const std::string key = Trim(line.substr(0, eq));
        const std::string value = Trim(line.substr(eq + 1));
        bool replaced = false;
        for (auto& kv : out)
            if (kv.first == key) {
                kv.second = value;
                replaced = true;
            }
        if (!replaced) out.emplace_back(key, value);
    }
    return out;
}

// ---- link-status.json -----------------------------------------------------------
json::Value ParseStatusText(const std::string& text, std::uint32_t expected_pid) {
    json::Value v;
    if (text.empty() || !json::Parse(text, v) || !v.is_object()) return {};
    const json::Value* ver = v.Find("v");
    if (!ver || ver->AsInt(-1) != 1 || !v.Find("state")) return {};
    if (expected_pid) {
        const json::Value* pid = v.Find("pid");
        if (!pid || pid->AsInt(-1) != static_cast<std::int64_t>(expected_pid)) return {};
    }
    return v;
}

bool StatusTimeFresh(const json::Value& status, std::int64_t now_ms) {
    if (!status.is_object()) return false;
    std::int64_t t = 0;
    if (!ParseUtc(status.Str("time_utc"), t)) return false;
    const std::int64_t age = now_ms - t;
    return age <= kStatusStaleMs && age >= -kStatusStaleMs;   // a clock a little ahead still counts
}

StatusView StatusViewOf(const json::Value& status, bool fresh, const std::string& role) {
    StatusView v;
    const bool host = role == "host";
    const bool echo = role == "echo";
    if (!status.is_object()) {
        v.headline = "Waiting for the mod";
        v.detail = "The game is starting. Co-op reports in once the game has loaded.";
        return v;
    }
    v.state = status.Str("state");
    v.transport = status.Str("transport");
    v.route = status.Str("route");
    v.peer = PeerDisplay(status.Str("peer"));
    v.remote = status.Str("remote");
    v.reason = status.Str("reason");
    v.features_off = status.Str("features_off");
    v.rtt_ms = static_cast<int>(status.Int("rtt_ms", 0));
    v.fresh = fresh;
    if (const json::Value* net = status.Find("net"); net && net->is_object()) {   // round 49 (M2 G15 / G11)
        v.connecting_s = static_cast<int>(net->Int("connecting_s", 0));
        v.reject = net->Str("reject");
        if (v.state == "connected") {
            const auto num = [&](const char* key) {
                const json::Value* x = net->Find(key);
                return x ? x->AsDouble(0.0) : 0.0;
            };
            char q[160];
            std::snprintf(q, sizeof(q), "Loss %.1f %%, jitter %lld ms, up %.1f KB/s, down %.1f KB/s", num("loss_permille") / 10.0,
                          static_cast<long long>(net->Int("jitter_ms", 0)), num("tx_kbs"), num("rx_kbs"));
            v.quality = q;
        }
    }
    if (!fresh) {
        v.headline = "The game is not responding";
        v.detail = "Co-op has not reported for a while. If the game has frozen or closed, this clears by itself once it exits.";
        v.tone = StatusView::Tone::warn;
        v.rtt_ms = 0;
        return v;
    }
    const std::string partner = v.peer.empty() ? std::string("your partner") : v.peer;
    const std::string& s = v.state;
    const std::string because = v.reason.empty() ? std::string() : " (" + v.reason + ")";
    if (role == "solo") {
        v.remote.clear();
        if (s == "error") {
            v.headline = "The debug tools hit an error";
            v.detail = v.reason.empty() ? std::string("See the mod log on the Debug page.") : v.reason;
            v.tone = StatusView::Tone::bad;
        } else {
            v.headline = "Debug tools running";
            v.detail = "No partner and no network: the in-game debug menu and the mod log are on.";
            v.tone = StatusView::Tone::good;
            v.connected = true;
        }
        return v;
    }
    if (echo) {
        if (s == "error") {
            v.headline = "The solo test hit an error";
            v.detail = v.reason.empty() ? std::string("Collect logs from Tools and report it.") : v.reason;
            v.tone = StatusView::Tone::bad;
        } else if (v.remote == "visible") {
            v.headline = "Solo test running";
            v.detail = "Your echo follows a few seconds behind you. Walk around and watch it replay your steps.";
            v.tone = StatusView::Tone::good;
            v.connected = true;
        } else if (v.remote == "failed") {
            v.headline = "The echo could not appear";
            v.detail = "The mod is running, but the copy of your character could not be shown." + because;
            v.tone = StatusView::Tone::bad;
        } else if (v.remote == "spawning") {
            v.headline = "Solo test starting";
            v.detail = "Your echo is appearing next to you...";
        } else {
            v.headline = "Solo test starting";
            v.detail = "Load your save. Your echo appears next to you once you are in the world.";
        }
        return v;
    }
    if (s == "connected") {
        v.connected = true;
        v.tone = StatusView::Tone::good;
        v.headline = "Connected to " + partner;
        if (v.remote == "visible") {
            v.detail = "You can see each other. Keep on keeping on.";
        } else if (v.remote == "spawning") {
            v.detail = "Your partner's porter is appearing in your world...";
        } else if (v.remote == "failed") {
            v.detail = "Connected, but your partner's character could not be shown." + because;
            v.tone = StatusView::Tone::warn;
        } else {
            v.detail = "Your partner appears once you are both in the world.";
        }
    } else if (s == "listening" || s == "waiting" || s == "idle") {
        v.headline = host ? "Waiting for your partner" : "Waiting for the host";
        v.detail = host ? "Send your partner the join code. They paste it on their Join tab."
                        : "The host's game is not reachable yet. It connects once they are in the game.";
    } else if (s == "retrying") {
        // Round 49 (M2 G10): Steam networking failed in the game; the mod restarts it by itself.
        v.headline = "Waiting for Steam";
        v.detail = "Steam networking is not ready in the game. Co-op restarts it by itself" + because +
                   ". If this stays, check that Steam is online, then restart the game.";
        v.tone = StatusView::Tone::warn;
    } else if (s == "connecting") {
        v.headline = "Connecting to " + partner;
        v.detail = v.transport == "udp" ? "Connecting directly over your network."
                                        : "Connecting through Steam. This usually takes a few seconds.";
    } else if (s == "handshake") {
        v.headline = "Securing the connection";
        v.detail = "Checking that you both use the same code and the same mod version.";
    } else if (s == "reconnecting") {
        v.headline = "Reconnecting to " + partner;
        v.detail = "The connection dropped for a moment. Co-op tries again by itself." + because;
        v.tone = StatusView::Tone::warn;
    } else if (s == "lost") {
        v.headline = "Lost the connection";
        v.detail = (v.reason.empty() ? std::string("Your partner left or their connection dropped.") : v.reason + ".") +
                   (host ? " They can join again with the same code." : " Ask the host whether they are still in the game.");
        v.tone = StatusView::Tone::warn;
    } else if (s == "rejected") {
        v.headline = "The connection was refused";
        // Round 49 (M2 G11): the host's reason in plain words (net_stats_rules.hpp RejectText), as the guest's game says it.
        const std::string plain = netstats::RejectText(v.reject.c_str());
        v.detail = !plain.empty() ? plain + "."
                   : v.reason.empty() ? std::string("Check that you both use the same code and the same version of Stranded Together.")
                                      : v.reason;
        v.tone = StatusView::Tone::bad;
    } else if (s == "error") {
        v.headline = "Co-op hit an error";
        v.detail = v.reason.empty() ? std::string("Collect logs from Tools and report it.") : v.reason;
        v.tone = StatusView::Tone::bad;
    } else if ((s == "off" || s == "disabled") && !v.reason.empty()) {
        // The mod's link never started (no valid secret, no host SteamID, a bind failure...).
        v.headline = "Co-op did not start";
        v.detail = v.reason + ". Collect logs from Tools and report it.";
        v.tone = StatusView::Tone::bad;
    } else if (s == "off" || s == "disabled") {
        v.headline = "Co-op is starting";
        v.detail = "The mod is loaded and is starting its connection.";
    } else {
        v.headline = "Co-op is starting";
        v.detail = "The mod reported a state this launcher does not know (" + s + ").";
    }
    // Round 49 (M2 G15): still not linked after a minute: a checklist instead of "a few seconds".
    if (netstats::ConnectingTooLong(s.c_str(), static_cast<std::uint32_t>(v.connecting_s < 0 ? 0 : v.connecting_s))) {
        v.headline = "Still connecting to " + partner;
        v.detail = "Over a minute without a connection. Check that the host's game is running and past the title screen, that "
                   "you used the newest code the host sent, that you both have the same Stranded Together version" +
                   std::string(v.transport == "udp" ? ", and that the LAN / VPN address and ports are right." : ", and that Steam is online on both PCs.");
        v.tone = StatusView::Tone::warn;
    }
    return v;
}

std::string PeerDisplay(const std::string& peer) {
    static const char kSteam[] = "steam:";
    if (peer.compare(0, sizeof(kSteam) - 1, kSteam) != 0) return peer;
    const std::string id = peer.substr(sizeof(kSteam) - 1);
    std::string digits;
    for (char c : id)
        if (IsDigit(c)) digits.push_back(c);
    if (digits.size() < 4) return "a Steam player";
    return "Steam player ..." + digits.substr(digits.size() - 4);
}

// ---- Steam Join Game (round 48, M14 G25) ----------------------------------------------
const char* JoinRequestStatusName(JoinRequestStatus status) {
    switch (status) {
    case JoinRequestStatus::ok: return "ok";
    case JoinRequestStatus::empty: return "empty";
    case JoinRequestStatus::bad_format: return "bad_format";
    case JoinRequestStatus::stale: return "stale";
    }
    return "?";
}

JoinRequestStatus ParseJoinRequestFile(const std::string& text, std::int64_t now_ms, std::string& invite_out) {
    invite_out.clear();
    if (text.empty()) return JoinRequestStatus::empty;
    if (text.size() > 512) return JoinRequestStatus::bad_format;
    std::vector<std::string> lines;
    std::string line;
    for (char c : text) {
        if (c == '\n') {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
            line.clear();
        } else {
            line.push_back(c);
        }
    }
    if (!line.empty()) lines.push_back(line);
    if (lines.size() < 2) return JoinRequestStatus::bad_format;
    static const char kInvite[] = "+stranded_join ";
    static const char kTime[] = "utc_ms=";
    const std::string& invite = lines[0];
    if (invite.compare(0, sizeof(kInvite) - 1, kInvite) != 0 || invite.size() <= sizeof(kInvite) - 1) return JoinRequestStatus::bad_format;
    for (char c : invite)
        if (c < 0x20 || c > 0x7e) return JoinRequestStatus::bad_format;
    const std::string& when = lines[1];
    if (when.compare(0, sizeof(kTime) - 1, kTime) != 0 || when.size() == sizeof(kTime) - 1 || when.size() > sizeof(kTime) - 1 + 15)
        return JoinRequestStatus::bad_format;
    std::int64_t ms = 0;
    for (std::size_t i = sizeof(kTime) - 1; i < when.size(); ++i) {
        if (!IsDigit(when[i])) return JoinRequestStatus::bad_format;
        ms = ms * 10 + (when[i] - '0');
    }
    if (ms > now_ms + 60 * 1000 || now_ms - ms > kJoinRequestMaxAgeMs) return JoinRequestStatus::stale;
    invite_out = invite;
    return JoinRequestStatus::ok;
}

// ---- Redaction (adapted from Diamond Dogs Together) -------------------------------
namespace {
bool CanonicalIPv4(const std::string& text, std::uint32_t& value) {
    std::uint32_t v = 0;
    int parts = 0;
    std::size_t i = 0;
    while (parts < 4) {
        if (i >= text.size() || !IsDigit(text[i])) return false;
        std::size_t start = i;
        unsigned octet = 0;
        while (i < text.size() && IsDigit(text[i])) {
            octet = octet * 10 + static_cast<unsigned>(text[i] - '0');
            if (i - start >= 3) return false;
            ++i;
        }
        if (i - start > 1 && text[start] == '0') return false;
        if (octet > 255) return false;
        v = (v << 8) | octet;
        ++parts;
        if (parts < 4) {
            if (i >= text.size() || text[i] != '.') return false;
            ++i;
        }
    }
    if (i != text.size()) return false;
    value = v;
    return true;
}

bool InRange(std::uint32_t v, std::uint32_t net, int bits) {
    const std::uint32_t mask = bits == 0 ? 0 : 0xFFFFFFFFu << (32 - bits);
    return (v & mask) == (net & mask);
}

bool ShownAddress(const std::string& ip) {
    std::uint32_t v = 0;
    if (!CanonicalIPv4(ip, v)) return false;
    return InRange(v, 0x7F000000u, 8) || InRange(v, 0x0A000000u, 8) || InRange(v, 0xAC100000u, 12) || InRange(v, 0xC0A80000u, 16) ||
           InRange(v, 0x64400000u, 10) || InRange(v, 0x1A000000u, 8);
}

// [0-9]{1,3}(\.[0-9]{1,3}){3} at `i`, not followed by [0-9.]; length in `n`.
bool MatchIp(const std::string& s, std::size_t i, std::size_t& n) {
    std::size_t p = i;
    for (int part = 0; part < 4; ++part) {
        std::size_t start = p;
        while (p < s.size() && IsDigit(s[p]) && p - start < 3) ++p;
        if (p == start) return false;
        if (part < 3) {
            if (p >= s.size() || s[p] != '.') return false;
            ++p;
        }
    }
    if (p < s.size() && (IsDigit(s[p]) || s[p] == '.')) return false;
    n = p - i;
    return true;
}

bool IStartsAt(const std::string& s, std::size_t i, const char* word) {
    const std::size_t n = std::strlen(word);
    if (i + n > s.size()) return false;
    for (std::size_t k = 0; k < n; ++k) {
        char a = s[i + k], b = word[k];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}
}  // namespace

std::string MaskAddress(const std::string& address) {
    if (address.empty()) return address;
    // ^a.b.c.d(:port)?$
    std::size_t colon = address.find(':');
    const std::string ip = colon == std::string::npos ? address : address.substr(0, colon);
    const std::string rest = colon == std::string::npos ? std::string() : address.substr(colon);
    if (!rest.empty()) {
        if (rest.size() < 2) return address;
        for (std::size_t i = 1; i < rest.size(); ++i)
            if (!IsDigit(rest[i])) return address;
    }
    std::size_t dots = 0;
    for (char c : ip) {
        if (c == '.') ++dots;
        else if (!IsDigit(c)) return address;
    }
    if (dots != 3) return address;
    const std::size_t d1 = ip.find('.'), d2 = ip.find('.', d1 + 1);
    if (d1 == 0 || d2 == d1 + 1) return address;
    if (ShownAddress(ip)) return address;
    return ip.substr(0, d2) + ".x.x" + rest;
}

std::string RedactSensitive(const std::string& text) {
    if (text.empty()) return text;
    std::string out;
    out.reserve(text.size());
    // 1. 17-digit runs: SteamIDs keep their first 7 and last 4 digits.
    for (std::size_t i = 0; i < text.size();) {
        if (IsDigit(text[i]) && (i == 0 || !IsDigit(text[i - 1]))) {
            std::size_t j = i;
            while (j < text.size() && IsDigit(text[j])) ++j;
            const std::string run = text.substr(i, j - i);
            if (run.size() == 17 && (StartsWith(run, "7656119") || IsIndividualSteamId64(run)))
                out += run.substr(0, 7) + "XXXXXX" + run.substr(13);
            else
                out += run;
            i = j;
            continue;
        }
        out.push_back(text[i++]);
    }
    // 2. Steam account numbers (the SteamID3 [U:1:N], i.e. the SteamID64 minus 76561197960265728):
    //    userdata\<account>, DeathStrandingDC\<account> (the game's save folder), and the mod log's
    //    "Steam account <n>" / "(account <n>" forms.
    std::string step2;
    for (std::size_t i = 0; i < out.size();) {
        bool done = false;
        for (const char* word : {"userdata", "DeathStrandingDC"}) {
            if (!IStartsAt(out, i, word)) continue;
            std::size_t j = i + std::strlen(word);
            std::size_t seps = j;
            while (seps < out.size() && (out[seps] == '\\' || out[seps] == '/')) ++seps;
            std::size_t digits = seps;
            while (digits < out.size() && IsDigit(out[digits])) ++digits;
            if (seps > j && digits > seps) {
                step2 += out.substr(i, seps - i) + "<account>";
                i = digits;
                done = true;
                break;
            }
        }
        if (!done) {
            for (const char* word : {"Steam account ", "(account "}) {
                if (!IStartsAt(out, i, word)) continue;
                std::size_t j = i + std::strlen(word);
                std::size_t digits = j;
                while (digits < out.size() && IsDigit(out[digits])) ++digits;
                if (digits > j) {
                    step2 += out.substr(i, j - i) + "<account>";
                    i = digits;
                    done = true;
                    break;
                }
            }
        }
        if (done) continue;
        step2.push_back(out[i++]);
    }
    // 3. X:\Users\<user>.
    std::string step3;
    for (std::size_t i = 0; i < step2.size();) {
        const char c = step2[i];
        const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if (letter && (i == 0 || !IsWordChar(step2[i - 1])) && i + 1 < step2.size() && step2[i + 1] == ':') {
            std::size_t p = i + 2;
            std::size_t s1 = p;
            while (p < step2.size() && (step2[p] == '\\' || step2[p] == '/')) ++p;
            if (p > s1 && IStartsAt(step2, p, "users")) {
                std::size_t q = p + 5;
                std::size_t s2 = q;
                while (q < step2.size() && (step2[q] == '\\' || step2[q] == '/')) ++q;
                std::size_t name = q;
                while (name < step2.size() && std::strchr("\\/\r\n\"';", step2[name]) == nullptr) ++name;
                if (q > s2 && name > q) {
                    step3 += step2.substr(i, q - i) + "<user>";
                    i = name;
                    continue;
                }
            }
        }
        step3.push_back(step2[i++]);
    }
    return step3;
}


std::string RedactNetwork(const std::string& text) {
    if (text.empty()) return text;
    // Join codes: DST1, blanks or dashes, 22 code characters, optional @host.
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        if (IStartsAt(text, i, "DST1")) {
            std::size_t p = i + 4;
            while (p < text.size() && (IsBlank(text[p]) || text[p] == '-')) ++p;
            int count = 0;
            std::size_t last_end = p;
            while (p < text.size() && count < 22) {
                if (!IsAlnumAscii(text[p])) break;
                ++count;
                ++p;
                last_end = p;
                if (count < 22)
                    while (p < text.size() && (IsBlank(text[p]) || text[p] == '-')) ++p;
            }
            if (count == 22) {
                std::size_t end = last_end;
                std::size_t q = end;
                while (q < text.size() && (IsBlank(text[q]) || text[q] == '-')) ++q;
                if (q + 1 < text.size() && text[q] == '@' && !IsBlank(text[q + 1])) {
                    q += 1;
                    while (q < text.size() && !IsBlank(text[q]) && text[q] != '"') ++q;
                    end = q;
                }
                out += "DST1-<redacted>";
                i = end;
                continue;
            }
        }
        out.push_back(text[i++]);
    }
    // Invite strings and secret= values.
    std::string step2;
    static const char kJoin[] = "+stranded_join";
    static const char kSecret[] = "secret=";
    for (std::size_t i = 0; i < out.size();) {
        if (out.compare(i, sizeof(kJoin) - 1, kJoin) == 0) {
            std::size_t p = i + sizeof(kJoin) - 1;
            const std::size_t blanks = p;
            while (p < out.size() && IsBlank(out[p])) ++p;
            std::size_t tok = p;
            while (tok < out.size() && !IsBlank(out[tok])) ++tok;
            if (p > blanks && tok > p) {
                step2 += "+stranded_join <redacted>";
                i = tok;
                continue;
            }
        }
        // Round 49 (M2 G09): a JSON key ending in "secret" (launcher-settings.json "host_secret"): its string value.
        if (out.compare(i, 7, "secret\"") == 0) {
            std::size_t p = i + 7;
            while (p < out.size() && IsBlank(out[p])) ++p;
            if (p < out.size() && out[p] == ':') {
                ++p;
                while (p < out.size() && IsBlank(out[p])) ++p;
                if (p < out.size() && out[p] == '"') {
                    std::size_t q = p + 1;
                    while (q < out.size() && out[q] != '"' && out[q] != '\n') ++q;
                    if (q < out.size() && out[q] == '"' && q > p + 1) {
                        step2 += out.substr(i, p + 1 - i) + "<redacted>\"";
                        i = q + 1;
                        continue;
                    }
                }
            }
        }
        if ((i == 0 || !IsWordChar(out[i - 1])) && out.compare(i, sizeof(kSecret) - 1, kSecret) == 0) {
            const std::size_t p = i + sizeof(kSecret) - 1;
            std::size_t tok = p;
            while (tok < out.size() && !IsBlank(out[tok]) && out[tok] != ';' && out[tok] != '"') ++tok;
            if (tok > p) {
                step2 += "secret=<redacted>";
                i = tok;
                continue;
            }
        }
        step2.push_back(out[i++]);
    }
    // Public IPv4 addresses after peer=, udp_peer=, host= and "peer":".
    std::string step3;
    for (std::size_t i = 0; i < step2.size();) {
        std::size_t prefix = 0;
        const bool boundary = i == 0 || !IsWordChar(step2[i - 1]);
        if (boundary && step2.compare(i, 5, "peer=") == 0) prefix = 5;
        else if (boundary && step2.compare(i, 9, "udp_peer=") == 0) prefix = 9;
        else if (boundary && step2.compare(i, 5, "host=") == 0) prefix = 5;
        else if (step2.compare(i, 6, "\"peer\"") == 0) {
            std::size_t p = i + 6;
            while (p < step2.size() && IsBlank(step2[p])) ++p;
            if (p < step2.size() && step2[p] == ':') {
                ++p;
                while (p < step2.size() && IsBlank(step2[p])) ++p;
                if (p < step2.size() && step2[p] == '"') prefix = p + 1 - i;
            }
        }
        std::size_t n = 0;
        if (prefix && MatchIp(step2, i + prefix, n)) {
            step3 += step2.substr(i, prefix) + MaskAddress(step2.substr(i + prefix, n));
            i += prefix + n;
            continue;
        }
        step3.push_back(step2[i++]);
    }
    return step3;
}

// Round 49 (M15 G132): what Collect logs packs leaves this PC. On top of the launcher's two passes: every public IPv4 address
// anywhere (the mod log's own rule, redact_rules.hpp: the game's stdout, a crash text, a hand-edited ini), and e-mail addresses.
std::string Redact(const std::string& text) {
    std::string r = RedactEmails(RedactNetwork(RedactSensitive(text)));
    if (r.empty()) return r;
    std::vector<char> buf(r.begin(), r.end());
    buf.push_back(0);
    const std::size_t n = redact::RedactLine(buf.data(), r.size());
    return std::string(buf.data(), n);
}

namespace {
bool EmailLocalChar(char c) { return IsWordChar(c) || c == '.' || c == '%' || c == '+' || c == '-'; }
bool EmailDomainChar(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.'; }
}  // namespace

std::string RedactEmails(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    std::size_t copied = 0;  // text[0..copied) is in out
    for (std::size_t at = text.find('@'); at != std::string::npos; at = text.find('@', at + 1)) {
        if (at < copied) continue;
        std::size_t b = at;
        while (b > copied && EmailLocalChar(text[b - 1])) --b;
        std::size_t e = at + 1;
        while (e < text.size() && EmailDomainChar(text[e])) ++e;
        while (e > at + 1 && (text[e - 1] == '.' || text[e - 1] == '-')) --e;  // a sentence's full stop
        if (b == at || e == at + 1) continue;
        // the domain: at least one dot, a top-level part of 2+ letters
        const std::string domain = text.substr(at + 1, e - at - 1);
        const std::size_t dot = domain.rfind('.');
        if (dot == std::string::npos || dot == 0 || domain.size() - dot - 1 < 2) continue;
        bool letters = true;
        for (std::size_t i = dot + 1; i < domain.size(); ++i) letters = letters && ((domain[i] >= 'a' && domain[i] <= 'z') || (domain[i] >= 'A' && domain[i] <= 'Z'));
        if (!letters) continue;
        out.append(text, copied, b - copied);
        out += "<email>";
        copied = e;
        at = e - 1;
    }
    out.append(text, copied, std::string::npos);
    return out;
}

std::string RedactWords(const std::string& text, const std::vector<std::string>& words) {
    std::string out = text;
    for (const std::string& w : words) {
        if (w.size() < 3) continue;
        std::string next;
        next.reserve(out.size());
        std::size_t i = 0;
        while (i < out.size()) {
            if ((i == 0 || !IsWordChar(out[i - 1])) && i + w.size() <= out.size() && IEqualsAscii(out.substr(i, w.size()), w) &&
                (i + w.size() == out.size() || !IsWordChar(out[i + w.size()]))) {
                next += "<user>";
                i += w.size();
                continue;
            }
            next.push_back(out[i++]);
        }
        out.swap(next);
    }
    return out;
}

std::string RedactForLog(const std::string& text) {
    const std::string r = Redact(text);
    std::string out;
    std::size_t i = 0;
    while (i < r.size()) {
        if (IsBlank(r[i])) {
            out.push_back(r[i++]);
            continue;
        }
        std::size_t j = i;
        while (j < r.size() && !IsBlank(r[j])) ++j;
        const std::string token = r.substr(i, j - i);
        out += token.find('\\') != std::string::npos || token.find(":/") != std::string::npos ? "<path>" : token;
        i = j;
    }
    return out;
}

}  // namespace st::core
