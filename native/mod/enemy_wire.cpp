// SEN1 / SEP1 codecs (enemy_wire.hpp).
#include "enemy_wire.hpp"

#include <cmath>
#include <cstring>

#include "enemy_census.hpp"

namespace st::ewire {
namespace {
constexpr double kPi = 3.14159265358979323846;
void Put16(std::uint8_t* p, std::uint16_t v) noexcept { p[0] = static_cast<std::uint8_t>(v), p[1] = static_cast<std::uint8_t>(v >> 8); }
void Put32(std::uint8_t* p, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
std::uint16_t Get16(const std::uint8_t* p) noexcept { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }
std::uint32_t Get32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 | static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}
bool EntryOk(const Enemy& e) noexcept {
    if (!enemy::IsHumanEnemyId(e.actor_id)) return false;
    if (e.flags & ~kEntryFlagsKnown) return false;  // round 23 B: bits 0-3 only (kInVehicle the newest)
    for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(e.pos[k]) || std::fabs(e.pos[k]) >= kMaxCoordM) return false;
        if (!std::isfinite(e.vel[k])) return false;
    }
    return std::isfinite(e.yaw);
}
std::int16_t VelCm(float v) noexcept {
    const double c = std::round(static_cast<double>(v) * 100.0);
    return static_cast<std::int16_t>(c > 32700 ? 32700 : c < -32700 ? -32700 : c);
}
}  // namespace

std::uint16_t YawToU16(float yaw) noexcept {
    double turn = static_cast<double>(yaw) / (2.0 * kPi);
    turn -= std::floor(turn);
    return static_cast<std::uint16_t>(static_cast<std::uint32_t>(std::llround(turn * 65536.0)) & 0xFFFFu);
}
float YawFromU16(std::uint16_t u) noexcept {
    double a = u / 65536.0 * 2.0 * kPi;
    if (a >= kPi) a -= 2.0 * kPi;
    return static_cast<float>(a);
}

std::size_t EncodeEnemies(const EnemyFrame& f, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || f.n == 0 || f.n > kSenMax) return 0;
    const std::size_t size = kSenHeader + kSenEntry * f.n;
    if (cap < size) return 0;
    for (unsigned i = 0; i < f.n; ++i)
        if (!EntryOk(f.e[i])) return 0;
    std::memset(out, 0, size);
    out[0] = 'S', out[1] = 'E', out[2] = 'N', out[3] = '1';
    out[4] = kVersion;
    out[5] = f.n;
    Put16(out + 6, f.flags);
    Put32(out + 8, f.seq);
    Put32(out + 12, f.sender_ms);
    Put32(out + 16, f.gen_tag);
    for (unsigned i = 0; i < f.n; ++i) {
        const Enemy& e = f.e[i];
        std::uint8_t* p = out + kSenHeader + kSenEntry * i;
        Put32(p + 0, e.actor_id);
        p[4] = e.owner_epoch, p[5] = e.state, p[6] = e.phase, p[7] = e.flags;
        for (int k = 0; k < 3; ++k) Put32(p + 8 + 4 * k, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(e.pos[k] * 1000.0))));
        Put16(p + 20, YawToU16(e.yaw));
        for (int k = 0; k < 3; ++k) Put16(p + 22 + 2 * k, static_cast<std::uint16_t>(VelCm(e.vel[k])));
    }
    return size;
}

bool DecodeEnemies(const std::uint8_t* d, std::size_t n, EnemyFrame& out) noexcept {
    if (!d || n < kSenHeader || d[0] != 'S' || d[1] != 'E' || d[2] != 'N' || d[3] != '1' || d[4] != kVersion) return false;
    const unsigned count = d[5];
    if (count == 0 || count > kSenMax || n != kSenHeader + kSenEntry * count) return false;
    static thread_local EnemyFrame f;
    f = EnemyFrame{};
    f.n = static_cast<std::uint8_t>(count);
    f.flags = Get16(d + 6);
    f.seq = Get32(d + 8);
    f.sender_ms = Get32(d + 12);
    f.gen_tag = Get32(d + 16);
    for (unsigned i = 0; i < count; ++i) {
        const std::uint8_t* p = d + kSenHeader + kSenEntry * i;
        Enemy& e = f.e[i];
        e.actor_id = Get32(p + 0);
        e.owner_epoch = p[4], e.state = p[5], e.phase = p[6], e.flags = p[7];
        for (int k = 0; k < 3; ++k) e.pos[k] = static_cast<std::int32_t>(Get32(p + 8 + 4 * k)) / 1000.0;
        e.yaw = YawFromU16(Get16(p + 20));
        for (int k = 0; k < 3; ++k) e.vel[k] = static_cast<float>(static_cast<std::int16_t>(Get16(p + 22 + 2 * k))) / 100.0f;
        if (!EntryOk(e)) return false;
    }
    out = f;
    return true;
}

