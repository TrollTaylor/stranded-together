#pragma once
// Round 43 (M9 G71): cargo in shared vehicles, the pure part (vehicle_cargo.{hpp,cpp}; docs/coop-session.md "Vehicle cargo").
// No game. The host's census of each shared vehicle's carrier is the truth: VCAR (BAG1 type 8) carries it to the guest, whose
// sandbox copy of that carrier is cleared of the host's pieces (nothing duplicates) and who draws them as collision-off props.
// Her load of a G69 proxy into a shared host vehicle is refused (no game path puts a piece into his carrier on his real save
// within the sanctioned effects); her unload is a request through the hand-over (a grant gives her the proxy).
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "world_cargo_rules.hpp"

namespace st::vcargorules {
namespace W = wcargorules;

// ---------------------------------------------------------------- the gate
// On for a host or the guest of a host_save=1 session with vehicle_cargo=1 and the world cargo (its table, its BAG1) on.
enum class Gate : std::uint8_t { on = 0, off_solo, off_switch, off_host_save, off_world_cargo };
inline Gate GateOf(int role, bool host_save, bool key, bool wcargo_on) noexcept {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (!key) return Gate::off_switch;
    if (!host_save) return Gate::off_host_save;
    if (!wcargo_on) return Gate::off_world_cargo;
    return Gate::on;
}
inline const char* GateText(Gate g) noexcept {
    switch (g) {
        case Gate::on: return "on";
        case Gate::off_solo: return "off (no co-op role)";
        case Gate::off_switch: return "off (vehicle_cargo=0)";
        case Gate::off_host_save: return "off (not a host_save=1 session: the guest plays her own world)";
        case Gate::off_world_cargo: return "off (the world cargo is off: no cargo table, no BAG1)";
    }
    return "?";
}

// ---------------------------------------------------------------- VCAR (BAG1 type 8, host -> guest)
// Header 16 B: "BAG1", version, type 8, vehicles, pieces, u32 seq, u32 the host's world serial. Per vehicle 8 B: u32 the host's
// vehicle id, u8 kind, u8 pieces, u8 left out, u8 0. Per piece 28 B: u16 sid (0: not in the table), u16 his slot, u32 NameCode,
// u8 model, u8 case, u8 slot type, u8 flags, i16 x3 its place in the vehicle's frame (mm), i16 x4 its rotation (quaternion
// / 32767), u16 order (low 16 bits). At most 4 vehicles and 32 pieces: 944 B, within link::kWorldCargoMax (1024).
inline constexpr std::uint8_t kTypeVcar = 8;
inline constexpr unsigned kMaxVehicles = 4, kMaxPieces = 32;
inline constexpr std::size_t kHeadSize = 16, kVehSize = 8, kPieceSize = 28;
inline constexpr std::size_t kMaxSize = kHeadSize + kMaxVehicles * kVehSize + kMaxPieces * kPieceSize;
static_assert(kMaxSize <= 1024, "VCAR within link::kWorldCargoMax");
inline constexpr float kMaxLocalM = 32.0f;  // the place in the vehicle's frame as i16 mm
enum PieceFlag : std::uint8_t { kPfGranted = 1, kPfOrder = 2, kPfPersonal = 4 };
inline constexpr std::uint8_t kPfKnown = kPfGranted | kPfOrder | kPfPersonal;

struct Piece {
    std::uint16_t sid = 0, idx = 0;
    std::uint32_t code = 0;
    std::uint8_t model = W::kModelNone, kase = 0, slot = 0, flags = 0;
    float t[3] = {};
    float q[4] = {0, 0, 0, 1};
    std::uint16_t order = 0;
};
struct Vehicle {
    std::uint32_t host_id = 0;
    std::uint8_t kind = 0, n = 0, dropped = 0;
};
struct Vcar {
    std::uint32_t seq = 0, world = 0;
    std::uint8_t nv = 0, np = 0;
    Vehicle v[kMaxVehicles];
    Piece p[kMaxPieces];  // vehicle by vehicle, in the order of v
    // the first piece of vehicle i
    unsigned First(unsigned i) const noexcept {
        unsigned f = 0;
        for (unsigned k = 0; k < i && k < nv; ++k) f += v[k].n;
        return f;
    }
    int VehicleOf(unsigned piece) const noexcept {
        unsigned f = 0;
        for (unsigned k = 0; k < nv; ++k) {
            if (piece < f + v[k].n) return static_cast<int>(k);
            f += v[k].n;
        }
        return -1;
    }
};

// A place the wire can carry (finite, within kMaxLocalM on each axis).
inline bool Fits(const float t[3]) noexcept {
    for (int a = 0; a < 3; ++a)
        if (!std::isfinite(t[a]) || std::fabs(t[a]) >= kMaxLocalM) return false;
    return true;
}

inline std::size_t EncodeVcar(const Vcar& m, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || m.nv > kMaxVehicles || m.np > kMaxPieces) return 0;
    unsigned sum = 0;
    for (unsigned i = 0; i < m.nv; ++i) sum += m.v[i].n;
    if (sum != m.np) return 0;
    const std::size_t need = kHeadSize + m.nv * kVehSize + m.np * kPieceSize;
    if (cap < need) return 0;
    for (unsigned i = 0; i < m.np; ++i)
        if (!Fits(m.p[i].t) || (m.p[i].flags & ~kPfKnown)) return 0;
    namespace d = W::detail;
    std::size_t at = 0;
    out[0] = 'B', out[1] = 'A', out[2] = 'G', out[3] = '1';
    at = 4;
    d::P8(out, at, W::kVersion), d::P8(out, at, kTypeVcar), d::P8(out, at, m.nv), d::P8(out, at, m.np);
    d::P32(out, at, m.seq), d::P32(out, at, m.world);
    for (unsigned i = 0; i < m.nv; ++i) {
        d::P32(out, at, m.v[i].host_id), d::P8(out, at, m.v[i].kind), d::P8(out, at, m.v[i].n), d::P8(out, at, m.v[i].dropped), d::P8(out, at, 0);
    }
    for (unsigned i = 0; i < m.np; ++i) {
        const Piece& p = m.p[i];
        d::P16(out, at, p.sid), d::P16(out, at, p.idx), d::P32(out, at, p.code);
        d::P8(out, at, p.model), d::P8(out, at, p.kase), d::P8(out, at, p.slot), d::P8(out, at, p.flags);
        for (int a = 0; a < 3; ++a) d::P16(out, at, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(p.t[a] * 1000.0f))));
        for (int a = 0; a < 4; ++a) d::P16(out, at, static_cast<std::uint16_t>(d::QI(p.q[a])));
        d::P16(out, at, p.order);
    }
    return at;
}

