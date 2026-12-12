// Story tools (docs/dev-tools.md "Story tools"), the pure part: the episodes, the mission states, the episode hash the game
// keeps in its CurrentEpisodeHashFact, the summary line, the [Slot] text of a save, and which session may load a story
// point. No game memory, no Windows: unit-tested in tests/story_rules_tests.cpp. The game side is story_state.cpp.
//
// The rule (a hard one): reading the story state is allowed everywhere the dev tools are on. Loading a story point
// replaces the world a save keeps, so it runs only in a game whose saves are sandboxed (the launcher's Local test with a
// test save, a hidden run), never in a session that plays on a real save, and never on a host-held save session's guest
// (the host's game holds the world: the host loads, M1 brings the guest along).
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "dev_rules.hpp"

namespace st::storyrules {

// ---------------------------------------------------------------- episodes (ds/mission/system/mission_goals.core Episodes[])
inline constexpr int kEpisodeCount = 16;  // 0 = the prologue, 1..15
inline const char* EpisodeName(int i) noexcept {
    static const char* const kNames[kEpisodeCount] = {
        "Prologue: Porter", "Bridget",  "Amelie",   "Fragile",        "Unger",   "Mama",      "Deadman", "Clifford",
        "Heartman",         "Higgs",    "Die-Hardman", "Clifford Unger", "Bridges", "Sam Strand", "Lou",   "Tomorrow is in Your Hands",
    };
    return i >= 0 && i < kEpisodeCount ? kNames[i] : "?";
}
// "Prologue" / "Episode 2" (the short label of the page and the log).
inline void EpisodeLabel(int i, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    if (i == 0) std::snprintf(out, cap, "Prologue");
    else if (i > 0 && i < kEpisodeCount) std::snprintf(out, cap, "Episode %d", i);
    else std::snprintf(out, cap, "episode unknown");
}

// The value the game writes into CurrentEpisodeHashFact for an episode resource (SetEpisode 0x14335F3A0, read back by the
// getter 0x14333C820): the SSE4.2 crc32 instruction (CRC-32C, reflected 0x82F63B78) over the GUID's two little-endian
// qwords, start value 0, no final inversion.
inline std::uint32_t Crc32cByte(std::uint32_t crc, std::uint8_t b) noexcept {
    crc ^= b;
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0x82F63B78u & (0u - (crc & 1u)));
    return crc;
}
inline std::uint32_t Crc32cU64(std::uint32_t crc, std::uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) crc = Crc32cByte(crc, static_cast<std::uint8_t>(v >> (8 * i)));
    return crc;
}
inline std::uint32_t EpisodeHash(std::uint64_t guid_lo, std::uint64_t guid_hi) noexcept { return Crc32cU64(Crc32cU64(0, guid_lo), guid_hi); }

// The episode from the two facts: the index fact when it holds 0..15; -2 (SetEpisode / ClearEpisode leave it so) or
// anything else: the hash fact matched against the Episodes array's hashes. -1 when neither says.
inline int ResolveEpisode(std::int32_t index_fact, std::uint32_t hash_fact, const std::uint32_t* hashes, int count) noexcept {
    if (index_fact >= 0 && index_fact < kEpisodeCount) return index_fact;
    if (!hash_fact || !hashes) return -1;
    for (int i = 0; i < count && i < kEpisodeCount; ++i)
        if (hashes[i] == hash_fact) return i;
    return -1;
}

// ---------------------------------------------------------------- missions (DSMissionInfo +0x2C, EDSMissionState)
inline const char* MissionStateName(std::uint16_t s) noexcept {
    switch (s) {
        case 0: return "invalid";
        case 1: return "available";
        case 2: return "ready";
        case 4: return "in progress";
        case 8: return "failed";
        case 16: return "done";
        case 32: return "cancelled";
        case 64: return "not available";
        case 128: return "returned";
        case 256: return "used";
        case 512: return "missing";
        case 1024: return "consigned";
        case 2048: return "complete (automation)";
        default: return "?";
    }
}
inline constexpr std::uint16_t kStateProgress = 4, kStateSuccess = 16;
// DSMissionInfo +0x2A: EDSMissionOrderState, the order's story progress (CountCompletedMissions 0x1433CBD90 counts == 4).
// +0x2C above is the current attempt's state (Progress while the order is being played).
inline constexpr std::uint8_t kOrderNotStarted = 1, kOrderNotCompleted = 2, kOrderCompleted = 4;
inline const char* OrderStateName(std::uint8_t s) noexcept {
    switch (s) {
        case 0: return "none";
        case kOrderNotStarted: return "not started";
        case kOrderNotCompleted: return "started";
        case kOrderCompleted: return "completed";
        default: return "?";
    }
}

// What future story sync can compare: one per game, read by story_state.cpp. `crc` folds every (MissionId, order state,
// state) of the game's main/sub list in its order, so two games at the same story point have the same value.
struct Summary {
    bool valid = false;
    int episode = -1;                 // 0 prologue .. 15; -1 unknown
    std::int32_t index_fact = -3;     // CurrentEpisodeIndexFact as read (-2: the hash fact decides)
    std::uint32_t hash_fact = 0;      // CurrentEpisodeHashFact as read
    int main_total = 0, main_done = 0, sub_total = 0, sub_done = 0;  // done = order state completed
    int main_started = 0;             // main orders started, not completed (order state 2)
    int available = 0;                // missions in state available / ready (+0x2C 1 / 2)
    int highest_done_order = 0;       // the highest Order No. of a completed main order
    static constexpr int kMaxProgress = 6;
    int progress_count = 0;           // missions in progress (main and sub)
    int progress_order[kMaxProgress] = {};
    std::uint64_t progress_id[kMaxProgress] = {};
    bool progress_main[kMaxProgress] = {};
    std::uint32_t crc = 0;
    // Story follow (round 32 D): a CRC-32C over (id, completed) only, so an attempt in progress (order state 2, mission state)
    // does not move it; completed_count = main_done + sub_done.
    std::uint32_t done_crc = 0;
    int completed_count = 0;
};
inline std::uint32_t FoldDone(std::uint32_t crc, std::uint64_t id, bool completed) noexcept {
    return Crc32cByte(Crc32cU64(crc, id), completed ? 1 : 0);
}
inline std::uint32_t FoldState(std::uint32_t crc, std::uint64_t id, std::uint8_t order_state, std::uint16_t state) noexcept {
    return Crc32cU64(Crc32cU64(crc, id), (static_cast<std::uint64_t>(order_state) << 16) | state);
}
inline void AddProgress(Summary& s, std::uint64_t id, int order, bool main) noexcept {
    if (s.progress_count >= Summary::kMaxProgress) return;
    s.progress_id[s.progress_count] = id;
    s.progress_order[s.progress_count] = order;
    s.progress_main[s.progress_count] = main;
    ++s.progress_count;
}
inline bool SameStory(const Summary& a, const Summary& b) noexcept {
    return a.valid == b.valid && a.episode == b.episode && a.crc == b.crc && a.main_done == b.main_done && a.sub_done == b.sub_done &&
           a.main_started == b.main_started && a.progress_count == b.progress_count;
}

// One line: Episode 2 "Amelie" | in progress: Order 5 (main, id 60) | main done 4/48 (highest Order 4, 1 started), sub done 0/34 |
// crc 0x...
inline std::size_t FormatSummary(const Summary& s, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!s.valid) {
        std::snprintf(out, cap, "no story state (not in a world)");
        return std::strlen(out);
    }
    char ep[24];
    EpisodeLabel(s.episode, ep, sizeof(ep));
    char prog[200] = {};
    std::size_t p = 0;
    for (int i = 0; i < s.progress_count && p + 1 < sizeof(prog); ++i) {
        const int k = std::snprintf(prog + p, sizeof(prog) - p, "%sOrder %d (%s, id %llu)", i ? ", " : "", s.progress_order[i],
                                    s.progress_main[i] ? "main" : "sub", static_cast<unsigned long long>(s.progress_id[i]));
        if (k < 0) break;
        p += static_cast<std::size_t>(k) < sizeof(prog) - p ? static_cast<std::size_t>(k) : sizeof(prog) - p - 1;
    }
    std::snprintf(out, cap, "%s \"%s\" | in progress: %s | main done %d/%d (highest Order %d, %d started), sub done %d/%d | crc 0x%08X", ep,
                  EpisodeName(s.episode), s.progress_count ? prog : "none", s.main_done, s.main_total, s.highest_done_order, s.main_started,
                  s.sub_done, s.sub_total, s.crc);
    return std::strlen(out);
}

// ---------------------------------------------------------------- story points (a save library, docs/dev-tools.md)
// tools/testenv/Story-Library.ps1 -Pack writes library entry NN as manualsave(10 + NN) of a seed folder (testenv-saves\
// story-pack): the hidden runs' -SeedSaves and the launcher's Local test test save. M1's guest uses manualsave5 / 6.
inline constexpr int kPackFirstSlot = 10, kPackSlots = 10;
inline constexpr int kMaxManualSlot = 22;  // the game's manual slots: manualsave0 .. manualsave22
inline bool ValidLoadSlot(int slot) noexcept { return slot >= 0 && slot <= kMaxManualSlot; }

inline constexpr const char* kLoadRealReason =
    "refused: this game plays on its real save; loading a story point would replace your progress at the next autosave (use the "
    "launcher's Local test with a test save, or a hidden run)";
inline constexpr const char* kLoadGuestReason =
    "refused on the guest: the host's game holds the world (load the story point on the host; its load comes to you)";

