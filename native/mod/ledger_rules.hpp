// Round 42 (M8 G63, docs/coop-session.md "The host pays for what she spends"): the resource ledger, the pure part. No game
// memory, no Windows: unit-tested in tests/ledger_rules_tests.cpp. The game side is res_ledger.cpp.
//
// The guest (host_save=1) plays a copy of the host's world: every load of his save gives her his chiral crystals and his
// carried materials again, so what she paid at a structure's terminal (crystals, resins, metals, ceramics, chemicals,
// special alloys) refilled at her next load. The user's decision (2026-12-04): the HOST PAYS. Each payment she makes in her
// sandbox goes to the host as a spend record (LDG1, a spend id = her game's nonce + a sequence number, resent until he
// answers); his game applies each id ONCE through the game's own paths (crystals: AddChiralCrystalCount with a negative
// count; material / PCC pieces: the game's DeleteBaggage of the matching pieces his Sam carries), never below zero (what he
// does not have is the shortfall, logged), and answers (LDG1 ack). His next save carries the debit, so her stock follows his
// at her next load. With guest_kit=1 her PCCs are her own kit (G62: never refilled), so a PCC she builds with is not paid
// for by the host (no duplicate to remove).
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace st::ledgerrules {

// ---------------------------------------------------------------- the resources
// 0..5 the game's material order (the contribution's m[6], world_rules.hpp; the DSGameRawMaterialtListItem +0x48 index),
// 6 PCC pieces (not a material: a PCC she built with).
inline constexpr int kMats = 6, kRes = 7, kPcc = 6;
inline const char* ResName(int i) noexcept {
    static const char* const kNames[kRes] = {"chiral crystals", "resins", "metals", "ceramics", "chemicals", "special alloys", "PCC"};
    return i >= 0 && i < kRes ? kNames[i] : "?";
}
inline constexpr std::uint32_t kPcc1 = 386219546u, kPcc2 = 1701756185u;  // PCC (Lv. 1) / (Lv. 2) (give_rules.hpp)
inline bool IsPcc(std::uint32_t code) noexcept { return code == kPcc1 || code == kPcc2; }

// ---------------------------------------------------------------- session.ini resource_ledger
// 1 (default): the host pays (her spend is sent, his game debits it); 0: off (her spend stays free, as before G63).
enum class Mode : int { off = 0, host_pays = 1 };
inline Mode ModeOf(int v) noexcept { return v == 0 ? Mode::off : Mode::host_pays; }
inline const char* ModeName(Mode m) noexcept { return m == Mode::off ? "off" : "the host pays"; }
inline bool ParseMode(const std::string& v, int* out) noexcept {
    if (v.size() != 1 || (v[0] != '0' && v[0] != '1')) return false;
    if (out) *out = v[0] - '0';
    return true;
}

// Who takes part. The guest sends: only the host_save=1 guest on her redirected sandbox (what she spends is her copy of his
// stock). The host pays: only a host_save=1 host (his real save: the one sanctioned write of M8, through the game's own
// paths). nullptr = on, else why off.
inline const char* Gate(int role, bool host_save, bool saves_redirected, Mode m) noexcept {
    if (m == Mode::off) return "resource_ledger=0";
    if (role != 1 && role != 2) return "not a co-op session";
    if (!host_save) return "host_save=0: each player spends from their own save";
    if (role == 2 && !saves_redirected) return "her saves are not redirected (never on a real save)";
    return nullptr;
}

// ---------------------------------------------------------------- what she spent
// Round 45 (M10 G80 phase B, the user's decision (b)): `road` is her auto-paver devote, a request to the host: his game
// applies it to his paver of the same id (road_rules.hpp DecideDevote / ClampDevote) and pays it like a contribution, or
// refuses it (nothing applied, nothing debited). Sent only to a host whose scene CAPS says kCap2Roads.
enum class Kind : std::uint8_t { contribution = 1, repair = 2, pcc = 3, test = 4, road = 5 };
inline const char* KindName(Kind k) noexcept {
    switch (k) {
        case Kind::contribution: return "a contribution";
        case Kind::repair: return "a repair";
        case Kind::pcc: return "a PCC build";
        case Kind::test: return "a test spend";
        case Kind::road: return "a road contribution";
    }
    return "?";
}
inline bool KindOk(std::uint8_t k) noexcept { return k >= 1 && k <= 5; }

inline constexpr int kMaxPieces = 8;
struct Piece {
    std::uint32_t idx = 0, code = 0;  // her baggage index (the host's, when his world loaded the same save) and NameCode
    std::uint8_t res = 0;             // 0..5 a material, 6 a PCC
    float amount = 0;                 // the piece's amount (+0x100); 1 for a PCC
};
// Kind::road: which auto-paver (the Stage id is the same in both worlds: her world loaded his save).
struct RoadRef {
    std::uint32_t paver = 0;  // cp+0x30
    std::int32_t road = -1;   // cp+0x520
    float pos[3] = {};        // cp+0x40 (the guard: his paver of that id must stand there)
};
struct Spend {
    std::uint32_t nonce = 0, seq = 0;  // the spend id
    Kind kind = Kind::contribution;
    std::uint8_t flags = 0;            // kFlagRetry, kFlagDev
    std::int32_t a[kRes] = {};         // what she spent of each resource
    Piece p[kMaxPieces];
    int n = 0;
    RoadRef road;                      // Kind::road only
};
inline constexpr std::uint8_t kFlagRetry = 1, kFlagDev = 2;

// The pieces of one payment, read in the commit (the request's list: whole pieces), against the amounts the game applied
// (m[1..5] is their sum by material; m[0] the crystals, not pieces): true when every material's sum matches within 1 (the
// list was read right).
inline bool PiecesMatchAmounts(const Piece* p, int n, const std::int32_t (&m)[kMats]) noexcept {
    double sum[kMats] = {};
    for (int i = 0; i < n; ++i) {
        if (p[i].res >= kMats) return false;
        sum[p[i].res] += p[i].amount;
    }
    for (int i = 1; i < kMats; ++i)
        if (std::fabs(sum[i] - m[i]) > 1.0) return false;
    return true;
}
inline bool AnySpent(const std::int32_t (&a)[kRes]) noexcept {
    for (int i = 0; i < kRes; ++i)
        if (a[i] > 0) return true;
    return false;
}

// ---------------------------------------------------------------- LDG1 (channel 6; only to a game whose SCN1 HELLO says kCapLedger)
// spend (guest -> host): 0 "LDG1", 4 type 1, 5 kind, 6 flags, 7 n pieces, 8 u32 nonce, 12 u32 seq, 16 i32 a[7], 44 n x 16 B
//   pieces {u32 idx, u32 code, u8 res, u8 0, u16 0, f32 amount}; Kind::road (round 45) then 20 B {u32 paver, i32 road, f32 x,
//   y, z}
// ack (host -> guest):  0 "LDG1", 4 type 2, 5 result, 6 flags, 7 why (0; round 45: a refused road devote's
//   road_rules.hpp DevoteWhy), 8 u32 nonce, 12 u32 seq, 16 i32 paid[7], 44 i32 short[7], 72 i32 his crystals after (-1 unknown);
//   flags & kAckRoad (round 45, the answer to a road devote) then 32 B {u32 paver, u32 his level after, i32 his paver's
//   invested after[6]}
inline constexpr std::size_t kSpendHead = 44, kPieceSize = 16, kRoadTail = 20, kSpendMax = kSpendHead + kMaxPieces * kPieceSize + kRoadTail, kAckSize = 76,
                             kAckRoadTail = 32, kAckRoadSize = kAckSize + kAckRoadTail;
inline constexpr std::size_t kMaxSize = kSpendMax;  // 192 (link.hpp kLedgerMax)
inline constexpr std::uint8_t kTypeSpend = 1, kTypeAck = 2;
inline constexpr std::uint8_t kAckRoad = 4;  // ack flags: the answer to a road devote (the 32-byte tail follows)
inline constexpr std::uint8_t kMaxWhy = 15;  // ack byte 7 (road_rules.hpp kDevoteWhyMax fits)
enum class Result : std::uint8_t { applied = 1, seen = 2, off = 3, refused = 4 };
inline const char* ResultName(Result r) noexcept {
    switch (r) {
        case Result::applied: return "applied";
        case Result::seen: return "seen before (not debited again)";
        case Result::off: return "off (resource_ledger=0 or not a host_save host)";
        case Result::refused: return "refused";
    }
    return "?";
}
struct Ack {
    std::uint32_t nonce = 0, seq = 0;
    Result result = Result::applied;
    std::uint8_t flags = 0;  // kFlagRetry, kAckRoad
    std::uint8_t why = 0;    // a refused road devote: road_rules.hpp DevoteWhy
    std::int32_t paid[kRes] = {};
    std::int32_t short_[kRes] = {};
    std::int32_t crystals_after = -1;
    // kAckRoad: his paver after the apply (her follow load compares hers with it)
    std::uint32_t paver = 0, level_after = 0;
    std::int32_t inv_after[kMats] = {};
};
inline constexpr std::int32_t kMaxAmount = 1000000;

namespace wire {
inline void Put32(std::uint8_t* b, std::uint32_t v) {
    b[0] = static_cast<std::uint8_t>(v), b[1] = static_cast<std::uint8_t>(v >> 8), b[2] = static_cast<std::uint8_t>(v >> 16),
    b[3] = static_cast<std::uint8_t>(v >> 24);
}
inline std::uint32_t Get32(const std::uint8_t* b) {
    return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) | (static_cast<std::uint32_t>(b[2]) << 16) |
           (static_cast<std::uint32_t>(b[3]) << 24);
}
inline bool AmountOk(std::int32_t v) { return v >= 0 && v <= kMaxAmount; }
inline bool AmountOk(std::int32_t v, bool allow_minus_one) { return AmountOk(v) || (allow_minus_one && v == -1); }
}  // namespace wire

