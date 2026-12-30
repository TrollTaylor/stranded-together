// The story catalogue (docs/dev-tools.md "Story jump tools"): the game's cutscenes (SequenceResource GUIDs), the demo
// scenes a world can hold (Scene GUIDs) and the movies of ds/movies/movie_list (MovieResource GUIDs), with their Order No.
// and episode. Generated into story_catalogue.inc by tools/re/gen_story_catalogue.py from tools/testenv/cutscenes.txt,
// demo-scenes.txt, movies.txt, cut-roots.txt and demo-review.txt (names and ids only). Rows are 0-based: story_cut /
// story_movie pick by row. GUIDs are the raw 16 bytes as the game holds them (scene_rules GuidText prints them as the lists'
// text). GitHub issue #2 (round 48 stage 0): the demo rows carry the scan's co-op columns, and the runtime cut roots (the
// SequenceResource a cut begin carries, scene_sync's root walk) have their own table, kRoots.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace st::storycat {

struct CutRow {
    const char* name;  // cs02_s00100 (or cs65_s00100/c100 for a sub-cut)
    std::uint8_t guid[16];
    const char* orders;   // "4" / "4,5" / "" unknown
    const char* episode;  // "2" / "11-12" / ""
};
// The demo rows' co-op columns (tools/re/gen_story_catalogue.py's docstring says how the scan finds each).
enum DemoClass : int { kDemoStory = 0, kDemoDeath = 1, kDemoSpecial = 2, kDemoOther = 3 };  // special: knotspace / nightmare / cs66
enum DemoTrig : int { kTrigNone = 0, kTrigWalkin = 1, kTrigArea = 2, kTrigNode = 3 };
enum DemoSetter : int { kSetUnknown = 0, kSetGraph = 1, kSetScript = 2, kSetNetwork = 3, kSetMixed = 4 };
enum DemoReview : int { kReviewNone = -1, kReviewOk = 0, kReviewBoss = 1, kReviewRoom = 2 };  // demo-review.txt
struct DemoRow {
    const char* name;  // the demo sequence (cs01_s00300)
    int order;
    const char* episode;
    int area;  // the world it lives in (-1 unknown)
    const char* play_name;  // the network's play fact (ldfn_00060_Cs02S00850_play; "" none)
    int play_persistent;    // 1: the play fact is saved (ldfp_): story_cut puts its value back
    int cls;                // DemoClass
    int mission;            // the gl_ld_mission/<id> folder (0 unknown)
    int trig;               // DemoTrig: how it starts (walk-in volume, its Scene's activation, a node / message / script)
    int leadin;             // 1: its walk-in script reads an *ingame_sequence* fact (an in-game lead-in, kind 2, comes first)
    int chain;              // 1: another demo network sets its play fact (it begins where the previous demo left Sam)
    int setter;             // DemoSetter: who may set the play fact (graph: only the mission's own graph references it)
    int review;             // DemoReview: the boss review (unreviewed rows are never followable)
    // Issue #2 r5 stage 0 (tools/re/gen_story_catalogue.py's Stage0, from the Scene conditions in the game data):
    int room_parent;  // 1: the private room's instances Scene (scn_private_room_instances, gated by the per-player
                      //    ldf_scene_active_privateroom) is an ancestor: never mirrored for, forced, pulled or teleported to
    int force_safe;   // 1: the guest may force its Scene active (route R2): story, a mission's, not boss / room / room_parent,
                      //    no result screen or fact pause in its network, no other self-started or walk-in cut in its
                      //    Scene, no ancestor (but allowed_parent) gated by a per-player fact
    int since;        // the cut_rows level its stage 0 data counts from (DemoInRows, DemoSceneAt): 0 always; 4 (kRowsReviewed)
                      //    for a row added (X2), reviewed (ok4 / boss4) or given its Scene GUID (L) in stage 0
    std::uint8_t guid[16];  // the Scene ObjectUUID (all zero: not in the data)
    std::uint8_t net[16];   // the root SequenceNetworkResource ObjectUUID (all zero: the scene has none; runtime: resource +8)
    // The Global BooleanFact the root's wait loop reads (all zero: none): the AutoStart network waits in its Wait_Sequence
    // loop until the mission sets it true (BooleanFact ObjectUUID, fact +8).
    std::uint8_t play[16];
    std::uint8_t already[16];  // the row's AlreadyPlaying fact (all zero: none found)
    std::uint8_t allowed_parent[16];  // an ancestor Scene that may be overridden with it (all zero: none; sq_cs03_s00100_parent)
};
// Issue #2 r5 stage 0 d: the fact mirror's allow-list (tools/testenv/mirror-facts.txt): the Global-context bool / int facts the
// story rows' own and ancestor Scene conditions read, and the row Scenes' force facts. Excluded by the generator: play facts,
// sequence network fact-node facts, per-player (T: room, terminal, beach position), debug, difficulty, and facts a boss row's
// Scene reads. Nothing reads this table yet (stage 1's resolver and stage 4's mirror will).
enum MFactKind : int { kMFactBool = 0, kMFactInt = 1 };
enum MFactClass : int {
    kMFactC = 0,  // a scene condition (activating_scn_*, *_active, *_streaming, *_condition): both ways
    kMFactP = 1,  // order / mission state (progress, start, success, mission_state, after_ending): rising only
    kMFactF = 2,  // an earlier demo's flag or a Scene force fact (AlreadyPlaying, *_end, finished, unload): rising only
    kMFactG = 3,  // an IntegerFact (ldf_story_progression_int): rising only
};
struct MFactRow {
    const char* name;
    int kind;        // MFactKind
    int cls;         // MFactClass
    int rising;      // 1: the guest applies only 0 -> 1 (int: a raise)
    int persistent;  // 1: an ldfp_ (saved) fact
    std::uint8_t guid[16];  // the BooleanFact / IntegerFact ObjectUUID (fact +8)
};
// (fact index, demo row) pairs, grouped by fact: its owner rows (whose AlreadyPlaying / force / finished fact it is) and its
// reader rows (whose own or ancestor Scene condition reads it).
struct MFactRowRef {
    int fact;
    int row;
};
// A runtime cut root: every SequenceResource of every sequence network core (cut-roots.txt), sorted by its GUID bytes.
enum RootClass : int {
    kRootStory = 0,    // a mission-folder network's root paired with a story demo row
    kRootMission = 1,  // a mission-folder network's other root (helpers, rows of other classes)
    kRootDeath = 2,    // cs99 / generic_demo deaths, repatriation, Game Over
    kRootRoom = 3,     // the private room (and its flashbacks)
    kRootCutin = 4,    // the generic terminal / delivery cut-ins (resident terminal, cs55, sq_deliverydemo_*)
    kRootBB = 5,       // BB / radio
    kRootSpecial = 6,  // knotspace / nightmare / ranking
    kRootOther = 7,
};
struct RootRow {
    const char* name;  // the SequenceResource's Name (sqCs00S00200)
    int cls;           // RootClass
    int mission;       // gl_ld_mission/<id> (0: not in a mission folder)
    int row;           // its demo row (-1 none)
    int stop;          // StopFrame
    std::uint8_t guid[16];
};
struct MovieRow {
    const char* name;  // the MovieFile (sq_cs02_s00400)
    std::uint8_t guid[16];
    const char* orders;
    const char* episode;
};