std::size_t EncodeEnemyPose(const EnemyPose& p, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kSepHeader + 1 || p.slot >= kSepSlots || !enemy::IsHumanEnemyId(p.actor_id)) return 0;
    const std::size_t j = wire::EncodeJoints(p.joints, out + kSepHeader, cap - kSepHeader);
    if (!j) return 0;
    out[0] = 'S', out[1] = 'E', out[2] = 'P', out[3] = '1';
    out[4] = kVersion;
    out[5] = p.slot;
    out[6] = out[7] = 0;
    Put32(out + 8, p.actor_id);
    Put32(out + 12, p.sender_ms);
    return kSepHeader + j;
}

// ---------------------------------------------------------------- SCB1
namespace {
constexpr std::uint8_t kScbVersion = 1;
bool AttackOk(std::uint16_t a) noexcept { return a >= 1 && a <= 0x18C && a != 0x180; }  // (0x18D: the enum's placeholder)
void PutF(std::uint8_t* p, float f) noexcept {
    std::uint32_t u = 0;
    std::memcpy(&u, &f, 4);
    Put32(p, u);
}
float GetF(const std::uint8_t* p) noexcept {
    const std::uint32_t u = Get32(p);
    float f = 0;
    std::memcpy(&f, &u, 4);
    return f;
}
std::int16_t Q15(float v) noexcept {
    double c = std::round(static_cast<double>(v) * 32767.0);
    return static_cast<std::int16_t>(c > 32767 ? 32767 : c < -32767 ? -32767 : c);
}
std::int16_t X100(float v) noexcept {
    double c = std::round(static_cast<double>(v) * 100.0);
    return static_cast<std::int16_t>(c > 32700 ? 32700 : c < -32700 ? -32700 : c);
}
std::size_t PerEntry(std::uint8_t type) noexcept {
    return type == kScbHit ? kHitSize : type == kScbHitRes ? kHitResSize : type == kScbOutcome ? kOutcomeSize : type == kScbResync ? 0
         : type == kScbOwn || type == kScbOwnAck ? kOwnSize : type == kScbOwnReset ? kOwnResetSize : type == kScbPlace ? kPlaceSize
         : type == kScbPhit ? kPhitSize : type == kScbIdMap ? kIdmpPairSize : type == kScbCorpse ? kCorpseSize : type == kScbAlert ? kAlertSize
         : type == kScbVitals ? kVitalsSize : SIZE_MAX;
}
// The bytes before the entries, after the header (round 34: IDMP's fixed part).
std::size_t FixedOf(std::uint8_t type) noexcept { return type == kScbIdMap ? kIdmpFixed : 0; }
unsigned MaxOf(std::uint8_t type) noexcept {
    return type == kScbHit ? kHitMax : type == kScbHitRes ? kHitResMax : type == kScbOutcome ? kOutcomeMax : type == kScbOwn || type == kScbOwnAck ? kOwnMax
         : type == kScbOwnReset || type == kScbPlace || type == kScbPhit ? 1 : type == kScbIdMap ? kIdmpMax : type == kScbCorpse ? kCorpseMax
         : type == kScbAlert ? kAlertMax : type == kScbVitals ? kVitalsMax : 0;
}
// (IDMP: n 0 is an empty map; its fixed part says so, DecodeIdmp checks it)
bool CountOk(std::uint8_t type, unsigned n) noexcept { return type == kScbResync ? n == 0 : type == kScbIdMap ? n <= kIdmpMax : n >= 1 && n <= MaxOf(type); }
std::size_t Header(const ScbHeader& h, std::uint8_t type, unsigned n, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || !CountOk(type, n)) return 0;
    const std::size_t size = kScbHeader + FixedOf(type) + PerEntry(type) * n;
    if (cap < size) return 0;
    std::memset(out, 0, size);
    out[0] = 'S', out[1] = 'C', out[2] = 'B', out[3] = '1';
    out[4] = type, out[5] = kScbVersion, out[6] = static_cast<std::uint8_t>(n), out[7] = 0;
    Put32(out + 8, h.guids_fp);
    Put32(out + 12, h.seq);
    return size;
}
bool HitOk(const Hit& x) noexcept {
    if (!enemy::IsHumanEnemyId(x.key) || !AttackOk(x.attack) || x.kind < kKindBullet || x.kind > kKindRestrain) return false;
    // round 23: a restrain carries no damage: k 0 / 2, a known signal, amount 0
    if (x.kind == kKindRestrain && ((x.b180 != 0 && x.b180 != 2) || x.depth < kRestrainNative || x.depth > kRestrainTest || x.amount != 0.0f)) return false;
    if (!std::isfinite(x.amount) || !std::isfinite(x.mult) || !std::isfinite(x.a20) || !std::isfinite(x.her_dist_m)) return false;
    for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(x.point[k]) || std::fabs(x.point[k]) > kHitPointMaxM) return false;
        if (!std::isfinite(x.normal[k]) || !std::isfinite(x.impulse[k])) return false;
    }
    return true;
}
}  // namespace

