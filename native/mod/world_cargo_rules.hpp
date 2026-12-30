// Round 43 (M9 G68, docs/coop-session.md "World cargo"): cargo on the ground in one world, the pure part. world_cargo.cpp reads
// the pieces lying in this game's world near its Sam (dropped, placed, thrown, spilled and lost cargo: the baggage manager's
// DSBaggage2 pieces on no holder with an entity of their own) and sends them as a BAG1 census; the partner's game draws each as a
// collision-off prop (bag_model's exact baggage model), never a real piece. The host keeps the cargo table: one entry per piece
// with a session id (the actor ids differ between worlds: a piece is matched by its NameCode and position), the world(s) it lies
// in, who carries it (the owner) and the pick-up arbitration (a request from the guest, the host's own pick-up; exactly one
// owner). The guest's grant becomes a proxy on her (G69, not built: until then a grant is refused unless a hidden run's test
// switch allows a table-only grant). Lost cargo lies on the ground too and goes in the same table. Unit-tested in
// tests/world_cargo_rules_tests.cpp. No game.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace st::wcargorules {

// ---------------------------------------------------------------- distances and limits
inline constexpr double kCensusRadiusM = 120.0;  // the sender's census: pieces on the ground within this of its Sam
inline constexpr double kDrawM = 150.0;          // the receiver draws a partner piece within this of its own Sam
inline constexpr double kTwinM = 1.5;            // the same piece in both worlds (a save both loaded): same NameCode this close
inline constexpr double kOnSamM = 4.0;           // a held piece within this of Sam is on Sam (dev_cargo's kOnSamM)
inline constexpr double kMoveM = 0.2;            // a piece moved (a census goes out again)
inline constexpr double kGoneMarginM = 5.0;      // a piece missing from a census well inside its radius is gone from that world
inline constexpr unsigned kMaxPieces = 24;       // per BAG1 census
inline constexpr unsigned kMaxHeld = 4;          // of those, pieces on the sender's Sam that lay on the ground before (kHeld)
inline constexpr unsigned kTableMax = 96;        // the host's table
inline constexpr unsigned kMemo = 64;            // the sender's memory of the pieces it saw on the ground / on its Sam
inline constexpr unsigned kAnswersKept = 16;     // the host's answered requests (a resent request gets the same answer)
inline constexpr double kSendEveryMs = 1000.0;   // a census at most this often while something changed
inline constexpr double kHeartbeatMs = 5000.0;   // and at least this often
inline constexpr std::uint8_t kModelNone = 0xFF;
inline constexpr std::uint8_t kDrawModels = 32;  // cargorules::kDrawModels: 0..30 and the body bag (31)

// ---------------------------------------------------------------- the gate
enum class Gate : std::uint8_t { on = 0, off_solo, off_switch, off_host_save };
inline Gate GateOf(int role, bool host_save, int world_cargo) noexcept {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (world_cargo == 0) return Gate::off_switch;
    if (!host_save) return Gate::off_host_save;
    return Gate::on;
}
inline const char* GateText(Gate g) noexcept {
    switch (g) {
        case Gate::on: return "on";
        case Gate::off_solo: return "off (solo)";
        case Gate::off_switch: return "off (world_cargo=0)";
        case Gate::off_host_save: return "off (host_save=0: each game plays its own save, there is no shared world)";
    }
    return "?";
}

// ---------------------------------------------------------------- one piece as a census carries it
enum PieceFlag : std::uint8_t {
    kHeld = 1,       // on the sender's Sam now; it lay on the ground earlier this session (a pick-up the table must see)
    kOrder = 2,      // it has an order (DSBaggage2 +0xB0)
    kFromSam = 4,    // it was on the sender's Sam earlier this session (dropped, thrown, spilled or lost by that player)
    kOwnHost = 8,    // host census only: the table says the host carries it
    kOwnGuest = 16,  // host census only: the table granted it to the guest
    kFlagMask = 31,
};
struct Piece {
    std::uint16_t sid = 0;   // the host's session id (0 in the guest's census, and before the host's table named it)
    std::uint16_t idx = 0;   // the baggage manager slot in the sender's world (the actor id's low 13 bits)
    std::uint32_t code = 0;  // the list item's NameCode
    std::uint8_t model = kModelNone;  // EDSBaggage2Model the game draws it with (cargorules::GameModel); kModelNone: not drawn
    std::uint8_t flags = 0;
    std::uint8_t life = 0xFF;  // cargorules::CondByte of the contents life (0..200), 0xFF unknown
    std::uint8_t kase = 0;     // the list item's case type
    float pos[3] = {};
    float q[4] = {0, 0, 0, 1};  // the rotation (x, y, z, w)
    std::uint8_t use = 0;       // DSBaggage2 +0x21 (the piece's state byte)
    std::uint8_t vol = 0;       // the list item's volume
    std::uint16_t order = 0;    // the order id's low 16 bits (0: none)
};

inline double Dist(const float a[3], const float b[3]) noexcept {
    const double dx = static_cast<double>(a[0]) - b[0], dy = static_cast<double>(a[1]) - b[1], dz = static_cast<double>(a[2]) - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
inline bool Finite3(const float p[3]) noexcept { return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]); }

// ---------------------------------------------------------------- rotation: the game's 3 rotation rows <-> a quaternion
// Round trip exact to the i16 quantisation (1/32767); rows that are not a rotation give the identity (false).
inline bool QuatFromRows(const float r[3][3], float q[4]) noexcept {
    for (int k = 0; k < 3; ++k) {
        const double len = static_cast<double>(r[k][0]) * r[k][0] + static_cast<double>(r[k][1]) * r[k][1] + static_cast<double>(r[k][2]) * r[k][2];
        if (!(len > 0.9 && len < 1.1)) {
            q[0] = q[1] = q[2] = 0, q[3] = 1;
            return false;
        }
    }
    const double m00 = r[0][0], m01 = r[0][1], m02 = r[0][2], m10 = r[1][0], m11 = r[1][1], m12 = r[1][2], m20 = r[2][0], m21 = r[2][1], m22 = r[2][2];
    const double tr = m00 + m11 + m22;
    double x, y, z, w;
    if (tr > 0) {
        const double s = std::sqrt(tr + 1.0) * 2;
        w = 0.25 * s, x = (m21 - m12) / s, y = (m02 - m20) / s, z = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        const double s = std::sqrt(1.0 + m00 - m11 - m22) * 2;
        w = (m21 - m12) / s, x = 0.25 * s, y = (m01 + m10) / s, z = (m02 + m20) / s;
    } else if (m11 > m22) {
        const double s = std::sqrt(1.0 + m11 - m00 - m22) * 2;
        w = (m02 - m20) / s, x = (m01 + m10) / s, y = 0.25 * s, z = (m12 + m21) / s;
    } else {
        const double s = std::sqrt(1.0 + m22 - m00 - m11) * 2;
        w = (m10 - m01) / s, x = (m02 + m20) / s, y = (m12 + m21) / s, z = 0.25 * s;
    }
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    if (!(n > 0)) {
        q[0] = q[1] = q[2] = 0, q[3] = 1;
        return false;
    }
    if (w < 0) x = -x, y = -y, z = -z, w = -w;
    q[0] = static_cast<float>(x / n), q[1] = static_cast<float>(y / n), q[2] = static_cast<float>(z / n), q[3] = static_cast<float>(w / n);
    return true;
}
inline void RowsFromQuat(const float qi[4], float r[3][3]) noexcept {
    double x = qi[0], y = qi[1], z = qi[2], w = qi[3];
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    if (!(n > 1e-6)) x = y = z = 0, w = 1;
    else x /= n, y /= n, z /= n, w /= n;
    r[0][0] = static_cast<float>(1 - 2 * (y * y + z * z)), r[0][1] = static_cast<float>(2 * (x * y - z * w)), r[0][2] = static_cast<float>(2 * (x * z + y * w));
    r[1][0] = static_cast<float>(2 * (x * y + z * w)), r[1][1] = static_cast<float>(1 - 2 * (x * x + z * z)), r[1][2] = static_cast<float>(2 * (y * z - x * w));
    r[2][0] = static_cast<float>(2 * (x * z - y * w)), r[2][1] = static_cast<float>(2 * (y * z + x * w)), r[2][2] = static_cast<float>(1 - 2 * (x * x + y * y));
}

// ---------------------------------------------------------------- BAG1 (channel 6; only to a game whose SCN1 CAPS says kCap2WorldCargo)
// Little-endian. Every message: 0 "BAG1", 4 u8 version (1), 5 u8 type, 6 u8 a, 7 u8 b.
//   census  (type 1, a = flags (kFromHost / kComplete), b = n): 8 u32 seq, 12 u32 the sender's clock (ms), 16 u32 the sender's
//           world serial (coop::LocalWorldSerial), 20 f32 x3 its Sam, 32 f32 the radius the census covers, then n x 36 B pieces:
//           u16 sid, u16 idx, u32 code, u8 model, u8 flags, u8 life, u8 case, f32 x3 pos, i16 x4 rotation (x, y, z, w / 32767),
//           u8 use, u8 volume, u16 order.
//   request (type 2, the guest to the host; a = kind (1 pick-up; 2 her own copy picked up in her world), b = 0): 8 u32 request
//           id, 12 u16 sid, 14 u16 the host's slot (0xFFFF unknown), 16 u32 code, 20 f32 x3 where she saw it (her prop).  32 B
//   answer  (type 3, the host to the guest; a = verdict, b = owner): 8 u32 request id (0: a revoke), 12 u16 sid, 14 u16 0,
//           16 u32 code.                                                                                                    20 B
inline constexpr std::uint8_t kVersion = 1;
enum class Type : std::uint8_t { census = 1, request = 2, answer = 3 };
inline constexpr std::size_t kHeaderSize = 36, kPieceSize = 36, kRequestSize = 32, kAnswerSize = 20;
inline constexpr std::size_t kMaxSize = kHeaderSize + kMaxPieces * kPieceSize;  // 900 (channel 6 takes 1024)
inline constexpr std::uint8_t kFromHost = 1, kComplete = 2;

