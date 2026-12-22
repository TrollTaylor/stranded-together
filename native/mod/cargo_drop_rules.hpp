// r15 (B2, docs/coop-session.md "Her drop, any piece, at any distance"): cargo_drop, the pure part.
//
// The tester's report ("player 2 drops things but player one cant pick it up"): before this, the host's game made a real piece
// for her drop only when it was gear from her kit or named one of his pieces, and only within 120 m of his Sam (cargo_give's
// GiveDecide, read from her 1 Hz census). Everything else she put down stayed a collision-off prop in his world.
// With cargo_drop (both games, CAPS3 kCap3CargoDrop) her game says what she did, explicitly, and his game decides:
//   * PICK (BAG1 13, the guest to the host): she picked up a piece lying on her ground (her 4 Hz read of the ground pieces near
//     her Sam saw it become carried). The host answers with PICKED (BAG1 14): held (his piece hidden, his pick-up refused),
//     his_first (verdict 5: his piece was on his Sam / held already, or his ledger is full: her game deletes her copy and
//     posts one native line), not_his (no piece of his: the entry is hers), refused (story cargo, which her game refuses
//     anyway: cargo_story_lock). Her own made piece he never touched goes from his world (it came from hers).
//   * DROP (BAG1 18): a carried piece of hers became a ground piece and settled (0.05 m on two reads 250 ms apart, or 3 s for
//     a throw). The host moves his held piece there (the hold ends, the amount is only lowered, the condition copied), moves
//     the piece her proxy / copy names, or MAKES one there (CreateBaggage with condition, contents and amount) at any
//     distance; story cargo and her own order's cargo (a small order id, not bound to his piece) are refused (a prop).
//     DROPPED (BAG1 19) answers with his slot.
//   * GONE (BAG1 20): a carried piece left her holders without a drop (used, destroyed, delivered, deleted by the mod,
//     unknown). The host shows his held piece again (or, with cargo_gone_delete, deletes it for used / destroyed).
// Her PICK / DROP / GONE stay in her outbox until answered (resent every 2 s, across a link outage and her world epoch),
// each with a per-slot sequence; the host applies them in order and answers a duplicate from its record. Pure: no game
// reads, no sockets (world_cargo.cpp reads, moves, makes, deletes and sends).
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "cargo_rules.hpp"
#include "lost_take_rules.hpp"
#include "world_cargo_rules.hpp"

namespace st::droprules {

namespace W = st::wcargorules;
namespace L = st::lostrules;

// ---------------------------------------------------------------- the wire (BAG1, world cargo's link channel 6)
inline constexpr std::uint8_t kTypePick = 13, kTypeDrop = 18, kTypeDropped = 19, kTypeGone = 20;
inline constexpr std::size_t kPickSize = 36, kDropSize = 64, kDroppedSize = 24, kGoneSize = 20;

//   PICK (13): a = 1, b = 0; 8 u32 pick id, 12 u16 her slot, 14 u16 sid (0 unknown), 16 u32 NameCode, 20 f32x3 where it lay,
//   32 u8 case, 33 u8 contents, 34 u16 per-slot seq.                                                                     36 B
struct Pick {
    std::uint32_t id = 0;
    std::uint16_t her_idx = 0, sid = 0;
    std::uint32_t code = 0;
    float pos[3] = {};
    std::uint8_t kase = 0, contents = 0;
    std::uint16_t seq = 0;
};
inline std::size_t EncodePick(const Pick& m, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kPickSize || !m.id || !W::Finite3(m.pos)) return 0;
    using namespace W::detail;
    std::size_t at = 0;
    Head(out, at, static_cast<W::Type>(kTypePick), 1, 0);
    P32(out, at, m.id), P16(out, at, m.her_idx), P16(out, at, m.sid), P32(out, at, m.code);
    for (float v : m.pos) PF(out, at, v);
    P8(out, at, m.kase), P8(out, at, m.contents), P16(out, at, m.seq);
    return at;
}
inline bool DecodePick(const std::uint8_t* d, std::size_t size, Pick& m) noexcept {
    if (W::TypeOf(d, size) != kTypePick || size != kPickSize || d[6] != 1) return false;
    using namespace W::detail;
    std::size_t at = 8;
    Pick x;
    x.id = G32(d, at), x.her_idx = G16(d, at), x.sid = G16(d, at), x.code = G32(d, at);
    for (float& v : x.pos) v = GF(d, at);
    x.kase = G8(d, at), x.contents = G8(d, at), x.seq = G16(d, at);
    if (!x.id || !W::Finite3(x.pos)) return false;
    m = x;
    return true;
}