std::size_t EncodeHits(const ScbHeader& h, const Hit* hits, unsigned n, std::uint8_t* out, std::size_t cap) noexcept {
    if (!hits) return 0;
    for (unsigned i = 0; i < n && i < kHitMax; ++i)
        if (!HitOk(hits[i])) return 0;
    const std::size_t size = Header(h, kScbHit, n, out, cap);
    if (!size) return 0;
    for (unsigned i = 0; i < n; ++i) {
        const Hit& x = hits[i];
        std::uint8_t* p = out + kScbHeader + kHitSize * i;
        Put32(p + 0, x.key);
        Put32(p + 4, x.hit_seq);
        Put16(p + 8, x.attack);
        p[10] = x.kind, p[11] = x.flags;
        Put32(p + 12, x.serial);
        p[16] = x.b12E, p[17] = x.b180, p[18] = x.depth, p[19] = 0;
        Put32(p + 20, x.v130);
        Put32(p + 24, x.v184);
        Put32(p + 28, x.v188);
        Put32(p + 32, x.part);
        PutF(p + 36, x.amount);
        PutF(p + 40, x.mult);
        PutF(p + 44, x.a20);
        for (int k = 0; k < 3; ++k) PutF(p + 48 + 4 * k, x.point[k]);
        for (int k = 0; k < 3; ++k) Put16(p + 60 + 2 * k, static_cast<std::uint16_t>(Q15(x.normal[k])));
        for (int k = 0; k < 3; ++k) Put16(p + 66 + 2 * k, static_cast<std::uint16_t>(X100(x.impulse[k])));
        Put32(p + 72, x.t_ms);
        const double dm = std::round(static_cast<double>(x.her_dist_m) * 10.0);
        Put16(p + 76, static_cast<std::uint16_t>(dm < 0 ? 0 : dm > 65535 ? 65535 : dm));
    }
    return size;
}

std::size_t EncodeHitRes(const ScbHeader& h, const HitRes* r, unsigned n, std::uint8_t* out, std::size_t cap) noexcept {
    if (!r) return 0;
    for (unsigned i = 0; i < n && i < kHitResMax; ++i)
        if (!enemy::IsHumanEnemyId(r[i].key) || r[i].result > kHitResultMax || r[i].owner > 3 || r[i].defeat > 5) return 0;
    const std::size_t size = Header(h, kScbHitRes, n, out, cap);
    if (!size) return 0;
    for (unsigned i = 0; i < n; ++i) {
        std::uint8_t* p = out + kScbHeader + kHitResSize * i;
        Put32(p + 0, r[i].key);
        Put32(p + 4, r[i].hit_seq);
        p[8] = r[i].result, p[9] = r[i].owner, p[10] = r[i].defeat, p[11] = 0;
    }
    return size;
}

std::size_t EncodeOutcomes(const ScbHeader& h, const Outcome* o, unsigned n, std::uint8_t* out, std::size_t cap) noexcept {
    if (!o) return 0;
    for (unsigned i = 0; i < n && i < kOutcomeMax; ++i)
        if (!enemy::IsHumanEnemyId(o[i].key) || o[i].defeat > 5 || o[i].cause > 3 || !std::isfinite(o[i].health) || !std::isfinite(o[i].stamina) || o[i].downbits > 0x3F)
            return 0;
    const std::size_t size = Header(h, kScbOutcome, n, out, cap);
    if (!size) return 0;
    for (unsigned i = 0; i < n; ++i) {
        std::uint8_t* p = out + kScbHeader + kOutcomeSize * i;
        Put32(p + 0, o[i].key);
        p[4] = o[i].defeat, p[5] = o[i].cause;
        Put16(p + 6, o[i].ver);
        p[8] = o[i].state, p[9] = o[i].downbits, p[10] = o[i].phase, p[11] = o[i].epoch;
        PutF(p + 12, o[i].health);
        PutF(p + 16, o[i].stamina);
        Put32(p + 20, o[i].last_seq);
    }
    return size;
}

std::size_t EncodeResync(const ScbHeader& h, std::uint8_t* out, std::size_t cap) noexcept { return Header(h, kScbResync, 0, out, cap); }

bool DecodeScbHeader(const std::uint8_t* d, std::size_t n, ScbHeader& h) noexcept {
    if (!d || n < kScbHeader || d[0] != 'S' || d[1] != 'C' || d[2] != 'B' || d[3] != '1' || d[5] != kScbVersion || d[7] != 0) return false;
    const std::uint8_t type = d[4];
    const std::size_t per = PerEntry(type);
    if (per == SIZE_MAX || !CountOk(type, d[6]) || n != kScbHeader + FixedOf(type) + per * d[6]) return false;
    h.type = type, h.n = d[6];
    h.guids_fp = Get32(d + 8);
    h.seq = Get32(d + 12);
    return true;
}