namespace detail {
inline void P8(std::uint8_t* b, std::size_t& at, std::uint8_t v) { b[at++] = v; }
inline void P16(std::uint8_t* b, std::size_t& at, std::uint16_t v) {
    b[at++] = static_cast<std::uint8_t>(v), b[at++] = static_cast<std::uint8_t>(v >> 8);
}
inline void P32(std::uint8_t* b, std::size_t& at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at++] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline void PF(std::uint8_t* b, std::size_t& at, float f) {
    std::uint32_t v;
    std::memcpy(&v, &f, 4);
    P32(b, at, v);
}
inline std::uint8_t G8(const std::uint8_t* b, std::size_t& at) { return b[at++]; }
inline std::uint16_t G16(const std::uint8_t* b, std::size_t& at) {
    const std::uint16_t v = static_cast<std::uint16_t>(b[at] | (b[at + 1] << 8));
    at += 2;
    return v;
}
inline std::uint32_t G32(const std::uint8_t* b, std::size_t& at) {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(b[at + i]) << (8 * i);
    at += 4;
    return v;
}
inline float GF(const std::uint8_t* b, std::size_t& at) {
    const std::uint32_t v = G32(b, at);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
inline std::int16_t QI(float v) {
    const double c = v < -1 ? -1.0 : v > 1 ? 1.0 : static_cast<double>(v);
    return static_cast<std::int16_t>(std::lround(c * 32767.0));
}
inline void Head(std::uint8_t* b, std::size_t& at, Type t, std::uint8_t a, std::uint8_t c) {
    b[0] = 'B', b[1] = 'A', b[2] = 'G', b[3] = '1';
    at = 4;
    P8(b, at, kVersion), P8(b, at, static_cast<std::uint8_t>(t)), P8(b, at, a), P8(b, at, c);
}
}  // namespace detail

// The message's type, or 0 when it is not a BAG1 of this version.
inline std::uint8_t TypeOf(const std::uint8_t* d, std::size_t size) noexcept {
    if (!d || size < 8 || std::memcmp(d, "BAG1", 4) != 0 || d[4] != kVersion) return 0;
    return d[5];
}

struct Census {
    std::uint8_t flags = 0;
    std::uint32_t seq = 0, sender_ms = 0, world = 0;
    float sam[3] = {};
    float radius = 0;
    std::uint8_t n = 0;
    Piece p[kMaxPieces];
};
inline std::size_t EncodeCensus(const Census& c, std::uint8_t* out, std::size_t cap) noexcept {
    if (c.n > kMaxPieces || (c.flags & ~(kFromHost | kComplete)) || !Finite3(c.sam) || !std::isfinite(c.radius) || c.radius < 0) return 0;
    const std::size_t need = kHeaderSize + c.n * kPieceSize;
    if (!out || cap < need) return 0;
    using namespace detail;
    std::size_t at = 0;
    Head(out, at, Type::census, c.flags, c.n);
    P32(out, at, c.seq), P32(out, at, c.sender_ms), P32(out, at, c.world);
    for (float v : c.sam) PF(out, at, v);
    PF(out, at, c.radius);
    for (unsigned i = 0; i < c.n; ++i) {
        const Piece& p = c.p[i];
        if (!Finite3(p.pos) || (p.flags & ~kFlagMask) || (p.model != kModelNone && p.model >= kDrawModels)) return 0;
        P16(out, at, p.sid), P16(out, at, p.idx), P32(out, at, p.code);
        P8(out, at, p.model), P8(out, at, p.flags), P8(out, at, p.life), P8(out, at, p.kase);
        for (float v : p.pos) PF(out, at, v);
        for (float v : p.q) P16(out, at, static_cast<std::uint16_t>(QI(v)));
        P8(out, at, p.use), P8(out, at, p.vol), P16(out, at, p.order);
    }
    return at;
}
inline bool DecodeCensus(const std::uint8_t* d, std::size_t size, Census& c) noexcept {
    if (TypeOf(d, size) != static_cast<std::uint8_t>(Type::census) || size < kHeaderSize) return false;
    using namespace detail;
    std::size_t at = 6;
    Census t;
    t.flags = G8(d, at);
    t.n = G8(d, at);
    if (t.n > kMaxPieces || size != kHeaderSize + t.n * kPieceSize || (t.flags & ~(kFromHost | kComplete))) return false;
    t.seq = G32(d, at), t.sender_ms = G32(d, at), t.world = G32(d, at);
    for (float& v : t.sam) v = GF(d, at);
    t.radius = GF(d, at);
    if (!Finite3(t.sam) || !std::isfinite(t.radius) || t.radius < 0) return false;
    for (unsigned i = 0; i < t.n; ++i) {
        Piece& p = t.p[i];
        p.sid = G16(d, at), p.idx = G16(d, at), p.code = G32(d, at);
        p.model = G8(d, at), p.flags = G8(d, at), p.life = G8(d, at), p.kase = G8(d, at);
        for (float& v : p.pos) v = GF(d, at);
        for (float& v : p.q) v = static_cast<float>(static_cast<std::int16_t>(G16(d, at)) / 32767.0);
        p.use = G8(d, at), p.vol = G8(d, at), p.order = G16(d, at);
        if (!Finite3(p.pos) || (p.flags & ~kFlagMask) || (p.model != kModelNone && p.model >= kDrawModels)) return false;
    }
    c = t;
    return true;
}

enum class ReqKind : std::uint8_t { pickup = 1, her_copy = 2 };
struct Request {
    ReqKind kind = ReqKind::pickup;
    std::uint32_t id = 0;
    std::uint16_t sid = 0, host_idx = 0xFFFF;
    std::uint32_t code = 0;
    float pos[3] = {};
};
inline std::size_t EncodeRequest(const Request& r, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kRequestSize || r.id == 0 || (r.kind != ReqKind::pickup && r.kind != ReqKind::her_copy) || !Finite3(r.pos)) return 0;
    using namespace detail;
    std::size_t at = 0;
    Head(out, at, Type::request, static_cast<std::uint8_t>(r.kind), 0);
    P32(out, at, r.id), P16(out, at, r.sid), P16(out, at, r.host_idx), P32(out, at, r.code);
    for (float v : r.pos) PF(out, at, v);
    return at;
}
inline bool DecodeRequest(const std::uint8_t* d, std::size_t size, Request& r) noexcept {
    if (TypeOf(d, size) != static_cast<std::uint8_t>(Type::request) || size != kRequestSize) return false;
    using namespace detail;
    std::size_t at = 6;
    Request t;
    const std::uint8_t k = G8(d, at);
    if (k != 1 && k != 2) return false;
    t.kind = static_cast<ReqKind>(k);
    G8(d, at);
    t.id = G32(d, at), t.sid = G16(d, at), t.host_idx = G16(d, at), t.code = G32(d, at);
    for (float& v : t.pos) v = GF(d, at);
    if (t.id == 0 || !Finite3(t.pos)) return false;
    r = t;
    return true;
}

// ---------------------------------------------------------------- the host's table
enum class Owner : std::uint8_t { none = 0, host = 1, guest = 2 };
inline const char* OwnerText(Owner o) noexcept { return o == Owner::host ? "the host" : o == Owner::guest ? "the guest" : "nobody (on the ground)"; }
enum W : unsigned { kHostW = 0, kGuestW = 1 };

enum class Verdict : std::uint8_t {
    granted = 1,       // she owns it now (G69 makes it a proxy on her; in G68 only with the hidden-run test switch: table only)
    taken_host = 2,    // the host carries it
    taken_guest = 3,   // granted to her before (another request)
    gone = 4,          // not in the host's world any more
    unknown = 5,       // no such piece in the table (nor one of that NameCode where she saw it)
    not_host = 6,      // it lies only in her world: hers to pick up there
    not_possible = 7,  // the grant is not possible: G69's hand-over does not carry this piece now (its kind, the gate); refused, nothing changes
    revoked = 8,       // (answer with request id 0) her grant is taken back: the host picked it up / the link went
};
inline const char* VerdictText(Verdict v) noexcept {
    switch (v) {
        case Verdict::granted: return "granted";
        case Verdict::taken_host: return "refused: the host carries it";
        case Verdict::taken_guest: return "refused: already granted to the guest";
        case Verdict::gone: return "refused: not in the host's world any more";
        case Verdict::unknown: return "refused: no such piece in the table";
        case Verdict::not_host: return "refused: it lies only in the guest's world (hers there)";
        case Verdict::not_possible: return "refused: a grant is not possible (the hand-over does not carry this piece now: G69)";
        case Verdict::revoked: return "revoked";
    }
    return "?";
}
inline bool VerdictOk(std::uint8_t v) noexcept { return v >= 1 && v <= 8; }

struct Answer {
    Verdict verdict = Verdict::unknown;
    Owner owner = Owner::none;
    std::uint32_t req = 0;
    std::uint16_t sid = 0;
    std::uint32_t code = 0;
};
inline std::size_t EncodeAnswer(const Answer& a, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kAnswerSize || !VerdictOk(static_cast<std::uint8_t>(a.verdict)) || static_cast<std::uint8_t>(a.owner) > 2) return 0;
    using namespace detail;
    std::size_t at = 0;
    Head(out, at, Type::answer, static_cast<std::uint8_t>(a.verdict), static_cast<std::uint8_t>(a.owner));
    P32(out, at, a.req), P16(out, at, a.sid), P16(out, at, 0), P32(out, at, a.code);
    return at;
}
inline bool DecodeAnswer(const std::uint8_t* d, std::size_t size, Answer& a) noexcept {
    if (TypeOf(d, size) != static_cast<std::uint8_t>(Type::answer) || size != kAnswerSize) return false;
    using namespace detail;
    std::size_t at = 6;
    const std::uint8_t v = G8(d, at), o = G8(d, at);
    if (!VerdictOk(v) || o > 2) return false;
    Answer t;
    t.verdict = static_cast<Verdict>(v), t.owner = static_cast<Owner>(o);
    t.req = G32(d, at), t.sid = G16(d, at);
    G16(d, at);
    t.code = G32(d, at);
    a = t;
    return true;
}

struct Entry {
    std::uint16_t sid = 0;
    std::uint32_t code = 0;
    float pos[3] = {};
    std::uint8_t model = kModelNone, kase = 0, flags = 0;
    int idx[2] = {-1, -1};          // the slot in the host's / the guest's world (-1: not there)
    bool held[2] = {false, false};  // on that world's Sam now
    unsigned home = kHostW;         // the world it was first seen in
    Owner owner = Owner::none;
    std::uint32_t owner_req = 0;  // the request that won (her grant)
    bool used = false;
    std::uint32_t vehicle = 0;    // round 43 (G71): in that shared vehicle's carrier in the host's world (its host id; 0: not)
    // r22: her slot before her census dropped it, for the next kHerLastN of her censuses: her PICK can come just after the census that
    // no longer has the piece, and her copy may have rolled away from his (run 20261221-205901: 5.5 m)
    int her_last = -1;
    unsigned her_last_n = 0;
};
inline constexpr unsigned kHerLastN = 3;

// What a merge or a claim did, for the log (and, for the guest, an answer to send).
struct Event {
    enum Kind : std::uint8_t { added, twin, picked_host, gone_world, removed, revoke, world_reset, her_copy_taken } kind = added;
    std::uint16_t sid = 0;
    std::uint32_t code = 0;
    unsigned world = kHostW;
};
struct Events {
    static constexpr unsigned kMax = 64;
    Event e[kMax];
    unsigned n = 0, lost = 0;
    void Add(Event::Kind k, const Entry& x, unsigned w) noexcept {
        if (n < kMax) e[n].kind = k, e[n].sid = x.sid, e[n].code = x.code, e[n].world = w, ++n;
        else ++lost;
    }
};

struct Table {
    Entry e[kTableMax];
    std::uint16_t next_sid = 1;
    std::uint32_t world[2] = {0, 0};  // the census' world serial per world (0: none yet)
    bool have_world[2] = {false, false};
    unsigned full = 0;  // pieces not added: the table was full
    struct Ans {
        std::uint32_t req = 0;
        std::uint32_t gen = 0;  // round 43 review fix: the link session the request came in (a rejoin's ids never match)
        Answer a;
    } answers[kAnswersKept];
    unsigned ans_next = 0;
    // Round 43 review fix: the answered requests go when the guest's session goes (the link, her world): a rejoined guest's
    // request ids start again and must never get the previous session's answers.
    void ClearAnswers() noexcept {
        for (Ans& a : answers) a = Ans{};
        ans_next = 0;
    }

