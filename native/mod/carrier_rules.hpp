// Round 44 (M10 G76, docs/coop-session.md "Floating carriers"): floating carriers as the fourth shared vehicle kind, the pure part.
// CAR1 (one body inside an SVM1 message of external type 53 on the link's reliable ordered channel 3, vehicle_share.hpp
// RegisterHandler / SendEvent), the identity match (G28), the hold classification, the host-validated ownership (the VOWN
// pattern), the mirror's extrapolation and the place error. No game memory, no link, no Windows: unit-tested in
// tests/carrier_rules_tests.cpp.
//
// The game (RE'd round 44): a carrier is a DSCartGameActor (actor type 9: id & 0x1FE000 == 0x12000) whose entity is a
// DSHoveringCartEntity. The entity's +0x77C is the actor id of what pulls it (0x1FFFFF none; a cart id: it is chained behind that
// cart, the root walk 0x14264EAD0 follows the chain), +0x774 the cart chained behind it, +0x314 every entity's own actor id (so
// "pulled by our Sam" is root == Sam entity +0x314, "towed by a vehicle" is root == that vehicle entity's +0x314). Our Sam rides it
// when his entity's parent (+0x70) is the cart entity.
//
// Identity (G28, runs 20261203-231551 / -231138): both worlds of a complete save hold the same carts under the same actor ids at
// the same places; there is no locator GUID and places repeat (three carts on one spot), so a cart is matched by its actor id AND
// its home (its first place after the world load) within kMatchM, or the partner's home within kMatchM of our copy's current place.
//
// Ownership (host-validated, the VOWN pattern): the host owns every carrier. The guest claims one when her Sam pulls / rides it or a
// vehicle she drives tows it; the host grants unless his own Sam (or his vehicle) holds his copy; she releases it 2 s after her
// hold ends (at rest), and the host announces it back. The owner sends CAR1 frames of the carriers it holds (15 a second while
// one moves, once a second at rest for kRestFrames); the other world poses its matched copy every tick with the actor teleport
// (held asleep) and logs the place error.
// Round 45 (review fix): the host's word wins over a stale view of hers (his take-back on a link drop, his world reload): see
// "stale ownership views" below.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace st::carrules {

// ---------------------------------------------------------------- the gate
enum class Gate : std::uint8_t { on = 0, off_solo, off_switch, off_host_save };
// Both roles need host_save=1 (the guest's carriers are copies of the host's only then).
inline Gate GateOf(int role, bool host_save, bool carrier_sync) noexcept {
    if (role != 1 && role != 2) return Gate::off_solo;
    if (!carrier_sync) return Gate::off_switch;
    if (!host_save) return Gate::off_host_save;
    return Gate::on;
}
inline const char* GateText(Gate g) noexcept {
    switch (g) {
        case Gate::on: return "on";
        case Gate::off_solo: return "off (solo)";
        case Gate::off_switch: return "off (session.ini carrier_sync=0)";
        case Gate::off_host_save: return "off (host_save=0: each world's carriers are its own)";
    }
    return "?";
}

// ---------------------------------------------------------------- ids
inline constexpr std::uint32_t kNoId = 0x1FFFFF;
inline bool IsCartId(std::uint32_t id) noexcept { return id != kNoId && (id & 0x1FE000u) == 0x12000u; }
inline constexpr int kMaxChain = 8;
// The root of a chain: follow `puller` while it is a cart (`next(id)` gives that cart's puller, kNoId when unknown). kNoId: none.
template <class Next>
std::uint32_t RootOf(std::uint32_t puller, Next next) {
    std::uint32_t id = puller;
    for (int i = 0; i < kMaxChain && IsCartId(id); ++i) {
        const std::uint32_t up = next(id);
        if (up == kNoId) return kNoId;  // the chain's front cart has no puller: nobody pulls the chain
        id = up;
    }
    return IsCartId(id) ? kNoId : id;
}