inline bool DecodeVcar(const std::uint8_t* b, std::size_t size, Vcar& m) noexcept {
    if (W::TypeOf(b, size) != kTypeVcar || size < kHeadSize) return false;
    namespace d = W::detail;
    std::size_t at = 6;
    Vcar t;
    t.nv = d::G8(b, at), t.np = d::G8(b, at);
    if (t.nv > kMaxVehicles || t.np > kMaxPieces || size != kHeadSize + t.nv * kVehSize + t.np * kPieceSize) return false;
    t.seq = d::G32(b, at), t.world = d::G32(b, at);
    unsigned sum = 0;
    for (unsigned i = 0; i < t.nv; ++i) {
        Vehicle& v = t.v[i];
        v.host_id = d::G32(b, at), v.kind = d::G8(b, at), v.n = d::G8(b, at), v.dropped = d::G8(b, at);
        ++at;
        if (!v.host_id) return false;
        sum += v.n;
    }
    if (sum != t.np) return false;
    for (unsigned i = 0; i < t.np; ++i) {
        Piece& p = t.p[i];
        p.sid = d::G16(b, at), p.idx = d::G16(b, at), p.code = d::G32(b, at);
        p.model = d::G8(b, at), p.kase = d::G8(b, at), p.slot = d::G8(b, at), p.flags = d::G8(b, at);
        if (p.flags & ~kPfKnown) return false;
        for (int a = 0; a < 3; ++a) p.t[a] = static_cast<float>(static_cast<std::int16_t>(d::G16(b, at))) / 1000.0f;
        for (int a = 0; a < 4; ++a) p.q[a] = static_cast<float>(static_cast<std::int16_t>(d::G16(b, at))) / 32767.0f;
        p.order = d::G16(b, at);
    }
    m = t;
    return true;
}

