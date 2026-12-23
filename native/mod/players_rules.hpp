// More than two players, stage 1 (docs/coop-session.md "More than two players"): the pure part. Which of the host's scene
// messages (SCN1, channel 6) go to every guest and which stay with the first guest; which of them a late second guest gets
// again when her link session starts; and the bodies of the players past the first partner: their numbers and slots, when one may
// be shown and which one loads next. No game memory, no Windows: unit-tested in tests/players_rules_tests.cpp.
#pragma once
#include <cstddef>
#include <cstdint>

namespace st::players {

// ---------------------------------------------------------------- the host's scene messages (SCN1 on channel 6)
// SCN1: "SCN1", u8 version 1, u8 type (scene_rules.hpp ScnType). Kept as raw numbers here: link.cpp does not include the
// scene rules, and these are the wire values.
inline constexpr std::uint8_t kScnHello = 0, kScnCut = 1, kScnPause = 2, kScnResume = 3, kScnSkip = 4, kScnArea = 5, kScnStoryTag = 6,
                              kScnCutPlan = 7, kScnDown = 8, kScnNode = 9, kScnFast = 10, kScnCaps = 11, kScnLike = 12, kScnLook = 13,
                              kScnSets = 14, kScnCutAsk = 15, kScnCutAns = 16, kScnCaps3 = 17, kScnFacts = 18, kScnFactReq = 19,
                              kScnResync = 20, kScnMovie = 21, kScnFhit = 22, kScnFun = 23, kScnRoster = 24;

// The message's SCN1 type, or -1 when it is not an SCN1 message (other channel 6 traffic: enemies, BTs, orders, ...).
inline int SceneType(const std::uint8_t* d, std::size_t n) {
    if (!d || n < 8 || d[0] != 'S' || d[1] != 'C' || d[2] != 'N' || d[3] != '1' || d[4] != 1) return -1;
    return d[5];
}

// The host's story, section and cutscene follow (stage 1: the host to every guest): his HELLO and CAPS (the guest needs them
// before she takes anything), his cutscene (CUT, the pause mirror, SKIP), his area (the section follow), his story tag, his
// cutscene plan and cut facts (the 1:1 cutscenes and the pull), the mission node, the fast travel follow, the movie follow, and
// his Fun modes' rule.
// Not: what answers or concerns the first guest only (CUTANS to her CUTASK, the friendly-fire hit, her likes and looks, the
// resync of her state), nor what only a guest sends (DOWN, CUTASK, FACTREQ). Those stay between the host and the first guest. Nor
// the roster (ROSTER): every guest gets one of her own, by her slot (player_roster.cpp).
inline bool ToEveryGuest(int type) {
    switch (type) {
        case kScnHello:
        case kScnCut:
        case kScnPause:
        case kScnResume:
        case kScnSkip:
        case kScnArea:
        case kScnStoryTag:
        case kScnCutPlan:
        case kScnNode:
        case kScnFast:
        case kScnCaps:
        case kScnSets:
        case kScnCaps3:
        case kScnFacts:
        case kScnMovie:
        case kScnFun: return true;
        default: return false;
    }
}

// What a second guest whose link session starts after the host sent it gets again at once (the newest of each type): his
// HELLO and his CAPS, without which her scene sync takes nothing of his, and then his Fun modes' rule (kept only once he sent one).
inline bool KeptForLateGuest(int type) { return type == kScnHello || type == kScnCaps || type == kScnCaps3 || type == kScnFun; }
inline int KeptIndex(int type) { return type == kScnHello ? 0 : type == kScnCaps ? 1 : type == kScnCaps3 ? 2 : type == kScnFun ? 3 : -1; }
inline constexpr unsigned kKeptTypes = 4;

// r15 (critique 17): the host's CAPS3 as a second (or later) guest's link slot gets it: every bit from 0x8000 up masked
// (scene_rules.hpp kCap3FirstGuestOnly / Caps3ForSecondGuest: the cargo modules talk to the first guest only). CAPS3 is
// "SCN1", u8 1, u8 17, u16 seq, u32 caps3 at 8, u32 0 (16 B). True when `d` was a CAPS3 frame (masked in place).
inline constexpr std::uint32_t kCaps3SecondGuestKeep = 0x00007FFFu;
inline bool MaskCaps3ForLaterGuest(std::uint8_t* d, std::size_t n) {
    if (SceneType(d, n) != kScnCaps3 || n != 16) return false;
    std::uint32_t c = static_cast<std::uint32_t>(d[8]) | (static_cast<std::uint32_t>(d[9]) << 8) | (static_cast<std::uint32_t>(d[10]) << 16) |
                      (static_cast<std::uint32_t>(d[11]) << 24);
    c &= kCaps3SecondGuestKeep;
    for (int i = 0; i < 4; ++i) d[8 + i] = static_cast<std::uint8_t>(c >> (8 * i));
    return true;
}
// Round 18 (review fix): the host's SETS that goes to a later guest's slot (link.cpp's star: SETS goes to every guest, and is kept
// for a late one) loses its language (scene_rules.hpp kSetsLanguage = flag 16, byte 3): the host adds it when the FIRST guest's
// CAPS3 say kCap3SetsLang, and a later guest's view of his CAPS3 has that bit masked (above), so she gets no language note and an
// older decoder never sees the flag. SETS is "SCN1", u8 1, u8 14, u16 seq, u8 flags at 8, u8 difficulty, u8 effective, u8 language
// at 11, u32 changes (16 B). True when `d` was a SETS frame (masked in place).
inline constexpr std::uint8_t kSetsLanguageFlag = 16;
inline bool MaskSetsForLaterGuest(std::uint8_t* d, std::size_t n) {
    if (SceneType(d, n) != kScnSets || n != 16) return false;
    d[8] = static_cast<std::uint8_t>(d[8] & ~kSetsLanguageFlag);
    d[11] = 0;
    return true;
}

// ---------------------------------------------------------------- the bodies past the first partner
// Every screen shows every other player: the first partner as in a two-player game, the others (a host's guests 2..7; a guest's
// other guests, whose frames the host relays) by player_sync's ExtraTick. All of it goes by player number (0 the host, 1..7 a guest),
// so nobody's body, tag or watch slot changes hands when somebody joins or leaves. The host is every guest's first partner and the
// first guest the host's: a further body is always one of 1..7.
inline constexpr unsigned kMaxPlayers = 8;  // link_protocol.hpp's (checked in player_sync.cpp)
// real_body's slots: the partner's, the self view's, then one per player number.
inline constexpr unsigned kPartnerSlot = 0, kSelfSlot = 1, kBodySlots = 2 + kMaxPlayers - 1;
constexpr unsigned BodySlotOf(unsigned p) { return p >= 1 && p < kMaxPlayers ? p + 1 : 0; }  // 0: not a further player
constexpr unsigned PlayerOfBodySlot(unsigned slot) { return slot > kSelfSlot && slot < kBodySlots ? slot - 1 : 0; }  // 0: the partner's or our own

// One body loads at a time and the next starts a second after that one is done, the nearest player's first: a load costs a long
// frame, and seven at once after a world load would be one long freeze. Asked every tick.
inline constexpr double kSpawnGapMs = 1000;
struct SpawnWant {
    bool want = false;  // her body may load now
    double dist_m = 0;  // from our Sam
};
class SpawnGate {
public:
    // Whose body starts to load now (0: nobody's). `loading`: one of the further bodies is loading.
    unsigned Next(const SpawnWant (&w)[kMaxPlayers], bool loading, double now_ms) {
        if (loading) {
            loading_ = true;
            return 0;
        }
        if (loading_) loading_ = false, next_ms_ = now_ms + kSpawnGapMs;
        if (now_ms < next_ms_) return 0;
        unsigned best = 0;
        for (unsigned p = 1; p < kMaxPlayers; ++p)
            if (w[p].want && (!best || w[p].dist_m < w[best].dist_m)) best = p;
        return best;
    }

private:
    bool loading_ = false;
    double next_ms_ = 0;
};

// Such a body may be shown when:
struct ShowIn {
    bool feature = true;        // partner_body=real and the real body available (a hologram game shows the first partner only)
    bool local_active = false;  // our own Sam is up (not loading, not in a cutscene, not in knot space)
    bool local_cut = false;     // our own cutscene: no partner body (cutscenes always show Sam, the game's own)
    bool have_pose = false;     // a pose of hers arrived this link session
    double pose_age_ms = 1e9;   // how old the newest one is
    bool pose_hidden = false;   // the newest pose says hidden (her cutscene, a load, the private room)
    bool joints_known = false;  // a playable joint frame (STJ1) arrived: the body's character is known
    double since_local_ms = 0;  // how long our own Sam has been this entity (a load swaps it a few times)
};
enum class Show : std::uint8_t { yes, off, asleep, cutscene, no_pose, stale, hidden, no_joints, settling };
inline constexpr double kStaleMs = 5000;    // no pose for 5 s: the body goes (she left, a load, a link drop)
inline constexpr double kSettleMs = 2000;   // the player entity is swapped a few times while a save loads
inline Show ShowDecide(const ShowIn& in) {
    if (!in.feature) return Show::off;
    if (!in.local_active) return Show::asleep;
    if (in.local_cut) return Show::cutscene;
    if (!in.have_pose) return Show::no_pose;
    if (in.pose_age_ms > kStaleMs) return Show::stale;
    if (in.pose_hidden) return Show::hidden;
    if (!in.joints_known) return Show::no_joints;
    if (in.since_local_ms < kSettleMs) return Show::settling;
    return Show::yes;
}
inline const char* ShowText(Show s) {
    switch (s) {
        case Show::yes: return "shown";
        case Show::off: return "off";
        case Show::asleep: return "our Sam is not up (load, cutscene or knot space)";
        case Show::cutscene: return "our cutscene";
        case Show::no_pose: return "no pose yet";
        case Show::stale: return "no pose for 5 s";
        case Show::hidden: return "hidden (a cutscene, a load or the private room)";
        case Show::no_joints: return "no joint frame yet";
        case Show::settling: return "our Sam just appeared";
    }
    return "?";
}

// The second partner's frame filter (link.cpp ExtraTake). A guest's second partner comes through the host's relay: RELAYED
// carries only the origin slot, never the session of the player behind it, and her pose and joint seqs (player_sync's
// per-process counter) start over at 0 in a new game process; another player may also take the slot. A frame whose seq is not
// newer than the last one taken starts the source over (restart) when it is far behind (more than kRestartBackSeq: about 8.5 s
// of poses at 30 Hz) or when nothing was taken for kRestartQuietMs; any other old seq is a late datagram (drop).
inline constexpr std::uint32_t kRestartBackSeq = 256;
inline constexpr double kRestartQuietMs = 2000;
enum class SeqTake : std::uint8_t { take, drop, restart };
inline SeqTake TakeSeq(bool have, std::uint32_t last, std::uint32_t seq, double since_last_ms) {
    if (!have) return SeqTake::take;
    const std::int32_t d = static_cast<std::int32_t>(seq - last);
    if (d > 0) return SeqTake::take;
    if (since_last_ms >= kRestartQuietMs || d < -static_cast<std::int32_t>(kRestartBackSeq)) return SeqTake::restart;
    return SeqTake::drop;
}

// The body's play time: the newest received frame time minus the interpolation delay (the first partner's interp_delay_ms),
// never before the oldest frame it has.
inline double PlayTime(double newest_key_ms, double oldest_key_ms, double now_ms, double newest_rx_ms, double delay_ms) {
    double play = newest_key_ms + (now_ms - newest_rx_ms) - delay_ms;
    if (play > newest_key_ms) play = newest_key_ms;
    if (play < oldest_key_ms) play = oldest_key_ms;
    return play;
}

// ---------------------------------------------------------------- what passes between the host and the further guests
// The three tables of link.cpp's star. Everything not named is refused: a message kind a later version adds stays between the host
// and the first guest until somebody decides here. The first guest is never looked up in them.
//
// Which parts of the game are ready for further guests. Each is opened by the work that makes its modules know the guest a message
// is from (link::RxSlot); until then its messages would be taken for the first guest's.
struct Open {
    bool story = false;     // her own scene HELLO / CAPS / RESYNC; the host's orders, subtitles, bots, Hey, pings, weather and clock
    bool world = false;     // structures (SWS1) and the resource ledger (LDG1)
    bool enemies = false;   // the shared enemies (SEH1, SEN1, SEP1, SFX1, SCB1)
    bool vehicles = false;  // the shared vehicles (SVM1; STD1 goes out to each guest by link::SendDriveTo)
};
inline constexpr Open kOpen{true, true, true, true};

inline constexpr unsigned kChFrame = 0, kChWorld = 1, kChVehicle = 3, kChCombat = 6;  // the link's channels; 0: a FRAME (a datagram)

inline bool HasMagic(const std::uint8_t* d, std::size_t n, const char (&m)[5]) {
    return d && n >= 8 && d[0] == static_cast<std::uint8_t>(m[0]) && d[1] == static_cast<std::uint8_t>(m[1]) &&
           d[2] == static_cast<std::uint8_t>(m[2]) && d[3] == static_cast<std::uint8_t>(m[3]);
}
// SCB1, BTS1, SWS1, SVM1 and LDG1 all have their type at byte 4.
inline int TypeOf(const std::uint8_t* d, std::size_t n, const char (&m)[5]) { return HasMagic(d, n, m) ? d[4] : -1; }

// A further guest's message to the host: may the game's modules see it? (Presence frames, the save channel and the link's own
// messages do not come here.)
inline bool AcceptFromLater(unsigned channel, const std::uint8_t* d, std::size_t n, const Open& open = kOpen) {
    switch (channel) {
        case kChFrame: return open.enemies && HasMagic(d, n, "SEH1");  // her beacon. Not STD1: the host drives his vehicles himself
        case kChWorld:
            if (!open.world) return false;
            switch (TypeOf(d, n, "SWS1")) {
                case 1: case 2: case 4: case 6: case 8: case 11: case 12: case 16: return true;  // world_wire.hpp's guest-to-host types
                default: return false;
            }
        case kChVehicle:
            if (!open.vehicles) return false;
            switch (TypeOf(d, n, "SVM1")) {
                case 1: case 4: case 5: case 7: case 16: return true;  // SNAP_REQ, REM, REQ, NEED, CLAIM (answered with DENY). Not RELEASE
                default: return false;
            }
        case kChCombat: {
            if (const int t = SceneType(d, n); t >= 0) return open.story && (t == kScnHello || t == kScnCaps || t == kScnCaps3 || t == kScnResync);
            if (const int t = TypeOf(d, n, "LDG1"); t >= 0) return open.world && t == 1;             // a spend
            if (const int t = TypeOf(d, n, "SCB1"); t >= 0) return open.enemies && (t == 4 || t == 8);  // HIT, RESYNC
            return false;
        }
        default: return false;
    }
}

// The host's message that goes to every guest. The rest of his messages go to the first guest, or to one guest by her slot
// (link::SendWorldTo and the others: structures, vehicles, an answer to the one who asked).
inline bool Broadcast(unsigned channel, const std::uint8_t* d, std::size_t n, const Open& open = kOpen) {
    if (channel == kChFrame)
        return open.enemies && (HasMagic(d, n, "SEH1") || HasMagic(d, n, "SEN1") || HasMagic(d, n, "SEP1") || HasMagic(d, n, "SFX1"));
    if (channel != kChCombat) return false;
    if (ToEveryGuest(SceneType(d, n))) return true;
    if (const int t = TypeOf(d, n, "BTS1"); t >= 0) return open.story && (t == 1 || t == 9 || t == 10 || t == 18);  // HELLO, WXROW, WXBEAT, CLOCK
    if (const int t = TypeOf(d, n, "SCB1"); t >= 0) return open.enemies && (t == 6 || t == 13 || t == 14);         // OUTCOME, IDMAP, CORPSE
    return open.story && (HasMagic(d, n, "ORD1") || HasMagic(d, n, "SUB1") || HasMagic(d, n, "BOT1") || HasMagic(d, n, "HEY1") || HasMagic(d, n, "PNG1"));
}

// What the host's own HELLO, CAPS, CAPS3, SETS, BT hello and enemy beacon say to a further guest: only what he does with her. A bit
// left on would make her game wait for an answer that never comes. The clearest case is kCap2CutRelay (0x80000000): with it she
// holds a cutscene's start back and asks the host, who drops her question, so every cutscene of hers began late.
inline constexpr std::uint32_t LaterCaps(const Open& open) {
    // Cut, Pause, Skip, Area, StoryTag, CutPlan, Node, Fast; never Down, Faint, Cargo, Bb
    return 0x1u | 0x2u | 0x4u | 0x8u | 0x10u | 0x20u | 0x200u | 0x1000u | (open.story ? 0x100u | 0x400u | 0x2000u : 0u) /* Orders, Sub, Ping */ |
           (open.world ? 0x4000u : 0u) /* Ledger */;
}
inline constexpr std::uint32_t LaterCaps2(const Open& open) {
    return 0x20000000u /* Settings */ | (open.story ? 0x1u | 0x40u | 0x4000000u : 0u) /* Hey, Bots, Time */ |
           (open.world ? 0x800u | 0x1000u : 0u) /* WorldPods, Roads */ | (open.enemies ? 0x2000u | 0x4000u : 0u) /* EnemyIdtab, EnemyCorpse */ |
           (open.vehicles ? 0x400u : 0u) /* OnlineVehicles; not Garage: his parking census goes to the first guest only */;
}
// FactMirror, Resync, Force, MovieFollow, GuestState. Not friendly fire, the carriers, lost cargo, likes, nor the enemies' and BTs' health.
inline constexpr std::uint32_t kLaterCaps3 = 0x1u | 0x2u | 0x4u | 0x8u | 0x2000u;
inline constexpr std::uint8_t kLaterBeaconClear = 8 | 32 | 128;               // SEH1 parts Own, Camp, Restrain (shot_wire.hpp)
inline constexpr std::uint8_t kHeyVoiceSync = 4;                                  // hey_rules.hpp kVoiceSync
inline constexpr std::uint16_t kLaterBtCaps = 0x300;                          // BTS1 HELLO: Wx, WxApply (bt_rules.hpp)

namespace detail {
inline std::uint32_t Read32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) | (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
inline void Write32(std::uint8_t* p, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
}  // namespace detail

// Every message on its way to a further guest passes here, in a copy of its own. True when it was one of the masked kinds.
// (All of them are short: kMaskedMax.)
inline constexpr std::size_t kMaskedMax = 32;
inline bool MaskForLater(std::uint8_t* d, std::size_t n, const Open& open = kOpen) {
    const int t = SceneType(d, n);
    if (t == kScnHello && n >= 10) {  // u16 caps at 8
        const std::uint32_t c = (static_cast<std::uint32_t>(d[8]) | (static_cast<std::uint32_t>(d[9]) << 8)) & LaterCaps(open);
        d[8] = static_cast<std::uint8_t>(c);
        d[9] = static_cast<std::uint8_t>(c >> 8);
        return true;
    }
    if (t == kScnCaps && n >= 12) {  // u32 caps2 at 8
        detail::Write32(d + 8, detail::Read32(d + 8) & LaterCaps2(open));
        return true;
    }
    if (MaskCaps3ForLaterGuest(d, n)) {
        detail::Write32(d + 8, detail::Read32(d + 8) & kLaterCaps3);
        return true;
    }
    if (MaskSetsForLaterGuest(d, n)) return true;
    if (HasMagic(d, n, "HEY1")) {  // flags at 4: "it comes with my voice lines (STS1) too" is true for the first guest only
        d[4] = static_cast<std::uint8_t>(d[4] & ~kHeyVoiceSync);
        return true;
    }
    if (HasMagic(d, n, "SEH1")) {  // parts at 5
        d[5] = static_cast<std::uint8_t>(d[5] & ~kLaterBeaconClear);
        return true;
    }
    if (TypeOf(d, n, "BTS1") == 1 && n >= 20) {  // u16 caps at 14, a second caps word at 16
        const std::uint32_t c = (static_cast<std::uint32_t>(d[14]) | (static_cast<std::uint32_t>(d[15]) << 8)) & kLaterBtCaps;
        d[14] = static_cast<std::uint8_t>(c);
        d[15] = static_cast<std::uint8_t>(c >> 8);
        detail::Write32(d + 16, 0);
        return true;
    }
    return false;
}

// What a further guest whose link session starts later gets first, before anything else: KeptIndex's scene messages, then the BT
// hello (her game drops the weather and the clock until it has one). -1: not kept.
inline constexpr unsigned kKeptMessages = kKeptTypes + 1;
inline int KeptMessage(const std::uint8_t* d, std::size_t n, const Open& open = kOpen) {
    if (const int t = SceneType(d, n); t >= 0) return KeptIndex(t);
    return open.story && TypeOf(d, n, "BTS1") == 1 ? static_cast<int>(kKeptTypes) : -1;
}

// ---------------------------------------------------------------- relay thinning (five or more players)
// The host sends every guest's frames on to every other one: with eight players about 9 Mbit/s of upload, most of it joint frames.
// Players far from each other get fewer of them: all within 60 m, every 4th to 250 m, every 16th beyond, and no gear further than
// 100 m. Poses, names, sounds and rides always go. An unknown distance (a load, a hidden player) counts as near.
inline constexpr unsigned kThinPlayers = 5;                              // up to four players: everything, always
inline constexpr double kThinNearM = 60, kThinEnterM = 66;               // off below / on above: no flapping at the edge
inline constexpr double kThinFarM = 250, kThinGearM = 100;
inline constexpr double kThinStaleMs = 5000;                             // a position older than this is unknown
class RelayThin {
public:
    // One joint frame of this pair (from one guest to another): does it go? `players` connected, the host included.
    bool Joints(unsigned players, double dist_m) {
        const unsigned every = Every(players, dist_m);
        const bool go = count_ % every == 0;
        ++count_;
        return go;
    }
    // One gear frame (layout, resource, look, pose). They all come again on their own (every 250 ms to 5 s).
    static bool Gear(unsigned players, double dist_m) { return players < kThinPlayers || dist_m < 0 || dist_m <= kThinGearM; }

private:
    unsigned Every(unsigned players, double dist_m) {
        if (players < kThinPlayers || dist_m < 0 || dist_m <= kThinNearM) thin_ = false;
        else if (dist_m > kThinEnterM) thin_ = true;
        return !thin_ ? 1u : dist_m <= kThinFarM ? 4u : 16u;
    }
    unsigned count_ = 0;
    bool thin_ = false;
};

// The playback delay of a player whose joint frames come every `joint_period_ms`: a body played closer to now than its frames are
// apart stops at the newest one and jumps to the next while it slides along.
inline double ExtraDelayMs(double base_ms, double joint_period_ms) {
    const double want = joint_period_ms * 1.5;
    return want > base_ms ? want : base_ms;
}
// The delay moves towards the wanted one at a quarter of the time that passed: the body walks a little slower or faster for a
// moment instead of jumping back or ahead. A first call (now_ms <= 0) takes it as it is.
inline double SlewDelay(double now_ms, double want_ms, double dt_ms) {
    if (now_ms <= 0) return want_ms;
    const double step = dt_ms > 0 ? dt_ms * 0.25 : 0;
    if (want_ms > now_ms + step) return now_ms + step;
    if (want_ms < now_ms - step) return now_ms - step;
    return want_ms;
}
// The joint period, from the sender's own clock: the mean of the newest few gaps, so one lost frame does not move the delay. A gap
// over a second is a pause (a cutscene, a load), not a period.
inline double JointPeriod(double period_ms, double gap_ms) {
    if (gap_ms <= 0 || gap_ms > 1000) return period_ms;
    return period_ms <= 0 ? gap_ms : period_ms + (gap_ms - period_ms) * 0.25;
}

}  // namespace st::players