// ---------------------------------------------------------------- the hold (what holds a carrier in one world)
enum class Hold : std::uint8_t { none = 0, sam = 1, ride = 2, vehicle = 3, other = 4, dev = 5 };
inline const char* HoldText(Hold h) noexcept {
    switch (h) {
        case Hold::none: return "none";
        case Hold::sam: return "pulled by Sam";
        case Hold::ride: return "ridden by Sam";
        case Hold::vehicle: return "towed by a vehicle";
        case Hold::other: return "pulled by another actor";
        case Hold::dev: return "dev tow";
    }
    return "?";
}
struct HoldIn {
    std::uint32_t root = kNoId;     // RootOf(entity +0x77C)
    std::uint32_t sam_id = kNoId;   // our Sam entity +0x314
    bool sam_rides = false;         // our Sam's parent is this cart (or the chain's front cart)
    bool dev_tow = false;           // the dev op's tow is on for it
    std::uint32_t vehicle_host_id = 0;  // the root is a shared vehicle: the host's id of it (0: not a shared vehicle)
    bool vehicle_ours = false;      // ... and our world owns that vehicle (VOWN)
};
struct HoldOut {
    Hold hold = Hold::none;
    bool ours = false;              // our world holds it (the owner's side)
    std::uint32_t tow_host_id = 0;  // Hold::vehicle: the towing vehicle (the host's id)
};
inline HoldOut Classify(const HoldIn& in) noexcept {
    HoldOut o;
    if (in.sam_rides) return o.hold = Hold::ride, o.ours = true, o;
    if (in.root != kNoId && in.sam_id != kNoId && in.root == in.sam_id) return o.hold = Hold::sam, o.ours = true, o;
    if (in.root != kNoId && in.vehicle_host_id) return o.hold = Hold::vehicle, o.ours = in.vehicle_ours, o.tow_host_id = in.vehicle_host_id, o;
    if (in.dev_tow) return o.hold = Hold::dev, o.ours = true, o;
    if (in.root != kNoId) return o.hold = Hold::other, o;
    return o;
}
// Carrier ride (docs/coop-session.md "Floating carriers": one rides while the other pulls): the puller decides where a carrier
// goes, so a hold's rank is tow 3 > pull 2 (the dev tow is the hidden runs' stand-in for a pull) > ride 1 > none / another actor 0.
inline int Rank(Hold h) noexcept {
    switch (h) {
        case Hold::vehicle: return 3;
        case Hold::sam:
        case Hold::dev: return 2;
        case Hold::ride: return 1;
        default: return 0;
    }
}

// ---------------------------------------------------------------- identity
inline constexpr double kMatchM = 2.0;
inline double Dist(const double (&a)[3], const double (&b)[3]) noexcept {
    const double dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
inline bool PosOk(const double (&p)[3]) noexcept {
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) && std::fabs(p[0]) < 1e6 && std::fabs(p[1]) < 1e6 && std::fabs(p[2]) < 1e6 &&
           !(p[0] == 0 && p[1] == 0 && p[2] == 0);
}
// adopt (carrier ride): the guest draws a carrier the host deployed this session with a spare carrier of her world ("copies of the
// host's new carriers" below).
enum class MatchHow : std::uint8_t { none = 0, home = 1, place = 2, adopt = 3 };
inline const char* MatchText(MatchHow m) noexcept {
    return m == MatchHow::home ? "id + home" : m == MatchHow::place ? "id + place" : m == MatchHow::adopt ? "a spare carrier of hers" : "no match";
}
// Our copy (`id`, its home, its current place) of the partner's carrier (`pid`, its home).
inline MatchHow Match(std::uint32_t id, const double (&home)[3], const double (&cur)[3], std::uint32_t pid, const double (&phome)[3]) noexcept {
    if (id != pid || !IsCartId(id) || !PosOk(phome)) return MatchHow::none;
    if (PosOk(home) && Dist(home, phome) <= kMatchM) return MatchHow::home;
    if (PosOk(cur) && Dist(cur, phome) <= kMatchM) return MatchHow::place;
    return MatchHow::none;
}

// ---------------------------------------------------------------- ownership (host-validated; the VOWN pattern)
inline constexpr std::uint8_t kOwnerHost = 0, kOwnerGuest = 1;
struct Own {
    std::uint8_t owner = kOwnerHost;
    std::uint32_t epoch = 0;
};
enum class Deny : std::uint8_t { none = 0, host_holds = 1, unknown = 2, world = 3, already = 4 };
inline const char* DenyText(Deny d) noexcept {
    switch (d) {
        case Deny::none: return "-";
        case Deny::host_holds: return "the host's Sam / vehicle holds it";
        case Deny::unknown: return "no matching carrier in the host's world";
        case Deny::world: return "not in the same world";
        case Deny::already: return "already hers";
    }
    return "?";
}
struct OwnStep {
    Own next;
    bool grant = false;
    Deny deny = Deny::none;
};
// Host: the guest claims (her world holds it). The host wins every tie.
inline OwnStep HostOnClaim(const Own& s, bool known, bool same_world, bool host_holds) noexcept {
    OwnStep o;
    o.next = s;
    if (!same_world) return o.deny = Deny::world, o;
    if (!known) return o.deny = Deny::unknown, o;
    if (s.owner == kOwnerGuest) return o.grant = true, o.deny = Deny::already, o;  // a repeat: the same grant again
    if (host_holds) return o.deny = Deny::host_holds, o;
    o.next.owner = kOwnerGuest, o.next.epoch = s.epoch + 1, o.grant = true;
    return o;
}
// Carrier ride: the ranked claim. The host denies only when his hold ranks at least hers (he still wins a tie), so her pull beats
// his ride and his pull beats her ride.
inline OwnStep HostOnClaimRanked(const Own& s, bool known, bool same_world, int host_rank, int her_rank) noexcept {
    return HostOnClaim(s, known, same_world, host_rank > 0 && host_rank >= her_rank);
}
// Carrier ride: the host takes a carrier she owns back (a new epoch, BACK) when his hold outranks hers: his Sam starts pulling it
// while she only rides it, or he rides it and she let go of the pull (her newest frame says so, or her frames stopped). The
// rider then owns it, and the game's own ride moves it (it slides on a slope, as in the base game).
inline bool HostTakeOver(Own& s, int host_rank, int her_rank) noexcept {
    if (s.owner != kOwnerGuest || host_rank <= 0 || host_rank <= her_rank) return false;
    s.owner = kOwnerHost, ++s.epoch;
    return true;
}
// Carrier ride, the guest: she claims a carrier her world holds unless the host's fresh frames carry a hold that ranks at least
// hers (her ride on his pulled carrier: no claim / deny loop every 3 s).
inline bool GuestMayClaim(int her_rank, int host_frame_rank, bool host_frame_fresh) noexcept {
    if (her_rank <= 0) return false;
    return !host_frame_fresh || host_frame_rank < her_rank;
}
// Host: the guest releases it (or her link went away): back to the host at a new epoch. False: it was the host's already.
inline bool HostOnRelease(Own& s) noexcept {
    if (s.owner != kOwnerGuest) return false;
    s.owner = kOwnerHost, ++s.epoch;
    return true;
}
// Guest: a grant / back announcement from the host. Taken when it is newer (or the same epoch, the same owner).
inline bool GuestOnAnnounce(Own& s, std::uint8_t owner, std::uint32_t epoch) noexcept {
    if (epoch < s.epoch || owner > 1) return false;
    s.owner = owner, s.epoch = epoch;
    return true;
}
inline constexpr double kReleaseAfterMs = 2000.0;  // her hold ended this long ago (at rest): RELEASE
inline constexpr double kClaimGapMs = 1000.0;      // a claim is repeated at most this often while unanswered