    unsigned Count() const noexcept {
        unsigned n = 0;
        for (const Entry& x : e) n += x.used ? 1u : 0u;
        return n;
    }
    Entry* Find(std::uint16_t sid) noexcept {
        if (!sid) return nullptr;
        for (Entry& x : e)
            if (x.used && x.sid == sid) return &x;
        return nullptr;
    }
    Entry* BySlot(unsigned w, int idx, std::uint32_t code) noexcept {
        for (Entry& x : e)
            if (x.used && x.idx[w] == idx && x.code == code) return &x;
        return nullptr;
    }
    // r22: his piece whose copy was in her slot `her_idx` until a moment ago (her_last), with his slot known.
    Entry* ByHerLast(int her_idx, std::uint32_t code) noexcept {
        for (Entry& x : e)
            if (x.used && x.code == code && x.her_last_n && x.her_last == her_idx && x.idx[kGuestW] < 0 && x.idx[kHostW] >= 0) return &x;
        return nullptr;
    }
    // r22: the session id her slot `her_idx` stands for: its entry now, else the one it left a moment ago (her_last), also when that
    // entry went with it (his cargo menu's empty census had taken his slot before). 0: none.
    std::uint16_t SidOfHers(int her_idx, std::uint32_t code) const noexcept {
        for (const Entry& x : e)
            if (x.used && x.code == code && x.idx[kGuestW] == her_idx) return x.sid;
        for (const Entry& x : e)
            if (x.code == code && x.her_last_n && x.her_last == her_idx && x.idx[kGuestW] < 0) return x.sid;
        return 0;
    }
    // r22: his cargo menu's empty census took the slot of his piece `idx` from its entry `sid`: the slot goes back before his next
    // census is merged. Else the piece becomes a second entry (held for her; or her copy had rolled away: no twin by place).
    bool Rebind(int idx, std::uint32_t code, std::uint16_t sid) noexcept {
        Entry* x = Find(sid);
        if (!x || x->code != code || x->idx[kHostW] >= 0 || idx < 0 || BySlot(kHostW, idx, code)) return false;
        x->idx[kHostW] = idx;
        return true;
    }
    // A piece of that NameCode within kTwinM of `pos` not yet bound in world w (the same piece in the other world).
    Entry* TwinFor(unsigned w, std::uint32_t code, const float pos[3]) noexcept {
        Entry* best = nullptr;
        double bd = kTwinM;
        for (Entry& x : e) {
            if (!x.used || x.idx[w] >= 0 || x.code != code) continue;
            const double d = Dist(x.pos, pos);
            if (d <= bd) bd = d, best = &x;
        }
        return best;
    }
    Entry* NewEntry(unsigned w, const Piece& p) noexcept {
        for (Entry& x : e) {
            if (x.used) continue;
            x = Entry{};
            x.used = true;
            x.sid = next_sid++;
            if (next_sid == 0) next_sid = 1;
            x.code = p.code;
            x.home = w;
            return &x;
        }
        ++full;
        return nullptr;
    }
    void Unbind(Entry& x, unsigned w, Events* ev) noexcept {
        if (w == kGuestW) x.her_last = x.idx[w], x.her_last_n = kHerLastN;  // r22
        x.idx[w] = -1, x.held[w] = false;
        if (w == kHostW) x.vehicle = 0;
        if (x.idx[kHostW] < 0 && x.idx[kGuestW] < 0) {
            if (ev) ev->Add(Event::removed, x, w);
            x.used = false;
        }
    }
    // A world's slots are not valid any more (that game loaded another world, or the link went): its pieces leave the table
    // (an entry only that world had goes); a grant to her is revoked when her world goes (her proxy comes back: G69).
    void ResetWorld(unsigned w, Events* ev) noexcept {
        for (Entry& x : e) {
            if (!x.used) {
                if (w == kGuestW) x.her_last = -1, x.her_last_n = 0;
                continue;
            }
            if (w == kGuestW && x.owner == Owner::guest) {
                x.owner = Owner::none, x.owner_req = 0;
                if (ev) ev->Add(Event::revoke, x, w);
            }
            if (x.idx[w] >= 0) Unbind(x, w, ev);
            if (w == kGuestW) x.her_last = -1, x.her_last_n = 0;  // her slots start over
        }
        have_world[w] = false;
        if (w == kGuestW) ClearAnswers();  // her session's answers go with her world
    }

    // One census of world w (the host's own, or the guest's from BAG1). `complete`: every piece within `radius` is in it (else the
    // radius is the farthest piece's). Pieces missing from it that lay well inside its radius are gone from that world.
    void Merge(unsigned w, const Piece* p, unsigned n, std::uint32_t world_serial, const float sam[3], double radius, Events* ev) noexcept {
        if (have_world[w] && world[w] != world_serial) {
            if (ev) {
                Entry dummy;
                ev->Add(Event::world_reset, dummy, w);
            }
            ResetWorld(w, ev);
        }
        have_world[w] = true, world[w] = world_serial;
        if (w == kGuestW)  // r22: her_last ages with her censuses
            for (Entry& x : e)
                if (x.her_last_n && --x.her_last_n == 0) x.her_last = -1;
        bool seen[kTableMax] = {};
        for (unsigned i = 0; i < n; ++i) {
            const Piece& q = p[i];
            const bool held = (q.flags & kHeld) != 0;
            Entry* x = BySlot(w, q.idx, q.code);
            if (!x && w == kGuestW && q.sid) {  // round 43 (G69): her proxy of a piece granted to her names its session id
                Entry* g = Find(q.sid);
                if (g && g->code == q.code && g->owner == Owner::guest) {
                    if (g->idx[w] >= 0 && g->idx[w] != q.idx) g->held[w] = false;  // her copy of it before (or an older proxy) is not it any more
                    x = g;
                }
            }
            if (!x && !held) {
                x = TwinFor(w, q.code, q.pos);
                if (x && ev) ev->Add(Event::twin, *x, w);
            }
            if (!x) {
                if (held) continue;  // on her / his Sam and not in the table (a reset since): nothing to track
                x = NewEntry(w, q);
                if (!x) continue;
                if (ev) ev->Add(Event::added, *x, w);
            }
            seen[x - e] = true;
            x->idx[w] = q.idx;
            if (w == kHostW) x->vehicle = 0;  // round 43 (G71): on the ground or on his Sam again: out of the vehicle
            const bool was_held = x->held[w];
            x->held[w] = held;
            if (!held && (w == kHostW || x->idx[kHostW] < 0)) std::memcpy(x->pos, q.pos, sizeof(x->pos));  // the host's place wins
            if (x->model == kModelNone) x->model = q.model;
            x->kase = q.kase;
            x->flags = static_cast<std::uint8_t>(q.flags & (kOrder | kFromSam));
            if (held && !was_held) {
                if (w == kHostW) HostPickedUp(*x, ev);
                else if (ev && x->owner != Owner::guest) ev->Add(Event::her_copy_taken, *x, w);  // granted to her: her proxy, no claim
            } else if (!held && was_held && w == kHostW && x->owner == Owner::host) {
                x->owner = Owner::none;  // he put it down again
            }
        }
        // missing: gone from world w when it lay well inside the census
        const double inside = radius - kGoneMarginM;
        for (unsigned k = 0; k < kTableMax; ++k) {
            Entry& x = e[k];
            if (!x.used || seen[k] || x.idx[w] < 0) continue;
            if (w == kHostW && x.vehicle) continue;  // round 43 (G71): in a shared vehicle's carrier (vehicle_cargo's census keeps it)
            if (x.held[w] || Dist(x.pos, sam) <= inside) {
                if (ev) ev->Add(Event::gone_world, x, w);
                if (w == kHostW && x.owner == Owner::host) x.owner = Owner::none;
                Unbind(x, w, ev);
            }
        }
    }

    // Round 43 (G71): a piece in a shared vehicle's carrier in the host's world (vehicle_cargo's census, not the ground census):
    // bound to its entry by its slot (a new entry when none), at the place given; a ground census never makes it "gone" (Merge
    // skips it). Put into the vehicle after his pick-up: nobody's claim any more (his claim is the one who holds it).
    Entry* PlaceVehicle(int idx, std::uint32_t code, const float pos[3], std::uint8_t model, std::uint8_t kase, std::uint32_t vehicle, Events* ev) noexcept {
        if (idx < 0 || !vehicle) return nullptr;
        Entry* x = BySlot(kHostW, idx, code);
        if (!x) {
            Piece p;
            p.code = code;
            x = NewEntry(kHostW, p);
            if (!x) return nullptr;
            x->idx[kHostW] = idx;
            if (ev) ev->Add(Event::added, *x, kHostW);
        }
        x->idx[kHostW] = idx, x->held[kHostW] = false, x->vehicle = vehicle;
        if (pos) std::memcpy(x->pos, pos, sizeof(x->pos));
        if (x->model == kModelNone) x->model = model;
        x->kase = kase;
        if (x->owner == Owner::host) x->owner = Owner::none;
        return x;
    }
    // Round 43 (G71): the piece left the shared vehicle's carrier and no ground census holds it now: it leaves the host's world
    // in the table (an entry only his world had goes; a hand-over of it returns: the entry is gone).
    bool LeftVehicle(int idx, std::uint32_t code, Events* ev) noexcept {
        Entry* x = BySlot(kHostW, idx, code);
        if (!x || !x->vehicle) return false;
        x->vehicle = 0;
        if (ev) ev->Add(Event::gone_world, *x, kHostW);
        Unbind(*x, kHostW, ev);
        return true;
    }

    // The host's Sam picked the piece up in his world: his claim. Nobody owned it: his. Granted to her (a hidden run's table-only
    // grant, or a proxy G69 gave her and he still reached his own piece): exactly one owner, the one who holds it: his, her grant
    // revoked.
    void HostPickedUp(Entry& x, Events* ev) noexcept {
        if (x.owner == Owner::guest && ev) ev->Add(Event::revoke, x, kHostW);
        x.owner = Owner::host, x.owner_req = 0;
        if (ev) ev->Add(Event::picked_host, x, kHostW);
    }

    // The answer to request `req` of link session `gen` (round 43 review fix: keyed on both; a rejoin's ids never match).
    const Answer* Answered(std::uint32_t req, std::uint32_t gen = 0) const noexcept {
        for (const Ans& a : answers)
            if (a.req == req && req && a.gen == gen) return &a.a;
        return nullptr;
    }
    // Her request (a pick-up of a host piece's prop, or her own copy picked up in her world). `host_held_now`: the host's piece
    // read from his world just now (his pick-up wins a race even before his next census): -1 unknown, 0 not on his Sam (the
    // ground, his shared vehicle), 1 on his Sam. `grant_possible`: a grant can become a proxy on her (G69; in G68 only the hidden
    // run's table-only test switch). `gen`: the link session the request came in (link::PopWorldCargo's generation).
    Answer Claim(const Request& r, int host_held_now, bool grant_possible, Events* ev, std::uint32_t gen = 0) noexcept {
        if (const Answer* a = Answered(r.id, gen)) return *a;  // a resent request: the same answer, never a second grant
        Answer a;
        a.req = r.id, a.sid = r.sid, a.code = r.code;
        Entry* x = Find(r.sid);
        if (x && x->code != r.code) x = nullptr;
        if (!x) {  // by NameCode where she saw it
            Entry* best = nullptr;
            double bd = kTwinM;
            for (Entry& y : e) {
                if (!y.used || y.code != r.code) continue;
                const double d = Dist(y.pos, r.pos);
                if (d <= bd) bd = d, best = &y;
            }
            x = best;
        }
        if (!x) a.verdict = Verdict::unknown;
        else {
            a.sid = x->sid;
            if (host_held_now == 1 && x->idx[kHostW] >= 0 && x->owner != Owner::host) {
                x->held[kHostW] = true;  // his next census that has it on the ground again ends his claim
                HostPickedUp(*x, ev);
            }
            if (x->owner == Owner::host) a.verdict = Verdict::taken_host;
            else if (x->owner == Owner::guest) a.verdict = Verdict::taken_guest;
            else if (x->idx[kHostW] < 0) a.verdict = x->home == kGuestW ? Verdict::not_host : Verdict::gone;
            else if (!grant_possible) a.verdict = Verdict::not_possible;
            else {
                a.verdict = Verdict::granted;
                x->owner = Owner::guest, x->owner_req = r.id;
            }
            a.owner = x->owner;
        }
        answers[ans_next % kAnswersKept] = {r.id, gen, a};
        ++ans_next;
        return a;
    }
    // The link went (or the session ended): her world's slots go, every grant to her is revoked (G69: the proxy comes back), the
    // answered requests go (ResetWorld).
    void LinkLost(Events* ev) noexcept { ResetWorld(kGuestW, ev); }