//   DROP (18): a = how, b = flags (1 bound: the sid names his piece); 8 u32 drop id, 12 u16 sid (0 hers), 14 u16 her slot,
//   16 u32 NameCode, 20 f32x3 place, 32 i16x4 rotation (a quaternion), 40 u8 case, 41 u8 contents, 42 u8 life, 43 u8 coat
//   (cargorules::CondByte, 0xFF unknown), 44 f32 amount (0: not a material), 48 u64 her order key, 56 u8 cargo slot, 57 u8
//   volume, 58 u16 per-slot seq, 60 u16 life duration, 62 u16 coat duration (the list item's, clipped).                 64 B
enum class How : std::uint8_t { put_down = 1, thrown = 2, unloaded = 3, off_carrier = 4, resettled = 5 };
inline const char* HowText(How h) noexcept {
    switch (h) {
        case How::put_down: return "put down";
        case How::thrown: return "thrown";
        case How::unloaded: return "unloaded from a vehicle";
        case How::off_carrier: return "taken off a carrier";
        case How::resettled: return "moved on the ground (re-settled)";
    }
    return "?";
}
inline constexpr std::uint8_t kDropBound = 1;
struct Drop {
    How how = How::put_down;
    std::uint8_t flags = 0;
    std::uint32_t id = 0;
    std::uint16_t sid = 0, her_idx = 0;
    std::uint32_t code = 0;
    float pos[3] = {};
    float q[4] = {0, 0, 0, 1};
    std::uint8_t kase = 0, contents = 0, life = cargorules::kCondUnknown, coat = cargorules::kCondUnknown;
    float amount = 0;
    std::uint64_t order = 0;
    std::uint8_t cargo_slot = 0, vol = 0;
    std::uint16_t seq = 0, life_dur = 0, coat_dur = 0;
};
inline std::uint16_t Clip16(std::uint32_t v) noexcept { return v > 0xFFFFu ? static_cast<std::uint16_t>(0xFFFFu) : static_cast<std::uint16_t>(v); }
inline std::size_t EncodeDrop(const Drop& m, std::uint8_t* out, std::size_t cap) noexcept {
    const std::uint8_t how = static_cast<std::uint8_t>(m.how);
    if (!out || cap < kDropSize || !m.id || how < 1 || how > 5 || (m.flags & ~kDropBound) || !W::Finite3(m.pos) || !std::isfinite(m.amount) || m.amount < 0)
        return 0;
    using namespace W::detail;
    std::size_t at = 0;
    Head(out, at, static_cast<W::Type>(kTypeDrop), how, m.flags);
    P32(out, at, m.id), P16(out, at, m.sid), P16(out, at, m.her_idx), P32(out, at, m.code);
    for (float v : m.pos) PF(out, at, v);
    for (float v : m.q) P16(out, at, static_cast<std::uint16_t>(QI(v)));
    P8(out, at, m.kase), P8(out, at, m.contents), P8(out, at, m.life), P8(out, at, m.coat);
    PF(out, at, m.amount);
    P32(out, at, static_cast<std::uint32_t>(m.order)), P32(out, at, static_cast<std::uint32_t>(m.order >> 32));
    P8(out, at, m.cargo_slot), P8(out, at, m.vol), P16(out, at, m.seq), P16(out, at, m.life_dur), P16(out, at, m.coat_dur);
    return at;
}
inline bool DecodeDrop(const std::uint8_t* d, std::size_t size, Drop& m) noexcept {
    if (W::TypeOf(d, size) != kTypeDrop || size != kDropSize) return false;
    const std::uint8_t how = d[6], fl = d[7];
    if (how < 1 || how > 5 || (fl & ~kDropBound)) return false;
    using namespace W::detail;
    std::size_t at = 8;
    Drop x;
    x.how = static_cast<How>(how), x.flags = fl;
    x.id = G32(d, at), x.sid = G16(d, at), x.her_idx = G16(d, at), x.code = G32(d, at);
    for (float& v : x.pos) v = GF(d, at);
    for (float& v : x.q) v = static_cast<float>(static_cast<std::int16_t>(G16(d, at))) / 32767.0f;
    x.kase = G8(d, at), x.contents = G8(d, at), x.life = G8(d, at), x.coat = G8(d, at);
    x.amount = GF(d, at);
    const std::uint32_t lo = G32(d, at), hi = G32(d, at);
    x.order = static_cast<std::uint64_t>(lo) | (static_cast<std::uint64_t>(hi) << 32);
    x.cargo_slot = G8(d, at), x.vol = G8(d, at), x.seq = G16(d, at), x.life_dur = G16(d, at), x.coat_dur = G16(d, at);
    if (!x.id || !W::Finite3(x.pos) || !std::isfinite(x.amount) || x.amount < 0) return false;
    if ((x.flags & kDropBound) && !x.sid) return false;
    m = x;
    return true;
}

//   DROPPED (19): a = verdict; 8 u32 drop id (a GONE's id for gone_noted), 12 u16 sid, 14 u16 his slot (0xFFFF none), 16 u32
//   NameCode, 20 u8 why, 21 pad 3.                                                                                       24 B
enum class Dropped : std::uint8_t { moved = 1, made = 2, refused = 3, already = 4, gone_noted = 5 };
enum class DropWhy : std::uint8_t { none = 0, story, her_order, his_has_it, full, failed, off, gone_shown, gone_deleted, gone_kept };
inline const char* DroppedText(Dropped v) noexcept {
    switch (v) {
        case Dropped::moved: return "his piece moved there";
        case Dropped::made: return "a real piece made there in his world";
        case Dropped::refused: return "refused (a prop in his world)";
        case Dropped::already: return "already answered";
        case Dropped::gone_noted: return "her GONE noted";
    }
    return "?";
}
inline const char* DropWhyText(DropWhy w) noexcept {
    switch (w) {
        case DropWhy::none: return "-";
        case DropWhy::story: return "story cargo (a body bag, a bomb, living cargo) is the host's";
        case DropWhy::her_order: return "the cargo of her own order (not relayed): stays a prop";
        case DropWhy::his_has_it: return "the piece it names is on his Sam or in his vehicle: never a second one";
        case DropWhy::full: return "his world is tracking too many shared pieces";
        case DropWhy::failed: return "the game's move / make did not take";
        case DropWhy::off: return "cargo_drop is off on the host";
        case DropWhy::gone_shown: return "his held piece shown again where it lay";
        case DropWhy::gone_deleted: return "his held piece deleted (used up / destroyed / delivered in her sandbox: the host pays)";
        case DropWhy::gone_kept: return "nothing of his to change";
    }
    return "?";
}
struct DroppedMsg {
    Dropped verdict = Dropped::refused;
    std::uint32_t id = 0;
    std::uint16_t sid = 0, host_idx = 0xFFFF;
    std::uint32_t code = 0;
    DropWhy why = DropWhy::none;
};
inline std::size_t EncodeDropped(const DroppedMsg& m, std::uint8_t* out, std::size_t cap) noexcept {
    const std::uint8_t v = static_cast<std::uint8_t>(m.verdict);
    if (!out || cap < kDroppedSize || !m.id || v < 1 || v > 5) return 0;
    using namespace W::detail;
    std::size_t at = 0;
    Head(out, at, static_cast<W::Type>(kTypeDropped), v, 0);
    P32(out, at, m.id), P16(out, at, m.sid), P16(out, at, m.host_idx), P32(out, at, m.code);
    P8(out, at, static_cast<std::uint8_t>(m.why)), P8(out, at, 0), P8(out, at, 0), P8(out, at, 0);
    return at;
}
inline bool DecodeDropped(const std::uint8_t* d, std::size_t size, DroppedMsg& m) noexcept {
    if (W::TypeOf(d, size) != kTypeDropped || size != kDroppedSize) return false;
    const std::uint8_t v = d[6];
    if (v < 1 || v > 5) return false;
    using namespace W::detail;
    std::size_t at = 8;
    DroppedMsg x;
    x.verdict = static_cast<Dropped>(v);
    x.id = G32(d, at), x.sid = G16(d, at), x.host_idx = G16(d, at), x.code = G32(d, at);
    const std::uint8_t w = G8(d, at);
    if (!x.id || w > static_cast<std::uint8_t>(DropWhy::gone_kept)) return false;
    x.why = static_cast<DropWhy>(w);
    m = x;
    return true;
}