// The bytes written, 0 when it does not fit or a field is out of range.
inline std::size_t EncodeSpend(const Spend& s, std::uint8_t* out, std::size_t cap) {
    using namespace wire;
    if (!out || s.n < 0 || s.n > kMaxPieces || !KindOk(static_cast<std::uint8_t>(s.kind)) || (s.flags & ~(kFlagRetry | kFlagDev))) return 0;
    const bool road = s.kind == Kind::road;
    const std::size_t size = kSpendHead + static_cast<std::size_t>(s.n) * kPieceSize + (road ? kRoadTail : 0);
    if (cap < size) return 0;
    for (int i = 0; i < kRes; ++i)
        if (!AmountOk(s.a[i])) return 0;
    for (int i = 0; i < s.n; ++i)
        if (s.p[i].res >= kRes || !std::isfinite(s.p[i].amount) || s.p[i].amount < 0 || s.p[i].amount > kMaxAmount) return 0;
    if (road)
        for (float v : s.road.pos)
            if (!std::isfinite(v)) return 0;
    std::memset(out, 0, size);
    std::memcpy(out, "LDG1", 4);
    out[4] = kTypeSpend, out[5] = static_cast<std::uint8_t>(s.kind), out[6] = s.flags, out[7] = static_cast<std::uint8_t>(s.n);
    Put32(out + 8, s.nonce), Put32(out + 12, s.seq);
    for (int i = 0; i < kRes; ++i) Put32(out + 16 + 4 * i, static_cast<std::uint32_t>(s.a[i]));
    for (int i = 0; i < s.n; ++i) {
        std::uint8_t* b = out + kSpendHead + kPieceSize * i;
        Put32(b, s.p[i].idx), Put32(b + 4, s.p[i].code);
        b[8] = s.p[i].res;
        std::uint32_t u;
        std::memcpy(&u, &s.p[i].amount, 4);
        Put32(b + 12, u);
    }
    if (road) {
        std::uint8_t* t = out + kSpendHead + kPieceSize * static_cast<std::size_t>(s.n);
        Put32(t, s.road.paver), Put32(t + 4, static_cast<std::uint32_t>(s.road.road));
        for (int k = 0; k < 3; ++k) {
            std::uint32_t u;
            std::memcpy(&u, &s.road.pos[k], 4);
            Put32(t + 8 + 4 * k, u);
        }
    }
    return size;
}
inline bool DecodeSpend(const std::uint8_t* b, std::size_t n, Spend* s) {
    using namespace wire;
    if (!b || !s || n < kSpendHead || std::memcmp(b, "LDG1", 4) != 0 || b[4] != kTypeSpend) return false;
    if (!KindOk(b[5]) || (b[6] & ~(kFlagRetry | kFlagDev)) || b[7] > kMaxPieces) return false;
    const bool road = b[5] == static_cast<std::uint8_t>(Kind::road);
    if (n != kSpendHead + static_cast<std::size_t>(b[7]) * kPieceSize + (road ? kRoadTail : 0)) return false;
    Spend r;
    r.kind = static_cast<Kind>(b[5]), r.flags = b[6], r.n = b[7];
    r.nonce = Get32(b + 8), r.seq = Get32(b + 12);
    if (r.seq == 0) return false;
    for (int i = 0; i < kRes; ++i) {
        r.a[i] = static_cast<std::int32_t>(Get32(b + 16 + 4 * i));
        if (!AmountOk(r.a[i])) return false;
    }
    for (int i = 0; i < r.n; ++i) {
        const std::uint8_t* q = b + kSpendHead + kPieceSize * i;
        if (q[9] || q[10] || q[11] || q[8] >= kRes) return false;
        r.p[i].idx = Get32(q), r.p[i].code = Get32(q + 4), r.p[i].res = q[8];
        const std::uint32_t u = Get32(q + 12);
        std::memcpy(&r.p[i].amount, &u, 4);
        if (!std::isfinite(r.p[i].amount) || r.p[i].amount < 0 || r.p[i].amount > kMaxAmount) return false;
    }
    if (road) {
        const std::uint8_t* t = b + kSpendHead + kPieceSize * static_cast<std::size_t>(r.n);
        r.road.paver = Get32(t), r.road.road = static_cast<std::int32_t>(Get32(t + 4));
        for (int k = 0; k < 3; ++k) {
            const std::uint32_t u = Get32(t + 8 + 4 * k);
            std::memcpy(&r.road.pos[k], &u, 4);
            if (!std::isfinite(r.road.pos[k])) return false;
        }
    }
    *s = r;
    return true;
}
inline std::size_t EncodeAck(const Ack& a, std::uint8_t* out, std::size_t cap) {
    using namespace wire;
    const bool road = (a.flags & kAckRoad) != 0;
    const std::size_t size = road ? kAckRoadSize : kAckSize;
    if (!out || cap < size) return 0;
    const auto rv = static_cast<std::uint8_t>(a.result);
    if (rv < 1 || rv > 4 || (a.flags & ~(kFlagRetry | kAckRoad)) || a.why > kMaxWhy || (a.why && !road)) return 0;
    for (int i = 0; i < kRes; ++i)
        if (!AmountOk(a.paid[i]) || !AmountOk(a.short_[i])) return 0;
    if (!AmountOk(a.crystals_after, true)) return 0;
    if (road)
        for (int i = 0; i < kMats; ++i)
            if (!AmountOk(a.inv_after[i])) return 0;
    std::memset(out, 0, size);
    std::memcpy(out, "LDG1", 4);
    out[4] = kTypeAck, out[5] = rv, out[6] = a.flags, out[7] = a.why;
    Put32(out + 8, a.nonce), Put32(out + 12, a.seq);
    for (int i = 0; i < kRes; ++i) Put32(out + 16 + 4 * i, static_cast<std::uint32_t>(a.paid[i])), Put32(out + 44 + 4 * i, static_cast<std::uint32_t>(a.short_[i]));
    Put32(out + 72, static_cast<std::uint32_t>(a.crystals_after));
    if (road) {
        Put32(out + 76, a.paver), Put32(out + 80, a.level_after);
        for (int i = 0; i < kMats; ++i) Put32(out + 84 + 4 * i, static_cast<std::uint32_t>(a.inv_after[i]));
    }
    return size;
}
inline bool DecodeAck(const std::uint8_t* b, std::size_t n, Ack* a) {
    using namespace wire;
    if (!b || !a || n < kAckSize || std::memcmp(b, "LDG1", 4) != 0 || b[4] != kTypeAck) return false;
    if (b[5] < 1 || b[5] > 4 || (b[6] & ~(kFlagRetry | kAckRoad))) return false;
    const bool road = (b[6] & kAckRoad) != 0;
    if (n != (road ? kAckRoadSize : kAckSize) || b[7] > kMaxWhy || (b[7] && !road)) return false;
    Ack r;
    r.result = static_cast<Result>(b[5]), r.flags = b[6], r.why = b[7];
    r.nonce = Get32(b + 8), r.seq = Get32(b + 12);
    if (r.seq == 0) return false;
    for (int i = 0; i < kRes; ++i) {
        r.paid[i] = static_cast<std::int32_t>(Get32(b + 16 + 4 * i));
        r.short_[i] = static_cast<std::int32_t>(Get32(b + 44 + 4 * i));
        if (!AmountOk(r.paid[i]) || !AmountOk(r.short_[i])) return false;
    }
    r.crystals_after = static_cast<std::int32_t>(Get32(b + 72));
    if (!AmountOk(r.crystals_after, true)) return false;
    if (road) {
        r.paver = Get32(b + 76), r.level_after = Get32(b + 80);
        for (int i = 0; i < kMats; ++i) {
            r.inv_after[i] = static_cast<std::int32_t>(Get32(b + 84 + 4 * i));
            if (!AmountOk(r.inv_after[i])) return false;
        }
    }
    *a = r;
    return true;
}
// 1 spend, 2 ack, 0 neither (not LDG1 or too short).
inline int TypeOf(const std::uint8_t* b, std::size_t n) noexcept {
    if (!b || n < 8 || std::memcmp(b, "LDG1", 4) != 0) return 0;
    return b[4] == kTypeSpend ? 1 : b[4] == kTypeAck ? 2 : 0;
}