// ---------------------------------------------------------------- CAR1
inline constexpr std::uint8_t kSvmType = 53;  // vehicle_share's external type for CAR1 (48..52 are taken; 54 is VBT1)
inline constexpr std::uint8_t kMagic[4] = {'C', 'A', 'R', '1'};
inline constexpr std::size_t kSvmHeaderSize = 8;
inline constexpr std::size_t kHead = 20;
inline constexpr std::size_t kEntrySize = 100;
inline constexpr std::size_t kMaxEntries = 8;
inline constexpr std::size_t kMaxSize = kSvmHeaderSize + kHead + kMaxEntries * kEntrySize;  // 828 (the link's 1024 cap)
// Kind 7 SEAT (carrier ride; only to a partner whose CAPS3 say kCap3CarrierRide: an older build's Decode refuses kinds over 6):
// one entry, the rider's Sam in the carrier's frame (see "the seat" below).
// Kind 8 GONE (round 50, the guard; only to a partner whose CAPS3 say kCap3CarrierGuard: an older build's Decode refuses kinds over
// 7): one entry, the owner's copy left its world (the entry's flags: Gone, its place the last place it was deployed).
enum class Kind : std::uint8_t { frame = 1, claim = 2, grant = 3, deny = 4, release = 5, back = 6, seat = 7, gone = 8 };
inline constexpr std::uint8_t kMaxKind = 8;
inline const char* KindText(Kind k) noexcept {
    switch (k) {
        case Kind::frame: return "FRAME";
        case Kind::claim: return "CLAIM";
        case Kind::grant: return "GRANT";
        case Kind::deny: return "DENY";
        case Kind::release: return "RELEASE";
        case Kind::back: return "BACK";
        case Kind::seat: return "SEAT";
        case Kind::gone: return "GONE";
    }
    return "?";
}
// ---------------------------------------------------------------- stale ownership views (round 45)
// Round 45 (review fix): the host's word wins. The host takes a carrier back when the partner leaves his world (a link drop: a new
// link session forgets the partner's world; or her world load) and his world reload forgets every record (owner host, epoch 0
// again), so the guest's view can be stale: hers at epoch N while he owns it. CAR1 rides the link's reliable ordered channel 3, so
// the host's latest GRANT / BACK / FRAME is the truth whatever its epoch.
//
// Guest: a GRANT / BACK / FRAME entry from the host. GRANT and BACK are taken at any epoch (a lower one is his world reload); a FRAME
// (he sends frames only of carriers he owns) is taken unless she owns it at that very epoch. True: taken (her view may be unchanged).
inline bool GuestOnHost(Own& s, Kind k, std::uint32_t epoch) noexcept {
    switch (k) {
        case Kind::grant: s.owner = kOwnerGuest, s.epoch = epoch; return true;
        case Kind::back: s.owner = kOwnerHost, s.epoch = epoch; return true;
        case Kind::frame:
            if (s.owner == kOwnerGuest && epoch == s.epoch) return false;
            s.owner = kOwnerHost, s.epoch = epoch;
            return true;
        default: return false;
    }
}
// Host: what he does with a RELEASE or a FRAME entry of the guest.
enum class Answer : std::uint8_t {
    take = 0,        // FRAME: hers at this epoch: pose his copy
    back_new = 1,    // RELEASE: hers (any epoch: she let go of it): his again at a new epoch, BACK
    back_again = 2,  // his already (a take-back she did not hear, or his world reload): BACK with his epoch again (rate-limited)
    drop = 3,        // FRAME: hers at another epoch (a frame from before a newer grant): dropped
};
inline const char* AnswerText(Answer a) noexcept {
    switch (a) {
        case Answer::take: return "take";
        case Answer::back_new: return "back (new epoch)";
        case Answer::back_again: return "back again";
        case Answer::drop: return "drop";
    }
    return "?";
}
inline Answer HostOnReleaseMsg(Own& s) noexcept { return HostOnRelease(s) ? Answer::back_new : Answer::back_again; }
inline Answer HostOnGuestFrame(const Own& s, std::uint32_t epoch) noexcept {
    if (s.owner != kOwnerGuest) return Answer::back_again;
    return epoch == s.epoch ? Answer::take : Answer::drop;
}
inline constexpr double kAnswerGapMs = 1000.0;  // a BACK again at most this often per carrier
// Guest: her RELEASE is repeated once a second; after kMaxReleases unanswered (an older host that took it back on a link drop and
// ignores a RELEASE of a carrier he owns; or one with no such carrier) she takes it as the host's at the next epoch, as he did.
inline constexpr int kMaxReleases = 5;
inline bool GuestReleaseGiveUp(Own& s, int sent) noexcept {
    if (s.owner != kOwnerGuest || sent < kMaxReleases) return false;
    s.owner = kOwnerHost, ++s.epoch;
    return true;
}