#define ST_CUT(n, o, e, ...) {n, {__VA_ARGS__}, o, e},
inline constexpr CutRow kCuts[] = {
#include "story_catalogue.inc"
};
#undef ST_CUT
#define ST_DEMO(n, o, e, a, pn, pp, c, m, t, l, ch, s, r, rp, fs, si, ...) {n, o, e, a, pn, pp, c, m, t, l, ch, s, r, rp, fs, si, __VA_ARGS__},
inline constexpr DemoRow kDemos[] = {
#include "story_catalogue.inc"
};
#undef ST_DEMO
#define ST_MFACT(n, k, c, r, p, ...) {n, k, c, r, p, {__VA_ARGS__}},
inline constexpr MFactRow kMirrorFacts[] = {
#include "story_catalogue.inc"
};
#undef ST_MFACT
#define ST_MFOWN(f, r) {f, r},
inline constexpr MFactRowRef kMFactOwners[] = {
#include "story_catalogue.inc"
};
#undef ST_MFOWN
#define ST_MFREAD(f, r) {f, r},
inline constexpr MFactRowRef kMFactReaders[] = {
#include "story_catalogue.inc"
};
#undef ST_MFREAD
#define ST_MFCRC(c) c
// The generator's crc of the allow-list (crc32 over each fact's GUID bytes and kind byte, in order): the FACTS message carries
// it, so a partner with another list is ignored. tests/story_rules_tests.cpp checks it against MirrorListCrc().
inline constexpr std::uint32_t kMirrorListCrc =
#include "story_catalogue.inc"
    ;