bool DecodeHits(const std::uint8_t* d, std::size_t n, ScbHeader& h, Hit (&out)[kHitMax]) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || hh.type != kScbHit) return false;
    for (unsigned i = 0; i < hh.n; ++i) {
        const std::uint8_t* p = d + kScbHeader + kHitSize * i;
        Hit x;
        x.key = Get32(p + 0);
        x.hit_seq = Get32(p + 4);
        x.attack = Get16(p + 8);
        x.kind = p[10], x.flags = p[11];
        x.serial = Get32(p + 12);
        x.b12E = p[16], x.b180 = p[17], x.depth = p[18];
        if (p[19] || Get16(p + 78)) return false;
        x.v130 = Get32(p + 20);
        x.v184 = Get32(p + 24);
        x.v188 = Get32(p + 28);
        x.part = Get32(p + 32);
        x.amount = GetF(p + 36);
        x.mult = GetF(p + 40);
        x.a20 = GetF(p + 44);
        for (int k = 0; k < 3; ++k) x.point[k] = GetF(p + 48 + 4 * k);
        for (int k = 0; k < 3; ++k) x.normal[k] = static_cast<float>(static_cast<std::int16_t>(Get16(p + 60 + 2 * k))) / 32767.0f;
        for (int k = 0; k < 3; ++k) x.impulse[k] = static_cast<float>(static_cast<std::int16_t>(Get16(p + 66 + 2 * k))) / 100.0f;
        x.t_ms = Get32(p + 72);
        x.her_dist_m = static_cast<float>(Get16(p + 76)) / 10.0f;
        if (!HitOk(x)) return false;
        out[i] = x;
    }
    h = hh;
    return true;
}

bool DecodeHitRes(const std::uint8_t* d, std::size_t n, ScbHeader& h, HitRes (&out)[kHitResMax]) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || hh.type != kScbHitRes) return false;
    for (unsigned i = 0; i < hh.n; ++i) {
        const std::uint8_t* p = d + kScbHeader + kHitResSize * i;
        HitRes r;
        r.key = Get32(p + 0);
        r.hit_seq = Get32(p + 4);
        r.result = p[8], r.owner = p[9], r.defeat = p[10];
        if (p[11] || !enemy::IsHumanEnemyId(r.key) || r.result > kHitResultMax || r.owner > 3 || r.defeat > 5) return false;
        out[i] = r;
    }
    h = hh;
    return true;
}

bool DecodeOutcomes(const std::uint8_t* d, std::size_t n, ScbHeader& h, Outcome (&out)[kOutcomeMax]) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || hh.type != kScbOutcome) return false;
    for (unsigned i = 0; i < hh.n; ++i) {
        const std::uint8_t* p = d + kScbHeader + kOutcomeSize * i;
        Outcome o;
        o.key = Get32(p + 0);
        o.defeat = p[4], o.cause = p[5];
        o.ver = Get16(p + 6);
        o.state = p[8], o.downbits = p[9], o.phase = p[10], o.epoch = p[11];
        o.health = GetF(p + 12);
        o.stamina = GetF(p + 16);
        o.last_seq = Get32(p + 20);
        if (!enemy::IsHumanEnemyId(o.key) || o.defeat > 5 || o.cause > 3 || o.downbits > 0x3F || !std::isfinite(o.health) || !std::isfinite(o.stamina))
            return false;
        out[i] = o;
    }
    h = hh;
    return true;
}

// ---------------------------------------------------------------- SCB1 OWN / OWNACK / OWNRESET (P1b)
namespace {
bool OwnOk(std::uint8_t type, const Own& o) noexcept {
    if (!enemy::IsHumanEnemyId(o.id) || (o.owner != 1 && o.owner != 2) || (o.phase > 5 && o.phase != 0xFF) || (o.flags & ~7u)) return false;
    if (type == kScbOwn ? (o.reason < 1 || o.reason > 14 || o.reason == 6 || o.result || o.refusal) : (o.reason != 6 || o.result > 2 || o.refusal > 9)) return false;
    for (int k = 0; k < 3; ++k)
        if (!std::isfinite(o.pos[k]) || std::fabs(o.pos[k]) >= kMaxCoordM || !std::isfinite(o.vel[k])) return false;
    return std::isfinite(o.yaw);  // health may be NaN (not carried)
}
}  // namespace

std::size_t EncodeOwns(const ScbHeader& h, std::uint8_t type, const Own* o, unsigned n, std::uint8_t* out, std::size_t cap) noexcept {
    if (!o || (type != kScbOwn && type != kScbOwnAck)) return 0;
    for (unsigned i = 0; i < n && i < kOwnMax; ++i)
        if (!OwnOk(type, o[i])) return 0;
    const std::size_t size = Header(h, type, n, out, cap);
    if (!size) return 0;
    for (unsigned i = 0; i < n; ++i) {
        const Own& x = o[i];
        std::uint8_t* p = out + kScbHeader + kOwnSize * i;
        Put32(p + 0, x.gen);
        Put32(p + 4, x.id);
        Put16(p + 8, x.epoch);
        p[10] = x.owner, p[11] = x.reason, p[12] = x.phase, p[13] = x.flags;
        Put16(p + 14, static_cast<std::uint16_t>(x.result << 8 | x.refusal));
        for (int k = 0; k < 3; ++k) Put32(p + 16 + 4 * k, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(x.pos[k] * 1000.0))));
        Put16(p + 28, YawToU16(x.yaw));
        for (int k = 0; k < 3; ++k) Put16(p + 30 + 2 * k, static_cast<std::uint16_t>(VelCm(x.vel[k])));
        PutF(p + 36, x.health);
    }
    return size;
}

std::size_t EncodeOwnReset(const ScbHeader& h, std::uint32_t gen, std::uint8_t* out, std::size_t cap) noexcept {
    const std::size_t size = Header(h, kScbOwnReset, 1, out, cap);
    if (size) Put32(out + kScbHeader, gen);
    return size;
}