inline devrules::Verdict DecideLoad(const devrules::Session& s) noexcept {
    devrules::Verdict v;
    if (!s.enabled) return v.why = devrules::kOffReason, v;
    if (s.role == 2 && s.host_save) return v.why = kLoadGuestReason, v;
    if (!s.saves_redirected) return v.why = kLoadRealReason, v;
    v.route = s.role == 1 && s.host_save ? devrules::Route::local : devrules::Route::local_only;
    return v;
}

// ---------------------------------------------------------------- story jumps (docs/dev-tools.md "Story jump tools")
// Two tiers over DecideLoad: sandbox (story_save, story_area, story_order 1/5, story_episode, story_cut, story_movie) and
// lab (story_order 2 / 4: they fake an order result the game may report online). lab_ok = a hidden run, or story_lab=1 in
// session.ini. Reading (story_order 0, story_cut 0 / 4, story_area -2) needs only the dev tools on.
enum class JumpTier : std::uint8_t { sandbox, lab };
inline constexpr const char* kJumpRealReason =
    "refused: this game plays on its real save; a story jump changes what the next autosave keeps (use the launcher's Local "
    "test with a test save, or a hidden run)";
inline constexpr const char* kJumpGuestReason =
    "refused on the guest: the host's game holds the world (jump on the host; story follow brings its next save to you)";
inline constexpr const char* kJumpLabReason =
    "refused: lab tool, it fakes an order result the game may report online (hidden runs, or story_lab=1 in session.ini)";

// Round 39 (M5 G41): guest_lock_test lets the lab tier (story_order 2, a complete) through on the guest of a host-held save as a
// stand-in for her terminal delivery, so a hidden run can prove the guest lock: the caller passes it only in a hidden run
// (automation, never story_lab=1) with the lock on (storylock::Active: the lock refuses the success, nothing completes), and
// only on her sandboxed copy. Every other tier and session keeps its refusal.
inline devrules::Verdict DecideJump(const devrules::Session& s, JumpTier t, bool lab_ok, bool guest_lock_test = false) noexcept {
    devrules::Verdict v = DecideLoad(s);
    if (!v.ok()) {
        if (v.why == kLoadGuestReason && t == JumpTier::lab && guest_lock_test && s.saves_redirected)
            return devrules::Verdict{devrules::Route::local_only, ""};
        if (v.why == kLoadRealReason) v.why = kJumpRealReason;
        if (v.why == kLoadGuestReason) v.why = kJumpGuestReason;
        return v;
    }
    if (t == JumpTier::lab && !lab_ok) return devrules::Verdict{devrules::Route::refused, kJumpLabReason};
    return v;
}
// The host of a host-held save session jumps alone (the guest follows only the next offered save): logged once.
inline bool JumpIsHostOnly(const devrules::Session& s) noexcept { return s.enabled && s.role == 1 && s.host_save; }