// kFlagFresh (carrier ride): the host's carrier is new this session (a deploy): a guest with no copy draws it with a spare.
inline constexpr std::uint8_t kFlagMoving = 1, kFlagRider = 2, kFlagFresh = 4;
struct Entry {
    std::uint32_t id = 0;
    Hold hold = Hold::none;
    std::uint8_t flags = 0;
    std::uint32_t tow_host_id = 0;
    std::uint32_t epoch = 0;
    float home[3] = {};
    double pos[3] = {};
    float rot[9] = {};
    float vel[3] = {};
};
struct Msg {
    Kind kind = Kind::frame;
    std::uint8_t from = 0;  // 0 host, 1 guest
    std::uint8_t reason = 0;  // DENY: Deny
    std::uint32_t world = 0, sender_ms = 0;
    std::uint16_t seq = 0;
    std::uint8_t n = 0;
    Entry e[kMaxEntries];
};
namespace detail {
template <class T>
inline void Put(std::uint8_t* p, const T& v) noexcept {
    std::memcpy(p, &v, sizeof(T));
}
template <class T>
inline T Get(const std::uint8_t* p) noexcept {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}
inline bool Fin(const float* f, int n) noexcept {
    for (int i = 0; i < n; ++i)
        if (!std::isfinite(f[i])) return false;
    return true;
}
}  // namespace detail
inline std::size_t Encode(const Msg& m, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || m.n > kMaxEntries || m.from > 1 || static_cast<std::uint8_t>(m.kind) < 1 || static_cast<std::uint8_t>(m.kind) > kMaxKind) return 0;
    if (m.kind != Kind::frame && m.n != 1) return 0;
    const std::size_t size = kSvmHeaderSize + kHead + m.n * kEntrySize;
    if (cap < size) return 0;
    std::memset(out, 0, size);
    out[0] = 'S', out[1] = 'V', out[2] = 'M', out[3] = '1', out[4] = kSvmType, out[5] = 1;
    std::uint8_t* b = out + kSvmHeaderSize;
    std::memcpy(b, kMagic, 4);
    b[4] = static_cast<std::uint8_t>(m.kind), b[5] = m.from, b[6] = m.n, b[7] = m.reason;
    detail::Put(b + 8, m.world), detail::Put(b + 12, m.sender_ms), detail::Put(b + 16, m.seq);
    for (unsigned i = 0; i < m.n; ++i) {
        const Entry& e = m.e[i];
        if (!IsCartId(e.id) || static_cast<std::uint8_t>(e.hold) > 5 || !detail::Fin(e.home, 3) || !detail::Fin(e.rot, 9) || !detail::Fin(e.vel, 3) ||
            !std::isfinite(e.pos[0]) || !std::isfinite(e.pos[1]) || !std::isfinite(e.pos[2]))
            return 0;
        std::uint8_t* p = b + kHead + i * kEntrySize;
        detail::Put(p, e.id);
        p[4] = static_cast<std::uint8_t>(e.hold), p[5] = e.flags;
        detail::Put(p + 8, e.tow_host_id), detail::Put(p + 12, e.epoch);
        std::memcpy(p + 16, e.home, 12);
        std::memcpy(p + 28, e.pos, 24);
        std::memcpy(p + 52, e.rot, 36);
        std::memcpy(p + 88, e.vel, 12);
    }
    return size;
}
inline bool Decode(const std::uint8_t* in, std::size_t size, Msg& m) noexcept {
    if (!in || size < kSvmHeaderSize + kHead || in[4] != kSvmType) return false;
    const std::uint8_t* b = in + kSvmHeaderSize;
    if (std::memcmp(b, kMagic, 4) != 0 || b[4] < 1 || b[4] > kMaxKind || b[5] > 1 || b[6] > kMaxEntries) return false;
    if (size != kSvmHeaderSize + kHead + b[6] * kEntrySize) return false;
    if (b[4] != static_cast<std::uint8_t>(Kind::frame) && b[6] != 1) return false;
    m = Msg{};
    m.kind = static_cast<Kind>(b[4]), m.from = b[5], m.n = b[6], m.reason = b[7];
    m.world = detail::Get<std::uint32_t>(b + 8), m.sender_ms = detail::Get<std::uint32_t>(b + 12), m.seq = detail::Get<std::uint16_t>(b + 16);
    for (unsigned i = 0; i < m.n; ++i) {
        const std::uint8_t* p = b + kHead + i * kEntrySize;
        Entry& e = m.e[i];
        e.id = detail::Get<std::uint32_t>(p);
        if (p[4] > 5) return false;
        e.hold = static_cast<Hold>(p[4]), e.flags = p[5];
        e.tow_host_id = detail::Get<std::uint32_t>(p + 8), e.epoch = detail::Get<std::uint32_t>(p + 12);
        std::memcpy(e.home, p + 16, 12);
        std::memcpy(e.pos, p + 28, 24);
        std::memcpy(e.rot, p + 52, 36);
        std::memcpy(e.vel, p + 88, 12);
        if (!IsCartId(e.id) || !detail::Fin(e.home, 3) || !detail::Fin(e.rot, 9) || !detail::Fin(e.vel, 3) || !std::isfinite(e.pos[0]) || !std::isfinite(e.pos[1]) ||
            !std::isfinite(e.pos[2]))
            return false;
    }
    return true;
}

