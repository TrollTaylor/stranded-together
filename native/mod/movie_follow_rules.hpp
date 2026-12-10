// GitHub issue #2 extra D3 (docs/coop-session.md "Flashback movies together (D3)"; cut_movie_follow): the host's private-room
// flashback movie played in the guest's own private room at the same time. The pure part: no game memory, no Windows;
// unit-tested in tests/movie_follow_rules_tests.cpp. The game side is movie_follow.cpp.
//
// 18 of the 20 "standalone" X3 movies (plus the 7 DC movies cs80_s00100_c001..c007) are the private room's flashbacks. One
// resident sequence network, sqn_common_flashback (f9c98f94), plays them: its wait loop reads the Global fact
// ldfn_common_play_flashback, then ldfp_common_is_memory_of_cliff, then a Branch whose conditions each name ONE entry of the
// EnumFact ldfp_common_play_flashback_enum; that entry's sequence holds a KJPGameMovieEvent (the movie, the game's own gs Movie
// state 0x40000) and a SkipSequenceEvent. The room's EXIT sets those facts (a vanilla flashback plays as Sam leaves the room, and
// the room's own exit tail lifts him out after it: flashback.md; not a rest flow). The follow never calls a movie, movie-player
// or menu function (the story_movie hang, run 20261128-121454, was the script export PlayMovie's UI movie menu page): the
// host's game is only read (his GameMovie +0x10 MovieResource while his game state has PrivateRoom and Movie), and the guest's
// game, in her OWN private room, gets the same three facts set in HER world (a throwaway copy of his save); her own network
// then plays the same sequence and movie, with its own skip prompt, pause and after-flashback facts.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "scene_rules.hpp"