// The area table (0x143EA5A60, {world name, area} x 13; RequestSwitchArea refuses any other). 300 (_l300_area03) is a
// stub world: refused.
inline constexpr int kAreaCount = 13;
inline constexpr std::uint16_t kAreas[kAreaCount] = {0, 100, 200, 300, 400, 500, 510, 520, 600, 700, 1100, 1200, 1400};
inline constexpr std::uint16_t kNoArea = 0xFFFF;  // the area manager's +0x4C while no change is pending
inline bool KnownArea(int area) noexcept {
    for (std::uint16_t a : kAreas)
        if (a == area) return true;
    return false;
}
inline bool ValidJumpArea(int area) noexcept { return KnownArea(area) && area != 300; }
// The game's world name (the table's strings) and what it is in the story.
inline const char* AreaWorld(int area) noexcept {
    switch (area) {
        case 0: return "_l000_area00";
        case 100: return "_l100_area01";
        case 200: return "_l200_area02";
        case 300: return "_l300_area03";
        case 400: return "_l400_area04";
        case 500: return "_l500_warrior01";
        case 510: return "_l510_warrior02";
        case 520: return "_l520_warrior03";
        case 600: return "_l600_beach01";
        case 700: return "_l700_frange01";
        case 1100: return "nm01";
        case 1200: return "nm02";
        case 1400: return "nm04";
        default: return "?";
    }
}
// Where a forward area jump lands Sam (the arrival transform the game's own ChangeArea node sets). The linear worlds have no
// designed spawn: their only AIMarker is P_1, a placeholder at (0, 0, 1990), and with no arrival the spawn put Sam ~100 m under
// the WW1 terrain (run 20261128-123913). These are the game's own mission locators on the ground (Z-up, read from the
// archive), +1 m on Z; the spawn adds 0.2 more. Other areas: none (the game's spawn, as before).
struct ArrivalPose {
    double pos[3];
    float rot[9];  // Col0, Col1, Col2 (the WorldTransform layout after the position)
    const char* locator;
};
inline bool ArrivalPoint(int area, ArrivalPose* out) noexcept {
    constexpr float kId[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const float* rot = kId;
    constexpr float kYaw36[9] = {0.809017f, 0.587785f, 0, -0.587785f, 0.809017f, 0, 0, 0, 1};
    switch (area) {
        case 500: *out = {{-4.907, -65.943, 86.434 + 1.0}, {}, "00320_marker_cliff_area_05"}; rot = kYaw36; break;
        case 510: *out = {{59.351, 91.847, 103.094 + 1.0}, {}, "locator_00500_marker_gate"}; break;
        case 520: *out = {{134.859, -76.338, 150.435 + 1.0}, {}, "locator_00630_marker_cliff_01"}; break;
        case 600: *out = {{10.154, 21.786, 102.252 + 1.0}, {}, "locator_00650_knot_space_sam_position"}; break;
        default: return false;
    }
    for (int i = 0; i < 9; ++i) out->rot[i] = rot[i];
    return true;
}
// Round 35 rematch: story_area <area> <preset> lands at a named locator instead of ArrivalPoint's (scenarios write the name,
// "story_area 600 b01"; the automation parser turns it into the preset number, the menu takes the number). 0 = none (the
// area's own ArrivalPoint, unchanged). Preset 1 b01 = ch_area_locator_b01_from_04_m00610 (ds/resident/area_change_locators;
// the private room's Sleep graph input 35 next to M20615): (-694.44, 165.39, 102.98), Col0 (-0.998, -0.061), Beach01 only,
// ~133 m from the cs07_00800 origin (-596, 75, 60). +1 m on Z as ArrivalPoint's.
inline constexpr int kArrivalPresetCount = 1;
inline int ArrivalPresetId(const char* name) noexcept {  // "b01" -> 1, "none" / "0" -> 0, -1 unknown
    if (!name) return -1;
    if (std::strcmp(name, "none") == 0 || std::strcmp(name, "0") == 0) return 0;
    if (std::strcmp(name, "b01") == 0) return 1;
    return -1;
}
inline const char* ArrivalPresetName(int preset) noexcept { return preset == 1 ? "b01" : preset == 0 ? "none" : "?"; }
// The pose of `preset` for a jump to `area`: true and *out; false when the preset is unknown or not for that area (`why`).
inline bool ArrivalPresetPoint(int area, int preset, ArrivalPose* out, const char** why) noexcept {
    if (why) *why = nullptr;
    if (preset == 1) {
        if (area != 600) {
            if (why) *why = "preset b01 is a Beach01 locator: area 600 only";
            return false;
        }
        constexpr float c = -0.99814f, s = -0.06101f;  // Col0 (-0.998, -0.061) normalised; Col1 = Col0 turned +90 degrees; Col2 up
        *out = {{-694.44, 165.39, 102.98 + 1.0}, {c, s, 0, -s, c, 0, 0, 0, 1}, "ch_area_locator_b01_from_04_m00610"};
        return true;
    }
    if (why) *why = "unknown arrival preset (1 b01)";
    return false;
}
// After the 3 s stand: Sam fell (no ground at the pose) when he is more than 3 m under it.
inline bool ArrivalFell(double target_z, double z) noexcept { return z < target_z - 3.0; }

// Round 41 (M7 G58, docs/coop-session.md "Arrival points"): where the guest's area follow lands in an open region when it
// cannot use the host's fresh pose (scenerules::ChooseFollowPose: FollowPose::facility / facility_default): the facility
// (delivery base, prepper shelter, safe house) of that region nearest the host's last pose there. The game's own data: the
// delivery points dev_places reads (DSConstructionPointManager, types 0..2; run 20261204-162244-probe-region-places: Central,
// the West and the East of the complete-100 save) and, where the game has its own area-change arrival within 15 m of one,
// that arrival (ds/resident/area_change_locators: ch_area_locator_<to>_from_<from>, m00020_area_change_start; flagged
// `game_arrival`), as the place's own point is its terminal. Left out: the Ruined Factory terminal (inside MULE camps), the
// chiral relay points (no shelter). Area 0 (area00): its one area-change arrival. The first row of an area is its default (no
// pose of the host's in that area): the region's gateway from its neighbour (Port Knot City for the East, Lake Knot City for
// Central, Edge Knot City for the West). Linear areas use ArrivalPoint; Frange 700 has FrangeArrival (frange_follow); the
// nightmares 1100 / 1200 / 1400 have no arrival in the game's data (area_change_locators names none for nm01 / nm02 / nm04):
// the follow there uses the host's own pose (fresh, else his last one in it on foot).
struct Facility {
    std::int16_t area;
    double pos[3];       // Z up (the game's), the place's point or the game's arrival
    const char* name;
    bool game_arrival;   // pos is the game's own area-change arrival next to the place
};
inline constexpr Facility kFacilities[] = {
    // ---- the East (100)
    {100, {-1984.41, -479.86, 138.63}, "Port Knot City", true},  // ch_area_locator_01_from_vw_00630 (3.8 m from the terminal)
    {100, {1443.41, 699.63, 136.48}, "Capital Knot City", true},  // m00020_area_change_start (11.6 m)
    {100, {-441.22, 264.47, 136.53}, "Distribution Center West of Capital Knot City", false},
    {100, {102.92, 538.83, 206.22}, "Ludens Fan", false},
    {100, {525.71, 329.02, 237.49}, "Incinerator West of Capital Knot City", false},
    {100, {304.45, 1157.09, 162.09}, "Waystation West of Capital Knot City", false},
    {100, {-982.11, -121.17, 183.67}, "Musician", false},
    {100, {-1492.67, 667.10, 204.76}, "Wind Farm", false},
    // ---- Central (200)
    {200, {2584.62, 2013.46, 208.63}, "Lake Knot City", true},  // ch_area_locator_02_from_b01_m00140 (2.7 m)
    {200, {-1103.35, 282.16, 352.51}, "Mountain Knot City", true},  // ch_area_locator_02_from_w2_m00500 (12.0 m)
    {200, {1378.90, -1284.69, 138.43}, "South Knot City", false},
    {200, {-1741.90, 2037.95, 226.17}, "Distribution Center North of Mountain Knot City", false},
    {200, {1054.34, 409.51, 143.63}, "Distribution Center South of Lake Knot City", false},
    {200, {-1427.25, 56.98, 359.71}, "Doctor", false},
    {200, {-1213.11, -221.44, 531.95}, "Heartman's Lab", false},
    {200, {-647.17, -146.53, 535.68}, "Roboticist", false},
    {200, {-920.12, 1063.61, 598.98}, "Mountaineer", false},
    {200, {-221.06, 726.37, 787.66}, "First Prepper", false},
    {200, {-898.98, -790.65, 624.68}, "Geologist", false},
    {200, {-2169.54, 602.02, 265.26}, "Photographer", false},
    {200, {-318.60, 990.34, 736.29}, "Spiritualist", false},
    {200, {36.47, -73.98, 310.49}, "Weather Station", false},
    {200, {-1831.92, -704.12, 466.11}, "Evo-devo Biologist", false},
    {200, {-1243.72, -1247.38, 411.33}, "Paleontologist", false},
    {200, {-421.59, -1164.98, 250.07}, "Veteran Porter", false},
    {200, {-2443.74, 1291.08, 250.19}, "Novelist's Son", false},
    {200, {186.75, 1641.40, 260.55}, "Waystation North of Mountain Knot City", false},
    {200, {717.90, -663.17, 100.86}, "Cosplayer", false},
    {200, {-341.64, 2226.21, 218.15}, "Incinerator West of Lake Knot City", false},
    {200, {91.08, -1619.15, 108.85}, "Timefall Farm", false},
    {200, {1140.46, 29.07, 134.39}, "Collector", false},
    {200, {1015.40, -974.61, 161.94}, "Mama's Lab", true},  // ch_area_locator_02_from_pvr_nightmare_m00430 (12.0 m)
    {200, {1226.28, 1318.63, 183.88}, "Craftsman", false},
    {200, {1620.10, -275.70, 135.50}, "Junk Dealer", false},
    {200, {-2631.38, -2038.59, 84.80}, "Aaron Hill's Safe House", true},  // ch_area_locator_02_from_b01_m00615 (its own point)
    {200, {1695.03, 702.07, 244.36}, "Elder", false},
    {200, {1328.19, 1789.56, 199.29}, "Ruined Shelter", false},
    {200, {2002.74, -24.41, 152.48}, "Film Director", false},
    {200, {1751.89, 1971.61, 210.60}, "Peter Englert", false},
    {200, {2193.54, 1189.78, 177.65}, "Engineer", false},
    {200, {2153.55, -910.83, 155.56}, "Chiral Artist's Studio", false},
    // ---- the West (400)
    {400, {-626.31, 157.33, 98.72}, "Edge Knot City", false},
    {400, {-189.65, 955.41, 98.43}, "Distribution Center North of Edge Knot City", false},
    // ---- area00 (0)
    {0, {271.32, 99.02, 194.50}, "the area's start", true},  // ch_area_locator_00_from_start
};
inline constexpr int kFacilityCount = static_cast<int>(sizeof(kFacilities) / sizeof(kFacilities[0]));
// The facility of `area` nearest (x, y) (flat), its distance in *dist_m; nullptr when the area has none.
inline const Facility* FacilityNear(int area, double x, double y, double* dist_m = nullptr) noexcept {
    const Facility* best = nullptr;
    double bd = 0;
    for (const Facility& f : kFacilities) {
        if (f.area != area) continue;
        const double dx = f.pos[0] - x, dy = f.pos[1] - y, d = dx * dx + dy * dy;
        if (!best || d < bd) best = &f, bd = d;
    }
    if (dist_m) *dist_m = best ? std::sqrt(bd) : -1;
    return best;
}
// The area's default facility (its first row), nullptr when it has none.
inline const Facility* FacilityDefault(int area) noexcept {
    for (const Facility& f : kFacilities)
        if (f.area == area) return &f;
    return nullptr;
}
// A facility as an arrival transform: its point +1 m on Z (as ArrivalPoint's), turned to the area's identity.
inline void FacilityArrival(const Facility& f, ArrivalPose* out) noexcept {
    *out = {{f.pos[0], f.pos[1], f.pos[2] + 1.0}, {1, 0, 0, 0, 1, 0, 0, 0, 1}, f.name};
}
// Frange (700, the firing range): the game's own start locators (ds/mission/frange_mission/frange_mission_locator):
// firing_entrance_start (1455.38, 1638.94, 182.00), Col0 (0, 1): turned +90 degrees. Used by the follow only with
// session.ini frange_follow=1 (default 0, the safe default: Frange is not followed, no stuck-free entry is proven).
inline bool FrangeArrival(ArrivalPose* out) noexcept {
    *out = {{1455.38, 1638.94, 182.00 + 1.0}, {0, 1, 0, -1, 0, 0, 0, 0, 1}, "firing_entrance_start"};
    return true;
}
inline const char* AreaName(int area) noexcept {
    switch (area) {
        case 0: return "area00";
        case 100: return "East (area01)";
        case 200: return "Central (area02)";
        case 300: return "area03 (stub)";
        case 400: return "West (area04)";
        case 500: return "WW1";
        case 510: return "WW2";
        case 520: return "Vietnam";
        case 600: return "Beach/Higgs/Ending";
        case 700: return "Frange";
        case 1100: return "nm01";
        case 1200: return "nm02";
        case 1400: return "nm04";
        default: return "?";
    }
}
// The area a jump may go to, from the user's number: why it is refused, or nullptr.
inline const char* AreaJumpRefusal(int target, int current) noexcept {
    if (!KnownArea(target)) return "not a known area";
    if (target == 300) return "area 300 is a stub world";
    if (target == current) return "same area";
    return nullptr;
}

// ---------------------------------------------------------------- orders: may this one start? (story_order 1)
// The linear-world orders the game starts from another order's area (m320 WW1, m500 WW2, m615 / m630 Vietnam / Beach, m650):
// no capacity or area refusal for them (DSMission data, docs/dev-tools.md "Story jump tools").
inline bool OrderSkipsCapacity(std::uint64_t id) noexcept { return id == 320 || id == 500 || id == 615 || id == 630; }
inline bool OrderSkipsArea(std::uint64_t id) noexcept { return OrderSkipsCapacity(id) || id == 650; }
inline constexpr std::uint16_t kStateComplete = 0x800;  // EDSMissionState 2048 (the attempt the game's automation leaves)
inline bool AttemptRunning(std::uint16_t attempt) noexcept { return attempt == kStateProgress || attempt == kStateComplete; }

struct OrderStartIn {
    int order_no = 0;
    std::uint64_t id = 0;
    std::uint8_t order_state = 0;   // +0x2A
    std::uint16_t attempt = 0;      // +0x2C
    int other_running_order = 0;    // another main order with attempt 4 / 0x800 (its Order No.), 0 = none
    int start_area = -1;            // the order point's area, -1 unknown
    int current_area = -1;          // the area manager's +0x48, -1 unknown
};
// true when the start may be requested; else `why` says why (the page and the log).
inline bool OrderStartCheck(const OrderStartIn& in, char* why, std::size_t cap) noexcept {
    if (why && cap) why[0] = 0;
    auto say = [&](const char* fmt, int a, int b) {
        if (why && cap) std::snprintf(why, cap, fmt, a, b, b);
        return false;
    };
    if (in.order_state == kOrderCompleted) return say("Order %d is completed in this save; load an earlier story point", in.order_no, 0);
    if (in.attempt >= 2) return say("Order %d is already running (attempt state %d)", in.order_no, in.attempt);
    if (in.other_running_order > 0 && in.other_running_order != in.order_no && !OrderSkipsCapacity(in.id))
        return say("Order %d is in progress; complete it or load a point", in.other_running_order, 0);
    if (in.start_area >= 0 && in.current_area >= 0 && in.start_area != in.current_area && !OrderSkipsArea(in.id))
        return say("Order %d starts in area %d; story_area %d first", in.order_no, in.start_area);
    return true;
}

// ---------------------------------------------------------------- orders: which record is "Order N"? (G29, round 37)
// The main / sub list (DSMissionSystem +0x618B0, list 0 of the three the by-id lookup 0x14333B5F0 walks) holds more than
// one record per Order No. (DisplayNo, resource +0x40): the Director's Cut nightmare boss rematches (ids 20xxx / 25xxx,
// ds/mission/nightmare_mission/<id>; 25130, 25320, 25500, 25610 ...) carry small Order Nos and sit before the story orders,
// so the old first-match lookup read them (Order 2 -> 25320 while 20 runs). The pick: a running record (attempt 4 /
// 0x800, the one the 'story 0' summary lists) first, then a story id over a nightmare id, then a story order record
// (DSExMissionResourceBase: main / sub, with an order point), then one with mission info; a tie keeps the list's order.
inline constexpr bool NightmareMissionId(std::uint64_t id) noexcept { return id >= 20000 && id < 30000; }
struct OrderCandidate {
    std::uint64_t id = 0;
    bool order_record = false;  // DSExMissionResourceBase (DSMainMissionResource / DSSubMissionResource)
    bool has_info = false;      // the mission info lookup found it
    std::uint16_t attempt = 0;  // info +0x2C
};
inline int OrderRecordScore(const OrderCandidate& c) noexcept {
    return (c.has_info && AttemptRunning(c.attempt) ? 8 : 0) + (NightmareMissionId(c.id) ? 0 : 4) + (c.order_record ? 2 : 0) + (c.has_info ? 1 : 0);
}
// The index of the record "Order N" means, -1 for none.
inline int PickOrderRecord(const OrderCandidate* c, int n) noexcept {
    int best = -1;
    for (int i = 0; i < n; ++i)
        if (best < 0 || OrderRecordScore(c[i]) > OrderRecordScore(c[best])) best = i;
    return best;
}
// Round 35 S2, story_order_id <op> <id> (route C: a mission by its id, 0x14333B210): ops 0 log, 5 go to its order point, 1 start
// only (never 2 complete or 4 fail: those fake a result the game may report online); the id a whole number 1 .. 2^32 - 1.
inline constexpr bool OrderIdOpOk(int op) noexcept { return op == 0 || op == 1 || op == 5; }
inline constexpr bool OrderIdOk(double id) noexcept { return id >= 1.0 && id <= 4294967295.0 && static_cast<double>(static_cast<std::uint64_t>(id)) == id; }

// Round 35 rematch, story_scene <op> <id>: a mission's large scene by its mission id (ActivateMissionLargeScene 0x1433C7010:
// the SceneActivationFact in DSMissionSceneContext). 0 log (read only), 1 on, 2 off. Same id rule as story_order_id.
inline constexpr bool SceneOpOk(int op) noexcept { return op == 0 || op == 1 || op == 2; }
// The ops that write (1 / 2): sandbox tier, never on the guest. 0 logs (also sandbox tier, never on the guest: its
// IsRunningMissionLargeScene read is skipped while the game's scene list is still empty, so the game's lazy fill is not run).
inline constexpr bool SceneOpWrites(int op) noexcept { return op == 1 || op == 2; }
// The missions whose large scene story_scene 1 / 2 may write, with the area that scene is in (ds/mission data: 615 and 20615
// Beach01, 600; 20610 Nm04, 1400). -1: never (every other id, so every ranking 25xxx / category-3 mission).
inline constexpr int SceneWriteArea(std::uint64_t id) noexcept { return id == 615 || id == 20615 ? 600 : id == 20610 ? 1400 : -1; }
struct SceneWriteIn {
    int op = 0;                 // 1 on, 2 off
    std::uint64_t id = 0;
    bool info_ok = false;       // the order's info read (attempt +0x2C)
    std::uint16_t attempt = 0;
    int current_area = -1;      // the area manager's +0x48, -1 unknown
    bool boss_battle = false;   // gs bit 15
    bool higgs_fight = false;   // gs bit 34
};
// Why story_scene 1 / 2 is refused in this state, or nullptr. On: only inside the mission's own running order (attempt 4 /
// 0x800), in the scene's area, with BossBattle held (route 1 step 3), so the shared scene fact (615 and 20615 share
// ldfp_00615_mission_scene_condition) is never set with no mission running. Off: never under a running order or a boss
// fight (the scene would unload under a live boss actor or cutscene); scenarios end with quit instead.
inline const char* SceneWriteRefusal(const SceneWriteIn& in) noexcept {
    const int area = SceneWriteArea(in.id);
    if (area < 0) return "story_scene 1 / 2 writes only 615, 20615 or 20610 (never a ranking 25xxx mission)";
    if (!in.info_ok) return "the order's info is unreadable";
    if (in.op == 1) {
        if (!AttemptRunning(in.attempt)) return "its order is not running (story_order_id 1 first: attempt 4 or 0x800)";
        if (in.current_area != area) return area == 600 ? "not in its scene's area (600)" : "not in its scene's area (1400)";
        if (!in.boss_battle) return "BossBattle (gs bit 15) is not set: the order does not hold its boss fight";
        return nullptr;
    }
    if (in.op == 2) {
        if (in.boss_battle || in.higgs_fight) return "a boss fight is on (BossBattle / HiggsFight): never unload the scene under it; quit instead";
        if (AttemptRunning(in.attempt)) return "its order is running: never unload the scene under it; quit instead (no save)";
        return nullptr;
    }
    return "story_scene: 1 on or 2 off";
}
// The mission's ObjectUUID in memory order (GGUUID: data1..3 little-endian, data4 as is), the fallback when the mission is not
// in the Order list (the resource's own +8 is used first). ds/mission data (names and GUIDs only): 615 8043b3b9-8b87-d543-
// 82ae-8977a0c80d7b, 20615 d2dc90c2-d7c8-6a4e-b170-12f286b9ad50, 20610 5ac2a802-ddcd-e842-ba55-761c68e6625c. Every use is
// checked by the game's own GUID lookup (0x14333B970) and the found resource's id (+0x38).
inline bool MissionGuidOf(std::uint64_t id, std::uint8_t (&out)[16]) noexcept {
    static constexpr std::uint8_t k615[16] = {0xB9, 0xB3, 0x43, 0x80, 0x87, 0x8B, 0x43, 0xD5, 0x82, 0xAE, 0x89, 0x77, 0xA0, 0xC8, 0x0D, 0x7B};
    static constexpr std::uint8_t k20615[16] = {0xC2, 0x90, 0xDC, 0xD2, 0xC8, 0xD7, 0x4E, 0x6A, 0xB1, 0x70, 0x12, 0xF2, 0x86, 0xB9, 0xAD, 0x50};
    static constexpr std::uint8_t k20610[16] = {0x02, 0xA8, 0xC2, 0x5A, 0xCD, 0xDD, 0x42, 0xE8, 0xBA, 0x55, 0x76, 0x1C, 0x68, 0xE6, 0x62, 0x5C};
    const std::uint8_t* g = id == 615 ? k615 : id == 20615 ? k20615 : id == 20610 ? k20610 : nullptr;
    if (!g) return false;
    std::memcpy(out, g, 16);
    return true;
}
// "d2dc90c2-d7c8-6a4e-b170-12f286b9ad50" from the memory-order bytes (out at least 37 bytes).
inline void GuidText(const std::uint8_t (&g)[16], char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::snprintf(out, cap, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", g[3], g[2], g[1], g[0], g[5], g[4], g[7], g[6], g[8], g[9],
                  g[10], g[11], g[12], g[13], g[14], g[15]);
}

// ---------------------------------------------------------------- the [Slot] text of a checkpoint.dat
// Three 8-byte decimal sizes (ini, PNG, data), then the ini ("Key = Value" lines, values URL-encoded: %22, %0A).
struct SlotText {
    char title[128] = {};
    char detail[128] = {};
};
// %XX and '+' decoded; control characters (the %0A line breaks) become " / " between non-empty parts.
inline void UrlDecodeLine(const char* in, std::size_t n, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    std::size_t o = 0;
    bool pending_sep = false;
    auto hex = [](char c) -> int { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    for (std::size_t i = 0; i < n && in[i]; ++i) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if (c == '%' && i + 2 < n && hex(in[i + 1]) >= 0 && hex(in[i + 2]) >= 0) {
            c = static_cast<unsigned char>(hex(in[i + 1]) * 16 + hex(in[i + 2]));
            i += 2;
        } else if (c == '+') {
            c = ' ';
        }
        if (c < 0x20) {
            pending_sep = o > 0;
            continue;
        }
        if (c > 0x7E) c = '?';
        if (pending_sep) {
            for (const char* s = " / "; *s && o + 1 < cap; ++s) out[o++] = *s;
            pending_sep = false;
        }
        if (o + 1 < cap) out[o++] = static_cast<char>(c);
    }
    out[o] = 0;
}
// false when the bytes are not a checkpoint.dat header (the sizes, the "[Slot]" line).
inline bool ParseSlotText(const std::uint8_t* data, std::size_t size, SlotText* out) noexcept {
    if (!data || !out || size < 24 + 6) return false;
    *out = SlotText{};
    std::size_t ini = 0;
    for (int i = 0; i < 8 && data[i] >= '0' && data[i] <= '9'; ++i) ini = ini * 10 + (data[i] - '0');
    if (ini < 6 || ini > 64 * 1024) return false;
    const char* p = reinterpret_cast<const char*>(data + 24);
    const std::size_t n = ini < size - 24 ? ini : size - 24;
    if (n < 6 || std::memcmp(p, "[Slot]", 6) != 0) return false;
    for (std::size_t i = 0; i < n;) {
        std::size_t e = i;
        while (e < n && p[e] != '\n' && p[e] != '\r') ++e;
        const char* line = p + i;
        const std::size_t len = e - i;
        const char* eq = static_cast<const char*>(std::memchr(line, '=', len));
        if (eq) {
            std::size_t klen = static_cast<std::size_t>(eq - line);
            while (klen && line[klen - 1] == ' ') --klen;
            const char* val = eq + 1;
            while (val < line + len && *val == ' ') ++val;
            const std::size_t vlen = static_cast<std::size_t>(line + len - val);
            if (klen == 5 && std::memcmp(line, "Title", 5) == 0) UrlDecodeLine(val, vlen, out->title, sizeof(out->title));
            else if (klen == 6 && std::memcmp(line, "Detail", 6) == 0) UrlDecodeLine(val, vlen, out->detail, sizeof(out->detail));
        }
        i = e + 1;
    }
    return out->title[0] != 0;
}

// ---------------------------------------------------------------- the guest lock (round 39, M5 G41)
// story_guest_lock (session.ini; default 3, the launcher writes it for a guest): bits 1 main, 2 sub. On the guest of a host-held
// save the game's order success 0x1433B82D0 of a locked kind is refused (her delivery counts on the host's game; the relay to
// the host is M9 G67), and a main order's start 0x1433B80A0 with bit 1 (sub starts run: she may take a sub order, not finish it).
// The list resource: +0x46 kind (0..1 main / sub orders; 2+ standard orders, never locked), +0x44 category (0 main), +0x40
// Order No. (> 0; the game's internal missions without one are never locked). Pure: tests/story_rules_tests.cpp.
inline constexpr int kLockMain = 1, kLockSub = 2, kLockAll = kLockMain | kLockSub, kLockDefault = kLockAll;
enum class LockKind : std::uint8_t { none, main, sub };
inline LockKind LockKindOf(std::uint8_t kind, std::uint16_t category, std::int32_t order_no) noexcept {
    if (kind > 1 || order_no <= 0) return LockKind::none;
    return category == 0 ? LockKind::main : LockKind::sub;
}
inline const char* LockKindName(LockKind k) noexcept { return k == LockKind::main ? "main" : k == LockKind::sub ? "sub" : "none"; }
// The success (a delivery) of a locked kind is refused; a start only for a main order with bit 1.
inline bool LockRefusesSuccess(int bits, LockKind k) noexcept {
    return (k == LockKind::main && (bits & kLockMain)) || (k == LockKind::sub && (bits & kLockSub));
}
inline bool LockRefusesStart(int bits, LockKind k) noexcept { return k == LockKind::main && (bits & kLockMain) != 0; }
// session.ini's value: "0".."3" (bits), the usual words for all / none ("1" is main only, as before round 39). -1: malformed.
inline int ParseLockBits(const char* v) noexcept {
    if (!v) return -1;
    if (v[0] >= '0' && v[0] <= '3' && v[1] == 0) return v[0] - '0';
    static const char* const kOn[] = {"true", "on", "yes"};
    static const char* const kOff[] = {"false", "off", "no"};
    for (const char* w : kOn)
        if (std::strcmp(v, w) == 0) return kLockAll;
    for (const char* w : kOff)
        if (std::strcmp(v, w) == 0) return 0;
    return -1;
}
// "main and sub orders" / "main orders" / "sub orders" / "nothing".
inline const char* LockBitsText(int bits) noexcept {
    switch (bits & kLockAll) {
        case kLockAll: return "main and sub orders";
        case kLockMain: return "main orders";
        case kLockSub: return "sub orders";
        default: return "nothing";
    }
}
// The guest's banner after a refusal, and when she opens a terminal while her deliveries are locked (8 s each).
enum class LockNote : std::uint8_t { none, start, delivery, terminal, host_has };
inline std::size_t LockBanner(LockNote n, const char* host, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    out[0] = 0;
    const char* h = host && *host ? host : "the host";
    switch (n) {
        case LockNote::start: std::snprintf(out, cap, "Orders start in %s's game: %s leads the story", h, h); break;
        case LockNote::delivery: std::snprintf(out, cap, "Deliveries count on %s's game; relay comes later", h); break;
        case LockNote::terminal: std::snprintf(out, cap, "Your deliveries here count on %s's game; relay comes later", h); break;
        case LockNote::host_has: std::snprintf(out, cap, "%s has that order: its cargo is %s's", h, h); break;  // GitHub issue #37
        default: break;
    }
    return std::strlen(out);
}
// The banner a refusal brings: a success is a delivery, a start an order start.
inline LockNote LockNoteOf(bool success) noexcept { return success ? LockNote::delivery : LockNote::start; }
// GitHub issue #37 (session.ini order_cargo_once, the guest of a host_save=1 session with the guest lock's detours): her game's
// start of ANY order (main, sub, standard) the host has in progress (his ORD1, fresh: `listed`) is refused, whatever the lock's
// bits: its cargo exists once, his (she can be handed it). Before, the lock refused only main orders' starts, so she could
// accept his sub or standard order again and get its cargo a second time. Her own New Game opening is never refused.
inline bool OnceRefusesStart(bool on, bool listed, bool co_started) noexcept { return on && listed && !co_started; }
// Round 39 (M5 G47, cut_diff.cpp): after a followed cutscene the lock is "wide" for cut_diff_lock_s: every order's start and
// success is refused (main and sub whatever the bits, a sub start, a standard order, a mission without an Order No.): her
// copy of the mission graph must not go on past the host's scene alone.
inline bool LockRefusesSuccessIn(int bits, LockKind k, bool wide) noexcept { return wide || LockRefusesSuccess(bits, k); }
inline bool LockRefusesStartIn(int bits, LockKind k, bool wide) noexcept { return wide || LockRefusesStart(bits, k); }
// The kind's name in a refusal line: "main" / "sub" / "other" (not in the main / sub list, or no Order No.).
inline const char* LockKindLabel(LockKind k) noexcept { return k == LockKind::none ? "other" : LockKindName(k); }

// ---------------------------------------------------------------- the followed cutscene's diff (round 39, M5 G47)
// docs/coop-session.md "After a followed cutscene". cut_diff.cpp takes a snapshot of the guest's own game right before her
// followed cutscene starts, when it ends, and kSceneDiffAfterMs after that end: her story (Summary), the baggage her Sam holds
// (an order-free CRC of (NameCode, order) per piece) and her chiral crystals. The diff says what her own copy of the mission
// graph did around the host's scene. Pure: tests/story_rules_tests.cpp.
inline constexpr double kSceneDiffAfterMs = 30000;
inline constexpr int kSceneLockDefaultS = 30, kSceneLockMaxS = 300;
struct SceneSnap {
    bool valid = false;           // her story was read
    std::uint32_t world = 0;      // coop::LocalWorldSerial (a load of the host's save in between: not compared)
    int episode = -1;
    std::uint32_t done_crc = 0, state_crc = 0;
    int completed = 0, main_started = 0, available = 0;
    int progress_count = 0;
    std::uint64_t progress_id[Summary::kMaxProgress] = {};
    int progress_order[Summary::kMaxProgress] = {};
    bool progress_main[Summary::kMaxProgress] = {};
    bool held_read = false;       // the baggage array was read
    int held = 0, order_pieces = 0;
    std::uint32_t held_crc = 0;
    bool crystals_read = false;
    int crystals = 0;
};
inline void SnapStory(SceneSnap& n, const Summary& s) noexcept {
    n.valid = s.valid;
    if (!s.valid) return;
    n.episode = s.episode;
    n.done_crc = s.done_crc;
    n.state_crc = s.crc;
    n.completed = s.completed_count;
    n.main_started = s.main_started;
    n.available = s.available;
    n.progress_count = s.progress_count < Summary::kMaxProgress ? s.progress_count : Summary::kMaxProgress;
    for (int i = 0; i < n.progress_count; ++i) {
        n.progress_id[i] = s.progress_id[i];
        n.progress_order[i] = s.progress_order[i];
        n.progress_main[i] = s.progress_main[i];
    }
}
// One held piece's part of the baggage CRC: summed, so the array's slot order does not count (0 never: an empty Sam is 0).
inline std::uint32_t HeldPieceHash(std::uint32_t name_code, std::uint32_t mission) noexcept {
    const std::uint32_t h = Crc32cU64(0x5A17u, (static_cast<std::uint64_t>(mission) << 32) | name_code);
    return h ? h : 1u;
}
// What moved (bits): the story's part decides "the story moved" (the follow's business: a done crc, an order in progress, the
// episode); state is an attempt's state inside the list; available, held, crystals the rest.
enum SceneMove : unsigned {
    kMoveEpisode = 1u, kMoveDone = 2u, kMoveProgress = 4u, kMoveState = 8u, kMoveAvailable = 16u, kMoveHeld = 32u, kMoveCrystals = 64u,
};
inline constexpr unsigned kMoveStory = kMoveEpisode | kMoveDone | kMoveProgress;
inline bool HasProgressId(const SceneSnap& s, std::uint64_t id) noexcept {
    for (int i = 0; i < s.progress_count; ++i)
        if (s.progress_id[i] == id) return true;
    return false;
}
struct SceneDiff {
    bool compared = false;
    const char* why = "";         // not compared: why
    unsigned moved = 0;           // SceneMove bits
    int started_n = 0, ended_n = 0;  // orders newly in progress / no longer in progress
    std::uint64_t started[Summary::kMaxProgress] = {}, ended[Summary::kMaxProgress] = {};
};
inline SceneDiff DiffScenes(const SceneSnap& a, const SceneSnap& b) noexcept {
    SceneDiff d;
    if (!a.valid || !b.valid) {
        d.why = !a.valid ? "her story was not read before" : "her story is not read now";
        return d;
    }
    if (a.world != b.world) {
        d.why = "a save of the host's loaded in between (her world was rebuilt)";
        return d;
    }
    d.compared = true;
    if (a.episode != b.episode) d.moved |= kMoveEpisode;
    if (a.done_crc != b.done_crc || a.completed != b.completed) d.moved |= kMoveDone;
    for (int i = 0; i < b.progress_count; ++i)
        if (!HasProgressId(a, b.progress_id[i])) d.started[d.started_n++] = b.progress_id[i];
    for (int i = 0; i < a.progress_count; ++i)
        if (!HasProgressId(b, a.progress_id[i])) d.ended[d.ended_n++] = a.progress_id[i];
    if (d.started_n || d.ended_n || a.main_started != b.main_started) d.moved |= kMoveProgress;
    if (a.state_crc != b.state_crc) d.moved |= kMoveState;
    if (a.available != b.available) d.moved |= kMoveAvailable;
    if (a.held_read && b.held_read && (a.held != b.held || a.held_crc != b.held_crc)) d.moved |= kMoveHeld;
    if (a.crystals_read && b.crystals_read && a.crystals != b.crystals) d.moved |= kMoveCrystals;
    return d;
}
// The wide lock after a followed scene: until its end + lock_s; when the diff kSceneDiffAfterMs after the end shows anything
// moved, once more lock_s from then (lock_s 0: no wide lock).
inline double SceneLockUntil(double end_ms, int lock_s) noexcept { return lock_s > 0 ? end_ms + 1000.0 * lock_s : 0; }
inline bool SceneLockExtends(const SceneDiff& d, bool extended_already) noexcept { return d.compared && d.moved != 0 && !extended_already; }
// GitHub issue #2 r5 stage 3 (docs/coop-session.md "Containment and resync"): the resync window. A followed cutscene she asked
// a resync for keeps the wide lock (and the Steam stats block) on from the ask until the next load of the host's save here
// (coop::LocalWorldSerial moves: his save replaced her diverged world), at most cut_resync_lock_s, never less than the host's
// follow save wait (coop_rules kFollowSaveMaxMs, 300 s: his game may take that long to write the save; then it is given up and
// her window ends with its cap). Counted from the ask, and again from the host's cut end when that comes later (his follow
// save starts at his chain's end). A next followed cutscene suspends the wide lock while it plays (nothing beyond the bits is
// refused in it) and the window re-opens at its end: only the load or the cap ends it. Her own relays (delivery, GBUILD,
// hand-over) are held only from the diverged copy's start to its end + kResyncRelayTailMs (critic C10: her real co-op actions
// are not held for the whole window).
inline constexpr int kResyncLockMinS = 300, kResyncLockMaxS = 900, kResyncLockDefaultS = 300;
inline constexpr double kResyncRelayTailMs = 10000;
inline int ClampResyncLockS(int s) noexcept { return s < kResyncLockMinS ? kResyncLockMinS : s > kResyncLockMaxS ? kResyncLockMaxS : s; }
struct ResyncWindow {
    bool on = false;
    std::uint32_t cut_no = 0;      // the host cut the ask was for
    std::uint32_t world = 0;       // her world serial at the ask
    double from_ms = 0;            // the cap counts from here (the ask, or his cut's end when later)
    int lock_s = kResyncLockDefaultS;
};
inline void ResyncWindowOpen(ResyncWindow& w, double now_ms, std::uint32_t cut_no, std::uint32_t world, int lock_s) noexcept {
    w.on = true;
    w.cut_no = cut_no;
    w.world = world;
    w.from_ms = now_ms;
    w.lock_s = ClampResyncLockS(lock_s);
}
// His cut (of the ask) ended at end_ms: the cap counts from then if that is later.
inline void ResyncWindowHostEnd(ResyncWindow& w, double end_ms) noexcept {
    if (w.on && end_ms > w.from_ms) w.from_ms = end_ms;
}
inline double ResyncWindowUntil(const ResyncWindow& w) noexcept { return w.on ? w.from_ms + 1000.0 * w.lock_s : 0; }
enum class ResyncWindowEnd : std::uint8_t { none, loaded, cap };
inline ResyncWindowEnd ResyncWindowTick(const ResyncWindow& w, double now_ms, std::uint32_t world) noexcept {
    if (!w.on) return ResyncWindowEnd::none;
    if (world != w.world) return ResyncWindowEnd::loaded;
    if (now_ms >= ResyncWindowUntil(w)) return ResyncWindowEnd::cap;
    return ResyncWindowEnd::none;
}
// "Episode 2, done crc 0x... (12 completed), in progress: Order 5 (main, id 60), 1 main started, 3 available, state crc 0x...;
// Sam holds 14 (2 order pieces, crc 0x...); chiral crystals 120"
inline std::size_t FormatSceneSnap(const SceneSnap& s, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!s.valid) {
        std::snprintf(out, cap, "story not read");
        return std::strlen(out);
    }
    char ep[24];
    EpisodeLabel(s.episode, ep, sizeof(ep));
    char prog[200] = {};
    std::size_t p = 0;
    for (int i = 0; i < s.progress_count && p + 1 < sizeof(prog); ++i) {
        const int k = std::snprintf(prog + p, sizeof(prog) - p, "%sOrder %d (%s, id %llu)", i ? ", " : "", s.progress_order[i],
                                    s.progress_main[i] ? "main" : "sub", static_cast<unsigned long long>(s.progress_id[i]));
        if (k < 0) break;
        p += static_cast<std::size_t>(k) < sizeof(prog) - p ? static_cast<std::size_t>(k) : sizeof(prog) - p - 1;
    }
    char held[80] = "Sam's baggage not read", cr[40] = "chiral crystals not read";
    if (s.held_read) std::snprintf(held, sizeof(held), "Sam holds %d (%d order pieces, crc 0x%08X)", s.held, s.order_pieces, s.held_crc);
    if (s.crystals_read) std::snprintf(cr, sizeof(cr), "chiral crystals %d", s.crystals);
    std::snprintf(out, cap, "%s, done crc 0x%08X (%d completed), in progress: %s, %d main started, %d available, state crc 0x%08X; %s; %s", ep,
                  s.done_crc, s.completed, s.progress_count ? prog : "none", s.main_started, s.available, s.state_crc, held, cr);
    return std::strlen(out);
}
// "unchanged (story, baggage, crystals)" / "MOVED: done crc 0x.. -> 0x..; orders in progress: + id 61, - id 60; ..." /
// "not compared: <why>". The story's part first; "progress and done crc unchanged" is what a hidden run checks.
inline std::size_t FormatSceneDiff(const SceneDiff& d, const SceneSnap& a, const SceneSnap& b, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!d.compared) {
        std::snprintf(out, cap, "not compared: %s", d.why);
        return std::strlen(out);
    }
    std::size_t p = 0;
    auto put = [&](const char* fmt, auto... args) {
        if (p + 1 >= cap) return;
        const int k = std::snprintf(out + p, cap - p, fmt, args...);
        if (k > 0) p += static_cast<std::size_t>(k) < cap - p ? static_cast<std::size_t>(k) : cap - p - 1;
    };
    if (!d.moved) {
        put("unchanged (progress and done crc unchanged; state, available, baggage%s, crystals%s too)", a.held_read && b.held_read ? "" : " not read",
            a.crystals_read && b.crystals_read ? "" : " not read");
        return p;
    }
    put("MOVED (%s):", (d.moved & kMoveStory) ? "her story" : "not her story: progress and done crc unchanged");
    if (d.moved & kMoveEpisode) put(" episode %d -> %d;", a.episode, b.episode);
    if (d.moved & kMoveDone) put(" done crc 0x%08X -> 0x%08X (%d -> %d completed);", a.done_crc, b.done_crc, a.completed, b.completed);
    if (d.moved & kMoveProgress) {
        put(" orders in progress (%d -> %d, main started %d -> %d):", a.progress_count, b.progress_count, a.main_started, b.main_started);
        for (int i = 0; i < d.started_n; ++i) put(" + id %llu", static_cast<unsigned long long>(d.started[i]));
        for (int i = 0; i < d.ended_n; ++i) put(" - id %llu", static_cast<unsigned long long>(d.ended[i]));
        put(";");
    }
    if (d.moved & kMoveState) put(" state crc 0x%08X -> 0x%08X;", a.state_crc, b.state_crc);
    if (d.moved & kMoveAvailable) put(" available %d -> %d;", a.available, b.available);
    if (d.moved & kMoveHeld) put(" Sam holds %d -> %d (order pieces %d -> %d, crc 0x%08X -> 0x%08X);", a.held, b.held, a.order_pieces, b.order_pieces, a.held_crc, b.held_crc);
    if (d.moved & kMoveCrystals) put(" chiral crystals %d -> %d;", a.crystals, b.crystals);
    if (p > 0 && out[p - 1] == ';') out[--p] = 0;
    return p;
}