    // Owners in the table (the race's proof: never two for one piece, by construction one field; counted per kind).
    void Owners(unsigned* host, unsigned* guest, unsigned* ground) const noexcept {
        unsigned h = 0, g = 0, n = 0;
        for (const Entry& x : e) {
            if (!x.used) continue;
            if (x.owner == Owner::host) ++h;
            else if (x.owner == Owner::guest) ++g;
            else ++n;
        }
        if (host) *host = h;
        if (guest) *guest = g;
        if (ground) *ground = n;
    }
};

// ---------------------------------------------------------------- the sender's census
// One in-use piece of this world as the reader sees it.
struct Seen {
    std::uint16_t idx = 0;
    std::uint32_t code = 0;
    bool ground = false;  // on no holder, with an entity of its own (lying in the world)
    bool on_sam = false;  // held, within kOnSamM of this game's Sam
    double dist = 1e18;   // from this game's Sam
};
// The sender's memory across reads: the pieces it saw on the ground and on its Sam (by slot and NameCode; a slot the game
// reuses for another piece is another piece).
struct Memo {
    struct Key {
        std::uint16_t idx = 0;
        std::uint32_t code = 0;
    };
    Key ground[kMemo], sam[kMemo];
    unsigned n_ground = 0, n_sam = 0;
    static bool Has(const Key* k, unsigned n, std::uint16_t idx, std::uint32_t code) noexcept {
        for (unsigned i = 0; i < n; ++i)
            if (k[i].idx == idx && k[i].code == code) return true;
        return false;
    }
    static void Put(Key* k, unsigned& n, std::uint16_t idx, std::uint32_t code) noexcept {
        if (Has(k, n, idx, code)) return;
        if (n == kMemo) {  // the oldest goes
            for (unsigned i = 1; i < kMemo; ++i) k[i - 1] = k[i];
            --n;
        }
        k[n].idx = idx, k[n].code = code, ++n;
    }
    bool WasGround(std::uint16_t idx, std::uint32_t code) const noexcept { return Has(ground, n_ground, idx, code); }
    bool WasOnSam(std::uint16_t idx, std::uint32_t code) const noexcept { return Has(sam, n_sam, idx, code); }
    void Clear() noexcept { n_ground = n_sam = 0; }
};

// Which pieces go in the census: the nearest on the ground within kCensusRadiusM (at most kMaxPieces), and up to kMaxHeld on
// this game's Sam that lay on the ground before (kHeld: a pick-up). Writes the chosen indices into `pick` (ground first, by
// distance), their flags into `flags`; `radius` the distance the census covers (kCensusRadiusM when complete, else the
// farthest ground piece in it); returns the count. Then the memo learns this read.
inline unsigned PickCensus(const Seen* s, unsigned n, Memo& memo, unsigned* pick, std::uint8_t* flags, double* radius, bool* complete) noexcept {
    unsigned k = 0, ground_in = 0;
    // ground pieces, nearest first (selection; n is small: the pieces within the radius)
    bool taken[512] = {};
    const unsigned lim = n < 512 ? n : 512;
    for (unsigned i = 0; i < lim; ++i)
        if (s[i].ground && s[i].dist <= kCensusRadiusM) ++ground_in;
    const unsigned room = kMaxPieces;
    double farthest = 0;
    while (k < room) {
        int best = -1;
        for (unsigned i = 0; i < lim; ++i)
            if (!taken[i] && s[i].ground && s[i].dist <= kCensusRadiusM && (best < 0 || s[i].dist < s[best].dist)) best = static_cast<int>(i);
        if (best < 0) break;
        taken[best] = true;
        pick[k] = static_cast<unsigned>(best);
        flags[k] = memo.WasOnSam(s[best].idx, s[best].code) ? kFromSam : 0;
        farthest = s[best].dist;
        ++k;
    }
    const bool all = k == ground_in;
    // on our Sam, after lying on the ground (a pick-up): replace the farthest ground pieces when the census is full
    unsigned held = 0;
    for (unsigned i = 0; i < lim && held < kMaxHeld; ++i) {
        if (!s[i].on_sam || !memo.WasGround(s[i].idx, s[i].code)) continue;
        if (k == room) {
            if (held >= k) break;
            --k;  // the farthest ground piece makes room
        }
        pick[k] = i;
        flags[k] = kHeld;
        ++k, ++held;
    }
    unsigned ground_kept = 0;
    farthest = 0;
    for (unsigned j = 0; j < k; ++j)
        if (!(flags[j] & kHeld)) ++ground_kept, farthest = s[pick[j]].dist > farthest ? s[pick[j]].dist : farthest;
    if (complete) *complete = all && ground_kept == ground_in;
    if (radius) *radius = (all && ground_kept == ground_in) ? kCensusRadiusM : farthest;
    for (unsigned i = 0; i < lim; ++i) {
        if (s[i].ground && s[i].dist <= kCensusRadiusM) Memo::Put(memo.ground, memo.n_ground, s[i].idx, s[i].code);
        if (s[i].on_sam) Memo::Put(memo.sam, memo.n_sam, s[i].idx, s[i].code);
    }
    return k;
}

// v1.5.3 (cargo_pick_newest=1, the host): which of his picked-up pieces the census lists when he carries more than kMaxHeld.
// PickCensus takes the first kMaxHeld in the order given, by slot: with four pieces already on his back a new pick-up was never
// listed, so her copy of it stayed on her ground. Here a pick-up not yet told (in fewer than kHeldTold sent censuses) goes first,
// the earliest first; then the newest pick-ups. With kMaxHeld or fewer nothing changes but the order.
inline constexpr unsigned kHeldTold = 3;  // the census is not acknowledged: a lost packet must not hide a pick-up
struct HeldOrder {
    struct E {
        std::uint16_t idx = 0;
        std::uint32_t code = 0;
        unsigned told = 0, seq = 0;
        bool seen = false;
    };
    E e[kMemo];
    unsigned n = 0, next = 0;
    const E* At(std::uint16_t idx, std::uint32_t code) const noexcept {
        for (unsigned i = 0; i < n; ++i)
            if (e[i].idx == idx && e[i].code == code) return &e[i];
        return nullptr;
    }
    // This read's pick-ups learned; one no longer on his Sam is forgotten (picked up again it is a new pick-up).
    void Learn(const Seen* s, unsigned count, const Memo& memo) noexcept {
        for (unsigned i = 0; i < n; ++i) e[i].seen = false;
        for (unsigned i = 0; i < count; ++i) {
            if (!s[i].on_sam || !memo.WasGround(s[i].idx, s[i].code)) continue;
            E* x = const_cast<E*>(At(s[i].idx, s[i].code));
            if (!x) {
                if (n == kMemo) continue;
                x = &e[n++];
                *x = E{}, x->idx = s[i].idx, x->code = s[i].code, x->seq = next++;
            }
            x->seen = true;
        }
        unsigned k = 0;
        for (unsigned i = 0; i < n; ++i)
            if (e[i].seen) e[k++] = e[i];
        n = k;
    }
    // a before b in the census
    bool Before(const Seen& a, const Seen& b) const noexcept {
        const E* x = At(a.idx, a.code);
        const E* y = At(b.idx, b.code);
        if (!x || !y) return x && !y;
        const bool nx = x->told < kHeldTold, ny = y->told < kHeldTold;
        if (nx != ny) return nx;
        return nx ? x->seq < y->seq : x->seq > y->seq;
    }
    void Sent(const Census& c) noexcept {
        for (unsigned i = 0; i < c.n; ++i)
            if (c.p[i].flags & kHeld)
                if (E* x = const_cast<E*>(At(c.p[i].idx, c.p[i].code))) ++x->told;
    }
    // Another partner session, or her world loaded again (her copies lie on her ground again): all told anew.
    void Retell() noexcept {
        for (unsigned i = 0; i < n; ++i) e[i].told = 0;
    }
    void Clear() noexcept { n = 0; }
};

// The census changed enough to send now: another set of pieces, a flag, or a piece moved more than kMoveM.
inline bool CensusMoved(const Census& was, const Census& now) noexcept {
    if (was.n != now.n) return true;
    for (unsigned i = 0; i < now.n; ++i) {
        const Piece& a = was.p[i];
        const Piece& b = now.p[i];
        if (a.idx != b.idx || a.code != b.code || a.flags != b.flags || a.sid != b.sid || Dist(a.pos, b.pos) > kMoveM) return true;
    }
    return false;
}
inline bool SendDue(bool changed, double last_send_ms, double now_ms) noexcept {
    const double since = now_ms - last_send_ms;
    return (changed && since >= kSendEveryMs) || since >= kHeartbeatMs;
}

// ---------------------------------------------------------------- the receiver's props
// A local piece of that NameCode within kTwinM: the same piece lies in this world too (a save both loaded): no prop.
inline bool LocalTwin(const Piece& p, const Piece* local, unsigned n) noexcept {
    for (unsigned i = 0; i < n; ++i)
        if (local[i].code == p.code && !(local[i].flags & kHeld) && Dist(local[i].pos, p.pos) <= kTwinM) return true;
    return false;
}
enum class PropWhy : std::uint8_t { draw = 0, held, no_model, too_far, twin, carried };
inline const char* PropWhyText(PropWhy w) noexcept {
    switch (w) {
        case PropWhy::draw: return "drawn";
        case PropWhy::held: return "on the partner's Sam (drawn by the partner's gear)";
        case PropWhy::no_model: return "no model the game draws";
        case PropWhy::too_far: return "beyond 150 m";
        case PropWhy::twin: return "the same piece lies in this world";
        case PropWhy::carried: return "granted to this player, who carries its proxy (G69)";
    }
    return "?";
}
// `proxy_here` (round 43, G69): the guest carries a proxy of this piece (the host's census says kOwnGuest and her hand-over has a
// proxy with its session id): his piece is not drawn for her a second time.
inline PropWhy PropFor(const Piece& p, double dist_to_local, bool twin, bool proxy_here = false) noexcept {
    if (p.flags & kHeld) return PropWhy::held;
    if (proxy_here && (p.flags & kOwnGuest)) return PropWhy::carried;
    if (p.model == kModelNone || p.model >= kDrawModels) return PropWhy::no_model;
    if (!(dist_to_local <= kDrawM)) return PropWhy::too_far;
    if (twin) return PropWhy::twin;
    return PropWhy::draw;
}

// The guest's one info-log line for a refused request (native UI: the game's own info log; `host` the host's name).
inline void RefusalNotice(const char* host, Verdict v, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    out[0] = 0;
    const char* h = host && host[0] ? host : "The host";
    switch (v) {
        case Verdict::taken_host: std::snprintf(out, cap, "%s is carrying that cargo", h); break;
        case Verdict::not_possible: std::snprintf(out, cap, "%s's cargo cannot be handed over yet", h); break;
        case Verdict::gone: std::snprintf(out, cap, "That cargo is no longer in %s's world", h); break;
        default: break;  // granted, taken by her, unknown, hers: log only
    }
}