// ---------------------------------------------------------------- the owner's send rate
inline constexpr double kMoveGapMs = 66.0;     // 15 a second while one of ours moves
inline constexpr double kRestGapMs = 1000.0;   // once a second at rest
inline constexpr int kRestFrames = 3;          // rest frames after the last move (then nothing until it moves again)
inline constexpr double kMovingMps = 0.15;     // above this it moves
inline bool SendDue(bool moving, double since_last_ms, int rest_frames_sent) noexcept {
    if (moving) return since_last_ms >= kMoveGapMs;
    return rest_frames_sent < kRestFrames && since_last_ms >= kRestGapMs;
}
// Velocity from two places (m/s); zero for a gap under 5 ms or over 2 s, or a jump over 40 m/s (a teleport).
inline void Velocity(const double (&a)[3], double a_ms, const double (&b)[3], double b_ms, float (&v)[3]) noexcept {
    v[0] = v[1] = v[2] = 0;
    const double dt = (b_ms - a_ms) / 1000.0;
    if (!(dt > 0.005) || dt > 2.0) return;
    float t[3];
    for (int i = 0; i < 3; ++i) t[i] = static_cast<float>((b[i] - a[i]) / dt);
    if (std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]) > 40.0f) return;
    for (int i = 0; i < 3; ++i) v[i] = t[i];
}

// ---------------------------------------------------------------- the mirror
inline constexpr double kMaxExtrapMs = 300.0;   // the frame's velocity carried at most this far
inline constexpr double kMirrorHoldMs = 3000.0;  // a mirror stays posed (asleep) this long after the owner's last frame
// The mirror's target: the newest frame carried forward by its velocity for the time since it arrived (at most kMaxExtrapMs;
// none at rest).
inline void Extrapolate(const Entry& e, double age_ms, double (&out)[3]) noexcept {
    const bool moving = (e.flags & kFlagMoving) != 0;
    const double t = moving ? (std::min)((std::max)(age_ms, 0.0), kMaxExtrapMs) / 1000.0 : 0.0;
    for (int i = 0; i < 3; ++i) out[i] = e.pos[i] + static_cast<double>(e.vel[i]) * t;
}

// ---------------------------------------------------------------- the place error
inline constexpr std::size_t kErrCap = 4096;
struct ErrStats {
    std::vector<float> v;
    std::size_t next = 0;
    std::uint64_t n = 0;
    float max = 0;
    void Add(double e) {
        if (!std::isfinite(e) || e < 0) return;
        const float f = static_cast<float>(e);
        if (v.size() < kErrCap) v.push_back(f);
        else v[next] = f, next = (next + 1) % kErrCap;
        ++n;
        if (f > max) max = f;
    }
    void Clear() { v.clear(), next = 0, n = 0, max = 0; }
};
inline double Percentile(const std::vector<float>& v, double q) {
    if (v.empty()) return 0;
    std::vector<float> s(v);
    std::sort(s.begin(), s.end());
    if (!(q > 0)) return s.front();
    if (q >= 1) return s.back();
    std::size_t k = static_cast<std::size_t>(std::ceil(q * static_cast<double>(s.size())));
    if (k < 1) k = 1;
    return s[k - 1];
}