#undef ST_MFCRC
#define ST_MOVIE(n, o, e, ...) {n, {__VA_ARGS__}, o, e},
inline constexpr MovieRow kMovies[] = {
#include "story_catalogue.inc"
};
#undef ST_MOVIE
#define ST_ROOT(n, c, m, r, s, ...) {n, c, m, r, s, {__VA_ARGS__}},
inline constexpr RootRow kRoots[] = {
#include "story_catalogue.inc"
};
#undef ST_ROOT

inline constexpr int kCutCount = static_cast<int>(sizeof(kCuts) / sizeof(kCuts[0]));
inline constexpr int kDemoCount = static_cast<int>(sizeof(kDemos) / sizeof(kDemos[0]));
inline constexpr int kMovieCount = static_cast<int>(sizeof(kMovies) / sizeof(kMovies[0]));
inline constexpr int kRootCount = static_cast<int>(sizeof(kRoots) / sizeof(kRoots[0]));
inline constexpr int kMFactCount = static_cast<int>(sizeof(kMirrorFacts) / sizeof(kMirrorFacts[0]));
inline constexpr int kMFactOwnerCount = static_cast<int>(sizeof(kMFactOwners) / sizeof(kMFactOwners[0]));
inline constexpr int kMFactReaderCount = static_cast<int>(sizeof(kMFactReaders) / sizeof(kMFactReaders[0]));
// The hand-kept rows before the scan's (round 32 + the research TSVs): v1.0.3's cut follow saw only these (cut_rows=1).
inline constexpr int kLegacyDemoCount = 51;

inline bool GuidZero(const std::uint8_t* g) noexcept {
    for (int i = 0; i < 16; ++i)
        if (g[i]) return false;
    return true;
}
template <class Row, int N>
inline int FindRow(const Row (&rows)[N], const std::uint8_t* guid) noexcept {
    if (!guid || GuidZero(guid)) return -1;
    for (int i = 0; i < N; ++i)
        if (std::memcmp(rows[i].guid, guid, 16) == 0) return i;
    return -1;
}
// The row of a GUID, -1 when it is not in the list.
inline int FindCut(const std::uint8_t* guid) noexcept { return FindRow(kCuts, guid); }
inline int FindDemo(const std::uint8_t* guid) noexcept { return FindRow(kDemos, guid); }
inline int FindMovie(const std::uint8_t* guid) noexcept { return FindRow(kMovies, guid); }
// A demo row the cut follow may plan, follow and answer a CUTASK for: a story row of a mission folder with its Scene GUID
// (the guest's teleport to a scene that is not streamed in needs its origin: FollowCutsceneScene), its play fact, and
// reviewed not a boss fight's nor a private room's (demo-review.txt; an unreviewed row is never followable).
inline bool DemoFollowable(const DemoRow& d) noexcept {
    return d.cls == kDemoStory && d.mission > 0 && !GuidZero(d.guid) && !GuidZero(d.play) && d.review == kReviewOk;
}
// The boss column (demo-review.txt), in place of round 35's name parse (scenerules::BossFightCutMission; the two agree on every
// hand-kept row: tests/story_rules_tests.cpp): a boss fight's cutscene is never followed on the guest, in any boss mode (its
// network would set the mission's facts in her world).
inline bool DemoBoss(const DemoRow& d) noexcept { return d.review == kReviewBoss; }

// A hand-kept story row v1.0.3 bound and followed (a mission's, its play fact, reviewed ok), with or without a Scene GUID: two of
// them have none (cs02_s03610, cs03_s00150), and the follow needs it only to teleport to a scene that is not streamed in
// (FollowCutsceneScene; with none, CutFollowNext holds as v1.0.3 did).
inline bool DemoLegacyStory(int i) noexcept {
    if (i < 0 || i >= kLegacyDemoCount || i >= kDemoCount) return false;
    const DemoRow& d = kDemos[i];
    return d.cls == kDemoStory && d.mission > 0 && !GuidZero(d.play) && d.review == kReviewOk;
}