bool DecodeOwns(const std::uint8_t* d, std::size_t n, ScbHeader& h, Own (&out)[kOwnMax]) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || (hh.type != kScbOwn && hh.type != kScbOwnAck)) return false;
    for (unsigned i = 0; i < hh.n; ++i) {
        const std::uint8_t* p = d + kScbHeader + kOwnSize * i;
        Own x;
        x.gen = Get32(p + 0);
        x.id = Get32(p + 4);
        x.epoch = Get16(p + 8);
        x.owner = p[10], x.reason = p[11], x.phase = p[12], x.flags = p[13];
        const std::uint16_t rw = Get16(p + 14);
        x.result = static_cast<std::uint8_t>(rw >> 8), x.refusal = static_cast<std::uint8_t>(rw & 0xFF);
        for (int k = 0; k < 3; ++k) x.pos[k] = static_cast<std::int32_t>(Get32(p + 16 + 4 * k)) / 1000.0;
        x.yaw = YawFromU16(Get16(p + 28));
        for (int k = 0; k < 3; ++k) x.vel[k] = static_cast<float>(static_cast<std::int16_t>(Get16(p + 30 + 2 * k))) / 100.0f;
        x.health = GetF(p + 36);
        if (!OwnOk(hh.type, x)) return false;
        out[i] = x;
    }
    h = hh;
    return true;
}

bool DecodeOwnReset(const std::uint8_t* d, std::size_t n, ScbHeader& h, std::uint32_t* gen) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || hh.type != kScbOwnReset) return false;
    if (gen) *gen = Get32(d + kScbHeader);
    h = hh;
    return true;
}

namespace {
bool PlaceOk(const Place& p) noexcept {
    return enemy::IsHumanEnemyId(p.id) && p.code >= 1 && p.code <= 9 && std::isfinite(p.x) && std::isfinite(p.y) && std::fabs(p.x) < kMaxCoordM &&
           std::fabs(p.y) < kMaxCoordM && std::isfinite(p.yaw);
}
}  // namespace

std::size_t EncodePlace(const ScbHeader& h, const Place& p, std::uint8_t* out, std::size_t cap) noexcept {
    if (!PlaceOk(p)) return 0;
    const std::size_t size = Header(h, kScbPlace, 1, out, cap);
    if (!size) return 0;
    std::uint8_t* q = out + kScbHeader;
    Put32(q + 0, p.id);
    Put32(q + 4, p.seq);
    Put32(q + 8, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(p.x * 1000.0))));
    Put32(q + 12, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(p.y * 1000.0))));
    Put16(q + 16, YawToU16(p.yaw));
    q[18] = p.code, q[19] = 0;
    Put32(q + 20, p.sender_ms);
    return size;
}

bool DecodePlace(const std::uint8_t* d, std::size_t n, ScbHeader& h, Place& out) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || hh.type != kScbPlace || hh.n != 1) return false;
    const std::uint8_t* q = d + kScbHeader;
    Place p;
    p.id = Get32(q + 0);
    p.seq = Get32(q + 4);
    p.x = static_cast<std::int32_t>(Get32(q + 8)) / 1000.0;
    p.y = static_cast<std::int32_t>(Get32(q + 12)) / 1000.0;
    p.yaw = YawFromU16(Get16(q + 16));
    p.code = q[18];
    p.sender_ms = Get32(q + 20);
    if (q[19] || !PlaceOk(p)) return false;
    out = p;
    h = hh;
    return true;
}

// ---------------------------------------------------------------- SCB1 CORPSE (round 45, M11 G90)
namespace {
bool AlertOk(const Alert& a) noexcept {
    return enemy::IsHumanEnemyId(a.key) && a.phase >= kAlertPhaseMin && a.phase <= kAlertPhaseMax && !(a.flags & ~kAlertFlagsKnown);
}
}  // namespace

std::size_t EncodeAlerts(const ScbHeader& h, const Alert* a, unsigned n, std::uint8_t* out, std::size_t cap) noexcept {
    if (!a) return 0;
    for (unsigned i = 0; i < n && i < kAlertMax; ++i)
        if (!AlertOk(a[i])) return 0;
    const std::size_t size = Header(h, kScbAlert, n, out, cap);
    if (!size) return 0;
    for (unsigned i = 0; i < n; ++i) {
        std::uint8_t* p = out + kScbHeader + kAlertSize * i;
        Put32(p + 0, a[i].key);
        p[4] = a[i].phase, p[5] = a[i].flags;
        Put16(p + 6, 0);
    }
    return size;
}

bool DecodeAlerts(const std::uint8_t* d, std::size_t n, ScbHeader& h, Alert (&out)[kAlertMax]) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || hh.type != kScbAlert) return false;
    for (unsigned i = 0; i < hh.n; ++i) {
        const std::uint8_t* p = d + kScbHeader + kAlertSize * i;
        Alert a;
        a.key = Get32(p + 0);
        a.phase = p[4], a.flags = p[5];
        if (Get16(p + 6) || !AlertOk(a)) return false;
        out[i] = a;
    }
    h = hh;
    return true;
}