//   GONE (20): a = reason; 8 u16 her slot, 10 u16 sid, 12 u32 NameCode, 16 u32 gone id.                                  20 B
enum class Gone : std::uint8_t { used = 1, destroyed = 2, delivered_him = 3, delivered_her = 4, ledger_spent = 5, deleted_mod = 6, unknown = 7 };
inline const char* GoneText(Gone g) noexcept {
    switch (g) {
        case Gone::used: return "used up";
        case Gone::destroyed: return "destroyed";
        case Gone::delivered_him: return "delivered for the host";
        case Gone::delivered_her: return "delivered in her sandbox";
        case Gone::ledger_spent: return "spent by the resource ledger";
        case Gone::deleted_mod: return "deleted by the mod (her pack restore)";
        case Gone::unknown: return "left her holders (reason unknown)";
    }
    return "?";
}
struct GoneMsg {
    Gone reason = Gone::unknown;
    std::uint16_t her_idx = 0, sid = 0;
    std::uint32_t code = 0, id = 0;
};
inline std::size_t EncodeGone(const GoneMsg& m, std::uint8_t* out, std::size_t cap) noexcept {
    const std::uint8_t r = static_cast<std::uint8_t>(m.reason);
    if (!out || cap < kGoneSize || !m.id || r < 1 || r > 7) return 0;
    using namespace W::detail;
    std::size_t at = 0;
    Head(out, at, static_cast<W::Type>(kTypeGone), r, 0);
    P16(out, at, m.her_idx), P16(out, at, m.sid), P32(out, at, m.code), P32(out, at, m.id);
    return at;
}
inline bool DecodeGone(const std::uint8_t* d, std::size_t size, GoneMsg& m) noexcept {
    if (W::TypeOf(d, size) != kTypeGone || size != kGoneSize) return false;
    const std::uint8_t r = d[6];
    if (r < 1 || r > 7) return false;
    using namespace W::detail;
    std::size_t at = 8;
    GoneMsg x;
    x.reason = static_cast<Gone>(r);
    x.her_idx = G16(d, at), x.sid = G16(d, at), x.code = G32(d, at), x.id = G32(d, at);
    if (!x.id) return false;
    m = x;
    return true;
}