// ---------------------------------------------------------------- the host: each spend id once
// The ids the host applied (across link sessions, for the game's life) with the answer each got: a resend gets the same
// answer, never a second debit. The oldest is forgotten past kCap (her game resends only its newest unanswered ones: at most
// kMaxPending each, of up to seven guests).
class Applied {
public:
    static constexpr unsigned kCap = 1024;
    const Ack* Find(std::uint32_t nonce, std::uint32_t seq) const noexcept {
        for (unsigned i = 0; i < n_; ++i)
            if (ids_[i].nonce == nonce && ids_[i].seq == seq) return &ids_[i];
        return nullptr;
    }
    void Add(const Ack& a) noexcept {
        ids_[next_] = a;
        next_ = (next_ + 1) % kCap;
        if (n_ < kCap) ++n_;
    }
    unsigned Size() const noexcept { return n_; }

private:
    Ack ids_[kCap] = {};
    unsigned n_ = 0, next_ = 0;
};
// The spends that wait for his world, in the order they came, each with the guest (her slot) who gets the answer. The same spend is
// never in it twice: her resend over a new link session, maybe in another slot, only moves the answer there.
class SpendQueue {
public:
    static constexpr unsigned kCap = 32;
    static constexpr unsigned kAlone = 16;    // two players: what the one guest may have waiting
    static constexpr unsigned kPerGuest = 8;  // more players: what each may, so one of them never fills it for the others
    struct Item {
        Spend s;
        unsigned slot = 0;
    };
    enum class Put : std::uint8_t { queued, waiting, full };  // full: she sends it again
    Put Add(const Spend& s, unsigned slot, unsigned per_guest) noexcept {
        unsigned hers = 0;
        for (unsigned i = 0; i < n_; ++i) {
            if (q_[i].s.nonce == s.nonce && q_[i].s.seq == s.seq) {
                q_[i].slot = slot;
                return Put::waiting;
            }
            if (q_[i].slot == slot) ++hers;
        }
        if (n_ == kCap || hers >= per_guest) return Put::full;
        q_[n_].s = s;
        q_[n_++].slot = slot;
        return Put::queued;
    }
    bool Take(Item* out) noexcept {
        if (!n_) return false;
        *out = q_[0];
        for (unsigned i = 1; i < n_; ++i) q_[i - 1] = q_[i];
        --n_;
        return true;
    }
    unsigned Size() const noexcept { return n_; }

private:
    Item q_[kCap] = {};
    unsigned n_ = 0;
};