// ---------------------------------------------------------------- carrier ride: the seat (SEAT, kind 7)
// The game's own ride (RE'd for this round, docs/coop-session.md "Floating carriers"): the get-on (the ride state 0x1427794D0)
// sets the cart's rider (+0x770, setter 0x14265A5A0), makes the rider its puller too when Sam drags no cart, and parents Sam to the
// cart entity (Sam +0x70); the cart's mode +0x698 is then 1 "ridden" (2 pulled, 0 free). "B rides while A pulls" is a mod-made
// state: A's world runs a normal pull, B's world has a ridden copy moved by A's frames. B's game sends SEAT: her Sam in the
// carrier's frame (rows convention of vehicle_sync.cpp: world = pos + p * R; the entry's pos = p, rot = the local rotation), so A's
// game places B's body at A's own carrier times that offset (no round trip behind the carrier). Entry flags bit 0: on (riding);
// 0 = got off.
inline constexpr std::uint8_t kSeatOn = 1;
inline constexpr double kSeatGapMs = 200.0;       // at most 5 a second while the offset changes
inline constexpr double kSeatKeepMs = 1000.0;     // a keepalive once a second
inline constexpr double kSeatFreshMs = 2500.0;    // the receiver uses a SEAT this long (2.5 keepalives)
inline constexpr double kSeatMoveM = 0.03;        // a change: 3 cm ...
inline constexpr double kSeatTurnCos = 0.99939;   // ... or 2 degrees (the cosine of the smallest axis turn)
inline constexpr double kSeatSaneM = 4.0;         // an offset farther than this from the carrier is no seat (a stale parent)
inline constexpr double kRideGapMs = 33.0;        // the owner's CAR1 30 a second while the partner rides one of its carriers
inline constexpr double kDetachWindowMs = 1500.0;  // after getting off: our Sam still its puller this long -> the game's detach
// The local transform of `child` in `parent`'s frame. rot: 9 floats, row-major (the game's RotMatrix rows are the axes).
inline void LocalOf(const double (&ppos)[3], const float (&prot)[9], const double (&cpos)[3], const float (&crot)[9], double (&lpos)[3],
                    float (&lrot)[9]) noexcept {
    const double d[3] = {cpos[0] - ppos[0], cpos[1] - ppos[1], cpos[2] - ppos[2]};
    for (int i = 0; i < 3; ++i) lpos[i] = d[0] * prot[i * 3 + 0] + d[1] * prot[i * 3 + 1] + d[2] * prot[i * 3 + 2];
    // child * parent^T
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            lrot[r * 3 + c] = crot[r * 3 + 0] * prot[c * 3 + 0] + crot[r * 3 + 1] * prot[c * 3 + 1] + crot[r * 3 + 2] * prot[c * 3 + 2];
}
// The world transform of a local offset in `parent`'s frame (LocalOf's inverse).
inline void Compose(const double (&ppos)[3], const float (&prot)[9], const double (&lpos)[3], const float (&lrot)[9], double (&wpos)[3],
                    float (&wrot)[9]) noexcept {
    for (int a = 0; a < 3; ++a) wpos[a] = ppos[a] + lpos[0] * prot[0 * 3 + a] + lpos[1] * prot[1 * 3 + a] + lpos[2] * prot[2 * 3 + a];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            wrot[r * 3 + c] = lrot[r * 3 + 0] * prot[0 * 3 + c] + lrot[r * 3 + 1] * prot[1 * 3 + c] + lrot[r * 3 + 2] * prot[2 * 3 + c];
}
inline bool RotOk(const float (&r)[9]) noexcept {
    for (int i = 0; i < 3; ++i) {
        const double n = r[i * 3] * r[i * 3] + r[i * 3 + 1] * r[i * 3 + 1] + r[i * 3 + 2] * r[i * 3 + 2];
        if (!std::isfinite(n) || std::fabs(n - 1.0) > 0.05) return false;
    }
    return true;
}
// A seat worth using: finite, within kSeatSaneM of the carrier, a rotation.
inline bool SeatSane(const double (&lpos)[3], const float (&lrot)[9]) noexcept {
    if (!std::isfinite(lpos[0]) || !std::isfinite(lpos[1]) || !std::isfinite(lpos[2])) return false;
    return std::sqrt(lpos[0] * lpos[0] + lpos[1] * lpos[1] + lpos[2] * lpos[2]) <= kSeatSaneM && RotOk(lrot);
}
// The offset changed enough to send again (kSeatMoveM, or an axis turned kSeatTurnCos).
inline bool SeatChanged(const double (&a)[3], const float (&ar)[9], const double (&b)[3], const float (&br)[9]) noexcept {
    if (Dist(a, b) > kSeatMoveM) return true;
    for (int i = 0; i < 3; ++i) {
        const double dot = ar[i * 3] * br[i * 3] + ar[i * 3 + 1] * br[i * 3 + 1] + ar[i * 3 + 2] * br[i * 3 + 2];
        if (dot < kSeatTurnCos) return true;
    }
    return false;
}
// The rider's SEAT is due: the mount / the get-off at once; then a change at most every kSeatGapMs; else a keepalive.
inline bool SeatDue(bool state_changed, bool offset_changed, double since_last_ms) noexcept {
    if (state_changed) return true;
    if (offset_changed) return since_last_ms >= kSeatGapMs;
    return since_last_ms >= kSeatKeepMs;
}
// After getting off (our Sam no longer rides it): the game's detach, when our Sam is still that copy's puller (the get-on made the
// rider the puller too) within kDetachWindowMs and the partner owns it with a pull / tow (so the rider never claims it back nor
// drags it against the partner's frames). If the partner did not pull it (a slope ride she owned), the native state stays.
inline bool DetachAfterRide(bool still_puller, bool partner_owns, int partner_rank, double since_off_ms) noexcept {
    return still_puller && partner_owns && partner_rank >= 2 && since_off_ms >= 0 && since_off_ms <= kDetachWindowMs;
}