// ---------------------------------------------------------------- world progress (round 39, M5 G44)
// docs/coop-session.md "World progress". What the host's world gains beyond the main and sub orders (done_crc): the
// connection level ("stars", 0..5) and points of each place's household (the residents manager's friendship table; a
// standard order's delivery adds points, a level up a star; the "already delivered" flag) and the state of each Q-pid unit
// (the chiral network: 0 undiscovered, 1 unconnected, 2 joined Bridges, 3 joined UCA: a prepper joining, a new network area)
// with its bandwidth level. story_state.cpp reads both tables (the game's own hash maps, byte-checked); this part folds them
// into one CRC that does not depend on the tables' slot order, and the lines. Pure: tests/story_rules_tests.cpp.
enum class ProgressKind : std::uint8_t { household = 1, qpid = 2 };
struct ProgressItem {
    ProgressKind kind = ProgressKind::household;
    std::int32_t id = 0;   // the household id (DSHouseholdInfoResource +0x40) / the Q-pid id (the map's key)
    std::int32_t a = 0;    // household: points; Q-pid: state
    std::int32_t b = 0;    // household: level; Q-pid: bandwidth level
    std::uint8_t c = 0;    // household: the "already delivered" flag; Q-pid: 0
};
inline constexpr int kMaxProgressItems = 2048;
inline constexpr std::uint8_t kQpidJoinedBridges = 2, kQpidJoinedUca = 3;
struct Progress {
    bool valid = false;           // at least one table read
    bool friends_read = false, qpid_read = false;
    int places = 0;               // households in the friendship table
    int connected = 0;            // ... at level 1 or more
    int stars = 0;                // the sum of their levels
    long long points = 0;         // the sum of their points
    int units = 0;                // Q-pid units
    int joined = 0;               // ... joined (Bridges or UCA)
    int uca = 0;                  // ... joined UCA
    bool cut = false;             // more than kMaxProgressItems: the rest is not folded
    std::uint32_t crc = 0;        // ProgressCrc (0: nothing read)
};
inline bool ProgressItemBefore(const ProgressItem& x, const ProgressItem& y) noexcept {
    if (x.kind != y.kind) return x.kind < y.kind;
    if (x.id != y.id) return x.id < y.id;
    if (x.a != y.a) return x.a < y.a;
    if (x.b != y.b) return x.b < y.b;
    return x.c < y.c;
}
// Sorted in place (kind, id, ...), then CRC-32C over every field: the same tables give the same CRC whatever their slot order.
inline std::uint32_t ProgressCrc(ProgressItem* items, int n) noexcept {
    if (!items || n <= 0) return 0;
    for (int i = 1; i < n; ++i) {   // insertion sort: a few hundred items, mostly in order already after the first read
        const ProgressItem v = items[i];
        int j = i - 1;
        while (j >= 0 && ProgressItemBefore(v, items[j])) {
            items[j + 1] = items[j];
            --j;
        }
        items[j + 1] = v;
    }
    std::uint32_t crc = 0;
    for (int i = 0; i < n; ++i) {
        const ProgressItem& it = items[i];
        const std::uint64_t head = (static_cast<std::uint64_t>(static_cast<std::uint8_t>(it.kind)) << 40) |
                                   (static_cast<std::uint64_t>(it.c) << 32) | static_cast<std::uint32_t>(it.id);
        crc = Crc32cU64(Crc32cU64(crc, head), (static_cast<std::uint64_t>(static_cast<std::uint32_t>(it.b)) << 32) | static_cast<std::uint32_t>(it.a));
    }
    return crc ? crc : 1u;
}
// The counts and the CRC of what was read (items: both tables; sorted by ProgressCrc).
inline void SummarizeProgress(ProgressItem* items, int n, bool friends_read, bool qpid_read, bool cut, Progress& p) noexcept {
    p = Progress{};
    p.friends_read = friends_read;
    p.qpid_read = qpid_read;
    p.valid = friends_read || qpid_read;
    p.cut = cut;
    if (!p.valid) return;
    for (int i = 0; items && i < n; ++i) {
        const ProgressItem& it = items[i];
        if (it.kind == ProgressKind::household) {
            ++p.places;
            if (it.b >= 1) ++p.connected;
            p.stars += it.b > 0 ? it.b : 0;
            p.points += it.a > 0 ? it.a : 0;
        } else {
            ++p.units;
            if (it.a >= kQpidJoinedBridges) ++p.joined;
            if (it.a == kQpidJoinedUca) ++p.uca;
        }
    }
    p.crc = ProgressCrc(items, n);
}
inline bool SameProgress(const Progress& a, const Progress& b) noexcept { return a.valid == b.valid && a.crc == b.crc; }
// "stars 31 at 14 places (12 connected), points 52310; Q-pid 64 units, 20 joined (9 UCA); crc 0x1A2B3C4D" / "not read".
inline std::size_t FormatProgress(const Progress& p, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!p.valid) {
        std::snprintf(out, cap, "not read");
        return std::strlen(out);
    }
    char f[96] = "connection levels not read", q[80] = "Q-pid not read";
    if (p.friends_read)
        std::snprintf(f, sizeof(f), "stars %d at %d places (%d connected), points %lld", p.stars, p.places, p.connected, p.points);
    if (p.qpid_read) std::snprintf(q, sizeof(q), "Q-pid %d units, %d joined (%d UCA)", p.units, p.joined, p.uca);
    std::snprintf(out, cap, "%s; %s; crc 0x%08X%s", f, q, p.crc, p.cut ? " (cut)" : "");
    return std::strlen(out);
}
// The story follow's key (coop_session.cpp StoryKeyOf) mixes the progress CRC in only through this: 0 (nothing read) stays 0.
inline std::uint32_t ProgressMix(std::uint32_t crc) noexcept {
    if (!crc) return 0;
    std::uint32_t h = crc * 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    return (h ^ (h >> 16)) | 0x10000u;
}
// The sandbox op `story 5 n` (raise one place's connection level by one, the game's own SetForceFirendshipOfHouseholdByGGUUID):
// n >= 1 the n-th household of the residents' list (the `story 4` dump's numbering), n 0 the first one at level 1..4. The
// level of each listed household (-1: no friendship entry). Returns the list index, or -1 (none fits: why says so).
inline constexpr int kMaxConnectionLevel = 5;
inline int PickRaise(const int* levels, int n, int want, const char** why) noexcept {
    const char* w = "";
    int pick = -1;
    if (!levels || n <= 0) {
        w = "no household in the residents' list";
    } else if (want >= 1) {
        const int l = want <= n ? levels[want - 1] : -2;
        if (l == -2) w = "no such household (see story 4)";
        else if (l < 0) w = "that household has no friendship entry";
        else if (l >= kMaxConnectionLevel) w = "that household is at level 5 already";
        else pick = want - 1;
    } else {
        for (int i = 0; i < n && pick < 0; ++i)
            if (levels[i] >= 1 && levels[i] < kMaxConnectionLevel) pick = i;
        if (pick < 0) w = "no connected household below level 5";
    }
    if (why) *why = w;
    return pick;
}

