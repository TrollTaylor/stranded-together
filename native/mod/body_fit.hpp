#pragma once
// Per-body fit rows (docs/real-partner-body.md section 48): what Sam's gear needs on each character body, in one table keyed
// on the wire body id (body_table.cpp), with defaults derived for every body without a row of its own. Pure (no game memory,
// no Windows): unit-tested in tests/body_fit_tests.cpp.
//
// Before 2026-12-08 four Fragile-only checks did this: real_body.cpp's kHeadgearRows (ids 3 and 16), partner_gear.cpp's
// `g_own_hoodless` / `g_own_fragile` (key starts with "fragile") and `IsHerSuit` (key "fragile_suit"). Fragile's rows here are
// bit-identical to those (the unit test asserts it); every other body gets the derived defaults plus, where a hidden run
// showed it, a head-cover flag.
//
// Fields:
//   head      the per-item offsets of Sam's head accessories in his HLP_Head frame (x = -lateral, y = forward, z = up), mm,
//             items eyewear0, glasses00-02, cap00-03 (realbody::kHeadItems order). Only on a body on its own skeleton copy
//             (the self fit runs there); without a row such a body keeps the v0.11 head lift (section 20). A body on Sam's
//             own Skeleton object has his head exactly: no offsets.
//   cover     the model's own mesh covers its head (a helmet, mask, visor, hood or cap of its own): Sam's hats (kCoverHats)
//             and / or glasses (kCoverGlasses) are hidden on both screens while this body is shown (session.ini head_cover).
//   odra      the joint the other screen hangs our Odradek on: 35 the left shoulder (Sam's frames, exact on a body on his
//             Skeleton object), 5 the chest (a body on its own skeleton copy: the shoulder frames turn there, run
//             20261117-132631 on Fragile; Mama's own HLP_Odradek sits on joint 5 too).
//   hoodless  the character has no rain hood of its own drawn: Sam's hat hidden by his raised hood is drawn on it instead
//             (section 26.8; Fragile's bodies).
//   feet      kFeetOwn: her own boots (the Fragile porter suit's boots_look, section 30); kFeetScaled: the body's feet
//             scaled under Sam's boots (section 21; every other body).
//   porter_suit  the body wears a porter suit (kPorterSuitIds, GitHub #34): with session.ini hood_suit_only=1 only these
//             bodies have Sam's raised rain hood drawn on them (the exo carrier's hood, section 37); every other body
//             keeps the rest of Sam's gear and wears his hat in the rain instead (HatInRain).

#include <cstddef>
#include <cstdint>