// ---------------------------------------------------------------- round 43 review fixes
// The guest's request ids: a per-process nonce in bits 16..30 (1..0x7FFF, from a seed such as the clock and the process id) and a
// counter in bits 0..15 (1..0xFFFF), so a rejoined guest's ids never repeat the previous process' (an older host keys its answers
// on the id alone) and never reach 0x80000000 and up (the host's own synthetic her-copy requests).
inline std::uint32_t RequestNonce(std::uint64_t seed) noexcept {
    std::uint64_t z = seed + 0x9E3779B97F4A7C15ull;  // splitmix64
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    return (static_cast<std::uint32_t>(z % 0x7FFFu) + 1u) << 16;
}
inline std::uint32_t NextRequestId(std::uint32_t nonce, std::uint32_t& counter) noexcept {
    counter = (counter & 0xFFFFu) + 1u;
    if (counter > 0xFFFFu) counter = 1;
    return (nonce & 0x7FFF0000u) | counter;
}

// The guest's memory of the requests the host answered (round 43 review fix: a second answer to the same request, after a resend
// that crossed the first answer, is ignored: no second info-log line, no second hand-over step). Revokes (id 0) always count.
struct AnsweredIds {
    static constexpr unsigned kKept = 32;
    std::uint32_t id[kKept] = {};
    unsigned next = 0;
    bool Has(std::uint32_t req) const noexcept {
        if (!req) return false;
        for (std::uint32_t x : id)
            if (x == req) return true;
        return false;
    }
    // True when this answer is a duplicate (already answered): ignore it. Otherwise remembers it.
    bool Duplicate(std::uint32_t req) noexcept {
        if (!req) return false;
        if (Has(req)) return true;
        id[next % kKept] = req, ++next;
        return false;
    }
    void Clear() noexcept {
        for (std::uint32_t& x : id) x = 0;
        next = 0;
    }
};

// Where one of the host's pieces is, from a LIVE read of it (round 43 review fix: not from the 1 Hz census, whose "in his shared
// vehicle" lags his unload onto his Sam by up to a second). DSBaggage2 +0x80 held, +0x90 its holder slot (+0 the carrier type,
// +0x28 the carrier), +0xD8 its entity index. Sam's carrier wins: a piece whose holder is on Sam's carrier is on his Sam whatever
// the census said.
// r20 (cargo_hold_menu): `away` is a piece that lies loose with no entity: every cargo menu takes the loose pieces' entities about
// 1 s after it opens (even 100 m from Sam), and a piece far from him streams out. It is where it was: nobody took it. Never
// `ground` (that would mark a far made piece as seen lying, and the next read would send a TAKE that deletes her cargo).
enum class Where : std::uint8_t { unknown = 0, ground, on_sam, shared_vehicle, other, away };
// r22: +0x21 is one of the game's live states (1..8, > 10). 9 is a piece his game gave up (0x142C692C0: deleted a moment later), 0 an
// empty slot, 10 not a piece it works on any more.
inline constexpr bool LiveState(std::uint8_t use) noexcept { return use && (static_cast<std::uint8_t>(use - 1) < 8 || use > 10); }
inline constexpr std::uint8_t kCarrierSam = 1;  // EDSBaggage2CarrierType: the player's own carrier (vehicle_cargo's kCarSam)
struct WhereIn {
    bool read = false;            // the piece read now: in use with the expected NameCode
    bool valid_state = false;     // its +0x21 state is one of the game's (1..8, > 10)
    std::uint8_t held = 0;        // +0x80
    bool has_holder = false;      // +0x90 not null
    bool holder_read = false;     // the holder slot's +0 carrier type and +0x28 carrier read (and their byte check passed)
    std::uint8_t carrier_type = 0;
    bool carrier_shared = false;  // that carrier is a live shared vehicle's (read now)
    bool has_entity = false;      // +0xD8 >= 0
    bool seat_pack = false;       // round 50 (r14, vehicle_cargo_seat=1): the holder slot is the vehicle's PassengerSeat (slot type 69):
                                  // the driver's own backpack while he drives, so the piece counts as on his Sam (no grant from it)
    bool menu_ground = false;     // r16 (B2, cargo_menu_ground=1): in the cargo menu's ground carrier (+0x80 0xC, its slot's +0 0xC;
                                  // cargorules::MenuGround): it lies on the ground (opening the menu adopts the loose pieces near Sam)
    bool away_on = false;         // r20 (cargo_hold_menu=1): a loose piece with no entity reads `away` (0: `other`, as v1.0.15)
    bool delivered = false;       // r20: +0x204 bit 0x80: a delivery took it (never `away`)
};
inline Where WhereOf(const WhereIn& in) noexcept {
    if (!in.read || !in.valid_state) return Where::unknown;
    if (in.menu_ground) return Where::ground;  // r16 (B2): never "elsewhere" (no TAKE, no his_first, no 'shown again' for it)
    if (in.has_holder) {
        if (!in.holder_read) return in.held == 1 ? Where::on_sam : Where::unknown;  // held, its carrier unknown: never hers
        if (in.carrier_type == kCarrierSam) return Where::on_sam;                    // Sam's carrier wins
        if (in.carrier_shared) return in.seat_pack ? Where::on_sam : Where::shared_vehicle;
        return Where::other;
    }
    if (in.held == 1) return Where::on_sam;  // held with no holder (not seen): treated as his
    if (in.has_entity) return Where::ground;
    return in.away_on && !in.delivered ? Where::away : Where::other;
}
// r20: where it lies untouched (a pick-up of hers holds it, a drop of hers moves it).
inline constexpr bool LiesThere(Where w) noexcept { return w == Where::ground || w == Where::away; }
// r20: the answer other files get (the hand-over, the vehicles): `away` is v1.0.15's `other` for them.
inline constexpr Where WhereOut(Where w) noexcept { return w == Where::away ? Where::other : w; }
inline const char* WhereText(Where w) noexcept {
    switch (w) {
        case Where::unknown: return "not readable";
        case Where::ground: return "on the ground";
        case Where::on_sam: return "on his Sam";
        case Where::shared_vehicle: return "in his shared vehicle";
        case Where::other: return "elsewhere in his world";
        case Where::away: return "loose with no entity (far away, or a cargo menu is up)";
    }
    return "?";
}
// Claim's host_held_now from the live read: 1 on his Sam, 0 on the ground / in his shared vehicle / elsewhere (no grant follows:
// the hand-over grants only a piece on the ground or in his shared vehicle), -1 not readable.
inline int HeldNowOf(Where w) noexcept { return w == Where::on_sam ? 1 : w == Where::unknown ? -1 : 0; }