// ---------------------------------------------------------------- the host's order start mirrored (GitHub issue #2 extra D2)
// docs/coop-session.md "The host's order start mirrored (D2)". story_guest_order_mirror (the guest of a host-held save, with the
// guest lock on): 0 off, 1 log only ("would start"), 2 (the default) her game's thread starts the host's
// in-progress main order in HER world through the game's own order start 0x1433B80A0(MS, id, 0, 0) (the lock's trampoline, so
// the lock does not refuse it), 3 also lets her own game's non-terminal start of such an order through the lock. The success
// (her delivery) stays refused, the host's world is never written: the id comes from his ORD1. Pure: tests/story_rules_tests.cpp.
inline constexpr int kOrderMirrorOff = 0, kOrderMirrorLog = 1, kOrderMirrorStart = 2, kOrderMirrorPass = 3;
inline constexpr int kOrderMirrorDefault = kOrderMirrorStart;  // config.hpp cites the runs
inline constexpr double kMirrorSeenMs = 2000;     // listed in 2 ORD1 sequences, or for 2 s (a start / fail flicker)
inline constexpr int kMirrorSeenSeqs = 2;
inline constexpr double kMirrorWorldMs = 5000;    // her world ready (the same serial) for 5 s
inline constexpr double kMirrorRetryMs = 10000;   // tries of one id at least 10 s apart
inline constexpr int kMirrorTries = 3;            // per id per world
inline constexpr double kMirrorWatchMs = 30000;   // the start's watch (attempt 4 or "stalled")
// session.ini's value: "0".."3"; -1 malformed.
inline int ParseOrderMirror(const char* v) noexcept {
    if (!v || v[0] < '0' || v[0] > '3' || v[1] != 0) return -1;
    return v[0] - '0';
}
inline const char* OrderMirrorText(int mode) noexcept {
    switch (mode) {
        case kOrderMirrorLog: return "log only";
        case kOrderMirrorStart: return "her game starts the host's main order";
        case kOrderMirrorPass: return "her game starts the host's main order, and her own start of it passes the lock";
        default: return "off";
    }
}
enum class MirrorGo : std::uint8_t { go, wait, no };
inline const char* MirrorGoName(MirrorGo g) noexcept { return g == MirrorGo::go ? "go" : g == MirrorGo::wait ? "wait" : "no"; }
struct OrderMirrorIn {
    int mode = 0;                       // story_guest_order_mirror
    bool guest = false, host_save = false, lock_on = false;
    bool new_game_together = false;     // ngt::GuestCoStarted: her own New Game opening
    double now_ms = 0;
    // the host's side (his newest fresh ORD1)
    bool ord1_fresh = false;
    bool his_main = false;              // listed in his orders in progress, main
    bool his_done = false;              // in his recent completions
    int his_order = 0;                  // its Order No. in ORD1
    int seen_seqs = 0;                  // ORD1 sequences that listed it
    double seen_ms = 0;                 // first listed (now_ms clock)
    // her world
    bool world_ready = false;           // coop::WorldReady
    double ready_ms = 0;                // ready since (the same world serial)
    const char* busy = nullptr;         // her game is not clean now (a cutscene, a load, a terminal, a menu, the private room, ...)
    bool terminal_flag = false;         // the start's own terminal branch (flow manager +0x58 bit 1) is set
    // her copy of the order
    bool story_read = false;            // her order list and the order's info were read
    bool listed_here = false, main_here = false, info_here = false;
    int order_here = 0;                 // its Order No. in her list
    bool in_progress_here = false;
    std::uint8_t order_state = 0;       // info +0x2A (4 completed)
    std::uint16_t attempt = 0;          // info +0x2C (the drain's start acts only below 2)
    int order_episode = -1, her_episode = -1;  // -1 unknown / none
    int point_area = -1, her_area = -1;        // -1 no order point / unknown
    int tries = 0;
    double last_try_ms = -1;            // -1 never
};
struct OrderMirrorOut {
    MirrorGo go = MirrorGo::no;
    const char* why = "";
};
// go: start it now (mode 1: log "would start"); wait: not now, asked again (the reason may change); no: not in this world (a
// load of the host's save starts the id's count again).
inline OrderMirrorOut OrderMirrorDecide(const OrderMirrorIn& in) noexcept {
    auto r = [](MirrorGo g, const char* w) { return OrderMirrorOut{g, w}; };
    if (in.mode <= kOrderMirrorOff) return r(MirrorGo::no, "off (story_guest_order_mirror=0)");
    if (!in.guest) return r(MirrorGo::no, "not a guest: the host leads the story");
    if (!in.host_save) return r(MirrorGo::no, "host_save=0: no host-held save");
    if (!in.lock_on) return r(MirrorGo::no, "the guest lock is off: her game starts orders itself");
    if (in.new_game_together) return r(MirrorGo::wait, "her own New Game opening (New Game together) runs");
    if (!in.ord1_fresh) return r(MirrorGo::wait, "no fresh ORD1 from the host");
    if (!in.his_main) return r(MirrorGo::no, "not a main order in progress on the host's side");
    if (in.his_done) return r(MirrorGo::no, "the host has completed it");
    if (in.seen_seqs < kMirrorSeenSeqs && in.now_ms - in.seen_ms < kMirrorSeenMs) return r(MirrorGo::wait, "seen in one ORD1 only");
    if (!in.world_ready) return r(MirrorGo::wait, "her world is not ready");
    if (in.now_ms - in.ready_ms < kMirrorWorldMs) return r(MirrorGo::wait, "her world is ready for less than 5 s");
    if (in.busy && *in.busy) return r(MirrorGo::wait, in.busy);
    if (in.terminal_flag) return r(MirrorGo::wait, "the game's terminal flag is set (the start would wait in the terminal's list)");
    if (!in.story_read) return r(MirrorGo::wait, "her order list is not read");
    if (!in.listed_here) return r(MirrorGo::no, "not in her main / sub list");
    if (!in.main_here) return r(MirrorGo::no, "not a main order in her world");
    if (in.order_here != in.his_order) return r(MirrorGo::no, "another Order No. in her world");
    if (in.in_progress_here) return r(MirrorGo::no, "already in progress here");
    if (!in.info_here) return r(MirrorGo::no, "no mission info in her world");
    if (in.order_state == kOrderCompleted) return r(MirrorGo::no, "completed in her world");
    if (in.attempt >= 2) return r(MirrorGo::no, "its state here is not startable (attempt 2 or more)");
    if (in.order_episode >= 0 && in.her_episode < 0) return r(MirrorGo::wait, "her episode is not read");
    if (in.order_episode >= 0 && in.order_episode > in.her_episode)
        return r(MirrorGo::no, "it needs a later episode than hers (never set here: his follow save brings it)");
    if (in.point_area >= 0 && in.point_area != in.her_area) return r(MirrorGo::wait, "it starts in another area than hers");
    if (in.tries >= kMirrorTries) return r(MirrorGo::no, "3 tries made in this world");
    if (in.last_try_ms >= 0 && in.now_ms - in.last_try_ms < kMirrorRetryMs) return r(MirrorGo::wait, "the last try was less than 10 s ago");
    return r(MirrorGo::go, in.mode == kOrderMirrorLog ? "log only" : "");
}
// Option A (mode 3): her own game's start of a main order the host has in progress (the allow-list the game thread writes from
// his fresh ORD1) passes the lock, unless a terminal made it (its return address is one of the three terminal call sites, or
// her game state says TerminalOperation / TerminalOperationSimple: the terminal's acceptance event fires before the start).
inline constexpr std::uint64_t kTerminalStartReturns[] = {0x142DD2FB5ull, 0x142DD06D6ull, 0x142DE0059ull};
inline bool TerminalStartReturn(std::uint64_t ret_va) noexcept {
    for (std::uint64_t t : kTerminalStartReturns)
        if (ret_va == t) return true;
    return false;
}
inline bool LockPassesHostOrder(int mode, LockKind kind, bool allow_listed, bool terminal_caller, bool terminal_gs) noexcept {
    return mode >= kOrderMirrorPass && kind == LockKind::main && allow_listed && !terminal_caller && !terminal_gs;
}
// cut_diff: the starts the mirror made (or let through) in this world are the host's state, not her graph running ahead: they
// neither extend the wide lock nor ask a resync. Drops those ids from `d.started`; when nothing else of the story moved, clears
// kMoveProgress, and with it the start's own side effects (its state in the state crc, one order fewer available) unless an
// episode, a done crc, Sam's baggage or the crystals moved too. Returns the number of starts discounted.
inline int MirrorDiscount(SceneDiff& d, const SceneSnap& a, const SceneSnap& b, const std::uint64_t* ids, int n) noexcept {
    if (!d.compared || !ids || n <= 0 || d.started_n <= 0) return 0;
    int kept = 0, gone = 0, gone_main = 0;
    for (int i = 0; i < d.started_n; ++i) {
        bool m = false;
        for (int j = 0; j < n && !m; ++j) m = ids[j] != 0 && ids[j] == d.started[i];
        if (!m) {
            d.started[kept++] = d.started[i];
            continue;
        }
        ++gone;
        for (int k = 0; k < b.progress_count; ++k)
            if (b.progress_id[k] == d.started[i] && b.progress_main[k]) ++gone_main;
    }
    if (!gone) return 0;
    for (int i = kept; i < d.started_n; ++i) d.started[i] = 0;
    d.started_n = kept;
    const int dm = b.main_started - a.main_started;
    if (kept == 0 && d.ended_n == 0 && dm >= 0 && dm <= gone_main) {
        d.moved &= ~kMoveProgress;
        if (!(d.moved & (kMoveEpisode | kMoveDone | kMoveHeld | kMoveCrystals))) d.moved &= ~(kMoveState | kMoveAvailable);
    }
    return gone;
}
// A piece of the mirrored order in her world that was not there at the start request (by baggage index; `n0` < 0: not read
// then, nothing counts as new): her world's copy of the host's order cargo, made by the order's start in both worlds.
inline bool MirrorPieceNew(std::uint32_t idx, const std::uint32_t* before, int n0) noexcept {
    if (n0 < 0) return false;
    for (int i = 0; i < n0; ++i)
        if (before && before[i] == idx) return false;
    return true;
}
// D2 review fixes (the copy's delete). The orders whose copy-cargo delete a hidden run proved: Order 3 (the President's body
// bag; runs 20261208-084219 / 084511). For any other main order her world's copy is kept and the +15 s check logs DUPLICATE:
// a cargo-lost rule of an unproven order could fail her copy of the order (Game Over / retry in her sandbox world).
inline constexpr int kMirrorDeleteOrders[] = {3};
inline bool MirrorDeleteProven(int order_no) noexcept {
    for (int o : kMirrorDeleteOrders)
        if (o == order_no) return true;
    return false;
}
// A delete pass runs only while her world is clean and settled, checked right before each pass (not only at the start
// request): a load of the host's save (its serial moves only at the load's END), a terminal or menu over the order's shelf, a
// cutscene, a Game Over. Postponed while blocked; a pass still blocked kMirrorDeleteLastS after the start request is dropped
// (her copy is kept, the +15 s check logs DUPLICATE).
inline constexpr double kMirrorDeleteLastS = 13;
// DSGameState bits: TerminalOperation 0 / 1, PauseMenu 2, BaggageSelect 4, HandcuffDevice 5, Cutscene 6, GameOver 13, Faint 14,
// Annihilation 17, Movie 18, InGameCutscene 19, RelocateBaggage 21, Loading 22, Setup 26, CallingRadio 27, SystemPause 28,
// AreaChanging 29.
inline constexpr std::uint64_t kMirrorDeleteGsBlock = (1ull << 0) | (1ull << 1) | (1ull << 2) | (1ull << 4) | (1ull << 5) | (1ull << 6) |
                                                      (1ull << 13) | (1ull << 14) | (1ull << 17) | (1ull << 18) | (1ull << 19) |
                                                      (1ull << 21) | (1ull << 22) | (1ull << 26) | (1ull << 27) | (1ull << 28) | (1ull << 29);