// ---------------------------------------------------------------- SCB1 VITALS (round 49, r12-health)
namespace {
bool VitalOk(float f) noexcept { return std::isfinite(f) && f >= 0.0f && f <= kVitalsMaxValue; }
bool VitalsOk(const Vitals& v) noexcept {
    return enemy::IsHumanEnemyId(v.key) && VitalOk(v.health) && VitalOk(v.stamina) && VitalOk(v.sleep) && !(v.flags & ~kVitalsFlagsKnown);
}
}  // namespace

std::size_t EncodeVitals(const ScbHeader& h, const Vitals* v, unsigned n, std::uint8_t* out, std::size_t cap) noexcept {
    if (!v) return 0;
    for (unsigned i = 0; i < n && i < kVitalsMax; ++i)
        if (!VitalsOk(v[i])) return 0;
    const std::size_t size = Header(h, kScbVitals, n, out, cap);
    if (!size) return 0;
    for (unsigned i = 0; i < n; ++i) {
        std::uint8_t* p = out + kScbHeader + kVitalsSize * i;
        Put32(p + 0, v[i].key);
        PutF(p + 4, v[i].health);
        PutF(p + 8, v[i].stamina);
        PutF(p + 12, v[i].sleep);
        p[16] = v[i].flags, p[17] = 0;
        Put16(p + 18, 0);
    }
    return size;
}

bool DecodeVitals(const std::uint8_t* d, std::size_t n, ScbHeader& h, Vitals (&out)[kVitalsMax]) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || hh.type != kScbVitals) return false;
    for (unsigned i = 0; i < hh.n; ++i) {
        const std::uint8_t* p = d + kScbHeader + kVitalsSize * i;
        Vitals v;
        v.key = Get32(p + 0);
        v.health = GetF(p + 4);
        v.stamina = GetF(p + 8);
        v.sleep = GetF(p + 12);
        v.flags = p[16];
        if (p[17] || Get16(p + 18) || !VitalsOk(v)) return false;
        out[i] = v;
    }
    h = hh;
    return true;
}

namespace {
bool CorpseOk(const Corpse& c) noexcept {
    if (!enemy::IsHumanEnemyId(c.key) || c.state > kCorpseStateMax || (c.flags & ~kCorpseFlagsKnown) || c.epoch == 0) return false;
    for (int k = 0; k < 3; ++k)
        if (!std::isfinite(c.pos[k]) || std::fabs(c.pos[k]) >= kMaxCoordM) return false;
    return std::isfinite(c.yaw);
}
}  // namespace

std::size_t EncodeCorpses(const ScbHeader& h, const Corpse* c, unsigned n, std::uint8_t* out, std::size_t cap) noexcept {
    if (!c) return 0;
    for (unsigned i = 0; i < n && i < kCorpseMax; ++i)
        if (!CorpseOk(c[i])) return 0;
    const std::size_t size = Header(h, kScbCorpse, n, out, cap);
    if (!size) return 0;
    for (unsigned i = 0; i < n; ++i) {
        std::uint8_t* p = out + kScbHeader + kCorpseSize * i;
        Put32(p + 0, c[i].key);
        Put16(p + 4, c[i].ver);
        p[6] = c[i].state, p[7] = c[i].flags;
        for (int k = 0; k < 3; ++k) Put32(p + 8 + 4 * k, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(c[i].pos[k] * 1000.0))));
        Put16(p + 20, YawToU16(c[i].yaw));
        p[22] = c[i].epoch, p[23] = 0;
    }
    return size;
}

bool DecodeCorpses(const std::uint8_t* d, std::size_t n, ScbHeader& h, Corpse (&out)[kCorpseMax]) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || hh.type != kScbCorpse) return false;
    for (unsigned i = 0; i < hh.n; ++i) {
        const std::uint8_t* p = d + kScbHeader + kCorpseSize * i;
        Corpse c;
        c.key = Get32(p + 0);
        c.ver = Get16(p + 4);
        c.state = p[6], c.flags = p[7];
        for (int k = 0; k < 3; ++k) c.pos[k] = static_cast<std::int32_t>(Get32(p + 8 + 4 * k)) / 1000.0;
        c.yaw = YawFromU16(Get16(p + 20));
        c.epoch = p[22];
        if (p[23] || !CorpseOk(c)) return false;
        out[i] = c;
    }
    h = hh;
    return true;
}

namespace {
std::int16_t Cm(float v) noexcept {
    const double c = std::round(static_cast<double>(v) * 100.0);
    return static_cast<std::int16_t>(c > 32767 ? 32767 : c < -32767 ? -32767 : c);
}
bool PhitOk(const Phit& p) noexcept {
    if (p.kind == kPhitHello) {
        if (p.id || p.attack || (p.flags & ~kPhitCapKnown) || p.depth_m != 0.0f) return false;
        for (int k = 0; k < 3; ++k)
            if (p.point[k] != 0.0f || p.her[k] != 0.0) return false;
        return p.dir[0] == 0.0f && p.dir[1] == 0.0f;
    }
    if (p.kind != kPhitSphere && p.kind != kPhitCapsule && p.kind != kPhitGrab) return false;
    // round 45 (M11 G93): a MULE's push 0x15E and ElectricZone 0x17B; a grab (kind 4) carries the escape's MulePush 0x170
    const bool basic = p.attack >= 0x16D && p.attack <= 0x171, more = p.attack == 0x15E || p.attack == 0x17B;
    if (!enemy::IsHumanEnemyId(p.id) || p.flags) return false;
    if (p.kind == kPhitGrab ? p.attack != kPhitGrabAttack : !(basic || more)) return false;
    if (!std::isfinite(p.depth_m) || p.depth_m < 0.0f || !std::isfinite(p.dir[0]) || !std::isfinite(p.dir[1])) return false;
    if (std::fabs(p.dir[0]) > 1.001f || std::fabs(p.dir[1]) > 1.001f) return false;
    for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(p.point[k]) || std::fabs(p.point[k]) > kHitPointMaxM) return false;
        if (!std::isfinite(p.her[k]) || std::fabs(p.her[k]) >= kMaxCoordM) return false;
    }
    return true;
}
}  // namespace