// ---------------------------------------------------------------- the vehicle's frame (rows: the frame's axes in world space)
struct Xf {
    double p[3] = {};
    float r[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
};
// child in parent's frame: p = (child - parent) * R^T, r = child.r * parent.r^T (vehicle_sync.cpp's LocalOf)
inline void LocalOf(const Xf& parent, const Xf& child, float (&p)[3], float (&r)[3][3]) noexcept {
    const double dd[3] = {child.p[0] - parent.p[0], child.p[1] - parent.p[1], child.p[2] - parent.p[2]};
    for (int i = 0; i < 3; ++i) p[i] = static_cast<float>(dd[0] * parent.r[i][0] + dd[1] * parent.r[i][1] + dd[2] * parent.r[i][2]);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r[i][j] = child.r[i][0] * parent.r[j][0] + child.r[i][1] * parent.r[j][1] + child.r[i][2] * parent.r[j][2];
}
// world = parent + p * R, rows r * parent.r (vehicle_sync.cpp's Compose)
inline void Compose(const Xf& parent, const float (&p)[3], const float (&r)[3][3], Xf& out) noexcept {
    for (int a = 0; a < 3; ++a) out.p[a] = parent.p[a] + p[0] * parent.r[0][a] + p[1] * parent.r[1][a] + p[2] * parent.r[2][a];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) out.r[i][j] = r[i][0] * parent.r[0][j] + r[i][1] * parent.r[1][j] + r[i][2] * parent.r[2][j];
}

// ---------------------------------------------------------------- the guest: her sandbox copy of a shared carrier
// The pieces in her copy of a shared vehicle's carrier when she first sees it bound in this world (her load of his save) came
// with his save: the host's. Those are cleared; a piece she loads later is hers (not in the memo) and stays.
struct MemoEntry {
    bool used = false, cleared = false;
    std::uint32_t host_id = 0;
    std::uint16_t idx = 0;
    std::uint32_t code = 0;
    std::uint8_t tries = 0;
};
struct Memo {
    static constexpr unsigned kMax = 64, kVehicles = 16;
    MemoEntry e[kMax];
    std::uint32_t seen[kVehicles] = {};
    unsigned n_seen = 0, full = 0;
    void Clear() noexcept { *this = Memo{}; }
    bool Seen(std::uint32_t host_id) const noexcept {
        for (unsigned i = 0; i < n_seen; ++i)
            if (seen[i] == host_id) return true;
        return false;
    }
    bool MarkSeen(std::uint32_t host_id) noexcept {
        if (Seen(host_id)) return true;
        if (n_seen >= kVehicles) return false;
        seen[n_seen++] = host_id;
        return true;
    }
    MemoEntry* Find(std::uint16_t idx, std::uint32_t code) noexcept {
        for (MemoEntry& x : e)
            if (x.used && x.idx == idx && x.code == code) return &x;
        return nullptr;
    }
    const MemoEntry* Find(std::uint16_t idx, std::uint32_t code) const noexcept {
        for (const MemoEntry& x : e)
            if (x.used && x.idx == idx && x.code == code) return &x;
        return nullptr;
    }
    MemoEntry* Add(std::uint32_t host_id, std::uint16_t idx, std::uint32_t code) noexcept {
        if (MemoEntry* x = Find(idx, code)) return x;
        for (MemoEntry& x : e)
            if (!x.used) {
                x = MemoEntry{};
                x.used = true, x.host_id = host_id, x.idx = idx, x.code = code;
                return &x;
            }
        ++full;
        return nullptr;
    }
    unsigned Count(bool cleared) const noexcept {
        unsigned n = 0;
        for (const MemoEntry& x : e) n += x.used && x.cleared == cleared ? 1u : 0u;
        return n;
    }
};

