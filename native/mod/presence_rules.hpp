// Round 48 (M14 G121 + G122 + G129): the partner's presence, the pure part. No game memory, no Windows: unit-tested in
// tests/presence_rules_tests.cpp. The game side: nametags.cpp (the tag's own gates), player_sync.cpp (the activity code on the
// poses, the lift hold after the private room, the double guard's body choice) and npc_double.cpp (the world walk).
//
// The user's native-UI rule (2026-12-04): nothing here draws. The partner's activity is logged (and, opt-in, one line in the
// game's own info log); the tag is only ever hidden; a body is only ever hidden or swapped for another real body.
#pragma once
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "loc_rules.hpp"
#include "pose_wire.hpp"

namespace st::presence {

// ---------------------------------------------------------------- G122: the name tag's own gates
// The tags are hidden first by the game's own IsStoppingGameEvent mask (nametags.cpp). These are the states it does not cover:
// the weapon selector (WeaponSelector, bit 7: a wheel over the screen), the game's own HUD hide (HUDHideImmediately 44,
// HUDHideFadeout 45: scripted moments that take the HUD away) and photo mode (no game-state bit: the photo-mode object's
// own flag, [0x147BFCFC0]+0x10, read byte-checked by nametags.cpp).
inline constexpr std::uint64_t kGsWeaponSelector = 1ull << 7;
inline constexpr std::uint64_t kGsHudHide = (1ull << 44) | (1ull << 45);
inline const char* TagHideWhy(std::uint64_t gs, bool photo) noexcept {
    if (photo) return "photo mode";
    if (gs & kGsWeaponSelector) return "the weapon selector";
    if (gs & kGsHudHide) return "the game's HUD is hidden";
    return nullptr;
}

// ---------------------------------------------------------------- G122: the partner's activity (the receiver)
// Fed with every pose that carries the code (live ones and the keepalive). A code not refreshed for wire::kStopFreshMs reads
// as playing again (the keepalive is 2 Hz; a live pose comes at send_hz). The opt-in notice: one info-log line once the same
// activity has lasted kActivityNoticeMs, once per run of it (never for 'playing', never for the weapon selector or a radio
// call: they are short and the partner is still in the world).
inline constexpr double kActivityNoticeMs = 30000;
struct ActivityWatch {
    wire::Activity shown = wire::Activity::none;
    double since = 0;    // our clock when `shown` began
    double last_rx = 0;  // our clock at the last pose that carried `shown`
    bool noticed = false;
    unsigned changes = 0, notices = 0;
};
enum class ActEv : std::uint8_t { none, changed, notice };
inline bool NoticeWorthy(wire::Activity a) noexcept {
    return a != wire::Activity::none && a != wire::Activity::weapon && a != wire::Activity::radio;
}
// One received pose. `changed` when the code is not the one shown.
inline ActEv OnActivity(ActivityWatch& w, wire::Activity a, double now) noexcept {
    if (a == w.shown) {
        if (a != wire::Activity::none) w.last_rx = now;
        return ActEv::none;
    }
    w.shown = a, w.since = now, w.last_rx = now, w.noticed = false;
    ++w.changes;
    return ActEv::changed;
}
// Every tick: an activity whose poses stopped reads as playing (`changed`); the notice when due (`notice`, notice_on only).
inline ActEv ActivityTick(ActivityWatch& w, double now, bool notice_on) noexcept {
    if (w.shown != wire::Activity::none && !wire::StopFresh(w.last_rx, now)) {
        w.shown = wire::Activity::none, w.since = now, w.noticed = false;
        ++w.changes;
        return ActEv::changed;
    }
    if (notice_on && !w.noticed && NoticeWorthy(w.shown) && now - w.since >= kActivityNoticeMs) {
        w.noticed = true;
        ++w.notices;
        return ActEv::notice;
    }
    return ActEv::none;
}
inline void Reset(ActivityWatch& w) noexcept { w = ActivityWatch{}; }
// GitHub issue #1 (host side): while the partner's game is in a system pause (its loads: it sends positions but no joint frames,
// STJ1) and her character is already known, the partner body that would glide in a frozen pose is taken away and nothing stands
// in for it, instead of the Bridges guard hologram (FD1B3326) the fallback chain shows: on the host a loading guest read as
// "not Fragile". The hologram stays for a partner that plays and still sends no joint frames, and for one whose character is
// not known yet (no STJ1 at all this link session). The code ages out like the rest (wire::kStopFreshMs without a pose with it).
inline bool NoBodyWhileLoading(const ActivityWatch& w, double now, bool character_known) noexcept {
    return character_known && w.shown == wire::Activity::system_pause && wire::StopFresh(w.last_rx, now);
}
// Round 13 (body_wait_stopped=1; the Discord report "the guest appears as the hologram object"): the first-joint wait (no STJ1
// yet this link session, her character not known) while the partner's game is stopped: a fresh stop pose (kPoseStopped within
// wire::kStopFreshMs: her pause menu, the cuff map, a system pause, a load, the loading screen's Accept wait), or a fresh
// system-pause / pause-menu code. A stopped game runs no animation, so no joint frame can come: the 3 s wait restarts after it
// instead of the hologram standing in (the user's session: 611 s of hologram while her game sat in a system pause). The
// hologram stays for a partner that plays and still sends no joint frames (no pose hook, an older build).
inline bool WaitFirstJoints(const ActivityWatch& w, double rx_stop_ms, double now) noexcept {
    if (wire::StopFresh(rx_stop_ms, now)) return true;
    return (w.shown == wire::Activity::system_pause || w.shown == wire::Activity::pause_menu) && wire::StopFresh(w.last_rx, now);
}
// ---------------------------------------------------------------- round 17 R1: a terminal or the cargo menu (body_ui_hold=1)
// The report "player that interacts with postbox turns the other player into a hologram", permanent until reconnecting
// (docs/real-partner-body.md "A terminal is not a refusal"). In a terminal / postbox / MULE post / locker UI or the cargo menu
// the game puts our Sam to sleep, with wake-ups of 15-860 ms between screens (run 20261206-201928-two-games-host-pays: a
// 'sam' load started on a 47 ms wake-up and passed its validation by 15 ms). The partner body cannot be seen in a full-screen
// UI anyway, so no partner body load starts (the first or the second partner, the climb back) unless our Sam has been awake for
// kUiAwakeMs without a break AND our activity is not a terminal or the cargo menu. Stuck-bit guard: once our Sam has been awake
// for kUiStuckMs without a break the activity half is ignored (a game-state bit that lingers after the UI would otherwise keep
// the partner body away for good: the report's very symptom). awake_ms: since our Sam woke (0 or less: asleep).
inline constexpr double kUiAwakeMs = 1000;
inline constexpr double kUiStuckMs = 10000;
inline constexpr bool UiBlocksLoad(double awake_ms, bool ui) noexcept {
    if (awake_ms < kUiAwakeMs) return true;
    return ui && awake_ms < kUiStuckMs;
}
// The activity half was ignored by the stuck-bit guard (its log line).
inline constexpr bool UiStuck(double awake_ms, bool ui) noexcept { return ui && awake_ms >= kUiStuckMs; }
// The receiver: the partner is in a terminal or the cargo menu (a pose or keepalive with that code within wire::kStopFreshMs;
// ui_last_ms 0: none this link session). Its body then stays where it stood: no "partner silent for 10 s" removal (its UI
// sends keepalives with no kPoseValid, as the pause menu's) and no starvation fallback to the hologram (its first live poses
// after a sleep carry no joint frame). The 1.5 s after the code ends cover those first poses.
inline constexpr bool UiHoldsBody(double ui_last_ms, double now) noexcept {
    return ui_last_ms > 0 && now - ui_last_ms < wire::kStopFreshMs;
}

// "<name> is in the map" (the opt-in notice; a stable text so nativeui's de-duplication works; loc_rules.hpp: the game's
// written language where the table has it).
inline loc::Msg ActivityMsg(wire::Activity a) noexcept {
    return a == wire::Activity::pause_menu     ? loc::Msg::act_pause_menu
           : a == wire::Activity::system_pause ? loc::Msg::act_system_pause
           : a == wire::Activity::map          ? loc::Msg::act_map
           : a == wire::Activity::terminal     ? loc::Msg::act_terminal
           : a == wire::Activity::cargo        ? loc::Msg::act_cargo
           : a == wire::Activity::photo        ? loc::Msg::act_photo
                                               : loc::Msg::act_busy;
}
inline void ActivityNoticeText(const char* name, wire::Activity a, char* out, std::size_t cap, int lang) noexcept {
    if (!out || !cap) return;
    const char* n = name && name[0] ? name : loc::Text(loc::Msg::Your_partner, lang);
    std::snprintf(out, cap, loc::Text(ActivityMsg(a), lang), n);
}
inline void ActivityNoticeText(const char* name, wire::Activity a, char* out, std::size_t cap) noexcept {
    ActivityNoticeText(name, a, out, cap, loc::CurrentLang());
}

// ---------------------------------------------------------------- G121: the private room's lift (the sender)
// Entering the room: the game sets PrivateRoom (requested) at the B press on the terminal's lift pad, before the lift moves
// (run 20261204-204535), so the hidden room poses cover the ride down. Leaving it: the lift brings Sam up after the room's
// state has gone, so the partner's game would see the body rise through its floor (its own lift is up). The hold keeps the
// room's hidden poses going after the room ends while Sam rises in place (more than kLiftRiseMps up, less than kLiftMoveM
// away from where the hold began), until he has not risen for kLiftStillMs or kLiftMaxMs is over. A hold that starts with
// Sam already still ends after kLiftStillMs.
inline constexpr double kLiftRiseMps = 0.25;
inline constexpr double kLiftMoveM = 1.5;
inline constexpr double kLiftStillMs = 500;
inline constexpr double kLiftMaxMs = 15000;
struct LiftHold {
    bool on = false;
    double since = 0, still_since = 0;
    double x0 = 0, y0 = 0;           // where it began (the first sample)
    double z = 0, z_ms = 0;          // the last sample
    bool have = false;
    double risen_m = 0;              // how far Sam rose while held
    unsigned holds = 0;
};
enum class LiftEnd : std::uint8_t { none, still, moved, max };
inline const char* LiftEndName(LiftEnd e) noexcept {
    return e == LiftEnd::still ? "Sam stopped rising" : e == LiftEnd::moved ? "Sam walked off" : e == LiftEnd::max ? "15 s over" : "-";
}
inline void LiftStart(LiftHold& h, double now) noexcept {
    h.on = true, h.since = now, h.still_since = now, h.have = false, h.risen_m = 0;
    ++h.holds;
}
// A position sample while the hold is on (`valid` false: no position this tick, nothing changes but the time limits).
// Returns how it ended (none: still on).
inline LiftEnd LiftStep(LiftHold& h, double now, bool valid, double x, double y, double z) noexcept {
    if (!h.on) return LiftEnd::none;
    LiftEnd end = LiftEnd::none;
    if (valid) {
        if (!h.have) {
            h.have = true, h.x0 = x, h.y0 = y, h.z = z, h.z_ms = now;
        } else if (now > h.z_ms) {
            const double dt = (now - h.z_ms) / 1000.0, dz = z - h.z;
            if (dt >= 0.05) {
                if (dz / dt > kLiftRiseMps) {
                    h.still_since = now;
                    h.risen_m += dz;
                }
                h.z = z, h.z_ms = now;
            }
            if (std::hypot(x - h.x0, y - h.y0) > kLiftMoveM) end = LiftEnd::moved;
        }
    }
    if (end == LiftEnd::none && now - h.still_since >= kLiftStillMs) end = LiftEnd::still;
    if (end == LiftEnd::none && now - h.since >= kLiftMaxMs) end = LiftEnd::max;
    if (end != LiftEnd::none) h.on = false;
    return end;
}

// ---------------------------------------------------------------- G129: a story NPC that is the partner's character
// The partner body is a cinematic body (body_table.cpp: ds/entities/cinematics/demo_<code>_...). When the world around it
// holds another entity of the same character (an in-engine scene's own Fragile, a hologram of Die-Hardman, ...), two of
// them would stand side by side: the receiver shows the porter body instead while one is within kDoubleNearM of the partner
// body, and goes back once none has been within kDoubleClearM for kDoubleClearMs. Sam, the porters, the guard and the medic
// are not story NPCs of their own (the world is full of porters; Sam is the local player).
inline constexpr double kDoubleNearM = 30.0;
inline constexpr double kDoubleClearM = 40.0;
inline constexpr double kDoubleClearMs = 5000.0;
inline constexpr double kDoubleScanMs = 1000.0;  // one walk of the world's entities a second

// The character code of a body path: "ds/entities/cinematics/demo_fgl_new" -> "fgl" (the token after "demo_"). False when the
// path has no such token or the code is not a story NPC's.
inline bool StoryCode(const char* path, char (&code)[8]) noexcept {
    code[0] = 0;
    if (!path) return false;
    const char* p = std::strstr(path, "demo_");
    if (!p) return false;
    p += 5;
    std::size_t n = 0;
    // 2026-12-08 (docs/real-partner-body.md section 48): the "apv" (variation) and "part" prefixes of some bodies are skipped:
    // demo_apv_fth_body_fbk_v00 is Cliff ("fth"), demo_part_spl_body_def_v00 a security policeman ("spl")
    for (;;) {
        n = 0;
        while (p[n] && p[n] != '_' && p[n] != '/' && n + 1 < sizeof(code)) {
            code[n] = static_cast<char>(std::tolower(static_cast<unsigned char>(p[n])));
            ++n;
        }
        code[n] = 0;
        if ((std::strcmp(code, "apv") == 0 || std::strcmp(code, "part") == 0) && p[n] == '_') {
            p += n + 1;
            continue;
        }
        break;
    }
    if (n < 3) return code[0] = 0, false;
    // Not story NPCs of their own: Sam, and the world's crowds (porters, Bridges staff, doctors, security police, Demens,
    // preppers, the war ghosts' soldiers), of whom there are many anyway.
    static const char* const kNotStory[] = {"sam", "bdv", "bgs", "bme", "bgm", "bdm", "bdf", "spl", "mut", "ppm", "ppf", "wwo", "wwt", "wvt", "wwa", "apv", "part"};
    for (const char* s : kNotStory)
        if (std::strcmp(code, s) == 0) return code[0] = 0, false;
    return true;
}
// Does an entity resource's location name that character: one of its tokens (split at '/', '_', '.', '-') is the code, any
// case. "ds/entities/cinematics/demo_fgl_body_suiti" and ".../fgl/holo_fgl" match "fgl"; "fglx" or "afgl" do not.
inline bool LocationMatches(const char* loc, const char* code) noexcept {
    if (!loc || !code || !code[0]) return false;
    const std::size_t cn = std::strlen(code);
    const char* p = loc;
    while (*p) {
        while (*p == '/' || *p == '_' || *p == '.' || *p == '-' || *p == '\\') ++p;
        const char* s = p;
        while (*p && *p != '/' && *p != '_' && *p != '.' && *p != '-' && *p != '\\') ++p;
        const std::size_t n = static_cast<std::size_t>(p - s);
        if (n == cn) {
            bool eq = true;
            for (std::size_t i = 0; i < n && eq; ++i)
                eq = std::tolower(static_cast<unsigned char>(s[i])) == std::tolower(static_cast<unsigned char>(code[i]));
            if (eq) return true;
        }
    }
    return false;
}
struct DoubleGuard {
    bool on = false;
    double since = 0;
    double clear_since = -1;  // our clock since no double has been within kDoubleClearM (-1: one is)
    unsigned entries = 0;
};
// One scan: the nearest double's distance from the partner body (< 0: none found). True when `on` changed.
inline bool DoubleStep(DoubleGuard& g, double now, double nearest_m) noexcept {
    const bool close_by = nearest_m >= 0 && nearest_m <= kDoubleNearM;
    const bool within_clear = nearest_m >= 0 && nearest_m <= kDoubleClearM;
    if (!g.on) {
        if (!close_by) return false;
        g.on = true, g.since = now, g.clear_since = -1;
        ++g.entries;
        return true;
    }
    if (within_clear) {
        g.clear_since = -1;
        return false;
    }
    if (g.clear_since < 0) g.clear_since = now;
    if (now - g.clear_since < kDoubleClearMs) return false;
    g.on = false, g.clear_since = -1;
    return true;
}
inline void Reset(DoubleGuard& g) noexcept {
    const unsigned e = g.entries;
    g = DoubleGuard{};
    g.entries = e;
}

}  // namespace st::presence