// ---------------------------------------------------------------- GitHub issue #31: her own copy follows the host's piece
// (the guest of a host_save=1 session, session.ini cargo_follow; docs/coop-session.md "Her copy follows his piece"). Both worlds
// come from the host's save, so a piece lying on the ground (lost cargo, a drop before the session) lies in her sandbox too, at
// the same place (the twin rule: the same NameCode within kTwinM). When the host picks his up, carries it and puts it down (drops
// or throws it) elsewhere, her copy would still lie where it was and his piece would be a collision-off prop she cannot take.
// Instead her OWN copy follows his: the place where his piece first lay in his census (its origin) is remembered; while he carries
// it her copy is hidden where it lies (out of her census); when he puts it down her copy is moved to his piece's place (the game's
// own baggage transform setter) and shown: a real piece she can pick up, no prop of his there. Picked up again by him: hidden
// again, followed again. Picked up by her: hers (her sandbox only; his world never changes: his piece simply stays his, its prop
// is not drawn while it lies where she took hers). Never the host's world: his side keeps props. Pure part; world_cargo.cpp
// does the game side (tests/world_cargo_rules_tests.cpp).
//
// The user's Local test report after v1.0.6 ("I grabbed cargo and dropped it as host and it showed up on the guest screen but
// they couldn't pick it up"; session.ini cargo_spawn, the guest): a piece he put down that has NO copy in her world (he carried
// it in from his back or inventory: kFromSam, no origin; or her copy went: his pick-up revoked her grant and deleted it, a
// search at the origin found nothing) was a collision-off prop. With cargo_spawn=1 her game makes a REAL piece of that NameCode
// at his piece's place in HER sandbox (the game's own CreateBaggage export; never his world, never a save) and it follows like a
// copy from the save: his pick-up deletes it again (the game's DeleteBaggage; no hidden piece left by her), his next drop makes
// a new one, her pick-up makes it hers (the host's table sees her copy picked up: the hand-over grants his order cargo, she
// carries it as the proxy, exactly one owner). Off (the default until its run): every step below is as before.
inline constexpr unsigned kFollowMax = 32;
inline constexpr double kFollowMoveM = 0.3;  // his piece moved this far from where hers was put: hers is put there again
inline constexpr double kSpawnM = kCensusRadiusM;  // cargo_spawn: only a piece of his this close to her Sam is made in her world
inline constexpr unsigned kSpawnFailMax = 3;       // cargo_spawn: makes that failed (refused or never arrived) before his piece stays a prop
inline constexpr double kSpawnWaitMs = 6000;       // cargo_spawn: the made piece must be in her baggage array within this
enum class FollowSt : std::uint8_t {
    watch = 0,  // his piece lies where it first lay (hers, if any, lies there too: the twin rule; nothing moves)
    parked,     // he carries it: her copy hidden where it lies, out of her census
    placed,     // he put it down elsewhere: her copy moved to his piece's place and shown; his prop is not drawn
    hers,       // she picked her copy up: never followed again (his prop not drawn while his piece lies where she took hers)
    lost,       // no copy of hers at the origin (or it went): his piece is a prop as before (cargo_spawn: one is made)
    making,     // cargo_spawn: a piece of that NameCode requested at his piece's place in her world (its slot not known yet)
};
inline const char* FollowText(FollowSt s) noexcept {
    switch (s) {
        case FollowSt::watch: return "where it first lay";
        case FollowSt::parked: return "carried by the host (her copy hidden)";
        case FollowSt::placed: return "her copy at his piece's place";
        case FollowSt::hers: return "her copy taken by her";
        case FollowSt::lost: return "no copy of hers";
        case FollowSt::making: return "her copy being made at his piece's place";
    }
    return "?";
}
struct Follow {
    bool used = false;
    std::uint16_t host_idx = 0;  // his piece: the slot in his world and its NameCode (the census' idx and code)
    std::uint32_t code = 0;
    std::uint16_t sid = 0;
    float origin[3] = {};  // where his piece lay when his census first had it on the ground
    FollowSt st = FollowSt::watch;
    int her_idx = -1;      // her copy's slot (-1: not matched)
    float target[3] = {};  // where her copy was put last (placed), or asked for (making)
    float taken[3] = {};   // hers: where her copy lay when she took it
    double seen_ms = 0;    // his census had it last
    unsigned places = 0;
    // cargo_spawn
    bool no_origin = false;    // first seen on the ground after it was on his Sam (kFromSam): no copy of hers can lie there
    bool made = false;         // her copy is a piece her game made (CreateBaggage), not one her save put there
    double make_ms = 0;        // making: asked then
    unsigned spawn_fails = 0;  // makes refused or never arrived (kSpawnFailMax: his piece stays a prop)
    unsigned makes = 0;        // pieces made for it
};
// Her copy as read now from her world (its slot, her_idx).
struct HerView {
    bool known = false;  // the slot is in use with the follow's NameCode
    bool taken = false;  // on her Sam or on any holder (not on the ground any more)
    float pos[3] = {};
};
enum class FollowDo : std::uint8_t {
    none = 0,
    search,   // find her copy: a piece of that NameCode on the ground within kTwinM of the origin (then step again)
    park,     // hide her copy (st -> parked)
    place,    // put her copy at his piece's place and show it (st -> placed; target = his place)
    release,  // she took her copy: show it again (st -> hers)
    gone,     // her copy is not in her world any more (st -> lost)
    spawn,    // cargo_spawn: make a piece of that NameCode at his piece's place in her world (st -> making; SpawnWanted first)
    unmake,   // cargo_spawn: he picked his piece up (or it left his world): her made copy deleted (st -> lost)
};
inline const char* FollowDoText(FollowDo d) noexcept {
    switch (d) {
        case FollowDo::none: return "none";
        case FollowDo::search: return "search";
        case FollowDo::park: return "park";
        case FollowDo::place: return "place";
        case FollowDo::release: return "release";
        case FollowDo::gone: return "gone";
        case FollowDo::spawn: return "spawn";
        case FollowDo::unmake: return "unmake";
    }
    return "?";
}
// One step of one follow. `p`: his piece in his current census (nullptr: not in it: out of his census, delivered, in a vehicle:
// nothing changes). `her`: her copy read now (only when her_idx >= 0). The caller carries the action out and then calls
// FollowDone (or FollowSearched after a search). Pure decision: the state changes in FollowDone.
// `spawn_on` (cargo_spawn=1): a lost follow whose piece lies on his ground asks for a made copy (spawn; the caller checks
// SpawnWanted), a made copy is deleted when he picks his piece up (unmake) or when `his_gone` (his complete census no longer has
// it although its place lies well inside it: delivered or gone from his world), and her taken copy that left her world (a
// revoke deleted her proxy, she delivered it) ends the follow's "hers" (gone -> lost: his next drop gets a new copy).
// spawn_on false: exactly the steps before cargo_spawn.
inline FollowDo FollowStep(const Follow& f, const Piece* p, const HerView& her, bool spawn_on = false, bool his_gone = false) noexcept {
    if (!f.used || f.st == FollowSt::making) return FollowDo::none;  // making: the caller looks for the new slot
    if (f.st == FollowSt::lost) return spawn_on && p && !(p->flags & kHeld) ? FollowDo::spawn : FollowDo::none;
    if (f.st == FollowSt::hers) return spawn_on && f.her_idx >= 0 && !her.known ? FollowDo::gone : FollowDo::none;  // FollowCovers handles the rest
    if (f.her_idx >= 0) {
        if (!her.known) return FollowDo::gone;
        if (her.taken) return FollowDo::release;
    }
    if (!p) return spawn_on && f.made && f.st == FollowSt::placed && his_gone ? FollowDo::unmake : FollowDo::none;
    const bool held = (p->flags & kHeld) != 0;
    if (held) {
        if (f.st == FollowSt::parked) return FollowDo::none;
        if (spawn_on && f.made && f.her_idx >= 0) return FollowDo::unmake;
        return f.her_idx < 0 ? FollowDo::search : FollowDo::park;
    }
    if (f.st == FollowSt::watch && Dist(p->pos, f.origin) <= kTwinM) return FollowDo::none;  // never moved: the twin rule
    if (f.her_idx < 0) return FollowDo::search;
    if (f.st != FollowSt::placed || Dist(p->pos, f.target) > kFollowMoveM) return FollowDo::place;
    return FollowDo::none;
}
// The action was carried out (ok) or failed (her copy is left as it is: lost, his piece a prop as before).
inline void FollowDone(Follow& f, FollowDo d, bool ok, const Piece* p) noexcept {
    switch (d) {
        case FollowDo::park: f.st = ok ? FollowSt::parked : FollowSt::lost; break;
        case FollowDo::place:
            if (ok && p) {
                f.st = FollowSt::placed, ++f.places;
                std::memcpy(f.target, p->pos, sizeof(f.target));
            } else f.st = FollowSt::lost;
            break;
        case FollowDo::release:  // where her copy lay when she took it: his place (placed) or the origin
            std::memcpy(f.taken, f.st == FollowSt::placed ? f.target : f.origin, sizeof(f.taken));
            f.st = FollowSt::hers;
            break;
        case FollowDo::gone: f.st = FollowSt::lost, f.her_idx = -1, f.made = false; break;
        case FollowDo::spawn:  // asked (ok) or refused: a refusal counts against kSpawnFailMax
            if (ok && p) {
                f.st = FollowSt::making, f.her_idx = -1, f.made = false;
                std::memcpy(f.target, p->pos, sizeof(f.target));
            } else ++f.spawn_fails;
            break;
        case FollowDo::unmake: f.st = FollowSt::lost, f.her_idx = -1, f.made = false; break;
        default: break;
    }
}
// The search's result: her copy's slot (-1: none there: lost, his piece a prop as before).
inline void FollowSearched(Follow& f, int her_idx) noexcept {
    if (her_idx < 0) f.st = FollowSt::lost;
    f.her_idx = her_idx;
}
// cargo_spawn: a lost follow's spawn goes ahead only for his piece on the ground within kSpawnM of her Sam (`dist`; < 0 unknown:
// no), with no piece of hers of that NameCode lying there (`twin`), not granted to her (kOwnGuest: she carries its proxy), and
// fewer than kSpawnFailMax failed makes.
inline bool SpawnWanted(const Follow& f, const Piece& p, double dist, bool twin) noexcept {
    if (!f.used || f.st != FollowSt::lost || (p.flags & (kHeld | kOwnGuest)) || twin) return false;
    if (f.spawn_fails >= kSpawnFailMax) return false;
    return dist >= 0 && dist <= kSpawnM;
}
// cargo_spawn: a piece of hers already lies at his piece's place (a copy with no entity now, the search's find): it is her copy
// there (placed, not made: it is moved, hidden and shown like a copy from the save, never deleted).
inline void FollowAdopt(Follow& f, int her_idx, const Piece& p) noexcept {
    f.st = FollowSt::placed, f.her_idx = her_idx, f.made = false;
    std::memcpy(f.target, p.pos, sizeof(f.target));
}
// cargo_spawn: the made piece is in her world at slot her_idx (placed at his piece's place, made: deleted when he picks his up).
inline void FollowMade(Follow& f, int her_idx) noexcept {
    if (f.st != FollowSt::making || her_idx < 0) return;
    f.st = FollowSt::placed, f.her_idx = her_idx, f.made = true;
    ++f.places, ++f.makes;
}
// cargo_spawn: the made piece did not arrive within kSpawnWaitMs: lost again (counts against kSpawnFailMax).
inline bool FollowMakeLate(const Follow& f, double now_ms) noexcept { return f.st == FollowSt::making && now_ms - f.make_ms > kSpawnWaitMs; }
inline void FollowMakeFailed(Follow& f) noexcept {
    if (f.st != FollowSt::making) return;
    f.st = FollowSt::lost, f.her_idx = -1, f.made = false;
    ++f.spawn_fails;
}
// His piece is not drawn as a prop for her: her copy lies at its place (placed), or she took her copy where his still lies (hers),
// or (cargo_spawn) her copy is being made there.
inline bool FollowCovers(const Follow& f, const Piece& p) noexcept {
    if (!f.used || f.host_idx != p.idx || f.code != p.code || (p.flags & kHeld)) return false;
    if (f.st == FollowSt::placed || f.st == FollowSt::making) return Dist(p.pos, f.target) <= kTwinM;
    if (f.st == FollowSt::hers) return Dist(p.pos, f.taken) <= kTwinM;
    return false;
}
struct Follows {
    Follow f[kFollowMax];
    unsigned evicted = 0;
    Follow* Find(std::uint16_t host_idx, std::uint32_t code) noexcept {
        for (Follow& x : f)
            if (x.used && x.host_idx == host_idx && x.code == code) return &x;
        return nullptr;
    }
    // Her slot is a parked copy (her census and her twin list leave it out).
    bool Parked(int her_idx, std::uint32_t code) const noexcept {
        for (const Follow& x : f)
            if (x.used && x.st == FollowSt::parked && x.her_idx == her_idx && x.code == code) return true;
        return false;
    }
    // Her slot is already some follow's copy (a search never takes it twice).
    bool Bound(int her_idx) const noexcept {
        for (const Follow& x : f)
            if (x.used && x.her_idx == her_idx && her_idx >= 0 && x.st != FollowSt::lost && x.st != FollowSt::hers) return true;
        return false;
    }
    // One census of the host's: each piece on the ground seen for the first time gets its origin (a full table drops the oldest
    // entry that has nothing of hers bound: watch or lost). Returns the count added. `spawn_on` (cargo_spawn): a piece first seen
    // on the ground after it was on his Sam (kFromSam) gets a follow too, with no origin, lost from the start (a copy is made).
    unsigned Learn(const Piece* p, unsigned n, double now_ms, bool spawn_on = false) noexcept {
        unsigned added = 0;
        for (unsigned i = 0; i < n; ++i) {
            Follow* x = Find(p[i].idx, p[i].code);
            if (x) {
                x->seen_ms = now_ms;
                if (p[i].sid) x->sid = p[i].sid;
                continue;
            }
            if (p[i].flags & kHeld) continue;  // first seen on his Sam: no origin known
            // Review fix: first seen on the ground after it was on his Sam this session (kFromSam: he dropped, threw or spilled it):
            // where it lies is his drop spot, not where the save has it, so no copy of hers can lie there; no origin, no follow.
            const bool no_origin = (p[i].flags & kFromSam) != 0;
            if (no_origin && !spawn_on) continue;
            Follow* slot = nullptr;
            for (Follow& y : f)
                if (!y.used) {
                    slot = &y;
                    break;
                }
            if (!slot) {
                for (Follow& y : f)
                    if ((y.st == FollowSt::watch && y.her_idx < 0) || y.st == FollowSt::lost)
                        if (!slot || y.seen_ms < slot->seen_ms) slot = &y;
                if (!slot) continue;
                ++evicted;
            }
            *slot = Follow{};
            slot->used = true, slot->host_idx = p[i].idx, slot->code = p[i].code, slot->sid = p[i].sid, slot->seen_ms = now_ms;
            std::memcpy(slot->origin, p[i].pos, sizeof(slot->origin));
            if (no_origin) slot->no_origin = true, slot->st = FollowSt::lost;
            ++added;
        }
        return added;
    }
    // Her world was loaded again: her slots are not valid any more and her copies lie where her save has them (back at the
    // origin): every follow starts again from watch (his pieces' origins stay: his world did not change). A follow with no
    // origin (cargo_spawn: his piece was carried in) starts again from lost (her made copy went with her world: a new one is made).
    void HerWorldReset() noexcept {
        for (Follow& x : f)
            if (x.used) {
                x.st = x.no_origin ? FollowSt::lost : FollowSt::watch, x.her_idx = -1, x.places = 0;
                x.made = false, x.spawn_fails = 0, x.make_ms = 0;
            }
    }
    void Clear() noexcept {
        for (Follow& x : f) x = Follow{};
    }
    unsigned Count(FollowSt s) const noexcept {
        unsigned n = 0;
        for (const Follow& x : f) n += (x.used && x.st == s) ? 1u : 0u;
        return n;
    }
};

