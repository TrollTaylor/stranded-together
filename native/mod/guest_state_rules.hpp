// Round 50 (r14, the user's request and the Discord "Backpack Customization Persistence"; docs/coop-session.md "The guest's saved
// state"): the guest's saved state, kept on the HOST's machine per host account and guest, the pure part. No game memory, no
// Windows: unit-tested in tests/guest_state_rules_tests.cpp. The game side is guest_state.cpp.
//
// What it is: one text file per (host account, guest) in the host's mod folder (guest-state\<host>\<guest>.txt, never in the
// save tree). The guest composes her state every 2 s while her world is steady (her look, her kit and pack, her vitals and
// boots, a safe position), sends it as GST1 on the link's save channel, the host writes it (temp file + rename). When she
// joins again (a new process: her first world), the host sends it back (GST1 STORED) and her game puts it back after her load.
//
// The rule that keeps a host's rollback from duplicating anything (critique "GUESTSTATE"): her WORLD fields (kit, pack,
// vitals, boots, position) apply only when the save she loaded is not earlier than the one her state was taken in: its play
// time (the save header's Title "... - HHH:MM:SS") at least the state's, and its story key (episode, main and sub orders done)
// not earlier. Otherwise (an earlier save, another playthrough, a New Game) only her LOOK and the kit pieces her copy of the
// host's world can have (unlock filtering) are put back, and her stored world part is kept as it is for a later save.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "cosmetics_rules.hpp"
#include "give_rules.hpp"
#include "kit_rules.hpp"