// ---------------------------------------------------------------- the host: what he pays
// Crystals: what he has, never below zero; the rest is the shortfall.
struct Debit {
    std::int32_t take = 0, short_ = 0;
};
inline Debit CrystalDebit(std::int32_t want, std::int32_t have) noexcept {
    Debit d;
    if (want <= 0) return d;
    if (have < 0) have = 0;
    d.take = want < have ? want : have;
    d.short_ = want - d.take;
    return d;
}

// One piece his Sam carries (the census).
struct HostPiece {
    std::uint32_t idx = 0, code = 0;
    float amount = 0;
};
inline constexpr int kMaxTake = 32;
struct Plan {
    int take[kMaxTake] = {};          // indexes into the host's pieces, in order
    int n = 0;
    std::int32_t paid[kRes] = {};     // what those pieces hold (materials: amounts; PCC: pieces)
    std::int32_t short_[kRes] = {};   // what he does not have as whole pieces of the same NameCode
    int exact = 0, same_code = 0, partial = 0;  // how each spent piece was matched (the log)
};
inline bool Near(float a, float b) noexcept { return std::fabs(a - b) < 0.5f; }
// Her spent pieces against his pieces: (1) his piece with the same baggage index, NameCode and amount (her world loaded his
// save: usually the very piece), (2) else his piece with the same NameCode and amount (the highest index), (3) else what is
// left of that resource is paid with his other pieces of the same NameCode that fit in it (the largest first): a piece
// larger than what is left is never taken (the game has no verified split path: no over-debit), the rest is the shortfall.
inline Plan MatchPieces(const Piece* spent, int n_spent, const HostPiece* his, int n_his) noexcept {
    Plan pl;
    bool used[256] = {};
    if (n_his > 256) n_his = 256;
    std::int32_t left_amt[kRes] = {};  // per resource: what (3) still has to cover
    std::uint32_t left_code[kMaxPieces] = {};
    std::uint8_t left_res[kMaxPieces] = {};
    int n_left = 0;
    const auto takeIt = [&](int k, std::uint8_t res) {
        if (pl.n >= kMaxTake) return false;
        used[k] = true;
        pl.take[pl.n++] = k;
        pl.paid[res] += res == kPcc ? 1 : static_cast<std::int32_t>(std::lround(his[k].amount));
        return true;
    };
    for (int i = 0; i < n_spent && i < kMaxPieces; ++i) {
        const Piece& s = spent[i];
        if (s.res >= kRes) continue;
        int pick = -1;
        for (int k = 0; k < n_his; ++k)
            if (!used[k] && his[k].idx == s.idx && his[k].code == s.code && Near(his[k].amount, s.amount)) pick = k;
        if (pick >= 0 && takeIt(pick, s.res)) {
            ++pl.exact;
            continue;
        }
        pick = -1;
        for (int k = 0; k < n_his; ++k)
            if (!used[k] && his[k].code == s.code && Near(his[k].amount, s.amount) && (pick < 0 || his[k].idx > his[pick].idx)) pick = k;
        if (pick >= 0 && takeIt(pick, s.res)) {
            ++pl.same_code;
            continue;
        }
        left_amt[s.res] += s.res == kPcc ? 1 : static_cast<std::int32_t>(std::lround(s.amount));
        bool have = false;
        for (int j = 0; j < n_left; ++j)
            if (left_code[j] == s.code) have = true;
        if (!have && n_left < kMaxPieces) left_code[n_left] = s.code, left_res[n_left] = s.res, ++n_left;
    }
    for (int j = 0; j < n_left; ++j) {
        const std::uint8_t r = left_res[j];
        for (;;) {
            if (left_amt[r] <= 0) break;
            int pick = -1;
            for (int k = 0; k < n_his; ++k) {
                if (used[k] || his[k].code != left_code[j]) continue;
                const std::int32_t v = r == kPcc ? 1 : static_cast<std::int32_t>(std::lround(his[k].amount));
                if (v <= 0 || v > left_amt[r]) continue;
                if (pick < 0 || his[k].amount > his[pick].amount) pick = k;
            }
            if (pick < 0) break;
            const std::int32_t v = r == kPcc ? 1 : static_cast<std::int32_t>(std::lround(his[pick].amount));
            if (!takeIt(pick, r)) break;
            ++pl.partial;
            left_amt[r] -= v;
        }
    }
    for (int r = 0; r < kRes; ++r) pl.short_[r] = left_amt[r] > 0 ? left_amt[r] : 0;
    return pl;
}