std::size_t EncodePhit(const ScbHeader& h, const Phit& p, std::uint8_t* out, std::size_t cap) noexcept {
    if (!PhitOk(p)) return 0;
    const std::size_t size = Header(h, kScbPhit, 1, out, cap);
    if (!size) return 0;
    std::uint8_t* q = out + kScbHeader;
    Put32(q + 0, p.id);
    Put32(q + 4, p.seq);
    Put16(q + 8, p.attack);
    q[10] = p.kind, q[11] = p.flags;
    for (int k = 0; k < 3; ++k) Put16(q + 12 + 2 * k, static_cast<std::uint16_t>(Cm(p.point[k])));
    for (int k = 0; k < 2; ++k) Put16(q + 18 + 2 * k, static_cast<std::uint16_t>(Q15(p.dir[k])));
    const double mm = std::round(static_cast<double>(p.depth_m) * 1000.0);
    Put16(q + 22, static_cast<std::uint16_t>(mm > 65535 ? 65535 : mm < 0 ? 0 : mm));
    for (int k = 0; k < 3; ++k) Put32(q + 24 + 4 * k, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(p.her[k] * 1000.0))));
    Put32(q + 36, p.sender_ms);
    return size;
}

bool DecodePhit(const std::uint8_t* d, std::size_t n, ScbHeader& h, Phit& out) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || hh.type != kScbPhit || hh.n != 1) return false;
    const std::uint8_t* q = d + kScbHeader;
    Phit p;
    p.id = Get32(q + 0);
    p.seq = Get32(q + 4);
    p.attack = Get16(q + 8);
    p.kind = q[10], p.flags = q[11];
    for (int k = 0; k < 3; ++k) p.point[k] = static_cast<float>(static_cast<std::int16_t>(Get16(q + 12 + 2 * k)) / 100.0);
    for (int k = 0; k < 2; ++k) p.dir[k] = static_cast<float>(static_cast<std::int16_t>(Get16(q + 18 + 2 * k)) / 32767.0);
    p.depth_m = static_cast<float>(Get16(q + 22) / 1000.0);
    for (int k = 0; k < 3; ++k) p.her[k] = static_cast<std::int32_t>(Get32(q + 24 + 4 * k)) / 1000.0;
    p.sender_ms = Get32(q + 36);
    if (!PhitOk(p)) return false;
    out = p;
    h = hh;
    return true;
}

// ---------------------------------------------------------------- SCB1 IDMP (round 34 D)
namespace {
bool IdmpPairOk(const IdmpPair& x) noexcept {
    if (x.id == 0 || x.id >= 0x1FFFFFu) return false;
    for (int k = 0; k < 16; ++k)
        if (x.guid[k]) return true;
    return false;  // a zero GUID names no NPC record: never in the map
}
bool IdmpPartOk(const IdmpPart& p) noexcept {
    if (p.total > kIdmpTotalMax || p.packets != IdmpPackets(p.total) || p.index >= p.packets || p.n != IdmpPairsIn(p.total, p.index)) return false;
    for (unsigned i = 0; i < p.n; ++i)
        if (!IdmpPairOk(p.pair[i])) return false;
    return true;
}
}  // namespace

std::size_t EncodeIdmp(const ScbHeader& h, const IdmpPart& p, std::uint8_t* out, std::size_t cap) noexcept {
    if (!IdmpPartOk(p)) return 0;
    const std::size_t size = Header(h, kScbIdMap, p.n, out, cap);
    if (!size) return 0;
    std::uint8_t* q = out + kScbHeader;
    Put16(q + 0, p.total);
    q[2] = p.index, q[3] = p.packets;
    Put16(q + 4, p.count);
    Put16(q + 6, p.map_seq);
    Put32(q + 8, p.guids);
    Put32(q + 12, p.classes);
    for (unsigned i = 0; i < p.n; ++i) {
        std::uint8_t* e = q + kIdmpFixed + kIdmpPairSize * i;
        Put32(e, p.pair[i].id);
        std::memcpy(e + 4, p.pair[i].guid, 16);
    }
    return size;
}