// Whether one piece in her copy of a shared carrier is deleted now (the game's DeleteBaggage, her sandbox only).
inline constexpr unsigned kClearTries = 3;
struct ClearIn {
    bool in_memo = false;          // came with his save (in the carrier when she first saw it bound)
    bool proxy = false;            // a G69 proxy of hers (never)
    bool state_ok = false;         // +0x21 is one the delete request takes (1, 2, 8)
    bool holder_flag = false;      // +0x80 != 0: the delete's type 2 branch takes it off its holder first (else a dangling slot)
    bool in_this_carrier = false;  // its holder slot's carrier is that vehicle's carrier (read just now)
    unsigned tries = 0;
};
enum class ClearWhy : std::uint8_t { clear = 0, hers, proxy, state, not_held, moved, gave_up };
inline ClearWhy DecideClear(const ClearIn& in) noexcept {
    if (in.proxy) return ClearWhy::proxy;
    if (!in.in_memo) return ClearWhy::hers;
    if (!in.in_this_carrier) return ClearWhy::moved;
    if (in.tries >= kClearTries) return ClearWhy::gave_up;
    if (!in.state_ok) return ClearWhy::state;
    if (!in.holder_flag) return ClearWhy::not_held;
    return ClearWhy::clear;
}
inline const char* ClearWhyText(ClearWhy w) noexcept {
    switch (w) {
        case ClearWhy::clear: return "cleared";
        case ClearWhy::hers: return "kept (hers: loaded after she first saw the vehicle)";
        case ClearWhy::proxy: return "kept (her proxy of a host piece)";
        case ClearWhy::state: return "NOT cleared (its state +0x21 is not one the delete request takes)";
        case ClearWhy::not_held: return "NOT cleared (+0x80 is 0: the delete would not take it off the carrier)";
        case ClearWhy::moved: return "not in that carrier any more";
        case ClearWhy::gave_up: return "NOT cleared (3 deletes did not take it)";
    }
    return "?";
}

// ---------------------------------------------------------------- round 50 (r14): slot type 69, the driver's own pack
// When Sam drives a truck or a roadster, the game moves his whole backpack into the vehicle carrier's slot type 69 (PassengerSeat,
// 10 places, placed at the passenger seat; RE: the carrier builders 0x142F6D630 / 0x142F6D730; run 20261205-224132 listed the
// host's own five pack pieces as "vehicle cargo" sids 19-23). With vehicle_cargo_seat=1 that slot is the driver's pack:
inline constexpr std::uint8_t kSlotPassengerSeat = 69;
inline bool SeatSlot(std::uint8_t slot_type, bool seat_key) noexcept { return seat_key && slot_type == kSlotPassengerSeat; }
// The host's census lists a piece of his shared vehicle's carrier as vehicle cargo (a sid, a VCAR entry, the census skip set).
inline bool HostLists(std::uint8_t slot_type, bool seat_key) noexcept { return !SeatSlot(slot_type, seat_key); }
// The guest's first sight of her copy of a shared vehicle: what one piece in it is.
//   memo      came with his save: cleared from her copy (as before);
//   her_pack  slot 69 of the vehicle she drives now: her own backpack (never memo'd, never cleared);
//   leftover  slot 69 while she does not drive it: a copy of the pack the host had on when his save was written, memo'd and
//             cleared as before (keeping it would duplicate his pack in her world), and logged.
enum class FirstSight : std::uint8_t { memo = 0, her_pack, leftover };
inline FirstSight FirstSightOf(std::uint8_t slot_type, bool she_drives_it, bool seat_key) noexcept {
    if (!SeatSlot(slot_type, seat_key)) return FirstSight::memo;
    return she_drives_it ? FirstSight::her_pack : FirstSight::leftover;
}
inline const char* FirstSightText(FirstSight f) noexcept {
    switch (f) {
        case FirstSight::memo: return "came with his save";
        case FirstSight::her_pack: return "her own backpack (slot type 69 of the vehicle she drives): kept";
        case FirstSight::leftover: return "slot type 69 while nobody drives it here: a copy of the host's pack from his save, cleared";
    }
    return "?";
}

// ---------------------------------------------------------------- the guest: a prop per host piece
struct PropIn {
    bool vehicle_here = false;  // his vehicle bound and live in her world
    bool model_ok = false;      // a model the props draw (a delivery case)
    bool granted = false;       // the host's table: granted to her
    bool proxy_here = false;    // she carries its proxy (the hand-over made it)
    bool her_copy = false;      // her own copy of it still in her copy of the carrier (not cleared yet): her game draws it
};
enum class PropWhy : std::uint8_t { draw = 0, no_vehicle, no_model, proxy, her_copy };
inline PropWhy PropFor(const PropIn& in) noexcept {
    if (!in.vehicle_here) return PropWhy::no_vehicle;
    if (!in.model_ok) return PropWhy::no_model;
    if (in.granted && in.proxy_here) return PropWhy::proxy;
    if (in.her_copy) return PropWhy::her_copy;
    return PropWhy::draw;
}