// Round 45 (G80 phase B): a road devote is paid for what his paver took (road_rules.hpp ClampDevote's `applied`), never for
// the excess his paver did not need. Crystals: min(spent, applied). Materials: her pieces of that material are kept in their
// order while they fit in what was applied (whole pieces: the game has no verified split path); the amount to pay is what was
// applied, so a gap a whole piece could not cover is the logged shortfall (never an over-debit). Returns the pieces dropped.
inline int TrimToApplied(Spend& s, const std::int32_t (&applied)[kMats]) noexcept {
    if (s.a[0] > applied[0]) s.a[0] = applied[0] > 0 ? applied[0] : 0;
    double kept[kMats] = {};
    Piece keep[kMaxPieces];
    int n = 0, dropped = 0;
    for (int i = 0; i < s.n && i < kMaxPieces; ++i) {
        const Piece& p = s.p[i];
        if (p.res >= kMats || p.res == 0) {  // a PCC (never in a devote) or a crystal "piece" (none): kept as it is
            keep[n++] = p;
            continue;
        }
        if (s.a[p.res] <= applied[p.res] || kept[p.res] + p.amount <= applied[p.res] + 0.5) {
            kept[p.res] += p.amount;
            keep[n++] = p;
        } else {
            ++dropped;
        }
    }
    for (int r = 1; r < kMats; ++r)
        if (s.a[r] > applied[r]) s.a[r] = applied[r] > 0 ? applied[r] : 0;
    for (int i = 0; i < n; ++i) s.p[i] = keep[i];
    s.n = n;
    return dropped;
}