// ---------------------------------------------------------------- the guest: her outbox (PICK / DROP / GONE until answered)
// Kept across a link outage and a change of her world epoch (the host answers a resend from its record); a message goes again
// every kOutRetryMs while the link is up; one older than kOutMaxAgeMs is dropped (logged by the caller).
inline constexpr unsigned kOutMax = 48;
inline constexpr double kOutRetryMs = 2000;
inline constexpr double kOutMaxAgeMs = 180000;
struct Out {
    bool used = false;
    std::uint8_t type = 0;  // kTypePick / kTypeDrop / kTypeGone
    std::uint32_t id = 0;
    std::uint16_t her_idx = 0;
    std::uint32_t code = 0;
    std::uint8_t bytes[kDropSize] = {};
    std::uint8_t len = 0;
    double first_ms = 0, sent_ms = -1e18;
    unsigned tries = 0;
};
struct Outbox {
    Out o[kOutMax];
    unsigned dropped = 0, overflow = 0;
    // A new message (its bytes copied); the oldest entry goes when every one is busy (counted).
    Out* Put(std::uint8_t type, std::uint32_t id, std::uint16_t her_idx, std::uint32_t code, const std::uint8_t* b, std::size_t n, double now) noexcept {
        if (!b || !n || n > kDropSize) return nullptr;
        Out* slot = nullptr;
        for (Out& x : o)
            if (!x.used) {
                slot = &x;
                break;
            }
        if (!slot) {
            slot = &o[0];
            for (Out& x : o)
                if (x.first_ms < slot->first_ms) slot = &x;
            ++overflow;
        }
        *slot = Out{};
        slot->used = true, slot->type = type, slot->id = id, slot->her_idx = her_idx, slot->code = code, slot->first_ms = now;
        std::memcpy(slot->bytes, b, n);
        slot->len = static_cast<std::uint8_t>(n);
        return slot;
    }
    // The answer for `id` came: the message leaves the outbox. False: not in it (a second answer).
    bool Answer(std::uint32_t id) noexcept {
        for (Out& x : o)
            if (x.used && x.id == id) return x = Out{}, true;
        return false;
    }
    // PICKED names no pick id: the oldest PICK for that slot and NameCode leaves the outbox (its id; 0: none waiting).
    std::uint32_t AnswerBy(std::uint8_t type, std::uint16_t her_idx, std::uint32_t code) noexcept {
        Out* best = nullptr;
        for (Out& x : o)
            if (x.used && x.type == type && x.her_idx == her_idx && x.code == code && (!best || x.first_ms < best->first_ms)) best = &x;
        if (!best) return 0;
        const std::uint32_t id = best->id;
        *best = Out{};
        return id;
    }
    // r22: a PICK of that NameCode within kTwinM of `at` waits for its answer: his piece there is the one she just picked up (never
    // "no copy of hers": cargo_spawn would make a second one).
    bool PickNear(std::uint32_t code, const float at[3]) const noexcept {
        Pick p;
        for (const Out& x : o)
            if (x.used && x.type == kTypePick && x.code == code && DecodePick(x.bytes, x.len, p) && W::Dist(p.pos, at) <= W::kTwinM) return true;
        return false;
    }
    bool Waiting(std::uint8_t type, std::uint16_t her_idx, std::uint32_t code) const noexcept {
        for (const Out& x : o)
            if (x.used && x.type == type && x.her_idx == her_idx && x.code == code) return true;
        return false;
    }
    // The next message due now (oldest first), or nullptr. Too old ones are dropped first (`dropped` counts them).
    Out* Due(double now) noexcept {
        Out* best = nullptr;
        for (Out& x : o) {
            if (!x.used) continue;
            if (now - x.first_ms > kOutMaxAgeMs) {
                x = Out{}, ++dropped;
                continue;
            }
            if (now - x.sent_ms < kOutRetryMs) continue;
            if (!best || x.first_ms < best->first_ms) best = &x;
        }
        return best;
    }
    unsigned Count() const noexcept {
        unsigned n = 0;
        for (const Out& x : o) n += x.used ? 1u : 0u;
        return n;
    }
    void Clear() noexcept {
        for (Out& x : o) x = Out{};
    }
};

// The per-slot sequence: `seq` is newer than `last` (16-bit, wrapping); a duplicate is the same, an older one is stale.
enum class SeqIs : std::uint8_t { fresh = 0, duplicate, stale };
inline SeqIs SeqOf(bool known, std::uint16_t last, std::uint16_t seq) noexcept {
    if (!known) return SeqIs::fresh;
    if (seq == last) return SeqIs::duplicate;
    const std::uint16_t d = static_cast<std::uint16_t>(seq - last);
    return d < 0x8000u ? SeqIs::fresh : SeqIs::stale;
}

// ---------------------------------------------------------------- the guest: her drop's settle rule
// A carried piece of hers that became a ground piece (no holder, not held) is read every 250 ms: settled when two reads in a row
// lie within kSettleM of each other, or kSettleMaxMs after it left her holders (a throw that rolls on).
inline constexpr double kSettleM = 0.05, kSettleMaxMs = 3000;
struct Settle {
    bool have = false;
    float last[3] = {};
    double t0 = 0;
};
inline bool SettleStep(Settle& s, const float pos[3], double now) noexcept {
    if (!s.have) {
        s.have = true, s.t0 = now;
        std::memcpy(s.last, pos, sizeof(s.last));
        return false;
    }
    const bool still = W::Dist(pos, s.last) <= kSettleM;
    std::memcpy(s.last, pos, sizeof(s.last));
    return still || now - s.t0 >= kSettleMaxMs;
}
// How it left her holders: thrown when it was in her hands and moved more than 1.5 m before it settled (a put-down lands at her
// feet), unloaded / off a carrier from her vehicle / carrier, else put down.
inline How HowOf(L::CarryWhere was, double travelled_m) noexcept {
    if (was == L::CarryWhere::vehicle) return How::unloaded;
    if (was == L::CarryWhere::carrier) return How::off_carrier;
    if (was == L::CarryWhere::hands && travelled_m > 1.5) return How::thrown;
    return How::put_down;
}
// A bound ground piece of hers (her DROP was answered moved / made) that moved more than this on the ground: DROP how = 5.
inline constexpr double kResettleM = 2.0;

// Why a carried piece left her holders without a drop (her own reads; the first that holds wins).
struct GoneIn {
    bool pack_window = false;  // gstate::PackApplyWindow(): the mod's own pack restore deleted it
    bool delivered = false;    // +0x204 bit 0x80 (her terminal took it)
    std::uint8_t last_life = cargorules::kCondUnknown;  // her last read of its contents life (CondByte)
    bool consumable = false;   // a kit consumable (give_rules' throwables / supplies / tools) whose slot went
    bool slot_gone = false;    // the slot is not in use with that NameCode any more
};
inline Gone GoneOf(const GoneIn& in) noexcept {
    if (in.pack_window) return Gone::deleted_mod;
    if (in.delivered) return Gone::delivered_her;
    // <= 1 % AND the slot went (r15 review fix: a worn piece she put in a locker / post box of her sandbox is still in use there:
    // unknown, his piece shown again, never deleted from his world)
    if (in.last_life != cargorules::kCondUnknown && in.last_life <= 2 && in.slot_gone) return Gone::destroyed;
    if (in.consumable && in.slot_gone) return Gone::used;
    return Gone::unknown;
}