bool DecodeIdmp(const std::uint8_t* d, std::size_t n, ScbHeader& h, IdmpPart& out) noexcept {
    ScbHeader hh;
    if (!DecodeScbHeader(d, n, hh) || hh.type != kScbIdMap) return false;
    const std::uint8_t* q = d + kScbHeader;
    static thread_local IdmpPart p;
    p = IdmpPart{};
    p.total = Get16(q + 0);
    p.index = q[2], p.packets = q[3];
    p.count = Get16(q + 4);
    p.map_seq = Get16(q + 6);
    p.guids = Get32(q + 8);
    p.classes = Get32(q + 12);
    p.n = hh.n;
    for (unsigned i = 0; i < p.n; ++i) {
        const std::uint8_t* e = q + kIdmpFixed + kIdmpPairSize * i;
        p.pair[i].id = Get32(e);
        std::memcpy(p.pair[i].guid, e + 4, 16);
    }
    if (!IdmpPartOk(p)) return false;
    out = p;
    h = hh;
    return true;
}

bool IdmpCollect::Add(const IdmpPart& p) noexcept {
    if (!IdmpPartOk(p)) return false;
    if (!have_ || p.map_seq != seq_ || p.total != total_ || p.count != count_ || p.guids != guids_ || p.classes != classes_) {
        have_ = true, got_ = 0, mask_ = 0;
        want_ = p.packets, total_ = p.total;
        seq_ = p.map_seq, count_ = p.count, guids_ = p.guids, classes_ = p.classes;
    }
    const std::uint64_t bit = std::uint64_t{1} << p.index;
    if (mask_ & bit) return true;  // seen
    mask_ |= bit;
    ++got_;
    for (unsigned i = 0; i < p.n; ++i) pair_[p.index * kIdmpMax + i] = p.pair[i];
    return true;
}

bool DecodeEnemyPose(const std::uint8_t* d, std::size_t n, EnemyPose& out) noexcept {
    if (!d || n <= kSepHeader || n > kSepMaxSize || d[0] != 'S' || d[1] != 'E' || d[2] != 'P' || d[3] != '1' || d[4] != kVersion) return false;
    if (d[5] >= kSepSlots || d[6] || d[7]) return false;
    const std::uint32_t id = Get32(d + 8);
    if (!enemy::IsHumanEnemyId(id)) return false;
    if (!wire::DecodeJoints(d + kSepHeader, n - kSepHeader, out.joints)) return false;
    out.slot = d[5];
    out.actor_id = id;
    out.sender_ms = Get32(d + 12);
    out.foreign_layout = out.joints.layout_hash != wire::kSamLayoutHash || out.joints.joint_count != 77;
    return true;
}

namespace {
void PutU32(std::uint8_t* p, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
std::uint32_t GetU32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 | static_cast<std::uint32_t>(p[2]) << 16 |
           static_cast<std::uint32_t>(p[3]) << 24;
}
}  // namespace

bool EncodeVisibility(const Visibility& v, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kSpvSize || !std::isfinite(v.vis) || !std::isfinite(v.a0) || !std::isfinite(v.b0)) return false;
    std::memset(out, 0, kSpvSize);
    std::memcpy(out, "SPV1", 4);
    out[4] = 1;
    out[5] = v.flags;
    out[6] = static_cast<std::uint8_t>(v.seq), out[7] = static_cast<std::uint8_t>(v.seq >> 8);
    PutU32(out + 8, v.sender_ms);
    const float c = v.vis < 0.f ? 0.f : v.vis > 4.f ? 4.f : v.vis;
    const auto q = static_cast<std::uint16_t>(c * 1000.f + 0.5f);
    out[12] = static_cast<std::uint8_t>(q), out[13] = static_cast<std::uint8_t>(q >> 8);
    out[14] = v.weapon;
    out[15] = v.health;
    std::memcpy(out + 16, &v.a0, 4);
    std::memcpy(out + 20, &v.b0, 4);
    PutU32(out + 24, v.pinfo_flags);
    out[28] = static_cast<std::uint8_t>(v.aim_cm), out[29] = static_cast<std::uint8_t>(v.aim_cm >> 8);
    out[30] = static_cast<std::uint8_t>(v.ride), out[31] = static_cast<std::uint8_t>(v.ride >> 8);
    return true;
}

bool DecodeVisibility(const std::uint8_t* d, std::size_t n, Visibility& out) noexcept {
    if (!d || n != kSpvSize || std::memcmp(d, "SPV1", 4) != 0 || d[4] != 1) return false;
    const std::uint16_t q = static_cast<std::uint16_t>(d[12] | d[13] << 8);
    if (q > 4000) return false;
    Visibility v;
    v.flags = d[5];
    v.seq = static_cast<std::uint16_t>(d[6] | d[7] << 8);
    v.sender_ms = GetU32(d + 8);
    v.vis = static_cast<float>(q) / 1000.f;
    v.weapon = d[14];
    v.health = d[15];
    std::memcpy(&v.a0, d + 16, 4);
    std::memcpy(&v.b0, d + 20, 4);
    if (!std::isfinite(v.a0) || !std::isfinite(v.b0)) return false;
    v.pinfo_flags = GetU32(d + 24);
    v.aim_cm = static_cast<std::uint16_t>(d[28] | d[29] << 8);
    v.ride = static_cast<std::uint16_t>(d[30] | d[31] << 8);
    out = v;
    return true;
}

}  // namespace st::ewire
