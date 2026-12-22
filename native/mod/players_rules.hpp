// More than two players, stage 1 (docs/coop-session.md "More than two players"): the pure part. Which of the host's scene
// messages (SCN1, channel 6) go to every guest and which stay with the first guest; which of them a late second guest gets
// again when her link session starts; and when the second partner's body (extra_partner.cpp) may be shown. No game memory,
// no Windows: unit-tested in tests/players_rules_tests.cpp.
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
                              kScnResync = 20, kScnMovie = 21, kScnFhit = 22, kScnFun = 23;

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
// resync of her state), nor what only a guest sends (DOWN, CUTASK, FACTREQ). Those stay between the host and the first guest.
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

// ---------------------------------------------------------------- the second partner's body (extra_partner.cpp)
// Each screen of a three-player session shows the other two players: the first partner as before (player_sync), the second one
// (a host's second guest; a guest's other guest, whose frames the host relays) by extra_partner.cpp. Its body may be shown when:
struct ShowIn {
    bool feature = true;        // partner_body=real and the real body available (a hologram game shows no second partner)
    bool local_active = false;  // our own Sam is up (not loading, not in a cutscene, not in knot space)
    bool local_cut = false;     // our own cutscene: no partner body (cutscenes always show Sam, the game's own)
    bool have_pose = false;     // a pose of the second partner arrived this link session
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
        case Show::no_pose: return "no pose from the second partner yet";
        case Show::stale: return "no pose from the second partner for 5 s";
        case Show::hidden: return "the second partner is hidden (a cutscene, a load or the private room)";
        case Show::no_joints: return "no joint frame from the second partner yet";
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

}  // namespace st::players