// ---------------------------------------------------------------- the host: the ledger (192 shared pieces)
// One entry per piece of hers that a PICK / DROP / GONE named (her slot and NameCode), with his piece's slot and the state.
// r15 review fix: only a held entry (a live hold: the host's 250 ms sweep ends a held entry whose hold went) and a make not yet
// answered are pinned; a full ledger evicts an ended entry first, then the oldest unpinned one (hers / made entries carry no
// state the host needs later: her slot's give and hold do). When every entry is pinned the message is answered his_first (PICK,
// only when a piece of his exists) / refused (DROP) with the line "<host>'s world is tracking too many shared pieces".
// The per-slot sequence is compared only with a message of the same guest game process (the id's nonce, bits 16..30); her game
// numbers PICK / DROP from one counter per process, so a slot reused after her world changed never looks like a resend.
inline constexpr unsigned kLedgerMax = 192;
enum class St : std::uint8_t { free = 0, h_ground, h_carried, held, hers, made, ended };
inline const char* StText(St s) noexcept {
    switch (s) {
        case St::free: return "free";
        case St::h_ground: return "his piece on his ground";
        case St::h_carried: return "carried by him";
        case St::held: return "held for her";
        case St::hers: return "hers only";
        case St::made: return "made in his world for her drop";
        case St::ended: return "ended";
    }
    return "?";
}
inline bool Pinned(St s) noexcept { return s == St::held; }
inline constexpr std::uint32_t kNonceMask = 0x7FFF0000u;  // world_cargo_rules NextRequestId: the per-process nonce
struct Entry {
    St st = St::free;
    std::uint16_t her_idx = 0, sid = 0;
    std::uint32_t code = 0;
    int host_idx = -1;
    bool seq_known = false;
    std::uint16_t seq = 0;
    std::uint32_t nonce = 0;  // the newest message's id & kNonceMask (her game process)
    double t_ms = 0;
    // the answer to the newest message (a duplicate gets it again)
    std::uint32_t ans_id = 0;
    std::uint8_t ans_type = 0, ans_verdict = 0, ans_why = 0;
    float at[3] = {};
};
// A make whose DROPPED has not gone yet stays too (DropMade answers it).
inline bool PinnedEntry(const Entry& x) noexcept {
    return Pinned(x.st) || (x.st == St::made && x.ans_type == kTypeDropped && x.ans_verdict == 0);
}
// The entry's sequence counts for a message only when both come from the same game process of hers.
inline bool SameSender(const Entry& e, std::uint32_t id) noexcept { return e.seq_known && e.nonce == (id & kNonceMask); }
// Her PICK against the entry: a resend (answered from the record), stale (older than the slot's newest message) or new.
// `hold_now`: a hold exists for her slot now. A recorded 'held' is repeated only while that hold exists (it can end outside a
// message: a re-check, a link drop past its grace, his reload); else the PICK is decided again.
enum class Resend : std::uint8_t { no = 0, again, stale };
inline Resend PickResend(const Entry* e, std::uint32_t id, std::uint16_t seq, bool hold_now, std::uint8_t picked_type, std::uint8_t held_verdict) noexcept {
    if (!e || !SameSender(*e, id) || e->ans_type != picked_type) return Resend::no;
    const SeqIs s = SeqOf(true, e->seq, seq);
    if (s == SeqIs::duplicate || (s == SeqIs::stale && e->ans_id == id)) return (e->ans_verdict == held_verdict && !hold_now) ? Resend::no : Resend::again;
    return s == SeqIs::stale ? Resend::stale : Resend::no;
}
inline bool DropStale(const Entry* e, std::uint32_t id, std::uint16_t seq) noexcept {
    return e && SameSender(*e, id) && SeqOf(true, e->seq, seq) == SeqIs::stale;
}
struct Ledger {
    Entry e[kLedgerMax];
    unsigned evicted = 0, full = 0;
    Entry* Find(std::uint16_t her_idx, std::uint32_t code) noexcept {
        for (Entry& x : e)
            if (x.st != St::free && x.her_idx == her_idx && x.code == code) return &x;
        return nullptr;
    }
    Entry* ByHost(int host_idx, std::uint32_t code) noexcept {
        if (host_idx < 0) return nullptr;
        for (Entry& x : e)
            if (x.st != St::free && x.st != St::ended && x.host_idx == host_idx && x.code == code) return &x;
        return nullptr;
    }
    Entry* ById(std::uint32_t id) noexcept {
        if (!id) return nullptr;
        for (Entry& x : e)
            if (x.st != St::free && x.ans_id == id) return &x;
        return nullptr;
    }
    // A free entry for (her_idx, code): a free one, else an ended one, else the oldest unpinned one (evicted); nullptr: full.
    Entry* New(std::uint16_t her_idx, std::uint32_t code, double now) noexcept {
        Entry* slot = nullptr;
        for (Entry& x : e)
            if (x.st == St::free) {
                slot = &x;
                break;
            }
        if (!slot)
            for (Entry& x : e)
                if (x.st == St::ended && (!slot || x.t_ms < slot->t_ms)) slot = &x;
        if (!slot) {
            for (Entry& x : e)
                if (!PinnedEntry(x) && (!slot || x.t_ms < slot->t_ms)) slot = &x;
            if (slot) ++evicted;
        }
        if (!slot) {
            ++full;
            return nullptr;
        }
        *slot = Entry{};
        slot->st = St::ended, slot->her_idx = her_idx, slot->code = code, slot->t_ms = now;
        return slot;
    }
    Entry* Get(std::uint16_t her_idx, std::uint32_t code, double now) noexcept {
        Entry* x = Find(her_idx, code);
        return x ? x : New(her_idx, code, now);
    }
    unsigned Count(St s) const noexcept {
        unsigned n = 0;
        for (const Entry& x : e) n += x.st == s ? 1u : 0u;
        return n;
    }
    unsigned Used() const noexcept {
        unsigned n = 0;
        for (const Entry& x : e) n += x.st != St::free ? 1u : 0u;
        return n;
    }
    void Clear() noexcept {
        for (Entry& x : e) x = Entry{};
    }
};