// One piece of her world the copy search looks at (SearchHer reads them from her baggage array; the choice is pure).
struct HerCand {
    int idx = -1;
    std::uint32_t code = 0;
    float pos[3] = {};
    bool lying = false;  // in use, on no holder, not held, not delivered
    bool hers = false;   // it was on her Sam earlier this session (her own census memo): a piece she carried, dropped or threw
};
// Review fix: her copy of his piece is only a piece the save put there: the nearest lying piece of that NameCode within kTwinM
// of his piece's origin that she never had on her Sam this session (her own cargo, dropped next to his, is never taken over)
// and that no other follow has. -1: none.
inline int PickHerCopy(const HerCand* c, unsigned n, std::uint32_t code, const float origin[3], const Follows& fs) noexcept {
    int best = -1;
    double bd = kTwinM;
    for (unsigned i = 0; i < n; ++i) {
        const HerCand& x = c[i];
        if (!x.lying || x.hers || x.code != code || x.idx < 0 || !Finite3(x.pos)) continue;
        const double d = Dist(x.pos, origin);
        if (d > bd || fs.Bound(x.idx)) continue;
        bd = d, best = x.idx;
    }
    return best;
}

// ---------------------------------------------------------------- GitHub issue #36: her drop is a real piece for the host
// (session.ini cargo_give, both games; docs/coop-session.md "Her drop, a real piece for the host"). Before, a piece the guest put
// down (a drop, a throw) was only a collision-off prop on the host's screen: he could see it, not take it. Now his game gets a REAL
// piece there, and the piece exists once:
//  * one of HIS pieces (her proxy of it, or her copy of it that followed his piece; her census names it with his session id): his
//    real piece is moved to her piece's place with the game's own baggage transform setter (the follow in reverse): the same piece;
//  * gear from her kit (a ladder, an anchor, a weapon: dev give's allow list) that names none of his pieces: a real piece of that
//    NameCode is made at her piece's place in his world (the game's CreateBaggage, as cargo_spawn does on her side), once per piece
//    of hers this session (GivenSet). Review fix (round 12): any other piece without a session id (materials, cargo she picked up
//    in her copy of the save, a pack piece re-added after a load) may still lie elsewhere in his world: it stays a prop; a piece
//    that names one of his pieces is only ever moved, never made.
// When he picks it up (the game's own pick-up), her piece goes: BAG1 TAKE (type 10) asks her game to delete it (the game's
// DeleteBaggage; her proxy is left to the hand-over, whose revoke removes it). When she takes hers back first (or it leaves her
// world), a piece made for it goes from his world; a piece of his that was moved stays where it lies (it is his). Order cargo
// with no piece of his named is never made in his world (it exists once). Review fix (round 12): the link going keeps every give
// (a TAKE not answered goes again when the link is back); her world loaded again ends the gives and a made piece still lying stays
// in his world (her piece went with her old world, or her new world has it from his save: his is a piece of his world either
// way), it is never deleted then. Pure part; world_cargo.cpp does the game side.
// r15 (B2, cargo_drop): 192 (was 24), the ledger's size: every piece she drops anywhere is a give (made or moved) until he takes it.
inline constexpr unsigned kGiveMax = 192;
inline constexpr double kGiveM = kCensusRadiusM;    // only a piece of hers this close to his Sam gets a real piece in his world
inline constexpr double kGiveWaitMs = 6000;         // a made piece must be in his baggage array within this
inline constexpr unsigned kGiveFailMax = 3;         // makes / moves that failed for one piece of hers (then it stays a prop)
inline constexpr double kGiveMoveM = 0.3;           // her piece moved this far from where his was put: his is put there again
inline constexpr double kTakeRetryMs = 2000;        // an unanswered TAKE goes again (the same id)
inline constexpr unsigned kTakeTries = 5;
inline constexpr double kTakeNearM = 5.0;           // her piece must lie this close to the place named in the TAKE (or be on her Sam)
inline constexpr double kGiveHelloMs = 5000;        // her GIVE hello (type 12): she takes TAKE
inline constexpr double kGiveHelloStaleMs = 15000;  // no hello for this long: she does not take TAKE (an older build, the link)
inline constexpr double kGiveQuietMs = 4000;        // a give that ended: no new one for that piece of hers this long (her 1 Hz census may still list
                                                    // a piece her game already deleted on a TAKE: never a second piece made for it)

enum class GiveDo : std::uint8_t { none = 0, move, make };
enum class GiveWhy : std::uint8_t { ok = 0, no_peer, held, not_hers, twin, distant, his_held, his_unknown, order, failed, his_named, not_gear, given };
inline const char* GiveWhyText(GiveWhy w) noexcept {
    switch (w) {
        case GiveWhy::ok: return "ok";
        case GiveWhy::no_peer: return "her build does not take TAKE (no GIVE hello)";
        case GiveWhy::held: return "on her Sam";
        case GiveWhy::not_hers: return "not put down by her this session (a piece of the save both worlds have, or of her world only)";
        case GiveWhy::twin: return "a piece of that NameCode lies there in his world already (the same piece)";
        case GiveWhy::distant: return "too far from his Sam";
        case GiveWhy::his_held: return "his piece is on his Sam or in his vehicle: never a second one";
        case GiveWhy::his_unknown: return "his piece could not be read";
        case GiveWhy::order: return "order cargo with no piece of his named: never made in his world (it exists once)";
        case GiveWhy::failed: return "it failed too often";
        case GiveWhy::his_named: return "it names one of his pieces that is not on his ground now (held, delivered, or his world loaded again): never a second one";
        case GiveWhy::not_gear: return "not gear from her kit (a piece of the save his world may still have elsewhere): stays a prop";
        case GiveWhy::given: return "a piece was made for it once already this session: never a second one";
    }
    return "?";
}
struct GiveIn {
    bool peer_takes = false;  // her GIVE hello is fresh (her game deletes her piece when he takes his)
    std::uint8_t flags = 0;   // her census piece's flags (kHeld, kOrder, kFromSam)
    bool twin = false;        // a piece of that NameCode lies within kTwinM of it in his world
    double dist = -1;         // from his Sam (< 0 unknown: no)
    bool bound = false;       // her piece names one of his pieces (a session id with the same NameCode, his slot known)
    Where his = Where::unknown;  // that piece of his, read now
    unsigned fails = 0;
    // Review fixes (round 12): a make only for her own gear, once.
    bool names_his = false;   // her piece carries a session id at all (his world has a counterpart, bound or not)
    bool gear = false;        // its NameCode is gear from her kit (dev give's allow list: weapons, tools, equipment)
    bool given = false;       // a piece was made in his world for this piece of hers already this session (GivenSet)
};
// What his game does for one piece of hers lying on the ground (no give for it yet). Pure.
inline GiveDo GiveDecide(const GiveIn& in, GiveWhy* why) noexcept {
    GiveWhy w = GiveWhy::ok;
    GiveDo d = GiveDo::none;
    if (!in.peer_takes) w = GiveWhy::no_peer;
    else if (in.flags & kHeld) w = GiveWhy::held;
    else if (!(in.flags & kFromSam)) w = GiveWhy::not_hers;
    else if (in.twin) w = GiveWhy::twin;
    else if (!(in.dist >= 0 && in.dist <= kGiveM)) w = GiveWhy::distant;
    else if (in.fails >= kGiveFailMax) w = GiveWhy::failed;
    else if (in.bound) {
        if (in.his == Where::ground) d = GiveDo::move;
        else w = in.his == Where::unknown || in.his == Where::away ? GiveWhy::his_unknown : GiveWhy::his_held;  // r20: away: asked again
    } else if (in.names_his) w = GiveWhy::his_named;  // a session id proves his counterpart: never made (review fix)
    else if (in.flags & kOrder) w = GiveWhy::order;
    else if (!in.gear) w = GiveWhy::not_gear;          // a piece of the save: his world may still have it elsewhere (review fix)
    else if (in.given) w = GiveWhy::given;             // made once already: never twice (review fix)
    else d = GiveDo::make;
    if (why) *why = w;
    return d;
}