struct MirrorDeleteIn {
    double t_s = 0;                    // since the start request
    const char* clean = nullptr;       // coop::StoryCleanBlock (nullptr: clean)
    const char* incoming = nullptr;    // coop::HostSaveIncoming (nullptr: none)
    bool world_ready = false;          // coop::WorldReady
    bool same_world = false;           // coop::LocalWorldSerial still the start request's
    bool gs_ok = false;
    std::uint64_t gs = 0;              // current | requested
};
enum class MirrorDelGo : std::uint8_t { go, wait, drop };
struct MirrorDeleteOut {
    MirrorDelGo go = MirrorDelGo::wait;
    const char* why = "";
};
inline MirrorDeleteOut MirrorDeleteDecide(const MirrorDeleteIn& in) noexcept {
    const char* block = nullptr;
    if (!in.same_world) block = "her world was replaced since the start request";
    else if (!in.world_ready) block = "her world is not ready (a load)";
    else if (in.incoming) block = in.incoming;
    else if (in.clean) block = in.clean;
    else if (!in.gs_ok) block = "her game state is unreadable";
    else if (in.gs & ((1ull << 22) | (1ull << 26) | (1ull << 29))) block = "her game loads (Loading / Setup / AreaChanging)";
    else if (in.gs & kMirrorDeleteGsBlock) block = "a terminal, menu, cutscene or Game Over is up in her game";
    if (!block) return {MirrorDelGo::go, "her world is clean"};
    return {in.t_s >= kMirrorDeleteLastS ? MirrorDelGo::drop : MirrorDelGo::wait, block};
}

}  // namespace st::storyrules