// ---------------------------------------------------------------- the host: his loose pieces before his cargo menu (r22, B)
// While a cargo menu of his is up, its pieces have no place in the world (the menu's own space), his census is empty and the table
// has lost his slots: her PICK of one of them found nothing ("hers only": two pieces). His loose pieces near him are remembered once
// a second while NO menu is up; under one her PICK finds his piece by where it lay before. The slot must still hold the same piece:
// the same cargo id (+0x18, unique) and NameCode.
struct MenuLay {
    int idx = -1;             // his slot
    std::uint32_t code = 0;
    std::uint64_t cid = 0;
    float at[3] = {};
    std::uint16_t sid = 0;    // the table's session id then (0 none)
};
inline constexpr unsigned kMenuLayMax = 256;
struct MenuMemory {
    MenuLay e[kMenuLayMax];
    unsigned n = 0;
    void Clear() noexcept { n = 0; }
    bool Put(const MenuLay& x) noexcept {
        if (n >= kMenuLayMax || x.idx < 0 || !x.code || !W::Finite3(x.at)) return false;
        e[n++] = x;
        return true;
    }
    // The remembered piece in that slot now (its live cargo id and NameCode agree), or nullptr.
    const MenuLay* At(int idx, std::uint32_t code, std::uint64_t cid) const noexcept {
        for (unsigned i = 0; i < n; ++i)
            if (e[i].idx == idx && e[i].code == code && e[i].cid == cid) return &e[i];
        return nullptr;
    }
    // The remembered piece of that session id (her copy's), wherever hers lies now: it may have rolled away from his. `ok` as below.
    template <class F>
    const MenuLay* BySid(std::uint16_t sid, std::uint32_t code, F ok) const noexcept {
        for (unsigned i = 0; sid && i < n; ++i)
            if (e[i].sid == sid && e[i].code == code && ok(e[i])) return &e[i];
        return nullptr;
    }
    // The nearest remembered piece of that NameCode within kTwinM of `at` that `ok` accepts (the caller reads its slot now: the same
    // piece, not held for her, not another give's, not order cargo).
    template <class F>
    const MenuLay* Near(std::uint32_t code, const float at[3], F ok) const noexcept {
        const MenuLay* best = nullptr;
        double bd = W::kTwinM;
        for (unsigned i = 0; i < n; ++i) {
            if (e[i].code != code) continue;
            const double d = W::Dist(e[i].at, at);
            if (d <= bd && ok(e[i])) bd = d, best = &e[i];
        }
        return best;
    }
};

// ---------------------------------------------------------------- the host: her PICK
enum class PickDo : std::uint8_t {
    hold = 0,   // his piece lies on his ground: held for her (hidden, his pick-up refused)
    his_first,  // his piece is on his Sam / in his vehicle / held for another slot of hers, or the ledger is full: her copy goes
    not_his,    // no piece of his: hers only
    unmake,     // her own made piece he never touched: deleted from his world; hers only
    claim,      // his ORDER cargo: the hand-over's claim as before (her proxy)
    refuse,     // story cargo (her game refuses the pick-up itself with cargo_story_lock)
    again,      // a resend of a PICK already answered: the same answer
};
inline const char* PickDoText(PickDo d) noexcept {
    switch (d) {
        case PickDo::hold: return "his piece held for her";
        case PickDo::his_first: return "his first";
        case PickDo::not_his: return "hers only (no piece of his)";
        case PickDo::unmake: return "her own made piece deleted from his world (hers only)";
        case PickDo::claim: return "his order cargo: the hand-over's claim";
        case PickDo::refuse: return "refused (story cargo)";
        case PickDo::again: return "answered before";
    }
    return "?";
}
struct PickIn {
    bool story = false;          // StoryOf(case, contents) of his piece (or of her PICK when his is not read)
    bool made_untouched = false; // the ledger's made entry for her slot, his made piece still lying where it was made
    bool found = false;          // a piece of his for it (the ledger's, the table's, or the far search)
    W::Where his = W::Where::unknown;
    bool held_other = false;     // his piece is held already for another slot of hers
    bool held_same = false;      // ... for this slot (a resend after the answer was lost)
    bool order = false;          // his piece is order cargo (r22: lostrules::OrderBlocksHold of its order key +0xB0)
    bool menu_lay = false;       // r22 (B): his cargo menu is up, the piece lay loose before it (MenuMemory) and no delivery took it: it
                                 // counts as lying whatever the menu's preview does with it now (after the menu the hold's step reads it);
                                 // never for order cargo
    bool full = false;           // no ledger entry could be had
    bool duplicate = false;      // the per-slot sequence says a resend
};
inline PickDo PickDecide(const PickIn& in) noexcept {
    if (in.duplicate) return PickDo::again;
    if (in.story) return PickDo::refuse;
    if (in.made_untouched) return PickDo::unmake;
    if (in.held_same) return PickDo::hold;
    // r15 review fix: no piece of his (or his piece is nowhere known): hers only, also with a full ledger (deleting her copy when
    // he has nothing would lose the piece from both worlds)
    if (!in.found) return PickDo::not_his;
    const W::Where his = in.menu_lay && !in.order ? W::Where::ground : in.his;
    if (his == W::Where::on_sam || his == W::Where::shared_vehicle || his == W::Where::other || in.held_other) return PickDo::his_first;
    if (!W::LiesThere(his)) return PickDo::not_his;  // r20: `away` (no entity now) lies there: held, never "his first"
    if (in.order) return PickDo::claim;
    if (in.full) return PickDo::his_first;
    return PickDo::hold;
}