// ---------------------------------------------------------------- carrier ride: copies of the host's new carriers (her sandbox)
// A carrier the host deploys during the session has no copy in her world (no id + home match). Her game then draws it with a spare
// carrier of her own sandbox world (the guest's world is a throwaway copy; her saves are refused): one nobody holds or mirrors,
// matched to no partner carrier, not an adopted one; realized ones farther than kSpareAwayM from her Sam first (her world's own
// carrier vanishes from where nobody looks), then any farther one, then the farthest. The host's world never gets a copy of hers.
inline constexpr double kSpareAwayM = 60.0;
inline constexpr double kFreshRestGapMs = 2000.0;  // the host's rest frame of a carrier new this session (a late guest sees it)
struct Spare {
    std::uint32_t id = 0;
    bool usable = false;   // seen, no hold, not mirrored, not adopted, matched to no partner carrier
    bool realized = false;
    double dist = 0;       // from her Sam (m; < 0: unknown)
};
// The index of the best spare (-1: none). `avoid_id`: a carrier not to use (the hidden runs' forced adoption: not the same id).
inline int PickSpare(const Spare* s, std::size_t n, std::uint32_t avoid_id = 0) noexcept {
    int best = -1, best_tier = -1;
    double best_d = -1;
    for (std::size_t i = 0; i < n; ++i) {
        if (!s[i].usable || !IsCartId(s[i].id) || (avoid_id && s[i].id == avoid_id)) continue;
        const bool away = s[i].dist < 0 || s[i].dist >= kSpareAwayM;
        const int tier = away ? (s[i].realized ? 2 : 1) : 0;
        if (tier > best_tier || (tier == best_tier && s[i].dist > best_d)) best = static_cast<int>(i), best_tier = tier, best_d = s[i].dist;
    }
    return best;
}

