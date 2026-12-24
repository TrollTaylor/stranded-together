// Round 35 S0 (docs/debug-actions.md "dev_goto: the ground and the fall watch", docs/coop-session.md "The guest down in a section"):
// the pure rules of the guest's safety in the scripted sections and of dev_goto's ground check. No game: unit-tested in
// tests/rescue_rules_tests.cpp (st_rescue_rules_tests).
//
//   FallStep        a falling track from z samples (descending faster than kFallSpeedMps, short hitches kept, a teleport restarts)
//   SettleGround    dev_goto: the ray under Sam when the tracker says "still" -> ground under him, ground far below, none, unseen
//   GotoWatchStep   dev_goto: the fall watch after "settled" (falling kGotoFallMs and kGotoFallDropM -> put back at his start)
//   RescueDecide    the guest in a section, falling: to the host's position (or the game's own safe position)
//   DownStep        the guest down (KnotSpace / PlayerDied) in a section: after kDownForceMs the forced follow or the host's save
//                   round 38 (G31): also in the open world: after kDownOpenMs the host's save here, else a request for his newest
//   DeathGuardBlocks  the guest's health setter in a section: a lethal write is dropped (never a heal, never a small hit)
//
// Hidden run 20261129-110523-two-games-boss-share-vietnam: the guest's enemy_look -13 25 goto placed her at Cliff's z with no
// ground (PlaceOn's +-2 m probe hit nothing, dz 0.00) and called it "settled" after 1.5 s of hanging still; she then fell for 8 s
// (about 1000 m), died (gs bit 42 PlayerDied, then KnotSpace: the Seam waits for input) and her section follow waited forever.
#pragma once

#include <cmath>
#include <cstdint>