// ---------------------------------------------------------------- the host: her DROP
enum class DropDo : std::uint8_t {
    move_held = 0,  // his piece held for her: moved to her drop and shown (the hold ends)
    move_his,       // the piece her proxy / copy names lies on his ground: moved there
    again,          // his piece already lies at her earlier drop for this slot (made or moved): put at the new place
    make,           // a real piece made there
    refuse,         // a prop (DropWhy says why)
    duplicate,      // a resend: the same answer
};
inline const char* DropDoText(DropDo d) noexcept {
    switch (d) {
        case DropDo::move_held: return "his held piece moved there and shown";
        case DropDo::move_his: return "the piece it names moved there";
        case DropDo::again: return "his piece put at the new place again";
        case DropDo::make: return "a real piece made there";
        case DropDo::refuse: return "refused";
        case DropDo::duplicate: return "answered before";
    }
    return "?";
}
struct DropIn {
    bool on = true;              // cargo_drop on the host (and its sites)
    bool duplicate = false;
    bool story = false;          // StoryOf(case, contents)
    bool held = false;           // a hold for her slot / sid
    bool taken = false;          // r22: a TAKE for her slot is on its way (he has his piece): her copy goes, never a second piece made
    bool lying_for_slot = false; // a give for her slot whose piece of his still lies on his ground
    bool bound = false;          // her DROP names his piece (sid) and his table / ledger has its slot
    W::Where his = W::Where::unknown;  // that piece, read now
    bool her_order = false;      // not bound and a small order id (cargorules::OrderIdOf): her own order's cargo
    bool full = false;
    bool can_make = true;        // CreateBaggage's byte checks and the manager
};
inline DropDo DropDecide(const DropIn& in, DropWhy* why) noexcept {
    DropWhy w = DropWhy::none;
    DropDo d = DropDo::make;
    if (in.duplicate) d = DropDo::duplicate;
    else if (!in.on) d = DropDo::refuse, w = DropWhy::off;
    else if (in.story) d = DropDo::refuse, w = DropWhy::story;
    else if (in.held) d = DropDo::move_held;
    else if (in.taken) d = DropDo::refuse, w = DropWhy::his_has_it;
    else if (in.lying_for_slot) d = DropDo::again;
    else if (in.bound && W::LiesThere(in.his)) d = DropDo::move_his;  // r20: `away` too (the move waits for its entity)
    else if (in.bound && (in.his == W::Where::on_sam || in.his == W::Where::shared_vehicle || in.his == W::Where::other)) d = DropDo::refuse, w = DropWhy::his_has_it;
    else if (in.her_order) d = DropDo::refuse, w = DropWhy::her_order;
    else if (in.full) d = DropDo::refuse, w = DropWhy::full;
    else if (!in.can_make) d = DropDo::refuse, w = DropWhy::failed;
    if (why) *why = w;
    return d;
}
// r20 (cargo_hold_menu): her DROP waits (nothing decided, nothing answered, her hold pinned) while a cargo menu of his is up, when
// it concerns a piece of his: held for her, lying for her slot, or named by it. The menu's previews put pieces on his Sam and
// back, so a decision there could say "he has it" or make a second piece. A drop of her own cargo makes a new piece: no wait.
inline constexpr bool DropWaitsForMenu(bool menu_up, bool held, bool give_lying, bool bound) noexcept { return menu_up && (held || give_lying || bound); }
// r20: his piece has no entity (`away`): the move waits for it at most kAwayWaitMs, then goes with the game's setter all the same
// (it writes the place without an entity: a piece far from his Sam has none until he comes near, and she may have put hers down
// next to him).
inline constexpr double kAwayWaitMs = 10000;
inline constexpr bool AwayWaits(bool away, double first_ms, double now) noexcept { return away && (first_ms < 0 || now - first_ms < kAwayWaitMs); }

// Her drop's amount on his piece: only ever lowered (she spent some), never raised; a made piece takes hers, at most the amount
// his game gave the fresh piece (r15 review fix: never more than a real piece of that material holds). -1: leave it.
inline double AmountFor(bool made, double his, double hers) noexcept {
    if (!(hers > 0) || !std::isfinite(hers)) return -1;
    if (made) return his > 0 ? (hers < his ? hers : his) : -1;
    if (!(his > 0)) return -1;
    return hers < his - 1e-3 ? hers : -1;
}