namespace st::moviefollow {

// ---------------------------------------------------------------- GUIDs
struct Guid {
    std::uint8_t b[16];
};
constexpr int HexVal(char c) noexcept {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}
// Decima's GGUUID text (scenerules::GuidText's order: the first three groups little-endian) to the 16 bytes the game holds.
// A malformed text gives all zero.
constexpr Guid ParseGuid(const char* s) noexcept {
    Guid g{};
    // the text's hex digit pairs, in text order, and the byte each one lands in
    constexpr int kAt[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    int pair = 0, i = 0;
    while (s[i] && pair < 16) {
        if (s[i] == '-') {
            ++i;
            continue;
        }
        const int hi = HexVal(s[i]), lo = s[i + 1] ? HexVal(s[i + 1]) : -1;
        if (hi < 0 || lo < 0) return Guid{};
        g.b[kAt[pair++]] = static_cast<std::uint8_t>(hi * 16 + lo);
        i += 2;
    }
    if (pair != 16 || s[i]) return Guid{};
    return g;
}
inline bool Same(const std::uint8_t* a, const Guid& b) noexcept { return a && std::memcmp(a, b.b, 16) == 0; }
inline bool Zero(const Guid& g) noexcept {
    for (std::uint8_t x : g.b)
        if (x) return false;
    return true;
}

// ---------------------------------------------------------------- the game data (decoded cores; scratchpad r7 d3-movie.txt 2.1-2.2)
// ds/resident/area_common/area_common_ld/privateroom/sqn_common_flashback.core: the SequenceNetworkResource
inline constexpr Guid kNetGuid = ParseGuid("f9c98f94-da5e-3341-bf83-efae56a6ffb3");
// ds/resident/area_common/area_common_ld/privateroom/ldf_privateroom.core (all Global facts)
inline constexpr const char* kFactCore = "ds/resident/area_common/area_common_ld/privateroom/ldf_privateroom";
inline constexpr Guid kPlayFactGuid = ParseGuid("53ee1807-2d41-8b43-948c-ddde4068b000");   // ldfn_common_play_flashback (bool)
inline constexpr Guid kCliffFactGuid = ParseGuid("4311f476-9c8a-bf4f-a005-b77da3f76166");  // ldfp_common_is_memory_of_cliff (bool)
inline constexpr Guid kEnumFactGuid = ParseGuid("06f50e4a-798b-d546-83ff-d38a909ed3a8");   // ldfp_common_play_flashback_enum
inline constexpr Guid kEnumDefGuid = ParseGuid("839c02be-6255-5a47-be86-e5ab0dd03ac1");    // its EnumFactDefinition (29 entries)
inline constexpr Guid kSpecifiedGuid = ParseGuid("da76341e-9848-ca4d-afd9-8ef1c1e29771");  // ldfn_is_enabled_specified_flashback (bool)

// The private room's EXIT (scratchpad r8 flashback.md section 1): a vanilla flashback plays only as Sam LEAVES his room. The
// exit network sqn_common_change_clothes (started by the Global bool ldf_common_play_exit_privateroom, its BooleanFact node)
// changes the suit, then, when ldfn_is_enabled_specified_flashback (or the birthday one) is set, calls the room graph's
// ExitRoom_Flashback_start (the flashback network plays the enum's movie); after the movie the room's exit scene script calls
// ExitRoom_Flashback_end: Sam in his suit, placed at the lift (bound to a sequence), ldf_common_term_exitprivateroom set, and the
// terminal network sqn_common_term_ctr_exitprivateroom plays the lift cut-in sqCs50S00911 (an area change). So the guest who
// follows the host's flashback rides the lift out with him by her own room's exit, as his does (runs 20261208-104318: the
// two lift cut-ins 0.6 s apart).
inline constexpr Guid kCcNetGuid = ParseGuid("2f8b4929-b1f2-a541-b2ba-75d512b357fb");     // sqn_common_change_clothes
inline constexpr Guid kPlayExitGuid = ParseGuid("92f58456-3a24-ca4d-9edf-530c51a46e09");  // ldf_common_play_exit_privateroom (bool)
inline constexpr Guid kTermNetGuid = ParseGuid("cf7bcbc0-7ef2-494e-850b-38c5a187dab7");   // sqn_common_term_ctr_exitprivateroom
inline constexpr Guid kTermExitGuid = ParseGuid("43628587-8c3e-634f-af69-50329ca5fc0b");  // ldf_common_term_exitprivateroom (bool)

// The 25 flashback entries that have a movie sequence in the network (r7 d3 entries.txt: the enum entry GUID, the movie's
// MovieResource GUID, the movie event's StopFrame, the X3 episode). req_sq_cs10_s00300 / _s00400, req_flashback_random and
// req_flashback_null have no movie sequence and are never followed.
struct Flashback {
    const char* name;  // the enum entry (req_sq_cs01_s00750)
    Guid entry;
    Guid movie;
    int frames;           // the movie event's frames (60 a second: run 20261208-102148, 480 frames played 8.1 s)
    const char* episode;  // "1" / "11-12" / "" (the DC movies)
};
// clang-format off
inline constexpr Flashback kFlashbacks[] = {
    {"req_sq_cs00_s00600", ParseGuid("ad182def-645a-9044-832e-8a08f3de51a2"), ParseGuid("16668af9-aee2-e64d-bb5f-f4f6e5901e74"), 5232, "0"},
    {"req_sq_cs01_s00750", ParseGuid("fc75cc31-7893-9241-99f7-0155cfdc175b"), ParseGuid("ad8f4a88-63fb-8843-9c0f-923ca3b79bd2"), 480, "1"},
    {"req_sq_cs02_s01500", ParseGuid("954304dd-cc4f-af43-ba59-2936942f905f"), ParseGuid("0157b54f-abed-9b47-a219-58654b4c6dc2"), 1560, "2"},
    {"req_sq_cs01_s00900", ParseGuid("66d038b0-aa3f-1547-ac0e-d4f8cc3679b5"), ParseGuid("b2e4ec25-51ee-244c-b812-22e5a56b41ae"), 2034, "1"},
    {"req_sq_cs02_s00700", ParseGuid("4ae93bbc-632a-944a-88a2-a25921055a5b"), ParseGuid("7562c99e-f875-d64e-9503-8daf8b734179"), 2730, "2"},
    {"req_sq_cs03_s00400", ParseGuid("ff3b6c23-83e9-a94f-b070-af95e5cbdbff"), ParseGuid("bddd3a49-ba77-2147-9695-967ee34dd9a8"), 1170, "3"},
    {"req_sq_cs08_s01080", ParseGuid("577196bd-9a23-0d4c-8b65-11234e11160a"), ParseGuid("c142341a-ec83-5c45-8615-a93c61f3064e"), 3186, "11-12"},
    {"req_sq_cs07_s00400", ParseGuid("0790cf63-0f8d-6a4c-a1f2-27bf0700bf34"), ParseGuid("629085a2-9b9a-d24b-ae23-4c02327ad3bd"), 2410, "9"},
    {"req_sq_cs08_s00200", ParseGuid("fcc75c5b-49fe-2d42-b22e-caf5fb6e4937"), ParseGuid("ade3a154-57b6-0a4f-b8ee-d2c941454c9d"), 1188, "11-12"},
    {"req_sq_cs04_s01100", ParseGuid("a479f94a-2d56-f44b-a6c2-5334d9c8464f"), ParseGuid("376d3803-4680-7748-b917-9ac943cc2eb6"), 1978, "4"},
    {"req_sq_cs05_s01500", ParseGuid("e4800554-e57d-f748-9efa-43bfcf10b212"), ParseGuid("55e2e65f-de64-4346-8434-61a591bd9a5a"), 2160, "7"},
    {"req_sq_cs08_s01020", ParseGuid("2ebeb8d7-3c6a-ee4d-b265-6b6ebbd015df"), ParseGuid("0644adb6-621e-1d4f-9ced-d88810ac2f40"), 2646, "11-12"},
    {"req_sq_cs03_s01000", ParseGuid("88135ee3-f847-b34b-9cc2-8f5c7ff69176"), ParseGuid("2312ef4c-4a61-624c-bebc-a313b6376011"), 1124, "3"},
    {"req_sq_cs04_s00700", ParseGuid("6613299d-478d-c442-92c1-bf66eeb294a9"), ParseGuid("7dffb59e-644e-f04a-a106-0d5b285f6e1f"), 1700, "4"},
    {"req_sq_cs08_s00350", ParseGuid("82b357ac-a00b-9741-8afd-419acbfd3945"), ParseGuid("0d614e87-3963-b943-9b82-001cbd5f7e00"), 6720, "11-12"},
    {"req_sq_cs05_s00050", ParseGuid("56e96baa-409a-9941-90fb-ed1249d8ea71"), ParseGuid("6143e4f9-cda9-f644-b94e-fa48e854ea93"), 1210, "7"},
    {"req_sq_cs05_s01400", ParseGuid("ca1264aa-fcd3-5445-9bed-ee522b527872"), ParseGuid("8cbe9924-c94b-874b-b109-58cd4b3f224a"), 2454, "7"},
    {"req_sq_cs07_s00300", ParseGuid("fd597196-12b1-a042-be0f-79122ae61138"), ParseGuid("a3257d86-1396-9547-994e-1b11c8e03138"), 1970, "9"},
    {"req_sq_cs80_s00100_c001", ParseGuid("e82e1a80-8338-4e4c-81f2-61959fe6f50a"), ParseGuid("7070377c-a37c-3449-8b9c-516e67dba088"), 3568, ""},
    {"req_sq_cs80_s00100_c002", ParseGuid("086255b9-c0b8-4f43-b2d1-d35703c400fb"), ParseGuid("3355e730-138a-944e-a764-098c189977c5"), 3630, ""},
    {"req_sq_cs80_s00100_c003", ParseGuid("3b56484a-522d-bc44-85a8-30259b5e2c3c"), ParseGuid("8fa614d5-33c6-a944-b0f1-f4c822f661cb"), 3106, ""},
    {"req_sq_cs80_s00100_c004", ParseGuid("36ac69f2-78e1-e042-8c58-c7443699c8aa"), ParseGuid("45f3b6af-9e98-a44d-ad05-7b142c552522"), 3156, ""},
    {"req_sq_cs80_s00100_c005", ParseGuid("906ea6dd-b14a-9147-b74f-30f788b17b70"), ParseGuid("da899597-6cf5-0b4f-871b-0b76e0f4fb9f"), 6412, ""},
    {"req_sq_cs80_s00100_c006", ParseGuid("ca66130f-9c52-7848-ac2a-4ac8fb5e3f41"), ParseGuid("be3f0b64-7539-704e-bce6-84ab56737832"), 3928, ""},
    {"req_sq_cs80_s00100_c007", ParseGuid("c28182ca-a5fd-4440-b36f-08d705205541"), ParseGuid("2c76f6d3-f1f7-d946-920a-eedf49291e8d"), 6480, ""},
};
// clang-format on
inline constexpr int kFlashbackCount = static_cast<int>(sizeof(kFlashbacks) / sizeof(kFlashbacks[0]));
static_assert(kFlashbackCount == 25, "the 25 movie entries of sqn_common_flashback");

inline const Flashback* FlashbackAt(int i) noexcept { return i >= 0 && i < kFlashbackCount ? &kFlashbacks[i] : nullptr; }
inline int FindByMovie(const std::uint8_t* guid) noexcept {
    for (int i = 0; guid && i < kFlashbackCount; ++i)
        if (Same(guid, kFlashbacks[i].movie)) return i;
    return -1;
}
inline int FindByEntry(const std::uint8_t* guid) noexcept {
    for (int i = 0; guid && i < kFlashbackCount; ++i)
        if (Same(guid, kFlashbacks[i].entry)) return i;
    return -1;
}
inline int FindByName(const char* name) noexcept {
    for (int i = 0; name && i < kFlashbackCount; ++i)
        if (std::strcmp(name, kFlashbacks[i].name) == 0) return i;
    return -1;
}
// The movie's length at 60 frames a second (the sequence's frames).
inline double MovieMs(int index) noexcept {
    const Flashback* f = FlashbackAt(index);
    return f ? f->frames * 1000.0 / 60.0 : 0;
}

// ---------------------------------------------------------------- the game state bits (DSGameState)
inline constexpr std::uint64_t kGsPrivateRoom = 1ull << 3, kGsCutscene = 1ull << 6, kGsMovie = 1ull << 18, kGsLoading = 1ull << 22,
                               kGsSetup = 1ull << 26, kGsAreaChanging = 1ull << 29, kGsStayRoom = 1ull << 39;
// A menu or a terminal of hers (coop_rules StoryFollowBlock's names): TerminalOperation 0 / 1, PauseMenu 2, BaggageSelect 4,
// HandcuffDevice 5, RelocateBaggage 21, CallingRadio 27, SystemPause 28. Her flashback waits until it is closed.
inline constexpr std::uint64_t kGsMenus = (1ull << 0) | (1ull << 1) | (1ull << 2) | (1ull << 4) | (1ull << 5) | (1ull << 21) | (1ull << 27) | (1ull << 28);
inline constexpr std::uint64_t kGsInGameCut = 1ull << 19;
inline bool InRoom(std::uint64_t gs) noexcept { return (gs & kGsPrivateRoom) != 0; }
inline bool MoviePlays(std::uint64_t gs) noexcept { return (gs & kGsMovie) != 0; }
// Her private room is playable for a flashback now: nullptr, else why it waits. Her room up and playable (StayPrivateRoom), no
// load, no cutscene, no menu or terminal. The playable room runs in PrivateRoom|Cutscene|StayPrivateRoom (0x8000000048: after
// a lift entry, a room cutscene or a flashback; roomoutfit::CutsceneState's rule), so the Cutscene bit counts only without
// StayPrivateRoom (the bed close-ups before and after the room load); an in-game cutscene always counts. Read by GuestDecide
// and again right before the fact sets (the review fix: the EnumFact may load up to 3 s after the go).
inline constexpr const char* kWhyMovieHere = "a movie already plays here (her own flashback)";  // final (a no), the others wait
inline const char* RoomBlock(std::uint64_t gs) noexcept {
    if (gs & (kGsLoading | kGsSetup | kGsAreaChanging)) return "her game loads";
    if (!InRoom(gs)) return "her private room is not up (only her own room plays a flashback)";
    if (MoviePlays(gs)) return kWhyMovieHere;
    if ((gs & kGsInGameCut) || ((gs & kGsCutscene) && !(gs & kGsStayRoom))) return "a cutscene plays here";
    if (!(gs & kGsStayRoom)) return "her private room is not playable yet (no StayPrivateRoom)";
    if (gs & kGsMenus) return "a menu or a terminal is open here";
    return nullptr;
}
// A host flashback: his private room and the game's Movie state at once, with his GameMovie's resource one of the 25.
inline bool HostFlashback(bool gs_ok, std::uint64_t gs, int index) noexcept { return gs_ok && InRoom(gs) && MoviePlays(gs) && FlashbackAt(index); }

// ---------------------------------------------------------------- timings
inline constexpr double kResendMs = 2000;     // the host's MOVIE begin again while his flashback plays (a late guest, a lost frame)
inline constexpr double kLateMs = 20000;      // the guest starts hers only within this time of the host's begin
inline constexpr double kFreshMs = 6000;      // the newest MOVIE begin must be this young (else the host's flashback is over)
inline constexpr double kStartMs = 8000;      // her game state must show Movie this soon after the play fact (else undone)
inline constexpr double kCapMs = 300000;      // the watch's cap (the longest movie, cs08_s00350, is 112 s)
inline constexpr double kSkipGraceMs = 1500;  // the host skipped: his skip relay's chance first, then the follow's own skip
inline constexpr double kSkipSlackMs = 2000;  // the host's movie ended this much before its length: a skip
// After a private-room movie ended here, the room's after-flashback flow runs (an awake one lifts Sam out about 18 s later,
// cut-in sqCs50S00911). A flashback set in that flow CRASHED both games at its end (run 20261208-111900: the second lab
// flashback 2.5 s after the first, ds.exe+0x282D327 on a worker thread, host and guest alike), so neither the follow nor
// dev_flashback sets one until this long after the last ended.
inline constexpr double kAfterFlashbackMs = 45000;
inline constexpr const char* kWhyAfterFlashback =
    "her room's after-flashback flow still runs (a flashback set in it crashed both games, run 20261208-111900)";
// The exit path's lab op (dev_flashback <row> <cliff> 1): the change-clothes network changes the suit and checks the hood and
// the mask before the room graph starts the movie, so her movie may begin this long after the exit facts.
inline constexpr double kExitStartMs = 45000;

// ---------------------------------------------------------------- the set gate (the crash of run 20261208-111900)
// ds.exe+0x282D327 (flashback.md section 3): the player state event switch 0x142760DA0 looks the player's SequenceComponent up
// (type 0x144B67BC0) and, in event 2, calls 0x14282D2D0 when the component's +0x50 (the current sequence instance) is set and
// its +0x78 byte is 0; that function resolves the sequence's resource and read through null when it had been released (the
// second flashback set while Sam was bound to the first one's exit sequence). So no flashback is set while Sam is bound (that
// exact predicate) or while her own room exit runs (ldf_common_play_exit_privateroom: the change-clothes network;
// ldf_common_term_exitprivateroom: the lift), for the follow, its fact sets' re-check and dev_flashback alike. kAfterFlashbackMs
// stays as well.
// Sam bound: 1, free: 0, unreadable: -1 (no player, a failed read). No SequenceComponent at all is free: the idle room's Sam
// has none (run 20261208-190903), and event 2's test starts with that too.
inline int SamBound(bool read_ok, std::uint64_t cur, std::uint8_t flag) noexcept {
    if (!read_ok) return -1;
    return cur != 0 && flag == 0 ? 1 : 0;
}
inline constexpr const char* kWhySamUnread = "her Sam's SequenceComponent is unreadable";
inline constexpr const char* kWhySamBound = "her Sam is bound to a sequence (SequenceComponent +0x50; the room's exit tail, the crash of run 20261208-111900)";
inline constexpr const char* kWhyExitRuns = "her own room exit runs (ldf_common_play_exit_privateroom or ldf_common_term_exitprivateroom)";
// nullptr: a flashback may be set; else why not (a wait for the follow, a refusal for dev_flashback). exit_runs: 1 either exit
// fact is 1, 0 both 0 or their networks are not registered here (no exit can run then), -1 unread.
inline const char* SetBlock(int sam_bound, int exit_runs) noexcept {
    if (sam_bound < 0) return kWhySamUnread;
    if (sam_bound > 0) return kWhySamBound;
    if (exit_runs > 0) return kWhyExitRuns;
    return nullptr;
}

// ---------------------------------------------------------------- MOVIE (SCN1 type 21, 52 B; the host to a guest whose CAPS3 say kCap3MovieFollow)
// u8 op (1 begin, 2 end), u8 the table index, u8 cliff (0 false, 1 true, 2 unknown), u8 flags (kMovieSkipped: an end before the
// movie's length), u32 the host's serial of this flashback (never 0), u32 ms since his begin, the entry GUID, the movie GUID.
// Both GUIDs must be the index's (a partner with another table is refused). An older build counts the type as bad, nothing else.
enum class MovieOp : std::uint8_t { begin = 1, end = 2 };
enum MovieFlag : std::uint8_t { kMovieSkipped = 1 };
inline constexpr std::uint8_t kCliffFalse = 0, kCliffTrue = 1, kCliffUnknown = 2;
struct MovieMsg {
    MovieOp op = MovieOp::begin;
    std::uint8_t index = 0;
    std::uint8_t cliff = kCliffUnknown;
    std::uint8_t flags = 0;
    std::uint32_t serial = 0;
    std::uint32_t elapsed_ms = 0;
    std::uint8_t entry[16] = {};
    std::uint8_t movie[16] = {};
};
inline MovieMsg MakeMovie(MovieOp op, int index, std::uint8_t cliff, std::uint32_t serial, std::uint32_t elapsed_ms, bool skipped) noexcept {
    MovieMsg m;
    m.op = op;
    m.index = static_cast<std::uint8_t>(index < 0 ? 0xFF : index);
    m.cliff = cliff;
    m.flags = skipped ? kMovieSkipped : 0;
    m.serial = serial;
    m.elapsed_ms = elapsed_ms;
    if (const Flashback* f = FlashbackAt(index)) {
        std::memcpy(m.entry, f->entry.b, 16);
        std::memcpy(m.movie, f->movie.b, 16);
    }
    return m;
}
inline bool MovieValid(const MovieMsg& m) noexcept {
    const Flashback* f = FlashbackAt(m.index);
    if (!f || m.serial == 0) return false;
    if (m.op != MovieOp::begin && m.op != MovieOp::end) return false;
    if (m.cliff > kCliffUnknown || (m.flags & ~kMovieSkipped) != 0) return false;
    if (m.op == MovieOp::begin && (m.flags & kMovieSkipped)) return false;
    return Same(m.entry, f->entry) && Same(m.movie, f->movie);
}
inline std::size_t EncodeMovie(std::uint16_t seq, const MovieMsg& m, std::uint8_t* out, std::size_t cap) {
    namespace d = scenerules::detail;
    if (!out || cap < scenerules::kScnMovieSize || !MovieValid(m)) return 0;
    std::size_t at = d::Head(out, scenerules::kScnMovie, seq);
    d::P8(out, at, static_cast<std::uint8_t>(m.op));
    d::P8(out, at, m.index);
    d::P8(out, at, m.cliff);
    d::P8(out, at, m.flags);
    d::P32(out, at, m.serial);
    d::P32(out, at, m.elapsed_ms);
    d::PB(out, at, m.entry, 16);
    d::PB(out, at, m.movie, 16);
    return at;
}
inline bool DecodeMovie(const std::uint8_t* b, std::size_t size, MovieMsg& out) {
    namespace d = scenerules::detail;
    scenerules::ScnHeader h;
    if (!scenerules::DecodeScnHeader(b, size, h) || h.type != scenerules::kScnMovie) return false;
    std::size_t at = scenerules::kScnHeader;
    MovieMsg m;
    m.op = static_cast<MovieOp>(d::G8(b, at));
    m.index = d::G8(b, at);
    m.cliff = d::G8(b, at);
    m.flags = d::G8(b, at);
    m.serial = d::G32(b, at);
    m.elapsed_ms = d::G32(b, at);
    d::GB(b, at, m.entry, 16);
    d::GB(b, at, m.movie, 16);
    if (!MovieValid(m)) return false;
    out = m;
    return true;
}

// ---------------------------------------------------------------- the host's side (read only)
// Stepped every tick on the host: his flashback's begin (a new serial), its MOVIE again every kResendMs, its end (skipped: it
// ended kSkipSlackMs or more before the movie's length).
struct HostTrack {
    bool on = false;
    int index = -1;
    std::uint32_t serial = 0;
    double since = 0, last_send = 0;
};
struct HostIn {
    double now = 0;
    bool gs_ok = false;
    std::uint64_t gs = 0;
    int index = -1;  // his GameMovie's resource in the table (-1: none, unreadable or another movie)
};
enum class HostEv : std::uint8_t { none, begin, resend, end };
struct HostOut {
    HostEv ev = HostEv::none;
    bool skipped = false;
    double elapsed_ms = 0;
};
inline HostOut HostStep(HostTrack& t, const HostIn& in) noexcept {
    HostOut o;
    if (!in.gs_ok) return o;  // an unreadable tick changes nothing
    const bool now_on = HostFlashback(in.gs_ok, in.gs, in.index);
    if (t.on && (!now_on || in.index != t.index)) {
        o.ev = HostEv::end;
        o.elapsed_ms = in.now - t.since;
        o.skipped = o.elapsed_ms + kSkipSlackMs < MovieMs(t.index);
        t.on = false;
        return o;  // another flashback begins on the next tick
    }
    if (!t.on && now_on) {
        t.on = true;
        t.index = in.index;
        t.since = t.last_send = in.now;
        if (++t.serial == 0) t.serial = 1;
        o.ev = HostEv::begin;
        return o;
    }
    if (t.on && in.now - t.last_send >= kResendMs && in.now - t.since <= kLateMs) {
        t.last_send = in.now;
        o.ev = HostEv::resend;
        o.elapsed_ms = in.now - t.since;
    }
    return o;
}

// ---------------------------------------------------------------- the guest's MOVIE state
// The host's newest flashback as she heard it. `handled` is the serial she played or refused for good. The host's serial is
// per process (it restarts at 1 with his game), so a new link session clears it all (RxNewLink, the review fix): else his
// restarted game's first flashback, serial 1 again, would count as one she already handled and never play.
struct Rx {
    bool have = false;
    MovieMsg m;
    double first_ms = 0, rx_ms = 0;  // the begin's first and newest arrival here
    std::uint32_t handled = 0;       // the serial played or refused for good
    bool ended = false, skipped = false;
    double end_ms = 0;
};
// A begin: true when it is a new flashback (a new serial), false for a resend of the one held.
inline bool RxBegin(Rx& r, const MovieMsg& m, double now_ms) noexcept {
    const bool fresh = !r.have || r.m.serial != m.serial;
    if (fresh) {
        const std::uint32_t handled = r.handled;
        r = Rx{};
        r.handled = handled;
        r.have = true;
        r.first_ms = now_ms;
    }
    r.m = m;
    r.rx_ms = now_ms;
    return fresh;
}
// An end of the held flashback (once): true when taken.
inline bool RxEnd(Rx& r, const MovieMsg& m, double now_ms) noexcept {
    if (!r.have || r.m.serial != m.serial || r.ended) return false;
    r.ended = true;
    r.skipped = (m.flags & kMovieSkipped) != 0;
    r.end_ms = now_ms;
    return true;
}
inline bool RxPending(const Rx& r) noexcept { return r.have && r.handled != r.m.serial; }
// A new link session (the host's game may have restarted): nothing of the old one counts.
inline void RxNewLink(Rx& r) noexcept { r = Rx{}; }

// ---------------------------------------------------------------- the guest's decision
enum class Go : std::uint8_t { no, wait, go };
struct GuestOut {
    Go go = Go::no;
    const char* why = "";
};
struct GuestIn {
    bool key = false;        // cut_movie_follow=1
    bool guest = false;      // the guest of a host_save=1 session
    bool calls_ok = false;   // the byte checks
    const char* off = nullptr;  // why the follow went off this session (nullptr: on)
    bool have = false;       // a MOVIE begin is held
    bool handled = false;    // its serial was already played or refused for good
    bool busy = false;       // a follow of hers runs
    double since_begin_ms = 0;  // the host's begin, as far as her clock tells (his elapsed + the message's age)
    double age_ms = 0;          // the newest MOVIE begin's age
    bool world_ready = false;
    bool incoming = false;   // a host save arrives
    bool gs_ok = false;
    std::uint64_t gs = 0;
    bool net = false;        // sqn_common_flashback is in her network registry
    double since_end_ms = -1;  // since a private-room movie last ended here (-1: none this session)
    int sam_bound = 0;         // SamBound: her Sam's SequenceComponent (1 bound, 0 free, -1 unreadable)
    int exit_runs = 0;         // her own room exit's facts (SetBlock)
};
inline GuestOut GuestDecide(const GuestIn& in) noexcept {
    auto no = [](const char* w) { return GuestOut{Go::no, w}; };
    auto wait = [](const char* w) { return GuestOut{Go::wait, w}; };
    if (!in.key) return no("cut_movie_follow=0");
    if (!in.guest) return no("not the guest of a co-op save session");
    if (!in.calls_ok) return no("a byte check failed");
    if (in.off) return no(in.off);
    if (!in.have) return no("no flashback of the host's");
    if (in.handled) return no("this flashback of the host's was already handled");
    if (in.busy) return wait("a flashback follow of hers still runs");
    if (in.since_begin_ms > kLateMs) return no("the host's flashback began too long ago");
    if (in.age_ms > kFreshMs) return no("the host's flashback is over (no MOVIE lately)");
    if (!in.world_ready || in.incoming) return wait("her world is not ready (a load, or a host save arriving)");
    if (in.since_end_ms >= 0 && in.since_end_ms < kAfterFlashbackMs) return wait(kWhyAfterFlashback);
    if (!in.gs_ok) return wait("her game state is unreadable");
    if (const char* b = RoomBlock(in.gs)) return b == kWhyMovieHere ? no(b) : wait(b);
    if (!in.net) return wait("the flashback network is not in her registry");
    if (const char* b = SetBlock(in.sam_bound, in.exit_runs)) return wait(b);
    return GuestOut{Go::go, "her private room is up and the flashback network waits"};
}

// ---------------------------------------------------------------- the watch after her play fact
struct Watch {
    bool on = false;
    int index = -1;
    double t0 = 0;
    bool started = false;
    double start_ms = 0;
    bool told_mismatch = false;
    bool skip_tried = false;
    double start_cap_ms = kStartMs;  // her game state must show Movie this soon (kExitStartMs on the exit path)
};
struct WatchIn {
    double now = 0;
    bool gs_ok = false;
    std::uint64_t gs = 0;
    int her_index = -1;  // her GameMovie's resource in the table (-1: none or unreadable)
    bool host_ended = false, host_skipped = false;
    double host_end_ms = 0;
};
enum class WatchEv : std::uint8_t { none, started, mismatch, ended, no_start, too_long, skip };
inline void WatchStart(Watch& w, int index, double now, double start_cap_ms = kStartMs) noexcept {
    w = Watch{};
    w.on = true;
    w.index = index;
    w.t0 = now;
    w.start_cap_ms = start_cap_ms;
}
inline WatchEv WatchStep(Watch& w, const WatchIn& in) noexcept {
    if (!w.on) return WatchEv::none;
    if (!w.started) {
        if (in.gs_ok && MoviePlays(in.gs)) {
            w.started = true;
            w.start_ms = in.now;
            return WatchEv::started;
        }
        if (in.now - w.t0 > w.start_cap_ms) {
            w.on = false;
            return WatchEv::no_start;
        }
        return WatchEv::none;
    }
    if (in.gs_ok && !MoviePlays(in.gs)) {
        w.on = false;
        return WatchEv::ended;
    }
    if (!w.told_mismatch && in.her_index >= 0 && in.her_index != w.index) {
        w.told_mismatch = true;
        return WatchEv::mismatch;
    }
    if (in.now - w.start_ms > kCapMs) {
        w.on = false;
        return WatchEv::too_long;
    }
    if (!w.skip_tried && in.host_ended && in.host_skipped && in.now - in.host_end_ms > kSkipGraceMs) {
        w.skip_tried = true;
        return WatchEv::skip;
    }
    return WatchEv::none;
}

}  // namespace st::moviefollow