// ---------------------------------------------------------------- round 50 (r14): the guard (carrier_guard=1; CAPS3 kCap3CarrierGuard)
// The reports (r14): "the host can't see the guest drop her carrier; the guest can use the host's", and "a carrier can be stolen by
// the other player trying to use it, which removes it from the game for the host when he tries attaching it". The match (id +
// home) never asked where a carrier is: one stored as cargo on one side (on a Sam's back, in a garage, in a vehicle) was still a
// copy, the guest's claim of it was granted, and her frames (or the place her actor jumped to when she put hers away) posed the
// host's real carrier out of his reach.
//
// The game (RE'd round 50): the cart actor's place mode +0x108, written only by the mode setter 0x14265A0B0 (actor, mode, xf):
// 1 (4 is taken as 1) = in the world at xf (the transform set, +0x10E "realize pending", its cargo object +0xF8's +0x88 bit 1
// cleared); 2 = stored as cargo (+0xF8's +0x88 bit 1 set, the puller detached through the cart attach with a null puller); every
// caller is the cargo code (0x142C8xxxx..0x142C9xxxx, the cargo menu 0x142D1729E) with 1 and a place or 2 and none. The actor's
// teardown 0x14264CAC0 resets it to 0. So 2 is "stored" (CartToBaggage, a garage, a truck's bed) and 1 "deployed".
inline constexpr std::int32_t kPlaceUnknown = -1, kPlaceWorld = 1, kPlaceStored = 2;
inline bool Stored(std::int32_t place) noexcept { return place == kPlaceStored; }
// Our copy is in this world as a carrier: realized (its entity, state 2) and not stored (an unknown mode: the byte check failed,
// only realized counts).
inline bool Deployed(bool realized, std::int32_t place) noexcept { return realized && !Stored(place); }
// GONE (kind 8, only to a partner whose CAPS3 say kCap3CarrierGuard): the owner's copy left its world. The entry's flags carry the
// reason. The guest releases at once; the receiver ends its mirror at the last good place (awake).
enum class Gone : std::uint8_t { none = 0, stored = 1, unseen = 2, unrealized = 3, jump = 4 };
inline const char* GoneText(Gone g) noexcept {
    switch (g) {
        case Gone::none: return "-";
        case Gone::stored: return "stored as cargo (put away)";
        case Gone::unseen: return "gone from the registry";
        case Gone::unrealized: return "no longer realized";
        case Gone::jump: return "a jump";
    }
    return "?";
}
inline constexpr double kGoneGraceMs = 1000.0;  // out of the registry / not realized this long counts as gone
// Why the owner's copy left the world (Gone::none: it did not). `unseen_ms` / `unrealized_ms`: since it was last seen / realized.
inline Gone GoneOf(bool seen, double unseen_ms, bool realized, double unrealized_ms, std::int32_t place, bool jumped) noexcept {
    if (!seen) return unseen_ms >= kGoneGraceMs ? Gone::unseen : Gone::none;
    if (Stored(place)) return Gone::stored;
    if (jumped) return Gone::jump;
    if (!realized && unrealized_ms >= kGoneGraceMs) return Gone::unrealized;
    return Gone::none;
}
// The jump filter: a place farther than kJumpM AND faster than kJumpMps from the last one is no carrier's move (a storage spot, a
// teleport). A towing vehicle at 30 m/s over a 1 s gap stays under it.
inline constexpr double kJumpM = 20.0, kJumpMps = 60.0;
inline bool Jump(const double (&a)[3], double a_ms, const double (&b)[3], double b_ms) noexcept {
    if (!PosOk(a) || !PosOk(b)) return false;
    const double d = Dist(a, b);
    if (d <= kJumpM) return false;
    const double dt = (b_ms - a_ms) / 1000.0;
    return !(dt > 0) || d / dt > kJumpMps;
}
// The sender's clock (CAR1 sender_ms, a u32 of its milliseconds): the gap between two frames, wrap-safe.
inline double SenderGapMs(std::uint32_t a, std::uint32_t b) noexcept { return static_cast<double>(static_cast<std::int32_t>(b - a)); }
// The host's claim check with the guard: also denied when his copy is stored on his side (Deny::stored: posing it would take it out
// of his storage) or her copy is not where his is (Deny::apart: her frames would teleport his carrier to hers).
inline constexpr Deny kDenyStored = static_cast<Deny>(5), kDenyApart = static_cast<Deny>(6);
inline constexpr double kApartM = kJumpM;
inline const char* GuardDenyText(Deny d) noexcept {
    if (d == kDenyStored) return "the host's copy is stored as cargo on his side";
    if (d == kDenyApart) return "her copy is not where the host's is";
    return DenyText(d);
}
inline OwnStep HostOnClaimGuarded(const Own& s, bool known, bool same_world, bool host_holds, bool host_stored, bool apart) noexcept {
    OwnStep o;
    o.next = s;
    if (!same_world) return o.deny = Deny::world, o;
    if (!known) return o.deny = Deny::unknown, o;
    if (host_stored) return o.deny = kDenyStored, o;
    if (s.owner != kOwnerGuest && apart) return o.deny = kDenyApart, o;
    return HostOnClaim(s, known, same_world, host_holds);
}
// The host's drop of a guest frame that is not fresh (no frame for kMirrorHoldMs) and farther than kApartM from his copy: only for
// a frame that would START a mirror. r14 fixer: a resumption of an ownership she already holds (a frame of hers was posed under
// this epoch) is posed again; else after a gap of more than 3 s while she pulled it on, every later frame was dropped (a dropped
// frame never refreshes the mirror) and the host never saw that carrier move again until she gave it up.
inline bool ApartDrop(bool fresh, bool host, bool positions_ok, double dist, bool resumes_her_ownership) noexcept {
    return !fresh && host && positions_ok && dist > kApartM && !resumes_her_ownership;
}
inline bool ResumesOwnership(const Own& s, std::uint32_t posed_epoch) noexcept {
    return s.owner == kOwnerGuest && posed_epoch != 0 && posed_epoch == s.epoch;
}
// The host takes his carrier back (a new epoch, BACK) while she owns it and his own Sam / vehicle holds his copy, once her frames
// say nobody holds it and it rests for kTakeBackMs (the coast after she lets go and the gap between pulls are not a let-go), or
// her frames stopped (kMirrorHoldMs). With the guard this applies with carrier_ride=0 too.
inline constexpr double kTakeBackMs = 2000.0;
inline bool GuardTakeBack(bool guest_owns, bool host_holds, bool her_frames_fresh, Hold her_hold, bool her_moving, double since_her_active_ms) noexcept {
    if (!guest_owns || !host_holds) return false;
    if (!her_frames_fresh) return true;
    return her_hold == Hold::none && !her_moving && since_her_active_ms >= kTakeBackMs;
}

// ---------------------------------------------------------------- the dev tow (hidden runs; not the game's pull)
inline constexpr double kTowBackM = 2.5;   // the carrier is kept this far behind Sam
inline constexpr double kTowSlackM = 4.0;  // ... once it is farther than this from him
// The place behind Sam (`fwd` his facing, unit length in the ground plane).
inline void TowPlace(const double (&sam)[3], double fx, double fy, double (&out)[3]) noexcept {
    double n = std::sqrt(fx * fx + fy * fy);
    if (!(n > 1e-6)) fx = 1, fy = 0, n = 1;
    out[0] = sam[0] - fx / n * kTowBackM, out[1] = sam[1] - fy / n * kTowBackM, out[2] = sam[2] + 0.5;
}

}  // namespace st::carrules