namespace st::rescue::rules {

// ---------------------------------------------------------------- falling
inline constexpr double kFallSpeedMps = 6.0;  // descending at least this fast between two samples: falling (walking downhill: < 3 m/s)
inline constexpr double kFallGapMs = 250.0;   // a sample that is not descending ends the fall only after this long (a frame hitch)
inline constexpr double kFallJumpM = 50.0;    // a step longer than this between two samples is a teleport (a placement): restart
struct FallTrack {
    bool have = false;
    double z = 0, ms = 0;      // the previous sample
    double since = -1;         // the fall's start (-1: not falling)
    double z0 = 0;             // z when it started
    double last_desc = -1;     // the newest descending sample
};
// One sample (z, now). Returns how long the fall has lasted (ms; 0 = not falling).
inline double FallStep(FallTrack& t, double z, double now_ms) noexcept {
    if (!std::isfinite(z) || !std::isfinite(now_ms)) {
        t = FallTrack{};
        return 0;
    }
    if (!t.have) {
        t.have = true, t.z = z, t.ms = now_ms;
        return 0;
    }
    if (now_ms <= t.ms) return t.since >= 0 ? now_ms - t.since : 0;  // the same tick twice
    const double dt_ms = now_ms - t.ms, down = t.z - z;
    t.z = z, t.ms = now_ms;
    if (std::fabs(down) > kFallJumpM) {
        t.since = -1, t.last_desc = -1;
        return 0;
    }
    if (down * 1000.0 / dt_ms >= kFallSpeedMps) {
        if (t.since < 0) t.since = now_ms - dt_ms, t.z0 = z + down;
        t.last_desc = now_ms;
    } else if (t.since >= 0 && now_ms - t.last_desc > kFallGapMs) {
        t.since = -1, t.last_desc = -1;
    }
    return t.since >= 0 ? now_ms - t.since : 0;
}
// How far the current fall has gone (m; 0 not falling).
inline double FallDrop(const FallTrack& t) noexcept { return t.since >= 0 ? t.z0 - t.z : 0; }

// ---------------------------------------------------------------- dev_goto: the ground under Sam
// The ray: from kRayUpM above his feet straight down to kRayDownM below them (the static layer 0x2F "Ray vs Static"; the first
// hit is the topmost surface). Ground "under" him: its hit within kGroundBelowM below and kGroundAboveM above his feet.
inline constexpr double kRayUpM = 2.0, kRayDownM = 300.0;
inline constexpr double kGroundBelowM = 1.5, kGroundAboveM = 1.0;
// Sam's z within this of the height PlaceOn was given: he still hangs where it put him (its own +-2 m probe hit nothing).
inline constexpr double kHangM = 0.05;
enum class Ground : std::uint8_t {
    unchecked,  // the ray could not be cast (its byte checks, no physics world, a fault): the old "settled"
    under,      // ground under his feet: settled
    below,      // he hangs where PlaceOn put him and the ground is further below: placed again on it
    none,       // he hangs where PlaceOn put him and the ray finds no ground at all: back to his start
    unseen,     // he stands (moved off the placement height) on something the static ray does not see: settled (noted)
};
// `ray`: WorldRay's result (hits, < 0 not cast); `hit_z`: its first hit; `feet`: Sam's z; `placed`: the height PlaceOn was given
// (NaN for the topmost-ground snap, mode 2: no hang test there).
inline Ground SettleGround(int ray, double hit_z, double feet, double placed) noexcept {
    if (ray < 0 || !std::isfinite(feet)) return Ground::unchecked;
    const bool hit = ray > 0 && std::isfinite(hit_z);
    if (hit && feet - hit_z <= kGroundBelowM && hit_z - feet <= kGroundAboveM) return Ground::under;
    const bool hang = std::isfinite(placed) && std::fabs(feet - placed) <= kHangM;
    if (!hang) return Ground::unseen;
    if (hit && hit_z < feet) return Ground::below;
    return hit ? Ground::unseen : Ground::none;
}
inline const char* GroundName(Ground g) noexcept {
    switch (g) {
        case Ground::unchecked: return "unchecked";
        case Ground::under: return "under him";
        case Ground::below: return "below him";
        case Ground::none: return "none";
        case Ground::unseen: return "unseen";
    }
    return "?";
}
// The start's ground (enemy_look -13): a hit within kStartGroundM of the reference height is used as the target's z.
inline constexpr double kStartUpM = 20.0, kStartDownM = 200.0;
// Review fix: the first ray starts this little above the reference (the ground at the spot, not an overhang, an arch, a roof or a
// canopy above it); only when it finds nothing is the ray from kStartUpM cast (the reference under a slope's surface).
inline constexpr double kStartNearUpM = 2.0;
inline bool StartGround(int ray, double hit_z, double ref_z) noexcept {
    return ray > 0 && std::isfinite(hit_z) && std::isfinite(ref_z) && hit_z <= ref_z + kStartUpM && hit_z >= ref_z - kStartDownM;
}

// ---------------------------------------------------------------- dev_goto: the fall watch after "settled"
inline constexpr double kGotoWatchMs = 10000;  // watched this long after it settled
inline constexpr double kGotoFallMs = 1000, kGotoFallDropM = 8.0;
enum class Watch : std::uint8_t { watching, falling, done };
inline Watch GotoWatchStep(double settled_ms, double fall_ms, double drop_m, double now_ms) noexcept {
    if (fall_ms >= kGotoFallMs && drop_m >= kGotoFallDropM) return Watch::falling;
    // a fall that began inside the window is followed to its end
    return now_ms - settled_ms >= kGotoWatchMs && fall_ms <= 0 ? Watch::done : Watch::watching;
}

// ---------------------------------------------------------------- the guest's fall rescue (in a section)
inline constexpr double kRescueFallMs = 2500;      // a long free fall (about 30 m)
inline constexpr double kRescueShortMs = 800;      // a shorter fall that is already far below the host or over no ground
inline constexpr double kRescueBelowHostM = 30.0;  // below the host's z by this
inline constexpr double kRescueGapMs = 5000;       // between two rescues
inline constexpr double kHostFreshMs = 1000;       // the host's newest pose at most this old
inline constexpr double kRescueRetryMs = 500;      // review fix: after a refused rescue, the next try no sooner (the 2/s teleport limit)
inline constexpr int kHostRefusalsMax = 2;         // review fix: refused this often to the host in one fall: the safe position instead
struct RescueIn {
    bool on = false;          // a guest of a host_save=1 session, section_rescue=1
    bool in_section = false;  // her area is a linear section (scenerules::LinearArea)
    bool riding = false;      // carried / on a vehicle: never
    double fall_ms = 0;       // FallStep
    double z = 0;             // her z
    bool host_ok = false;     // the host's pose is fresh and in her area
    bool host_riding = false;
    double host_z = 0;
    bool no_ground = false;   // the ray under her finds nothing within kRayDownM (cast only while she falls)
    double now = 0;
    double last_ms = -1;      // the newest rescue (-1 none)
    double refused_ms = -1;   // review fix: the newest refused try in this fall (-1 none)
    int host_refusals = 0;    // review fix: tries to the host refused in this fall
};
// to_host: placed at the host's position (PlaceOn mode 1: its own ground probe); to_safe: no fresh host pose on foot in her area,
// the game's own safe position (game::Unstuck: the transform its "return to safe position" warp uses).
enum class Rescue : std::uint8_t { none, to_host, to_safe };
inline Rescue RescueDecide(const RescueIn& in) noexcept {
    if (!in.on || !in.in_section || in.riding || in.fall_ms <= 0) return Rescue::none;
    if (in.last_ms >= 0 && in.now - in.last_ms < kRescueGapMs) return Rescue::none;
    if (in.refused_ms >= 0 && in.now - in.refused_ms < kRescueRetryMs) return Rescue::none;
    const bool host = in.host_ok && !in.host_riding;
    const bool below = host && in.z < in.host_z - kRescueBelowHostM;
    const bool fell = in.fall_ms >= kRescueFallMs || ((below || in.no_ground) && in.fall_ms >= kRescueShortMs);
    if (!fell) return Rescue::none;
    return host && in.host_refusals < kHostRefusalsMax ? Rescue::to_host : Rescue::to_safe;
}

// ---------------------------------------------------------------- the guest down in a section (and in the open world)
// Down: KnotSpace (gs bit 9) or PlayerDied (gs bit 42). Fragile has no save: the Seam's way back (a load of her own save) never
// comes, so after kDownForceMs her game is moved on by the mod: the host's story-follow save loads at once when one is here (or
// arriving), else the section follow is forced past its Sam gate (game::PlacementGate refuses KnotSpace|bit42) when the host is
// in another area; with the host in her own section nothing is forced (logged once: she waits for his next save or her input).
//
// Round 38 (G31, docs/coop-session.md "The guest down in the open world"): in an open region (her last known area is one of the
// five open regions) the user's decision holds: a death, a voidout or a Game Over ends with her loading the host's newest save
// (or the host's save already waiting for her) and being teleported to him. After kDownOpenMs a save here loads at once; with
// none, from kDownRequestMs she asks the host for his newest save (a DOWN message with a request number; a host story save
// that arrives first wins), again every kDownRequestRetryMs while she stays down and nothing arrives.
inline constexpr double kDownForceMs = 20000, kDownRetryMs = 10000;
inline constexpr double kDownOpenMs = 3000, kDownRequestMs = 6000, kDownRequestRetryMs = 30000;
// Round 24 (r24, docs/coop-session.md "A scripted Seam (r24)"; down_story_seam=1): the story itself sends both players to the Seam at the
// end of a cutscene (the Prologue's voidout). That is no death: the host's newest save is then the scene's own checkpoint, and loading it
// plays the scene again, alone. A down that begins within kStorySeamCutMs of a story cutscene of hers linked to his, with him in the Seam
// too or still in that cutscene, asks for no save for kDownStoryMs (her Seam ends by itself after about 70 s); then as any other.
inline constexpr double kStorySeamCutMs = 3000, kDownStoryMs = 100000;
struct DownTrack {
    bool after_cut = false;  // round 24: it began right after a story cutscene shared with the host
    bool story = false;      // ... and he is in it too: the story's own Seam
    double since = -1;       // down since (-1 up)
    double last_force = -1;  // the newest forced follow
    int forces = 0;
    bool told_wait = false;
    double last_request = -1;  // round 38: the newest request for the host's newest save (open world)
    int requests = 0;
};
struct DownIn {
    bool on = false;          // a guest of a host_save=1 session with section follow, section_rescue=1
    bool in_section = false;  // her area (or her last known area while down) is a linear section
    bool open = false;        // round 38: her area (or her last known area while down) is an open region (down_rejoin=1)
    bool down = false;
    bool follow_busy = false;  // an area change of hers runs
    bool follow_due = false;   // the host is (fresh) in another area she can follow into
    bool save_here = false;    // a story-follow save of the host's waits at its gate or is arriving
    bool after_cut = false;    // round 24: a story cutscene of hers linked to the host's runs or ended under kStorySeamCutMs ago
    bool host_too = false;     // round 24: the host is in the Seam as well, or still in that cutscene
    double now = 0;
};
enum class DownAct : std::uint8_t { none, load_save, follow, wait_host, request };
// The down time after which the mod moves her game on (the coop gate's down force): 3 s in the open world, 20 s in a section.
inline double DownForceAfter(bool open) noexcept { return open ? kDownOpenMs : kDownForceMs; }
inline DownAct DownStep(DownTrack& t, const DownIn& in) noexcept {
    const bool open = in.open && !in.in_section;
    if (!in.on || !(in.in_section || open) || !in.down) {
        t.since = -1, t.told_wait = false;
        t.last_force = -1, t.forces = 0;  // review fix: each down episode counts its own tries and retry gap
        t.last_request = -1, t.requests = 0;
        t.after_cut = t.story = false;
        return DownAct::none;
    }
    if (t.since < 0) t.since = in.now, t.after_cut = in.after_cut;
    if (t.after_cut && in.host_too && open && in.now - t.since < kDownRequestMs) t.story = true;  // before the ask is due
    if (in.now - t.since < DownForceAfter(open)) return DownAct::none;
    if (in.save_here) return DownAct::load_save;  // the coop gate loads it (no retry gap: it is one load)
    if (open) {
        if (in.follow_busy || in.now - t.since < (t.story ? kDownStoryMs : kDownRequestMs)) return DownAct::none;
        if (t.last_request >= 0 && in.now - t.last_request < kDownRequestRetryMs) return DownAct::none;
        t.last_request = in.now, ++t.requests;
        return DownAct::request;
    }
    if (in.follow_busy) return DownAct::none;
    if (in.follow_due) {
        if (t.last_force >= 0 && in.now - t.last_force < kDownRetryMs) return DownAct::none;
        t.last_force = in.now, ++t.forces;
        return DownAct::follow;
    }
    return DownAct::wait_host;
}
// The down time (ms) for the log.
inline double DownFor(const DownTrack& t, double now) noexcept { return t.since >= 0 ? now - t.since : 0; }
// The coop gate (coop_session.cpp StoryGateOpen): the story-follow save loads while she is down when the only thing that holds it
// is the Seam (its cap reason "KnotSpace"); a cutscene, a load, an area change or a game over still hold it. Review fix: the cap
// reason is only the first of its bits (KnotSpace comes before AreaChanging, Loading and Setup), so `cap_rest` is the cap reason
// with the KnotSpace bit masked out (coop_rules StoryCapHardBlock(gs & ~bit 9, ...)): it must be null (nothing else holds the load).
// Round 39 (G43): both are the HARD cap set (StoryCapHardBlock): the cap's newer never-cut states (a boss fight, a menu, a ride)
// never hold the load while she is down.
inline bool StoryLoadWhileDown(bool down_force, const char* cap_reason, const char* cap_rest) noexcept {
    if (!down_force || !cap_reason || cap_rest) return false;
    const char* k = "KnotSpace";
    const char* c = cap_reason;
    while (*k && *c == *k) ++k, ++c;
    return *k == 0 && *c == 0;
}

// ---------------------------------------------------------------- the guest's death guard (in a section)
// ride_together's health setter hook (0x1427400F0, byte-checked): while the guard covers her Sam, a write that would take her
// health below kDeathFloor (and lower than it is) is dropped (the setter's own "no decrease" path; at 0 it asks for PlayerDied).
inline constexpr float kDeathFloor = 1.0f;
inline bool DeathGuardBlocks(float cur, float value) noexcept {
    return !(value >= kDeathFloor) && !(value >= cur);  // NaN / infinite kills too (the setter's clamps make those 0)
}

}  // namespace st::rescue::rules