enum class GiveSt : std::uint8_t {
    making = 0,  // a piece of that NameCode asked at her piece's place in his world (its slot not known yet)
    lying,       // his real piece lies at her piece's place (moved or made)
    taken,       // he picked it up: her piece is asked to go (TAKE), until her game answers
    ended,       // nothing more to do (kept for the counts until the slot is reused)
};
inline const char* GiveStText(GiveSt s) noexcept {
    switch (s) {
        case GiveSt::making: return "being made in his world";
        case GiveSt::lying: return "his piece at her piece's place";
        case GiveSt::taken: return "taken by him (her piece asked to go)";
        case GiveSt::ended: return "ended";
    }
    return "?";
}
struct Give {
    bool used = false;
    std::uint16_t her_idx = 0;  // her piece: her slot and NameCode (her census' idx and code)
    std::uint32_t code = 0;
    std::uint16_t sid = 0;      // the moved piece's session id (0: a made piece)
    bool made = false;          // his piece was made for it (CreateBaggage), not moved
    GiveSt st = GiveSt::making;
    int host_idx = -1;          // his piece's slot (-1: not known yet)
    float at[3] = {};           // where his piece was put (her piece's place)
    double ask_ms = 0;          // making: asked then
    unsigned fails = 0, moves = 0;
    std::uint32_t take_id = 0;  // taken: the TAKE's id, when it went, how often
    double take_ms = 0;
    unsigned take_tries = 0;
    double end_ms = 0;  // ended then
    bool seen_ground = false;  // his piece was read lying on his ground (with an entity) at least once while lying
    // r22: her game refused the TAKE of a piece he took while it was held for her (hers lies elsewhere: her put-down has not settled
    // yet, or it is in a vehicle). Kept `taken` until kTakeRefusedKeepMs after this, so her DROP finds that he has it.
    double refused_ms = -1;
};
// The TAKE ids of a hold that ended with his pick-up (lost_take); the give's own TAKEs have 0x40000000.
inline constexpr std::uint32_t kHoldTakeId = 0x50000000u;
// Her put-down settles within 3 s (droprules::kSettleMaxMs) and her outbox sends its DROP again every 2 s.
inline constexpr double kTakeRefusedKeepMs = 15000;
inline bool TakeWaitsForDrop(const Give& g, bool refused) noexcept { return refused && !g.made && (g.take_id & 0xF0000000u) == kHoldTakeId; }
inline void GiveEnd(Give& g, double now_ms) noexcept { g.st = GiveSt::ended, g.end_ms = now_ms; }
// Where her piece is now, from her newest census: `q` her piece by slot and NameCode (nullptr: not in it). Her piece lying where his
// was put; moved (lying elsewhere); taken (on her Sam again); gone (her complete census does not have it although its place lies
// well inside it); unknown (no news: out of her census' reach).
enum class HerSide : std::uint8_t { lying = 0, moved, taken, gone, unknown };
inline HerSide GiveHerSide(const Give& g, const Piece* q, bool complete, const float sam[3], double radius) noexcept {
    if (q) {
        if (q->flags & kHeld) return HerSide::taken;
        return Dist(q->pos, g.at) > kGiveMoveM ? HerSide::moved : HerSide::lying;
    }
    if (complete && sam && Dist(g.at, sam) <= radius - kGoneMarginM) return HerSide::gone;
    return HerSide::unknown;
}
enum class GiveStep : std::uint8_t {
    none = 0,
    take,    // he picked his piece up (on his Sam, or into his shared vehicle): TAKE her piece (st -> taken)
    unmake,  // she took hers back or it left her world: the piece made for it deleted from his world (st -> ended)
    leave,   // she took hers back or it left her world: his moved piece stays where it lies, it is his (st -> ended)
    again,   // her piece moved on (rolled, picked up and put down again): his is put at her place again
    end,     // his piece is not readable any more (its slot gone): nothing more (st -> ended); a made piece stays given (GivenSet)
};
inline const char* GiveStepText(GiveStep s) noexcept {
    switch (s) {
        case GiveStep::none: return "none";
        case GiveStep::take: return "take";
        case GiveStep::unmake: return "unmake";
        case GiveStep::leave: return "leave";
        case GiveStep::again: return "again";
        case GiveStep::end: return "end";
    }
    return "?";
}
// One step of a lying give. `his`: his piece read now (LiveWhere); `her`: GiveHerSide. His pick-up wins over hers (the host's world
// decides): a piece on his Sam is taken even when her census says she took hers too (her game deletes it from her Sam).
// Review fix (round 12): a piece that lay on his ground and is now anywhere else his game controls (another carrier, a floating
// carrier, no entity) is taken too: her piece goes, his stays (never two). Before it was read lying once, `other` waits (a made
// piece can be in the array before its entity is). r20 (cargo_hold_menu): `away` (loose, no entity) is nobody's pick-up: none.
inline GiveStep GiveHostStep(const Give& g, Where his, HerSide her) noexcept {
    if (!g.used || g.st != GiveSt::lying) return GiveStep::none;
    if (his == Where::on_sam || his == Where::shared_vehicle) return GiveStep::take;
    if (his == Where::other) return g.seen_ground ? GiveStep::take : GiveStep::none;
    if (his == Where::unknown) return GiveStep::end;
    if (his == Where::away) return GiveStep::none;
    if (her == HerSide::taken || her == HerSide::gone) return g.made ? GiveStep::unmake : GiveStep::leave;
    if (her == HerSide::moved) return GiveStep::again;
    return GiveStep::none;
}
struct Gives {
    Give g[kGiveMax];
    Give* Find(std::uint16_t her_idx, std::uint32_t code) noexcept {
        for (Give& x : g)
            if (x.used && x.st != GiveSt::ended && x.her_idx == her_idx && x.code == code) return &x;
        return nullptr;
    }
    // The give whose piece of his is at slot host_idx (a made or moved piece; the host's census leaves nothing out for it).
    Give* ByHost(int host_idx, std::uint32_t code) noexcept {
        for (Give& x : g)
            if (x.used && x.st != GiveSt::ended && x.host_idx == host_idx && host_idx >= 0 && x.code == code) return &x;
        return nullptr;
    }
    // A free entry (an ended one is reused, oldest first by slot order); nullptr when every one is busy.
    Give* New() noexcept {
        for (Give& x : g)
            if (!x.used) return &(x = Give{});
        for (Give& x : g)
            if (x.st == GiveSt::ended) return &(x = Give{});
        return nullptr;
    }
    unsigned Count(GiveSt s) const noexcept {
        unsigned n = 0;
        for (const Give& x : g) n += (x.used && x.st == s) ? 1u : 0u;
        return n;
    }
    // A give of her piece ended less than kGiveQuietMs ago (no new one yet).
    bool Quiet(std::uint16_t her_idx, std::uint32_t code, double now_ms) const noexcept {
        for (const Give& x : g)
            if (x.used && x.st == GiveSt::ended && x.her_idx == her_idx && x.code == code && now_ms - x.end_ms < kGiveQuietMs) return true;
        return false;
    }
    // Failed makes / moves remembered for her piece (an ended give of it).
    unsigned FailsOf(std::uint16_t her_idx, std::uint32_t code) const noexcept {
        unsigned f = 0;
        for (const Give& x : g)
            if (x.used && x.her_idx == her_idx && x.code == code && x.fails > f) f = x.fails;
        return f;
    }
    void Clear() noexcept {
        for (Give& x : g) x = Give{};
    }
};
// Review fix (round 12): the pieces of hers a piece was made for in his world this session (her slot and NameCode). A made piece
// is never made twice for one piece of hers: a TAKE that failed, was refused or went unanswered, a give that ended with his piece
// on a carrier, a link drop: her piece may still lie there, but his world has its piece already. Dropped only when her piece is
// known gone (her answer deleted / not there / her proxy), when the piece made for it was deleted from his world again (she took
// hers back) or never came (the create faulted); cleared when her world is loaded again (her slots are not valid then).
inline constexpr unsigned kGivenMax = 48;
struct GivenSet {
    struct Key {
        std::uint16_t idx = 0;
        std::uint32_t code = 0;
    };
    Key k[kGivenMax];
    unsigned n = 0;
    bool Has(std::uint16_t idx, std::uint32_t code) const noexcept {
        for (unsigned i = 0; i < n; ++i)
            if (k[i].idx == idx && k[i].code == code) return true;
        return false;
    }
    void Put(std::uint16_t idx, std::uint32_t code) noexcept {
        if (Has(idx, code)) return;
        if (n == kGivenMax) {  // the oldest goes
            for (unsigned i = 1; i < kGivenMax; ++i) k[i - 1] = k[i];
            --n;
        }
        k[n].idx = idx, k[n].code = code, ++n;
    }
    void Drop(std::uint16_t idx, std::uint32_t code) noexcept {
        for (unsigned i = 0; i < n; ++i)
            if (k[i].idx == idx && k[i].code == code) {
                for (unsigned j = i + 1; j < n; ++j) k[j - 1] = k[j];
                --n;
                return;
            }
    }
    void Clear() noexcept { n = 0; }
};

// The wire (BAG1, world cargo's link channel 6; only to a partner whose GIVE hello is fresh):
//   take   (type 10, the host to the guest): 8 u32 take id, 12 u16 her slot, 14 u16 sid (his piece's, 0 a made one), 16 u32
//          code, 20 f32 x3 where his piece was put (her piece's place).                                                 32 B
//   taken  (type 11, the guest to the host; a = TakeResult): 8 u32 take id, 12 u16 her slot, 14 u16 0, 16 u32 code.    20 B
//   hello  (type 12, the guest to the host; a = 1): 8 u32 her world serial.                                              12 B
inline constexpr std::uint8_t kTypeTake = 10, kTypeTaken = 11, kTypeGiveHello = 12;
inline constexpr std::size_t kTakeSize = 32, kTakenSize = 20, kGiveHelloSize = 12;
enum class TakeResult : std::uint8_t {
    deleted = 1,    // her piece deleted from her world (the game's DeleteBaggage)
    proxy = 2,      // her proxy of his piece: left to the hand-over (his pick-up revokes her grant, the revoke removes it)
    not_there = 3,  // the slot no longer holds that piece (she delivered it, it went with her world): nothing to do
    refused = 4,    // not on the ground near that place nor on her Sam (in a vehicle, a locker): left as it is
    failed = 5,     // the delete was refused or faulted
};
inline const char* TakeResultText(TakeResult r) noexcept {
    switch (r) {
        case TakeResult::deleted: return "her piece deleted from her world";
        case TakeResult::proxy: return "her proxy of his piece: the hand-over removes it";
        case TakeResult::not_there: return "her piece is not in her world any more";
        case TakeResult::refused: return "her piece is not on the ground there nor on her Sam: left as it is";
        case TakeResult::failed: return "her piece could NOT be deleted";
    }
    return "?";
}
struct Take {
    std::uint32_t id = 0;
    std::uint16_t her_idx = 0, sid = 0;
    std::uint32_t code = 0;
    float pos[3] = {};
};
inline std::size_t EncodeTake(const Take& t, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kTakeSize || t.id == 0 || !Finite3(t.pos)) return 0;
    using namespace detail;
    std::size_t at = 0;
    Head(out, at, static_cast<Type>(kTypeTake), 0, 0);
    P32(out, at, t.id), P16(out, at, t.her_idx), P16(out, at, t.sid), P32(out, at, t.code);
    for (float v : t.pos) PF(out, at, v);
    return at;
}
inline bool DecodeTake(const std::uint8_t* d, std::size_t size, Take& t) noexcept {
    if (TypeOf(d, size) != kTypeTake || size != kTakeSize) return false;
    using namespace detail;
    std::size_t at = 8;
    Take x;
    x.id = G32(d, at), x.her_idx = G16(d, at), x.sid = G16(d, at), x.code = G32(d, at);
    for (float& v : x.pos) v = GF(d, at);
    if (x.id == 0 || !Finite3(x.pos)) return false;
    t = x;
    return true;
}
struct Taken {
    std::uint32_t id = 0;
    TakeResult result = TakeResult::failed;
    std::uint16_t her_idx = 0;
    std::uint32_t code = 0;
};
inline std::size_t EncodeTaken(const Taken& t, std::uint8_t* out, std::size_t cap) noexcept {
    const std::uint8_t r = static_cast<std::uint8_t>(t.result);
    if (!out || cap < kTakenSize || t.id == 0 || r < 1 || r > 5) return 0;
    using namespace detail;
    std::size_t at = 0;
    Head(out, at, static_cast<Type>(kTypeTaken), r, 0);
    P32(out, at, t.id), P16(out, at, t.her_idx), P16(out, at, 0), P32(out, at, t.code);
    return at;
}
inline bool DecodeTaken(const std::uint8_t* d, std::size_t size, Taken& t) noexcept {
    if (TypeOf(d, size) != kTypeTaken || size != kTakenSize) return false;
    using namespace detail;
    std::size_t at = 6;
    const std::uint8_t r = G8(d, at);
    G8(d, at);
    if (r < 1 || r > 5) return false;
    Taken x;
    x.result = static_cast<TakeResult>(r);
    x.id = G32(d, at), x.her_idx = G16(d, at);
    G16(d, at);
    x.code = G32(d, at);
    if (x.id == 0) return false;
    t = x;
    return true;
}
inline std::size_t EncodeGiveHello(std::uint32_t world, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kGiveHelloSize) return 0;
    using namespace detail;
    std::size_t at = 0;
    Head(out, at, static_cast<Type>(kTypeGiveHello), 1, 0);
    P32(out, at, world);
    return at;
}
inline bool DecodeGiveHello(const std::uint8_t* d, std::size_t size, std::uint32_t* world) noexcept {
    if (TypeOf(d, size) != kTypeGiveHello || size != kGiveHelloSize || d[6] != 1) return false;
    using namespace detail;
    std::size_t at = 8;
    const std::uint32_t w = G32(d, at);
    if (world) *world = w;
    return true;
}
// Her game's answer to a TAKE, from her piece read now: `known` the slot is in use with that NameCode; `proxy` it is her proxy of
// one of his pieces (the hand-over's); `on_sam` held by her Sam; `on_ground` lying (no holder, not held); `dist` from the place
// named in the TAKE. Pure: the caller deletes on `deleted` (and answers `failed` when the delete does not go).
inline TakeResult TakeDecide(bool known, bool proxy, bool on_sam, bool on_ground, double dist) noexcept {
    if (!known) return TakeResult::not_there;
    if (proxy) return TakeResult::proxy;
    if (on_sam) return TakeResult::deleted;
    if (on_ground && dist >= 0 && dist <= kTakeNearM) return TakeResult::deleted;
    return TakeResult::refused;
}
// Her answer to a TAKE says her piece is gone from her world (its slot free for another piece): the given mark can go.
inline bool TakeLeftNoPiece(TakeResult r) noexcept { return r == TakeResult::deleted || r == TakeResult::not_there || r == TakeResult::proxy; }

}  // namespace st::wcargorules