// ---------------------------------------------------------------- the host: her GONE
enum class GoneDo : std::uint8_t { show = 0, remove, nothing, job };
// `gone_delete` the host's cargo_gone_delete; `online` his piece's +0x204 bit 0x800000 (made from server data: never deleted,
// its delete would be reported by otgc_delete_wasted_baggages' path); `held` a hold exists for it.
// r15 B3 (delivery_lost=2, `sandbox_lost`): her sandbox delivered her copy of a piece he holds for her (GONE delivered_her):
// his held piece is deleted (exactly one delivery), unless it was made from server data (shown again).
// r16 (B3, delivery_lost=3, `lost_job`): instead of the delete, his game delivers his held piece (delivery.cpp's lost job: his
// own lost-cargo order made by the game's own handler, the terminal path at its point): `job`. Its fallbacks (the job refused
// or failed before his piece was taken) show his piece again where it lay; it is never deleted. An online piece: shown again.
inline GoneDo GoneDecide(Gone r, bool held, bool gone_delete, bool online, bool sandbox_lost = false, bool lost_job = false) noexcept {
    if (!held) return GoneDo::nothing;
    if (r == Gone::delivered_him || r == Gone::ledger_spent) return GoneDo::nothing;  // his own paths consume / debit his piece
    if (gone_delete && !online && (r == Gone::used || r == Gone::destroyed)) return GoneDo::remove;
    if (sandbox_lost && !online && r == Gone::delivered_her) return lost_job ? GoneDo::job : GoneDo::remove;
    return GoneDo::show;
}
// r20 review fix: her GONE too: a `show`, `remove` or `job` would end or change the hold of a piece his menu may be working on.
// `his_now`: he has the held piece (his Sam, a vehicle, another carrier): the hold's own step reads that first.
inline constexpr bool GoneWaits(GoneDo d, bool menu_up, bool his_now) noexcept { return d != GoneDo::nothing && (menu_up || his_now); }
// Her GONE (kept, or sent again) is older than the newest PICK / DROP answered for that slot and NameCode: it is about the piece
// that was there before, never about what she holds now. Both ids from one game process of hers (the nonce).
inline bool GoneStale(const Entry* e, std::uint32_t id) noexcept {
    return e && e->ans_id && (e->ans_id & kNonceMask) == (id & kNonceMask) &&
           SeqOf(true, static_cast<std::uint16_t>(e->ans_id), static_cast<std::uint16_t>(id)) == SeqIs::stale;
}
// Her messages kept in his game while his cargo menu is up, run again every second until they are decided (her outbox gives one up
// after 180 s). One per id. Room for one per held piece and for more than her whole outbox: before the r20 review it was 16, and
// with more waiting the holds without one ended with `show` after a long menu: two pieces.
inline constexpr unsigned kMenuWaitMax = 64;
inline constexpr double kMenuWaitEveryMs = 1000;
static_assert(kMenuWaitMax >= L::kHoldMax && kMenuWaitMax >= kOutMax, "every held piece's and every outbox message fits");
template <class M>
struct MenuWaitList {
    struct Slot {
        bool used = false;
        M m;
        double first_ms = 0, next_ms = 0;
    };
    Slot e[kMenuWaitMax];
    unsigned kept = 0, ran = 0, full = 0;
    // False: no room (counted). A message kept already only takes the newer bytes.
    bool Keep(const M& m, double now) noexcept {
        Slot* s = nullptr;
        for (Slot& x : e)
            if (x.used && x.m.id == m.id) return x.m = m, true;
        for (Slot& x : e)
            if (!s && !x.used) s = &x;
        if (!s) return ++full, false;
        *s = Slot{};
        s->used = true, s->m = m, s->first_ms = now, s->next_ms = now + kMenuWaitEveryMs;
        ++kept;
        return true;
    }
    void Forget(std::uint32_t id) noexcept {  // decided by another copy of it (her resend)
        for (Slot& x : e)
            if (x.used && x.m.id == id) x = Slot{};
    }
    unsigned Count() const noexcept {
        unsigned n = 0;
        for (const Slot& x : e) n += x.used ? 1u : 0u;
        return n;
    }
    void Clear() noexcept {
        for (Slot& x : e) x = Slot{};
    }
};

// ---------------------------------------------------------------- the guest: guest_pack_clean's choice
// At her first in-world load of the session with no stored pack, after the host's CAPS3 say kCap3CargoDrop (never on a second
// guest): each piece on her Sam is kept (her kit: give_rules' list; a held pick-up or a proxy; order cargo, which
// cargo_strip handles; story cargo) or deleted (her copy of his pack: materials, cases, lost cargo he still carries).
enum class PackDo : std::uint8_t { keep_kit = 0, keep_held, keep_order, keep_story, remove };
inline PackDo PackChoice(bool kit, bool held_or_proxy, cargorules::Verdict v, bool story) noexcept {
    if (held_or_proxy) return PackDo::keep_held;
    if (story) return PackDo::keep_story;
    if (v == cargorules::Verdict::order || v == cargorules::Verdict::hazard) return PackDo::keep_order;
    if (kit) return PackDo::keep_kit;
    return PackDo::remove;
}
enum class PackGate : std::uint8_t { run = 0, off, not_guest, second_guest, stored_pack, no_peer_bit, done };
inline PackGate PackGateOf(bool on, bool guest, bool first_guest, bool stored, bool peer_drop, bool done) noexcept {
    if (!on) return PackGate::off;
    if (!guest) return PackGate::not_guest;
    if (!first_guest) return PackGate::second_guest;
    if (done) return PackGate::done;
    if (stored) return PackGate::stored_pack;
    if (!peer_drop) return PackGate::no_peer_bit;
    return PackGate::run;
}

// ---------------------------------------------------------------- the guest: cargo_story_lock's choice
// Her move of a list of pieces into a slot (the game's can-move check): refused when the slot is her Sam's carrier and a piece
// is story cargo lying on her ground (a pick-up). Every other move goes to the game.
inline bool StoryLockRefuses(std::uint8_t dst_carrier, bool any_story_on_ground) noexcept {
    return dst_carrier == W::kCarrierSam && any_story_on_ground;
}

// ---------------------------------------------------------------- the native lines (her screen; nativeui::PostFrom)
inline void LineHisFirst(const char* host, char* out, std::size_t cap) noexcept {
    if (out && cap) std::snprintf(out, cap, "%s picked that up first", host && *host ? host : "The host");
}
inline void LineFull(const char* host, char* out, std::size_t cap) noexcept {
    if (out && cap) std::snprintf(out, cap, "%s's world is tracking too many shared pieces", host && *host ? host : "The host");
}
inline void LineStory(const char* host, char* out, std::size_t cap) noexcept {
    if (out && cap) std::snprintf(out, cap, "Only %s can carry this cargo", host && *host ? host : "the host");
}
inline void LineStore(const char* host, char* out, std::size_t cap) noexcept {
    if (out && cap) std::snprintf(out, cap, "Cargo you share with %s can't go in there yet", host && *host ? host : "the host");
}

}  // namespace st::droprules