// GitHub issue #2 stage 2, the cut_rows key: which demo rows the cut follow binds (the host's plan, the guest's follow, the
// play fact watch, the armed hold, the CUTASK answer). 0: none (the cut follow names no cutscene: the pull alone links them);
// 1: the hand-kept rows (v1.0.3); 2: the hand-kept story rows as v1.0.3 followed them, and of the scanned rows the followable
// ones whose play fact only the mission's own graph references (setter graph: the corrected plan's rule); 3 (default): every
// followable row whatever its setter (the follow sets a script- or network-set play fact in the guest's world, a throwaway
// copy of the host's: run 20261207-220921, cs02_s01910, setter script). 2 and 3 also bind the rows reviewed a boss fight's
// (bound so that the boss refusal names them; never followed). 4 (issue #2 r5 stage 0 i, kRowsReviewed): 3 plus the rows whose
// data stage 0 added (DemoRow::since 4): the reviewed class I rows (ok4 / boss4), the X2 rows (no play fact: CUTPLAN's idle
// start) and the Scene GUIDs found for the L rows. Below 4 those rows and GUIDs do not exist: 3 keeps the earlier set.
enum CutRows : int { kRowsNone = 0, kRowsLegacy = 1, kRowsFollowable = 2, kRowsAll = 3, kRowsReviewed = 4 };
inline constexpr int kRowsDefault = kRowsAll;
inline constexpr int kRowsMax = kRowsReviewed;
// A row's stage 0 data counts at this cut_rows level (DemoRow::since).
inline bool DemoSinceOk(const DemoRow& d, int rows) noexcept { return rows >= d.since; }
// The row's Scene GUID at this cut_rows level: zero below its `since` (a hand-kept row bound without one, cs02_s03610 /
// cs03_s00150, keeps v1.0.3's "no Scene to teleport to" at cut_rows 1-3).
inline const std::uint8_t* DemoSceneAt(const DemoRow& d, int rows) noexcept {
    static constexpr std::uint8_t kZero[16] = {};
    return DemoSinceOk(d, rows) ? d.guid : kZero;
}
// A stage 0 X2 row: a story network with no play fact that starts itself once its Scene is active (CUTPLAN's idle start).
inline bool DemoSelfStart(const DemoRow& d) noexcept { return GuidZero(d.play) && !GuidZero(d.net) && d.trig == kTrigArea; }
inline bool DemoInRows(int i, int rows) noexcept {
    if (i < 0 || i >= kDemoCount || rows <= kRowsNone) return false;
    if (rows == kRowsLegacy) return i < kLegacyDemoCount;
    const DemoRow& d = kDemos[i];
    if (i < kLegacyDemoCount) return DemoBoss(d) || DemoLegacyStory(i);
    if (!DemoSinceOk(d, rows)) return false;
    if (DemoBoss(d)) return true;
    if (DemoSelfStart(d))  // X2: followable but for the play fact it has none of
        return d.cls == kDemoStory && d.mission > 0 && !GuidZero(d.guid) && d.review == kReviewOk;
    return DemoFollowable(d) && (rows >= kRowsAll || d.setter == kSetGraph);
}
// May the guest's bool set detour hold her mission's set of this row's play fact (the armed table)? A bound row with a play fact,
// not a boss fight's. A scanned row only when its mission graph is the only other referencer of the play fact: the hold is
// proven only there (cs00_s00200, run 20261207-153649), and holding a set its own network or a scene script makes could stall
// that network for cut_relay_wait_s. The hand-kept rows keep v1.0.3's arming. Issue #2 r5 stage 7: the reviewed script-set rows
// (DemoScriptArm) with `script` (cut_arm_script=1), held for cut_relay_script_s only.
// Issue #2 r5 stage 7 (cut_arm_script): the class D rows of the r5 inventory whose play fact a scene script sets: a node trigger
// (no walk-in volume, no chain), no Scene condition of their own, reviewed ok, not a mission beat. Her own set of one of them was
// never held (she played it alone); with cut_arm_script=1 it is held too, for the short cut_relay_script_s only (a script that set
// the fact may wait on the network it starts): her CUTASK pulls the host to her, and his own set of it (the same mission state:
// the fact mirror) sends his plan. Kept by name (tests/story_rules_tests.cpp checks each row's columns), so a data change that adds
// a script row needs its own review. cs50 NXT beats 189-194 are decision D4's (DemoBeatArm, cut_arm_beats), not these.
inline constexpr const char* kScriptArmRows[] = {"cs02_s01910", "cs06_s00200", "cs06_s00500", "cs10_s00360"};
inline bool DemoBeat(const DemoRow& d) noexcept;
inline bool DemoScriptArm(int i) noexcept {
    if (i < kLegacyDemoCount || i >= kDemoCount) return false;
    const DemoRow& d = kDemos[i];
    if ((d.setter != kSetScript && d.setter != kSetNetwork) || d.trig != kTrigNode || d.chain || d.review != kReviewOk || d.room_parent ||
        GuidZero(d.play) || DemoBeat(d))
        return false;
    for (const char* n : kScriptArmRows)
        if (std::strcmp(d.name, n) == 0) return true;
    return false;
}
// Issue #2 extra D4 (cut_arm_beats, default 0, with cut_pull_beats and cut_arm_script): the cs50 NXT mission beats of missions 1010 / 1020 / 1030 (rows
// 189-194: three walk-ins whose play fact the walk-in script and the mission graph set (setter mixed), and the three script-set
// cs50_s56100 copies that follow them, trigger node). Her own set of one of them is held like a script-set row's, for the short
// cut_relay_script_s only: her CUTASK pulls the host to her (his own set there, the same mission state, sends his plan), else
// she plays it alone. Kept by name (tests/story_rules_tests.cpp checks each row's columns): a mission beat, reviewed ok, not a
// boss / private room / chained row, a play fact of its own.
inline constexpr const char* kBeatArmRows[] = {"cs50_s56000",
                                               "cs50_s56100",
                                               "cs50_s56010",
                                               "cs50_s56100~ldfn_01020_demo_playing_Cs50s56100_nxt",
                                               "cs50_s56020",
                                               "cs50_s56100~ldfn_01030_demo_playing_Cs50s56100_nxt"};