// ---------------------------------------------------------------- the guest: her moves into / out of a shared carrier
struct MoveIn {
    bool dst_shared = false;     // the destination slot is in a shared host vehicle's carrier (her copy of it)
    bool any_proxy = false;      // a piece moved is her G69 proxy (a host-owned piece)
    bool src_host_copy = false;  // a piece moved lies in a shared carrier and is the host's (her uncleared copy of it)
};
enum class MoveKind : std::uint8_t { none = 0, load_refused, take_refused };
inline MoveKind DecideMove(const MoveIn& in) noexcept {
    if (in.src_host_copy) return MoveKind::take_refused;
    if (in.dst_shared && in.any_proxy) return MoveKind::load_refused;
    return MoveKind::none;
}
// Her game's own info log (nativeui::Post): one line, never a banner.
inline const char* MoveLine(MoveKind k) noexcept {
    switch (k) {
        case MoveKind::load_refused: return "Co-op: cargo handed over to you cannot be loaded onto the host's vehicle. Nothing was loaded.";
        case MoveKind::take_refused: return "Co-op: this cargo is in the host's vehicle. Ask for it to be handed over. Nothing was taken.";
        case MoveKind::none: return "";
    }
    return "";
}
inline const char* MoveName(MoveKind k) noexcept {
    return k == MoveKind::load_refused ? "load of a host-owned piece into his vehicle" : k == MoveKind::take_refused ? "take of the host's piece from his vehicle" : "none";
}
// The same refusal line not again within 10 s.
struct Throttle {
    static constexpr double kRepeatMs = 10000;
    double last[3] = {};
    bool seen[3] = {};
    bool Allow(MoveKind k, double now_ms) noexcept {
        const unsigned i = static_cast<unsigned>(k);
        if (k == MoveKind::none || i >= 3) return false;
        if (seen[i] && now_ms >= last[i] && now_ms - last[i] < kRepeatMs) return false;
        seen[i] = true, last[i] = now_ms;
        return true;
    }
};

// ---------------------------------------------------------------- the guest: her unload request
// Her k-th (1-based) piece of the host's vehicles that a request can name (a session id, not granted yet); `vehicle` 0: any.
inline int PickUnload(const Vcar& m, unsigned k, std::uint32_t vehicle) noexcept {
    if (!k) return -1;
    unsigned seen = 0;
    for (unsigned i = 0; i < m.np; ++i) {
        const Piece& p = m.p[i];
        if (!p.sid || (p.flags & kPfGranted)) continue;
        const int v = m.VehicleOf(i);
        if (v < 0 || (vehicle && m.v[v].host_id != vehicle)) continue;
        if (++seen == k) return static_cast<int>(i);
    }
    return -1;
}

// ---------------------------------------------------------------- the host: when VCAR goes out
// When the census changed (pieces, sids, grants or a place by more than 2 cm), else every 5 s.
inline constexpr double kSendEveryMs = 5000, kMoveM = 0.02;
inline bool SameCensus(const Vcar& a, const Vcar& b) noexcept {
    if (a.nv != b.nv || a.np != b.np || a.world != b.world) return false;
    for (unsigned i = 0; i < a.nv; ++i)
        if (a.v[i].host_id != b.v[i].host_id || a.v[i].n != b.v[i].n || a.v[i].dropped != b.v[i].dropped) return false;
    for (unsigned i = 0; i < a.np; ++i) {
        const Piece &x = a.p[i], &y = b.p[i];
        if (x.sid != y.sid || x.idx != y.idx || x.code != y.code || x.flags != y.flags || x.model != y.model) return false;
        for (int k = 0; k < 3; ++k)
            if (std::fabs(x.t[k] - y.t[k]) > kMoveM) return false;
    }
    return true;
}
inline bool SendNow(bool changed, double now_ms, double last_ms) noexcept { return changed || now_ms - last_ms >= kSendEveryMs; }

}  // namespace st::vcargorules