namespace st::gstaterules {

inline constexpr int kVersion = 1;
inline constexpr std::size_t kMaxText = 16384;   // a state file / a GST1 transfer, at most
inline constexpr double kHealthFloor = 0.25;     // her health never put back below a quarter of its maximum

// ---------------------------------------------------------------- the state
struct Story {
    int episode = -1, main_done = -1, sub_done = -1;
    bool Valid() const noexcept { return episode >= 0 && main_done >= 0 && sub_done >= 0; }
};
// a earlier than b in any part (DS's orders and episodes only grow within a playthrough)
inline bool StoryEarlier(const Story& a, const Story& b) noexcept {
    return a.episode < b.episode || a.main_done < b.main_done || a.sub_done < b.sub_done;
}
inline bool StorySame(const Story& a, const Story& b) noexcept {
    return a.Valid() && b.Valid() && a.episode == b.episode && a.main_done == b.main_done && a.sub_done == b.sub_done;
}
struct Vitals {
    float battery = -1;  // fraction of the suit battery's maximum (0..1), -1 unknown
    float health = -1;   // fraction of the maximum health
    float stamina = -1;  // fraction of the maximum stamina
    int bb = -1;         // BB stress percent 0..100 (only when her BB worked), -1 unknown
    int boots_type = -1; // the worn boots' type byte (status +0x3B8), -1 none / unknown
    float boots = -1;    // the worn boots' life fraction
};
struct Pos {
    bool valid = false;
    double x = 0, y = 0, z = 0;
    int area = -1;
};
struct State {
    bool valid = false;
    std::uint32_t rev = 0;      // her counter: +1 per change
    std::uint32_t host_pt = 0;  // seconds of play time of the host save her world came from (0 unknown)
    Story story;                // her world's story key when composed
    bool world = false;         // the world part (kit, pack, vitals, position) is there
    cosmetics::Look look;
    std::uint64_t look_time = 0;  // FILETIME of her look's last change (her PC's clock), 0 unknown
    kitrules::Kit kit, pack;
    Vitals vit;
    Pos pos;
};

inline bool Fraction(float f) noexcept { return f >= 0.0f && f <= 1.0f; }
inline float Clamp01(float f) noexcept { return f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f; }

// ---------------------------------------------------------------- the file / the wire text
// "stguest v1" first, then "key value..." lines, CRLF; "end" last (a cut transfer or file never decodes). Unknown keys are skipped
// (a newer build may add some); another major version is refused.
inline std::string Encode(const State& st) {
    std::string s;
    char b[200];
    s += "stguest v1\r\n";
    std::snprintf(b, sizeof(b), "rev %u\r\nhost_pt %u\r\nstory %d %d %d\r\nworld %d\r\n", st.rev, st.host_pt, st.story.episode,
                  st.story.main_done, st.story.sub_done, st.world ? 1 : 0);
    s += b;
    if (st.look.valid) {
        std::snprintf(b, sizeof(b), "look %u %u %u %u %u %u %u %u %llu\r\n", st.look.b[0], st.look.b[1], st.look.b[2], st.look.b[3], st.look.b[4],
                      st.look.b[5], static_cast<unsigned>(st.look.have), static_cast<unsigned>(st.look.worn),
                      static_cast<unsigned long long>(st.look_time));
        s += b;
    }
    if (st.world) {
        for (int i = 0; i < st.kit.codes; ++i) {
            std::snprintf(b, sizeof(b), "kit %u %d\r\n", st.kit.c[i].code, st.kit.c[i].n);
            s += b;
        }
        for (int i = 0; i < st.pack.codes; ++i) {
            std::snprintf(b, sizeof(b), "pack %u %d\r\n", st.pack.c[i].code, st.pack.c[i].n);
            s += b;
        }
        std::snprintf(b, sizeof(b), "vit %.3f %.3f %.3f %d\r\nboots %d %.3f\r\n", st.vit.battery, st.vit.health, st.vit.stamina, st.vit.bb,
                      st.vit.boots_type, st.vit.boots);
        s += b;
        if (st.pos.valid) {
            std::snprintf(b, sizeof(b), "pos %.2f %.2f %.2f %d\r\n", st.pos.x, st.pos.y, st.pos.z, st.pos.area);
            s += b;
        }
    }
    s += "end\r\n";
    return s;
}

enum class DecodeError { ok, empty, too_large, not_a_state, version, bad_line, cut };
inline const char* DecodeErrorName(DecodeError e) noexcept {
    switch (e) {
        case DecodeError::ok: return "ok";
        case DecodeError::empty: return "empty";
        case DecodeError::too_large: return "too large";
        case DecodeError::not_a_state: return "not a guest state";
        case DecodeError::version: return "another version (left untouched)";
        case DecodeError::bad_line: return "a bad line";
        case DecodeError::cut: return "cut short (no end line)";
    }
    return "?";
}

namespace detail {
inline bool ParseFrac(const char* s, float* out) noexcept {
    char* e = nullptr;
    const double v = std::strtod(s, &e);
    if (e == s || !std::isfinite(v)) return false;
    if (v < 0) {
        *out = -1.0f;  // unknown
        return true;
    }
    if (v > 1.0001) return false;
    *out = static_cast<float>(v > 1.0 ? 1.0 : v);
    return true;
}
}  // namespace detail

inline DecodeError Decode(const char* text, std::size_t n, State* out) {
    if (!text || !n) return DecodeError::empty;
    if (n > kMaxText) return DecodeError::too_large;
    State st;
    bool first = true, ended = false;
    std::size_t at = 0;
    while (at < n) {
        std::size_t e = at;
        while (e < n && text[e] != '\n') ++e;
        std::string line(text + at, e - at);
        at = e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (ended) return DecodeError::bad_line;  // nothing after "end"
        if (first) {
            first = false;
            unsigned v = 0;
            if (std::sscanf(line.c_str(), "stguest v%u", &v) != 1) return DecodeError::not_a_state;
            if (v != static_cast<unsigned>(kVersion)) return DecodeError::version;
            if (line != "stguest v1") return DecodeError::not_a_state;
            continue;
        }
        const char* l = line.c_str();
        char key[16] = {};
        if (std::sscanf(l, "%15s", key) != 1) return DecodeError::bad_line;
        const char* rest = l + std::strlen(key);
        if (std::strcmp(key, "end") == 0) {
            ended = true;
        } else if (std::strcmp(key, "rev") == 0) {
            unsigned long v = 0;
            if (std::sscanf(rest, "%lu", &v) != 1 || v > 0xFFFFFFFFul) return DecodeError::bad_line;
            st.rev = static_cast<std::uint32_t>(v);
        } else if (std::strcmp(key, "host_pt") == 0) {
            unsigned long v = 0;
            if (std::sscanf(rest, "%lu", &v) != 1 || v > 100000ul * 3600ul) return DecodeError::bad_line;
            st.host_pt = static_cast<std::uint32_t>(v);
        } else if (std::strcmp(key, "story") == 0) {
            int a = 0, b = 0, c = 0;
            if (std::sscanf(rest, "%d %d %d", &a, &b, &c) != 3 || a < -1 || a > 15 || b < -1 || b > 10000 || c < -1 || c > 10000)
                return DecodeError::bad_line;
            st.story.episode = a, st.story.main_done = b, st.story.sub_done = c;
        } else if (std::strcmp(key, "world") == 0) {
            int w = 0;
            if (std::sscanf(rest, "%d", &w) != 1 || (w != 0 && w != 1)) return DecodeError::bad_line;
            st.world = w == 1;
        } else if (std::strcmp(key, "look") == 0) {
            char lb[96];
            unsigned long long t = 0;
            unsigned v[8] = {};
            if (std::sscanf(rest, "%u %u %u %u %u %u %u %u %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &t) != 9)
                return DecodeError::bad_line;
            std::snprintf(lb, sizeof(lb), "cosmetics v1 %u %u %u %u %u %u %u %u", v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
            if (!cosmetics::Decode(lb, &st.look)) return DecodeError::bad_line;
            st.look_time = t;
        } else if (std::strcmp(key, "kit") == 0 || std::strcmp(key, "pack") == 0) {
            unsigned long code = 0;
            int cnt = 0;
            if (std::sscanf(rest, "%lu %d", &code, &cnt) != 2 || code == 0 || code > 0xFFFFFFFFul || cnt < 1 || cnt > 999) return DecodeError::bad_line;
            kitrules::Kit& k = key[0] == 'k' ? st.kit : st.pack;
            if (kitrules::CountOf(k, static_cast<std::uint32_t>(code)) != 0) return DecodeError::bad_line;  // one line per code
            for (int i = 0; i < cnt; ++i) kitrules::Add(k, static_cast<std::uint32_t>(code));
            k.read = true;
        } else if (std::strcmp(key, "vit") == 0) {
            char a[32], b[32], c[32];
            int bb = 0;
            if (std::sscanf(rest, "%31s %31s %31s %d", a, b, c, &bb) != 4 || bb < -1 || bb > 100) return DecodeError::bad_line;
            if (!detail::ParseFrac(a, &st.vit.battery) || !detail::ParseFrac(b, &st.vit.health) || !detail::ParseFrac(c, &st.vit.stamina))
                return DecodeError::bad_line;
            st.vit.bb = bb;
        } else if (std::strcmp(key, "boots") == 0) {
            int t = 0;
            char a[32];
            if (std::sscanf(rest, "%d %31s", &t, a) != 2 || t < -1 || t > 255 || !detail::ParseFrac(a, &st.vit.boots)) return DecodeError::bad_line;
            st.vit.boots_type = t;
        } else if (std::strcmp(key, "pos") == 0) {
            double x = 0, y = 0, z = 0;
            int area = 0;
            if (std::sscanf(rest, "%lf %lf %lf %d", &x, &y, &z, &area) != 4 || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
                std::fabs(x) > 50000 || std::fabs(y) > 50000 || std::fabs(z) > 10000 || area < -1 || area > 0xFFFF)
                return DecodeError::bad_line;
            st.pos.valid = true, st.pos.x = x, st.pos.y = y, st.pos.z = z, st.pos.area = area;
        }
        // any other key: a newer build's, skipped
    }
    if (first) return DecodeError::empty;
    if (!ended) return DecodeError::cut;
    st.valid = true;
    *out = st;
    return DecodeError::ok;
}

// ---------------------------------------------------------------- the save's play time
// The header ini's Title ends " - H:MM:SS" (hours not padded: "00:21:07", "169:34:18"). Seconds, or false when it does not.
inline bool PlaytimeFromTitle(const char* title, std::uint32_t* secs) noexcept {
    if (!title || !secs) return false;
    std::size_t n = std::strlen(title);
    while (n && (title[n - 1] == ' ' || title[n - 1] == '\r' || title[n - 1] == '\n')) --n;
    // ...:MM:SS at the end
    if (n < 7) return false;
    const char* p = title + n;
    auto dig = [](char c) { return c >= '0' && c <= '9'; };
    if (!dig(p[-1]) || !dig(p[-2]) || p[-3] != ':' || !dig(p[-4]) || !dig(p[-5]) || p[-6] != ':') return false;
    const unsigned ss = static_cast<unsigned>((p[-2] - '0') * 10 + (p[-1] - '0'));
    const unsigned mm = static_cast<unsigned>((p[-5] - '0') * 10 + (p[-4] - '0'));
    if (ss > 59 || mm > 59) return false;
    std::size_t h_end = n - 6, h_begin = h_end;
    while (h_begin > 0 && dig(title[h_begin - 1]) && h_end - h_begin < 6) --h_begin;
    if (h_begin == h_end) return false;
    if (h_begin < 3 || title[h_begin - 1] != ' ' || title[h_begin - 2] != '-' || title[h_begin - 3] != ' ') return false;
    unsigned long h = 0;
    for (std::size_t i = h_begin; i < h_end; ++i) h = h * 10 + static_cast<unsigned long>(title[i] - '0');
    if (h > 100000ul) return false;
    *secs = static_cast<std::uint32_t>(h * 3600ul + mm * 60u + ss);
    return true;
}

// ---------------------------------------------------------------- which part applies
enum class World { apply, none, earlier_playtime, earlier_story, unknown };
inline const char* WorldName(World w) noexcept {
    switch (w) {
        case World::apply: return "applies (the loaded save is not earlier)";
        case World::none: return "no world part stored";
        case World::earlier_playtime: return "not applied: the loaded save has less play time (an earlier save)";
        case World::earlier_story: return "not applied: the loaded save's story is earlier (an earlier save or another playthrough)";
        case World::unknown: return "not applied: the loaded save's play time or story is not known";
    }
    return "?";
}
// `loaded_pt` the loaded save's play time (0 unknown), `loaded` its story key as her game reads it after the load.
inline World WorldVerdict(const State& s, std::uint32_t loaded_pt, const Story& loaded) noexcept {
    if (!s.valid || !s.world) return World::none;
    if (!loaded_pt || !s.host_pt) return World::unknown;
    if (loaded_pt < s.host_pt) return World::earlier_playtime;
    if (!loaded.Valid() || !s.story.Valid()) return World::unknown;
    if (StoryEarlier(loaded, s.story)) return World::earlier_story;
    return World::apply;
}

// ---------------------------------------------------------------- unlock filtering (an earlier save, another playthrough, a New Game)
// Her kit in a world her state does not apply to: only what that world can have. A piece whose recipe needs no unlock
// (giverules Entry.late false), or one her copy of the host's Sam already holds (positive evidence it exists in this world). A
// "late" piece without that evidence is skipped (logged; it stays in the file for a later save). Codes not on the allow list
// are skipped too (never given).
struct KitFilter {
    kitrules::Kit keep;
    kitrules::Step skipped[kitrules::kMaxCodes] = {};
    int n_skipped = 0, skipped_pieces = 0;
};
inline KitFilter FilterKit(const kitrules::Kit& want, const kitrules::Kit& world_has) noexcept {
    KitFilter f;
    f.keep.read = true;
    for (int i = 0; i < want.codes; ++i) {
        const std::uint32_t code = want.c[i].code;
        const giverules::Entry* e = giverules::Find(code);
        const bool ok = e && (!e->late || kitrules::CountOf(world_has, code) > 0);
        if (ok) {
            for (int k = 0; k < want.c[i].n; ++k) kitrules::Add(f.keep, code);
        } else if (f.n_skipped < kitrules::kMaxCodes) {
            f.skipped[f.n_skipped++] = kitrules::Step{code, want.c[i].n};
            f.skipped_pieces += want.c[i].n;
        }
    }
    return f;
}
// Her look in a world her state does not apply to: the suit colours 15 / 16 (silver, gold: late unlocks) only when this world's
// suit colour is that already; an accessory worn only where this world's accessory list has one of its type (guestcos's plan
// skips those as "missing" anyway; the mask says which, for the log). `skipped` the cosmetics field mask left as this world's.
inline cosmetics::Look FilterLook(const cosmetics::Look& want, const cosmetics::Look& world, bool same_or_later, std::uint32_t* skipped) noexcept {
    cosmetics::Look out = want;
    std::uint32_t m = 0;
    if (!same_or_later && want.valid) {
        const std::uint8_t suit = want.b[cosmetics::kSuitByte];
        if ((suit == 15 || suit == 16) && world.valid && world.b[cosmetics::kSuitByte] != suit) {
            out.b[cosmetics::kSuitByte] = world.b[cosmetics::kSuitByte];
            m |= 1u << cosmetics::kSuitByte;
        }
    }
    if (want.valid && world.valid)
        for (int i = 0; i < cosmetics::kTypeCount; ++i)
            if ((want.worn & (1u << i)) && !(world.have & (1u << i))) m |= 1u << (cosmetics::kBytes + i);
    if (skipped) *skipped = m;
    return out;
}
// Her look from the host's file against her own PC's (guest_cosmetics.txt): the newer change wins; on a tie (or no time on
// the host's) hers stays (she changed it last on her PC). true: take the host's.
inline bool TakeStoredLook(const cosmetics::Look& stored, std::uint64_t stored_time, bool local_valid, std::uint64_t local_time) noexcept {
    if (!stored.valid) return false;
    if (!local_valid) return true;
    return stored_time != 0 && stored_time > local_time;
}

// ---------------------------------------------------------------- the vitals' targets
inline float BatteryTarget(float frac, float max) noexcept { return max > 0 ? Clamp01(frac) * max : -1.0f; }
// Health: never below kHealthFloor of the maximum (a rejoin is never a near-death).
inline float HealthTarget(float frac, float max) noexcept {
    if (!(max > 0) || frac < 0) return -1.0f;
    const float f = Clamp01(frac);
    return (f < static_cast<float>(kHealthFloor) ? static_cast<float>(kHealthFloor) : f) * max;
}
inline float StaminaTarget(float frac, float max) noexcept { return max > 0 && frac >= 0 ? Clamp01(frac) * max : -1.0f; }
// BB stress: only when her BB works now AND worked when stored (bb >= 0); a blacked-out pod is the host's story state.
inline float BbRate(int stored_pct, bool working_now) noexcept {
    if (!working_now || stored_pct < 0 || stored_pct > 100) return -1.0f;
    return static_cast<float>(stored_pct) / 100.0f;
}
// Boots: the stored life only for the same type of boots (another pair's wear means nothing); -1 none.
inline float BootsRate(int stored_type, float stored_life, int type_now) noexcept {
    if (stored_type < 0 || type_now < 0 || stored_type != type_now || stored_life < 0) return -1.0f;
    return Clamp01(stored_life);
}

// ---------------------------------------------------------------- the position (guest_state_pos)
struct PosIn {
    bool on = false;             // guest_state_pos
    Pos saved;                   // the stored safe spot
    Story saved_story, now_story;
    int area_now = -1;           // her area after the load
    bool host_known = false;
    double host[3] = {};         // the host's position
    double max_m = 2000;         // guest_state_pos_max_m
    const char* block = nullptr; // a room, cutscene, pull, terminal or load on either side (the caller's checks), nullptr none
};
inline double Dist(const double (&a)[3], double x, double y, double z) noexcept {
    const double dx = a[0] - x, dy = a[1] - y, dz = a[2] - z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
// nullptr: put her at the saved spot; else why not (she stays where the load put her; the "Teleport to host" offer stands).
inline const char* PosWhy(const PosIn& in) noexcept {
    if (!in.on) return "guest_state_pos=0";
    if (!in.saved.valid) return "no safe spot stored";
    if (!StorySame(in.saved_story, in.now_story)) return "the story differs from when the spot was stored";
    if (in.saved.area < 0 || in.area_now < 0 || in.saved.area != in.area_now) return "another area than the stored spot's";
    if (!in.host_known) return "no position of the host";
    if (!(Dist(in.host, in.saved.x, in.saved.y, in.saved.z) <= in.max_m)) return "the stored spot is too far from the host";
    if (in.block) return in.block;
    return nullptr;
}

// ---------------------------------------------------------------- GST1 (the link's save channel 4, beside STX1)
// 0 "GST1" | 4 u8 kind | 5 u8 flags 0 | 6 u16 xfer | 8 u16 part | 10 u16 parts | 12 u16 len | 14 payload (len bytes, <= kChunk)
//   1 ASK     guest->host  payload: her guest key (16 lower-case hex)
//   2 PUT     guest->host  the parts' payloads joined: "<key>\n" + her state text (Encode)
//   3 STORED  host->guest  the parts joined: the stored state text
//   4 NONE    host->guest  no state stored for her key (payload empty)
//   5 ACK     host->guest  payload "<rev>": her PUT of that revision is written
// Only to a game whose SCN1 CAPS3 say kCap3GuestState (an older build never gets one; it would drop it as an unknown save message).
inline constexpr std::size_t kHead = 14, kChunk = 900, kMaxParts = (kMaxText + 64 + kChunk - 1) / kChunk;
enum class Kind : std::uint8_t { ask = 1, put = 2, stored = 3, none = 4, ack = 5 };
inline const char* KindName(Kind k) noexcept {
    switch (k) {
        case Kind::ask: return "ASK";
        case Kind::put: return "PUT";
        case Kind::stored: return "STORED";
        case Kind::none: return "NONE";
        case Kind::ack: return "ACK";
    }
    return "?";
}
inline bool IsGst(const std::uint8_t* b, std::size_t n) noexcept { return b && n >= kHead && std::memcmp(b, "GST1", 4) == 0; }
struct Msg {
    Kind kind = Kind::ask;
    std::uint16_t xfer = 0, part = 0, parts = 1, len = 0;
    const std::uint8_t* data = nullptr;
};
inline std::size_t EncodeMsg(Kind kind, std::uint16_t xfer, std::uint16_t part, std::uint16_t parts, const void* data, std::size_t len,
                             std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || len > kChunk || cap < kHead + len || parts == 0 || part >= parts || parts > kMaxParts) return 0;
    std::memcpy(out, "GST1", 4);
    out[4] = static_cast<std::uint8_t>(kind);
    out[5] = 0;
    auto p16 = [&](std::size_t at, std::uint16_t v) { out[at] = static_cast<std::uint8_t>(v & 0xFF), out[at + 1] = static_cast<std::uint8_t>(v >> 8); };
    p16(6, xfer), p16(8, part), p16(10, parts), p16(12, static_cast<std::uint16_t>(len));
    if (len) std::memcpy(out + kHead, data, len);
    return kHead + len;
}
inline bool DecodeMsg(const std::uint8_t* b, std::size_t n, Msg* m) noexcept {
    if (!IsGst(b, n) || !m) return false;
    auto g16 = [&](std::size_t at) { return static_cast<std::uint16_t>(b[at] | (b[at + 1] << 8)); };
    const std::uint8_t k = b[4];
    if (k < 1 || k > 5 || b[5] != 0) return false;
    Msg r;
    r.kind = static_cast<Kind>(k), r.xfer = g16(6), r.part = g16(8), r.parts = g16(10), r.len = g16(12);
    if (r.parts == 0 || r.parts > kMaxParts || r.part >= r.parts || r.len > kChunk || n != kHead + r.len) return false;
    r.data = b + kHead;
    *m = r;
    return true;
}
// A message's parts put together (one transfer at a time per sender; a new xfer or kind starts over).
struct Assembler {
    Kind kind = Kind::ask;
    std::uint16_t xfer = 0, parts = 0, got = 0;
    bool active = false;
    std::string part[kMaxParts];
    bool have[kMaxParts] = {};
    // true when `m` completed a transfer: `out` the joined payloads.
    bool Feed(const Msg& m, std::string* out) {
        if (!active || m.xfer != xfer || m.kind != kind || m.parts != parts) {
            active = true, kind = m.kind, xfer = m.xfer, parts = m.parts, got = 0;
            for (std::size_t i = 0; i < kMaxParts; ++i) have[i] = false, part[i].clear();
        }
        if (!have[m.part]) {
            have[m.part] = true;
            part[m.part].assign(reinterpret_cast<const char*>(m.data), m.len);
            ++got;
        }
        if (got != parts) return false;
        std::string all;
        for (std::uint16_t i = 0; i < parts; ++i) all += part[i];
        active = false;
        if (out) *out = all;
        return true;
    }
};
// A guest key: 16 lower-case hex digits (her random id from guest_id.txt).
inline bool IsKey(const char* s, std::size_t n) noexcept {
    if (!s || n != 16) return false;
    for (std::size_t i = 0; i < n; ++i)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return false;
    return true;
}
// A PUT's joined payload: "<key>\n<state text>". false when the key or the newline is missing.
inline bool SplitPut(const std::string& all, std::string* key, std::string* text) {
    const std::size_t nl = all.find('\n');
    if (nl != 16 || !IsKey(all.data(), 16)) return false;
    if (key) *key = all.substr(0, 16);
    if (text) *text = all.substr(17);
    return true;
}

// ---------------------------------------------------------------- the guest's holds-aware pack
// Her pack as stored: her pack minus the pieces the host holds for her (lost_take: his piece shows again where it lay when the
// link drops, so a stored copy would make the piece twice) and minus floating carriers (a carrier is a vehicle-like actor of
// the host's world, never re-made from a NameCode).
inline kitrules::Kit StorablePack(const kitrules::Kit& pack, const kitrules::Kit& held, const std::uint32_t* never, int n_never) noexcept {
    kitrules::Kit out;
    out.read = pack.read;
    for (int i = 0; i < pack.codes; ++i) {
        const std::uint32_t code = pack.c[i].code;
        bool skip = false;
        for (int k = 0; k < n_never; ++k) skip = skip || never[k] == code;
        if (skip) continue;
        const int keep = pack.c[i].n - kitrules::CountOf(held, code);
        for (int k = 0; k < keep; ++k) kitrules::Add(out, code);
    }
    return out;
}
// r14 fixer: the held pieces StorablePack takes off her pack are only those whose piece in her slot is itself a pack piece. Her
// copy of a held piece gains an order key at the pick-up in her sandbox (the game's dynamic lost-cargo order, run
// 20261213-221453), so it is not in her pack; taking its NameCode off would drop an unrelated pack piece of hers with that code.
struct HeldSlot {
    std::uint32_t idx = 0, code = 0;  // the slot the host holds a piece for, and her piece's NameCode there
};
struct SamPiece {
    std::uint32_t idx = 0, code = 0;
    bool in_pack = false;  // kitrules::InPack (and not a proxy): the piece guestkit puts in her pack
};
inline kitrules::Kit HeldInPack(const HeldSlot* held, int n_held, const SamPiece* pieces, int n_pieces) noexcept {
    kitrules::Kit out;
    out.read = true;
    for (int i = 0; held && i < n_held; ++i)
        for (int k = 0; pieces && k < n_pieces; ++k)
            if (pieces[k].idx == held[i].idx && pieces[k].code == held[i].code) {
                if (pieces[k].in_pack) kitrules::Add(out, held[i].code);
                break;
            }
    return out;
}

// ---------------------------------------------------------------- the guest's PUT pace and the host's answers (r14 fixer)
// A PUT for a change at most every kPutEveryMs; a forced one (before a load, the debug action) right away. `now` is always the
// game clock: a forced send once passed 1e18 as its clock, the stamp became 1e18 and no periodic PUT went out again in that
// game process. Sent() ignores a clock that cannot be real, so one bad caller never stops the pace.
inline constexpr double kPutEveryMs = 10000;
struct PutPace {
    double last = -1e18;
    bool Due(double now, bool changed, bool forced) const noexcept { return forced || (changed && now - last >= kPutEveryMs); }
    void Sent(double now) noexcept {
        if (std::isfinite(now) && now >= 0 && now < 1e15) last = now;
    }
};
// The host's answer to her ASK. NONE ("nothing stored for her") only when that is certain. A temporary failure (the host's
// account not known yet, the file there but not readable now: a lock, an I/O error) is a RETRY: a NONE whose payload is
// "retry". She asks again and sends no PUT until a real answer came, so her fresh state never replaces a stored one she could
// not get. A damaged file (it reads but does not decode) is a NONE: the host keeps it aside as .bad before its next write.
enum class Answer { stored, none, retry };
inline Answer HostAnswer(bool account_known, bool file_exists, bool read_ok, DecodeError e) noexcept {
    if (!account_known) return Answer::retry;
    if (!file_exists) return Answer::none;
    if (!read_ok) return Answer::retry;
    if (e == DecodeError::ok || e == DecodeError::version) return Answer::stored;
    return Answer::none;
}
inline constexpr const char* kRetryPayload = "retry";
inline bool NoneIsRetry(const std::string& payload) noexcept { return payload == kRetryPayload; }
// Before the host writes her PUT over her file: a newer build's file (version) is never written over; a file that does not
// read now waits (the PUT stays pending); a damaged one is kept aside (.bad) first.
enum class Overwrite { write, keep_bad_then_write, wait, refuse };
inline Overwrite HostOverwrite(bool file_exists, bool read_ok, DecodeError e) noexcept {
    if (!file_exists) return Overwrite::write;
    if (!read_ok) return Overwrite::wait;
    if (e == DecodeError::ok) return Overwrite::write;
    if (e == DecodeError::version) return Overwrite::refuse;
    return Overwrite::keep_bad_then_write;
}
// Her world's play time after a load in a live world (a story follow, the host loading another save): that load's own play
// time, lower or higher, so the stored host_pt always describes the world her state came from (r14 fixer: it was only ever
// raised, and a mid-session rollback left a later play time on an earlier world's state). 0 (unknown) keeps the old one.
inline std::uint32_t LivePlaytime(std::uint32_t old_pt, bool title_ok, std::uint32_t title_pt) noexcept {
    return title_ok && title_pt ? title_pt : old_pt;
}

}  // namespace st::gstaterules