inline bool DemoBeatArm(int i) noexcept {
    if (i < kLegacyDemoCount || i >= kDemoCount) return false;
    const DemoRow& d = kDemos[i];
    if (!DemoBeat(d) || DemoBoss(d) || d.chain || d.review != kReviewOk || d.room_parent || GuidZero(d.play) ||
        (d.trig != kTrigWalkin && d.trig != kTrigNode))
        return false;
    for (const char* n : kBeatArmRows)
        if (std::strcmp(d.name, n) == 0) return true;
    return false;
}
// A held set of this row waits the short script hold (cut_relay_script_s): a script-set row (stage 7) or an armed beat (D4).
inline bool DemoShortHold(int i) noexcept { return DemoScriptArm(i) || DemoBeatArm(i); }
// GitHub issue #2 extra D1 (docs/coop-session.md "Private room together (D1), removed"; its code went with issue #27, these rows
// stay catalogue data): the private room's story rows,
// the ones worth playing together (scratchpad r7 d1-room.txt section 5). Two kinds: every room_parent row reviewed ok (a story
// row of a mission under scn_private_room_instances: 6, 14, 15, 17, 18, 25, 26, 28, 101, 119, 126, 187; the cut follow binds
// them already) and the class G story rows reviewed 'room' (demo-review.txt), kept by name here: the Ep2 wake-up 53, 58, 70,
// 71, 127, 134, and the bed / rest rows 80, 81, 91, 92, 100, 114, 116. Not these: the one-time room-feature intros (54-57: the
// weapon shelf, the mannequin) and every room root with no demo row (the lift, bed, shower, figure and BB routines, the menus,
// the dream demos): those stay each player's own. tests/story_rules_tests.cpp checks each named row's columns.
inline constexpr const char* kRoomStoryRows[] = {"cs02_s00100~ldfn_00030_play_sqCs02S00100_after",
                                                 "cs02_s01300",
                                                 "cs03_s01150",
                                                 "cs03_s01200",
                                                 "cs04_s00900",
                                                 "cs04_s00950",
                                                 "cs05_s00100",
                                                 "cs05_s00150",
                                                 "cs05_s01450",
                                                 "cs07_s00200",
                                                 "cs07_s00350",
                                                 "cs08_s00120",
                                                 "cs08_s01050"};