// The session's totals (the host: paid / short; the guest: sent / answered).
struct Totals {
    std::int64_t paid[kRes] = {};
    std::int64_t short_[kRes] = {};
    unsigned spends = 0;
};
inline void AddTo(Totals& t, const std::int32_t (&paid)[kRes], const std::int32_t (&sh)[kRes]) noexcept {
    for (int i = 0; i < kRes; ++i) t.paid[i] += paid[i], t.short_[i] += sh[i];
    ++t.spends;
}

// ---------------------------------------------------------------- the guest: resend until answered
inline constexpr double kResendMs = 3000.0;
inline constexpr int kMaxPending = 32;
struct PendingSpend {
    Spend s;
    bool used = false, acked = false, sent = false;
    double sent_at = 0;
    std::uint32_t sent_gen = 0;
};
// Send (again) now: never sent, a new link session since it was sent, or no answer for kResendMs.
inline bool SendDue(const PendingSpend& p, double now, std::uint32_t gen) noexcept {
    if (!p.used || p.acked) return false;
    if (!p.sent) return true;
    if (p.sent_gen != gen) return true;
    return now - p.sent_at >= kResendMs;
}

// ---------------------------------------------------------------- text
// "chiral crystals 32, metals 100" (only the non-zero ones; "nothing" when all are 0). PCC: "PCC 1 piece(s)".
template <class T>
inline void AmountsText(const T (&a)[kRes], char* out, std::size_t cap) {
    if (!out || !cap) return;
    out[0] = 0;
    std::size_t w = 0;
    for (int i = 0; i < kRes; ++i) {
        if (a[i] <= 0) continue;
        const int k = std::snprintf(out + w, cap - w, "%s%s %lld%s", w ? ", " : "", ResName(i), static_cast<long long>(a[i]), i == kPcc ? " piece(s)" : "");
        if (k < 0 || static_cast<std::size_t>(k) >= cap - w) break;
        w += static_cast<std::size_t>(k);
    }
    if (!w) std::snprintf(out, cap, "nothing");
}
// After her next load: her crystals against the host's count after his newest payment.
inline const char* StockVerdict(std::int32_t hers, std::int32_t his_after) noexcept {
    if (hers < 0 || his_after < 0) return "not read";
    return hers == his_after ? "equal (her stock follows his)" : "DIFFER";
}

}  // namespace st::ledgerrules