namespace st::bodyfit {

inline constexpr int kItems = 8;  // realbody::kHeadItems (static_assert in real_body.cpp)
inline constexpr int kFirstCap = 4;  // realbody::kHeadItemFirstCap: items 0-3 glasses, 4-7 hats
enum : std::uint8_t { kCoverHats = 1, kCoverGlasses = 2, kCoverAll = 3 };
enum : std::uint8_t { kFeetScaled = 0, kFeetOwn = 1 };
inline constexpr std::uint8_t kOdraShoulder = 35;  // JNT_L_B_000_Shoulder (gearodra::kJointShoulderL)
inline constexpr std::uint8_t kOdraChest = 5;      // the chest (gearodra::kJointSpine5)
// body_table.hpp Body::flags kSamSkeleton (repeated here so the header stays free of the table)
inline constexpr std::uint8_t kFlagSamSkeleton = 1;

struct Fit {
    std::uint8_t body_id = 0;
    bool head_row = false;                 // head[] holds tuned offsets
    std::int16_t head[kItems][3] = {};     // mm, HLP_Head frame
    std::uint8_t cover = 0;                // kCoverHats | kCoverGlasses
    std::uint8_t odra = kOdraShoulder;     // 35 / 5
    bool hoodless = false;
    std::uint8_t feet = kFeetScaled;
    bool derived = true;                   // no row of its own: all from the defaults
    bool porter_suit = true;               // kPorterSuitIds (GitHub #34): the raised hood may be drawn on it (no body: Sam's own)
};

// GitHub #34 (the user: "Hood shouldnt show on any characters who don't have the porter suit"): the bodies whose outfit is a
// porter suit, from body_table.cpp: Sam in the porter suit (1) and in the starting suit, which the sender shows as the MULE
// suit bodies (15, 23: real_body.cpp LookBodyId sends a Sam in the starting suit as 'sam_mule'), the porter in the suit (2)
// and its variants (52, 53), Fragile in her porter suit (16) and Higgs in his porter disguise (46, the Bridges porter suit:
// the tour frame 46-higgs_porter of run 20261209-092405). Not: the plain porter "no suit" (6), Sam's casual, private room,
// naked and child bodies, Fragile's other outfits, the Bridges uniforms, the story characters, the soldiers.
inline constexpr std::uint8_t kPorterSuitIds[] = {1, 2, 15, 16, 23, 46, 52, 53};
constexpr bool WearsPorterSuit(std::uint8_t body_id) noexcept {
    for (std::uint8_t id : kPorterSuitIds)
        if (id == body_id) return true;
    return false;
}

// Fragile's head (fgl_head_def; both Fragile bodies share it): runs 20261118-105952-self-headgear and 20261120-024449-fragile-caps
// (section 26.3): the glasses 1.1 cm up, 0.4 cm back; cap00 4.2 cm, cap01 3.5, cap02 4.0, cap03 3.8 cm up, 1.2 cm back.
inline constexpr std::int16_t kFragileHead[kItems][3] = {{0, -4, 11}, {0, -4, 11}, {0, -4, 11},  {0, -4, 11},
                                                        {0, -12, 42}, {0, -12, 35}, {0, -12, 40}, {0, -12, 38}};

enum class Head : std::uint8_t { none = 0, fragile = 1 };
struct Row {
    std::uint8_t body_id;
    Head head;
    std::uint8_t cover;
    std::uint8_t odra;      // 0: derived from the skeleton
    bool hoodless;
    std::uint8_t feet;
};

// The rows. Anything not listed takes Derive(). Cover flags come from the tour frames (real-body-tour-new run
// 20261209-092405: Sam's cap and glasses worn on each body): a body whose own mesh wears a helmet, hood or cap that Sam's
// cap clips through, or that hides Sam's cap inside it, gets kCoverAll (his glasses go with the cap: a helmet and his
// glasses look wrong together). Bareheaded bodies wear Sam's cap and glasses like Sam.
inline constexpr Row kRows[] = {
    // Fragile: the four checks this table replaces (bit-identical)
    {3, Head::fragile, 0, kOdraChest, true, kFeetScaled},      // fragile (demo_fgl_new)
    {16, Head::fragile, 0, kOdraChest, true, kFeetOwn},        // fragile_suit (demo_fgl_body_suiti): her own boots
    {25, Head::fragile, 0, kOdraChest, true, kFeetScaled},     // fragile_aged: the same fgl head rig
    {26, Head::fragile, 0, kOdraChest, true, kFeetScaled},     // fragile_naked
    {27, Head::fragile, 0, kOdraChest, true, kFeetScaled},     // fragile_v01 (her black suit)
    // The porter (the launcher's Recommended row): his visor helmet covers the head (the user's decision 2026-12-08: Sam's hat
    // and glasses hidden on him).
    {2, Head::none, kCoverAll, 0, false, kFeetScaled},
    // Review fix (2026-12-09): the older bodies 4-15 toured with Sam's cap and glasses worn (real-body-tour-cover run
    // 20261209-190200). Die-Hardman's mask and Higgs' hood and mask: Sam's cap sits on the mask / pokes out of the hood and
    // his glasses over the mask. The rest of 4-15 (the plain porter's headset, the guard, Cliff, Deadman, Heartman, Mama,
    // Lockne, Amelie, the medic, Sam in the MULE suit) are bareheaded under Sam's cap: no row.
    {4, Head::none, kCoverAll, 0, false, kFeetScaled},   // diehardman: mask
    {12, Head::none, kCoverAll, 0, false, kFeetScaled},  // higgs: hood and mask
    {52, Head::none, kCoverAll, 0, false, kFeetScaled},  // porter_v01: the porter's cap and headset
    {53, Head::none, kCoverAll, 0, false, kFeetScaled},  // porter_v02
    // Helmets, caps and hoods (Sam's skeleton; the frames show Sam's cap through or inside them).
    {61, Head::none, kCoverAll, 0, false, kFeetScaled},  // guard_fbk: helmet
    {65, Head::none, kCoverAll, 0, false, kFeetScaled},  // security: camo cap
    {66, Head::none, kCoverAll, 0, false, kFeetScaled},  // security_v01
    {67, Head::none, kCoverAll, 0, false, kFeetScaled},  // security_v02
    {68, Head::none, kCoverAll, 0, false, kFeetScaled},  // security_v02b (not offered yet; the same mesh as 67)
    {69, Head::none, kCoverAll, 0, false, kFeetScaled},  // security_v03
    {70, Head::none, kCoverAll, 0, false, kFeetScaled},  // security_v04
    {71, Head::none, kCoverAll, 0, false, kFeetScaled},  // demens: helmet
    {72, Head::none, kCoverAll, 0, false, kFeetScaled},  // demens_v01
    {76, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_ww1: helmet
    {77, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_ww1_v02
    {78, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_ww1_v03
    {79, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_ww1_v04
    {80, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_ww2: helmet
    {81, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_ww2_v01
    {82, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_ww2_v02
    {83, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_ww2_v03
    {84, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_ww2_v04
    {85, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_vietnam: helmet
    {86, Head::none, kCoverAll, 0, false, kFeetScaled},  // soldier_afghan: helmet
};

inline constexpr std::size_t kRowCount = sizeof(kRows) / sizeof(kRows[0]);

// The defaults for a body without a row: no head offsets (the lift on an own-skeleton body), nothing covered, the Odradek on
// the shoulder on Sam's Skeleton object and on the chest elsewhere, Sam's hood, the feet scaled under Sam's boots.
constexpr Fit Derive(std::uint8_t body_id, std::uint8_t table_flags) noexcept {
    Fit f;
    f.body_id = body_id;
    f.odra = (table_flags & kFlagSamSkeleton) ? kOdraShoulder : kOdraChest;
    f.porter_suit = body_id == 0 || WearsPorterSuit(body_id);  // id 0: Sam's own model, his own hood
    return f;
}

constexpr const Row* FindRow(std::uint8_t body_id) noexcept {
    for (std::size_t i = 0; i < kRowCount; ++i)
        if (kRows[i].body_id == body_id) return &kRows[i];
    return nullptr;
}

// The fit of body `body_id` (body_table flags `table_flags`). Id 0 (no body / Sam's own model) and Sam (id 1) take the
// defaults on Sam's skeleton.
constexpr Fit For(std::uint8_t body_id, std::uint8_t table_flags) noexcept {
    Fit f = Derive(body_id, table_flags);
    const Row* r = FindRow(body_id);
    if (!r) return f;
    f.derived = false;
    if (r->head == Head::fragile) {
        f.head_row = true;
        for (int i = 0; i < kItems; ++i)
            for (int k = 0; k < 3; ++k) f.head[i][k] = kFragileHead[i][k];
    }
    f.cover = r->cover;
    if (r->odra) f.odra = r->odra;
    f.hoodless = r->hoodless;
    f.feet = r->feet;
    return f;
}

// GitHub #34: is Sam's raised rain hood drawn on this body? Always with hood_suit_only=0 (v1.0.6: on every body); else only
// on a porter-suit body.
constexpr bool HoodDrawn(const Fit& f, bool suit_only) noexcept { return !suit_only || f.porter_suit; }

// Does the hat the game hides under Sam's raised hood stay on this body (section 26.8, partner_gear.cpp ReadHoodHat)? On a
// body without a hood of its own drawn: Fragile's rows (`hoodless`), and with hood_suit_only=1 every body without a porter
// suit (no hood is drawn on it, so his hat stays on in the rain). Never a hat the body's own head covers (`cover` with
// head_cover on): that hat is not worn on it at all.
constexpr bool HatInRain(const Fit& f, bool suit_only, bool cover_on) noexcept {
    if (cover_on && (f.cover & kCoverHats)) return false;
    return f.hoodless || !HoodDrawn(f, suit_only);
}

// Is head item `item` (0..7) hidden on this body: glasses items 0..3, hats 4..7.
constexpr bool Covers(const Fit& f, int item) noexcept {
    if (item < 0 || item >= kItems) return false;
    return (f.cover & (item >= kFirstCap ? kCoverHats : kCoverGlasses)) != 0;
}

}  // namespace st::bodyfit