inline bool DemoRoomStory(int i) noexcept {  // a named class G row (story, a mission's, its play fact, reviewed 'room')
    if (i < 0 || i >= kDemoCount) return false;
    const DemoRow& d = kDemos[i];
    if (d.cls != kDemoStory || d.mission <= 0 || GuidZero(d.play) || d.review != kReviewRoom) return false;
    for (const char* n : kRoomStoryRows)
        if (std::strcmp(d.name, n) == 0) return true;
    return false;
}
// D1's rows: a story room row played in each player's own room at the same time.
inline bool DemoRoomSync(int i) noexcept {
    if (i < 0 || i >= kDemoCount) return false;
    const DemoRow& d = kDemos[i];
    if (d.room_parent && d.cls == kDemoStory && d.mission > 0 && !GuidZero(d.play) && d.review == kReviewOk) return true;
    return DemoRoomStory(i);
}
// `script` (cut_arm_script=1): the DemoScriptArm rows too, when bound; with `beats` as well (cutfollow::ArmBeats: cut_arm_beats=1
// and cut_pull_beats=1, issue #2 extra D4) the DemoBeatArm rows.
inline bool DemoArmable(int i, int rows, bool script = false, bool beats = false) noexcept {
    if (!DemoInRows(i, rows)) return false;
    const DemoRow& d = kDemos[i];
    if (GuidZero(d.play) || DemoBoss(d)) return false;
    if (i < kLegacyDemoCount || d.setter == kSetGraph) return true;
    return script && (DemoScriptArm(i) || (beats && DemoBeatArm(i)));
}
// v1.5.3 (cut_room_own): a row of the private room (its Scene under the room's instances, or reviewed 'room'): each player's own.
// Her own set of one is never held for the host: he is never pulled there, his copy is not a cutscene to the presence (no
// CUTPLAN comes), and the room's script waits on the demo, so the hold left her in a dead room for cut_relay_wait_s.
inline bool DemoRoomOwn(int i) noexcept { return i >= 0 && i < kDemoCount && (kDemos[i].room_parent || kDemos[i].review == kReviewRoom); }
// Round 33 S3 (the cut follow's binding): the bound row (DemoInRows) whose root SequenceNetwork is `net`, -1 none. `play`
// non-zero (a play fact start): only a row whose play fact it is; else the first bound row of that network.
inline int FindDemoNet(const std::uint8_t* net, const std::uint8_t* play, int rows) noexcept {
    if (!net || GuidZero(net)) return -1;
    const bool fact = play && !GuidZero(play);
    for (int i = 0; i < kDemoCount; ++i)
        if (std::memcmp(kDemos[i].net, net, 16) == 0 && (!fact || std::memcmp(kDemos[i].play, play, 16) == 0) && DemoInRows(i, rows)) return i;
    return -1;
}
// The play fact watch's rows of one network instance (storyjump::WatchPlayFacts): every bound row of `net` with a play fact,
// one per play fact (cs03_s00100 and its _parent row share theirs: the first), in row order. Several rows share a network
// (37abf773: cs00_s00200 and cs00_s00220; --check lists them all), and each row's play fact starts its own demo. Returns how
// many (at most cap are written).
inline int DemoRowsOfNet(const std::uint8_t* net, int rows, int* out, int cap) noexcept {
    if (!net || GuidZero(net)) return 0;
    int n = 0;
    for (int i = 0; i < kDemoCount; ++i) {
        if (std::memcmp(kDemos[i].net, net, 16) != 0 || GuidZero(kDemos[i].play) || !DemoInRows(i, rows)) continue;
        bool dup = false;
        for (int j = 0; j < i && !dup; ++j)
            dup = std::memcmp(kDemos[j].net, net, 16) == 0 && std::memcmp(kDemos[j].play, kDemos[i].play, 16) == 0 && DemoInRows(j, rows);
        if (dup) continue;
        if (out && n < cap) out[n] = i;
        ++n;
    }
    return n;
}
// A cutscene's name from its root SequenceResource GUID (scene_sync's probe and CUT lines), nullptr when unknown.
inline const char* CutName(const std::uint8_t* guid) noexcept {
    const int i = FindCut(guid);
    return i >= 0 ? kCuts[i].name : nullptr;
}
inline const CutRow* Cut(int row) noexcept { return row >= 0 && row < kCutCount ? &kCuts[row] : nullptr; }
inline const DemoRow* Demo(int row) noexcept { return row >= 0 && row < kDemoCount ? &kDemos[row] : nullptr; }
inline const MovieRow* Movie(int row) noexcept { return row >= 0 && row < kMovieCount ? &kMovies[row] : nullptr; }
inline const RootRow* Root(int i) noexcept { return i >= 0 && i < kRootCount ? &kRoots[i] : nullptr; }

// ---------------------------------------------------------------- GitHub issue #2: the runtime cut roots
// The root table's index of a runtime root GUID (a CUT's guid, scene_sync's root walk), -1 when it is not in the table (or
// zero). kRoots is sorted by its 16 bytes (memcmp order; tests/scene_rules_tests.cpp checks it), so this bisects.
inline int FindRoot(const std::uint8_t* guid) noexcept {
    if (!guid || GuidZero(guid)) return -1;
    int lo = 0, hi = kRootCount - 1;
    while (lo <= hi) {
        const int mid = lo + (hi - lo) / 2;
        const int c = std::memcmp(kRoots[mid].guid, guid, 16);
        if (c == 0) return mid;
        if (c < 0) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}
inline const char* RootClassName(int cls) noexcept {
    static constexpr const char* k[] = {"story", "mission", "death", "private room", "cut-in", "BB / radio", "knotspace / nightmare", "other"};
    return cls >= 0 && cls < static_cast<int>(sizeof(k) / sizeof(k[0])) ? k[cls] : "?";
}
// Which root classes may ever be shared between the two games (pulled or followed). Per player (the main session's decisions,
// round 48): deaths / Game Over / the Seam / Knot Space, the private room, BB / radio. The generic terminal / delivery cut-ins
// (kRootCutin) are this one switch, so it can be flipped later.
inline constexpr bool kCutinsShared = false;
inline constexpr bool RootClassShared(int cls) noexcept {
    return cls == kRootStory || (cls == kRootCutin && kCutinsShared);
}
// A runtime root's class as the pull and the logs use it: the table's, except that a story root whose demo row is reviewed
// the private room's (demo-review.txt 'room') is a private room root (the generator classes roots before the review).
inline int RootClassOf(const RootRow& r) noexcept {
    if (r.cls == kRootStory && r.row >= 0 && r.row < kDemoCount && kDemos[r.row].review == kReviewRoom) return kRootRoom;
    return r.cls;
}
// The kind 2 pull (the partner's in-game sequence: a story trigger's lead-in) is made at once, before its root is known (a
// lead-in's root is often zero until the demo). When a root of that cut does come and it is one of a per-player class (a
// death's, the private room's, a generic cut-in's while those are not shared, BB / radio, Knot Space), the pull is not for it.
// A story or mission root, one of no class, or none keeps the pull (the lead-ins).
inline bool RootVetoesKind2(bool found, int cls) noexcept {
    if (!found) return false;
    return cls == kRootDeath || cls == kRootRoom || cls == kRootBB || cls == kRootSpecial || (cls == kRootCutin && !kCutinsShared);
}
// A runtime root in one phrase for the logs ("sqCs00S00200 (story, mission 10, row 1 cs00_s00200)"); "not in the root
// table" when FindRoot misses, so a new root shows up in the runs as a fact to add to tools/testenv/cut-roots.txt.
inline void RootText(const std::uint8_t* guid, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    const RootRow* r = Root(FindRoot(guid));
    if (!r) {
        std::snprintf(out, cap, "not in the root table");
        return;
    }
    const DemoRow* d = Demo(r->row);
    char where[48] = "";
    if (r->mission > 0) std::snprintf(where, sizeof(where), ", mission %d", r->mission);
    const int cls = RootClassOf(*r);
    if (d) std::snprintf(out, cap, "%s (%s%s, row %d %s)", r->name, RootClassName(cls), where, r->row, d->name);
    else std::snprintf(out, cap, "%s (%s%s)", r->name, RootClassName(cls), where);
}
// A demo a positional pull can start (stage 3): its own walk-in volume or its Scene's activation, never a chained demo (that
// begins where the previous demo left Sam).
inline bool DemoPositional(const DemoRow& d) noexcept { return (d.trig == kTrigWalkin || d.trig == kTrigArea) && !d.chain; }
// A mission beat (the main session's decision, round 48): a cs5x-cs7x demo (the name's two digits 50..79) in a mission folder
// with its own play fact. It is story (the host's plan follows it, host first). Round 48 never pulled it (its walk-in or area
// trigger is a mission step's); issue #2 extra D4 (cut_pull_beats=1) pulls it both ways like a main story cut (CutPullGate).
inline bool DemoBeat(const DemoRow& d) noexcept {  // (declared above: DemoScriptArm)
    const char* n = d.name;
    if (!n || n[0] != 'c' || n[1] != 's' || n[2] < '5' || n[2] > '7' || n[3] < '0' || n[3] > '9') return false;
    return d.mission > 0 && !GuidZero(d.play);
}
// What the kind 1 pull's gate needs to know of a runtime root (scenerules::CutPullIn's root_* fields): its row in the root table,
// its class (and whether that class is shared), its mission, and of its demo row: positional, the review, and whether the
// row is bound here and followable (the host's plan leads it: the guest's pull defers to the plan).
struct RootPullFacts {
    bool found = false;
    int cls = -1, mission = 0, row = -1;
    bool shared = false, story = false, positional = false, boss = false, reviewed = false, followable = false;
    bool beat = false;  // DemoBeat: pulled only with cut_pull_beats=1 (issue #2 extra D4)
};
inline RootPullFacts RootPull(const std::uint8_t* guid, int rows) noexcept {
    RootPullFacts f;
    const RootRow* r = Root(FindRoot(guid));
    if (!r) return f;
    f.found = true;
    f.cls = RootClassOf(*r);
    f.mission = r->mission;
    f.row = r->row;
    f.shared = RootClassShared(f.cls);
    f.story = f.cls == kRootStory;
    if (const DemoRow* d = Demo(r->row)) {
        f.positional = DemoPositional(*d);
        f.boss = DemoBoss(*d) && DemoSinceOk(*d, rows);
        f.reviewed = d->review == kReviewOk && DemoSinceOk(*d, rows);
        f.followable = DemoInRows(r->row, rows) && (DemoFollowable(*d) || DemoSelfStart(*d));
        f.beat = DemoBeat(*d);
    }
    return f;
}
// ---------------------------------------------------------------- GitHub issue #27: a cutscene's length, the room passages
// A root sequence's StopFrame counts 60 frames a second (the flashback movies' sequences, run 20261208-102148; cs00_s00200's
// root 16576 = 4.6 min). A demo row's length: its longest root in the table (a row plays its roots one after another; the
// longest is a floor). Under kLenMinS (a 1-frame node sequence, a movie's stub): not known.
inline constexpr double kStopFramesPerS = 60.0;
inline constexpr double kLenMinS = 1.0;
inline double DemoRowSeconds(int row) noexcept {
    if (row < 0) return -1;
    int best = 0;
    for (int i = 0; i < kRootCount; ++i)
        if (kRoots[i].row == row && kRoots[i].stop > best) best = kRoots[i].stop;
    const double s = best / kStopFramesPerS;
    return s >= kLenMinS ? s : -1;
}
// A runtime root's cutscene length: its demo row's (DemoRowSeconds), else its own StopFrame; -1 not known (not in the table,
// or too short to be the cutscene itself).
inline double RootSeconds(const std::uint8_t* guid) noexcept {
    const RootRow* r = Root(FindRoot(guid));
    if (!r) return -1;
    if (r->row >= 0) {
        const double s = DemoRowSeconds(r->row);
        if (s >= 0) return s;
    }
    const double s = r->stop / kStopFramesPerS;
    return s >= kLenMinS ? s : -1;
}
// A private-room passage: a root of the private room's class, or the lift's cut-ins (sqCs50S00910..00914: the ride down into
// the room and up out of it; class cut-in, 00914 the first visit's story row 39). While either game plays one, nobody is moved.
inline bool RootRoomPassage(const std::uint8_t* guid) noexcept {
    const RootRow* r = Root(FindRoot(guid));
    if (!r) return false;
    if (RootClassOf(*r) == kRootRoom) return true;
    return r->name && std::strncmp(r->name, "sqCs50S0091", 11) == 0 && r->name[11] >= '0' && r->name[11] <= '4' && r->name[12] == 0;
}
// ---------------------------------------------------------------- issue #2 r5 stage 0 d: the mirror allow-list
// The list crc as the generator computes it (zlib crc32, reflected 0xEDB88320, over each fact's 16 GUID bytes then its kind byte).
inline constexpr std::uint32_t Crc32Byte(std::uint32_t c, std::uint8_t b) noexcept {
    c ^= b;
    for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    return c;
}
inline constexpr std::uint32_t MirrorListCrc() noexcept {
    std::uint32_t c = 0xFFFFFFFFu;
    for (int i = 0; i < kMFactCount; ++i) {
        for (int k = 0; k < 16; ++k) c = Crc32Byte(c, kMirrorFacts[i].guid[k]);
        c = Crc32Byte(c, static_cast<std::uint8_t>(kMirrorFacts[i].kind));
    }
    return ~c;
}
// The allow-list index of a fact GUID, -1 when it is not mirrored.
inline int FindMFact(const std::uint8_t* guid) noexcept { return FindRow(kMirrorFacts, guid); }
inline const MFactRow* MFact(int i) noexcept { return i >= 0 && i < kMFactCount ? &kMirrorFacts[i] : nullptr; }
// Whether demo row `row` owns / reads mirrored fact `fact`, and how many rows do (the tables are grouped by fact).
template <int N>
inline bool MFactHas(const MFactRowRef (&t)[N], int fact, int row) noexcept {
    for (int i = 0; i < N; ++i)
        if (t[i].fact == fact && t[i].row == row) return true;
    return false;
}
inline bool MFactOwnedBy(int fact, int row) noexcept { return MFactHas(kMFactOwners, fact, row); }
inline bool MFactReadBy(int fact, int row) noexcept { return MFactHas(kMFactReaders, fact, row); }
inline const char* MFactClassName(int cls) noexcept {
    static constexpr const char* k[] = {"C scene condition", "P order state", "F demo flag", "G int"};
    return cls >= 0 && cls < 4 ? k[cls] : "?";
}

// The row of a name (the page's filter, scenarios by name), -1 when unknown.
template <class Row, int N>
inline int FindName(const Row (&rows)[N], const char* name) noexcept {
    if (!name) return -1;
    for (int i = 0; i < N; ++i)
        if (std::strcmp(rows[i].name, name) == 0) return i;
    return -1;
}

}  // namespace st::storycat
