// The Fun modes, the pure part (docs/coop-session.md "Fun modes"): the host's rule and its message (SCN1 type 23), each player's
// state frame (STF1) with its events, who takes an event once, the gate every mode shares, and shared pain's bookkeeping. No game
// memory, no Windows: unit-tested in tests/fun_rules_tests.cpp. The modes' names, options and ranges: fun_table.hpp.
//
// The host decides: his session.ini's fun_ keys become a Rule, and FUN (reliable, channel 6) takes it to every guest. The epoch
// moves with every change, and STF1 carries it, so a frame or an event made under another rule never counts.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "fun_table.hpp"
#include "scene_rules.hpp"

namespace st::fun {

// ---------------------------------------------------------------- the rule
struct Rule {
    std::uint32_t modes = 0;   // Mask(bit)s; 0: everything off
    std::uint32_t epoch = 0;   // 0: no rule yet
    std::uint32_t seed = 0;    // the same on every game, for what must be random and alike
    // the options, in the table's units; the defaults are the table's (fun_rules_tests checks it)
    std::uint8_t rope_m = 6;
    std::uint8_t strength = 1;     // 0 soft, 1 normal, 2 strict
    bool stumble = true;
    std::uint8_t pace_pct = 130;
    std::uint8_t pain_pct = 50;
    std::uint8_t moon_pct = 20;
    bool On(unsigned bit) const noexcept { return (modes & Mask(bit)) != 0; }
};
inline bool SameSettings(const Rule& a, const Rule& b) noexcept {
    return a.modes == b.modes && a.rope_m == b.rope_m && a.strength == b.strength && a.stumble == b.stumble && a.pace_pct == b.pace_pct &&
           a.pain_pct == b.pain_pct && a.moon_pct == b.moon_pct;
}
// One fun_ key of session.ini into the rule (a mode's own key: 0 off, anything else on; an option: into its range). False: no
// such key in the table.
inline bool SetKey(Rule& r, std::string_view key, int v) noexcept {
    const Option* o = nullptr;
    const Mode* m = FindByKey(key, &o);
    if (!m) return false;
    if (!o) {
        r.modes = v ? r.modes | Mask(m->bit) : r.modes & ~Mask(m->bit);
        return true;
    }
    const int c = ClampOption(*o, v);
    if (key == "fun_tether_length") r.rope_m = static_cast<std::uint8_t>(c);
    else if (key == "fun_tether_strength") r.strength = static_cast<std::uint8_t>(c);
    else if (key == "fun_tether_stumble") r.stumble = c != 0;
    else if (key == "fun_speed_pace") r.pace_pct = static_cast<std::uint8_t>(c);
    else if (key == "fun_pain_share") r.pain_pct = static_cast<std::uint8_t>(c);
    else if (key == "fun_moon_gravity") r.moon_pct = static_cast<std::uint8_t>(c);
    else return false;
    return true;
}
inline int GetKey(const Rule& r, std::string_view key) noexcept {
    if (key == "fun_tether_length") return r.rope_m;
    if (key == "fun_tether_strength") return r.strength;
    if (key == "fun_tether_stumble") return r.stumble ? 1 : 0;
    if (key == "fun_speed_pace") return r.pace_pct;
    if (key == "fun_pain_share") return r.pain_pct;
    if (key == "fun_moon_gravity") return r.moon_pct;
    const Option* o = nullptr;
    const Mode* m = FindByKey(key, &o);
    return m && !o && r.On(m->bit) ? 1 : 0;
}
// The modes a session of `players` can play: a mode not made for so many players goes, and of two that exclude each other the
// later row goes. (A host still alone keeps his modes: his partner is on the way.)
inline std::uint32_t ModesFor(std::uint32_t modes, unsigned players) noexcept {
    std::size_t n = 0;
    const Mode* const m = Modes(&n);
    std::uint32_t out = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t b = Mask(m[i].bit);
        if ((modes & b) && players <= m[i].max_players && !(out & m[i].excludes)) out |= b;
    }
    // a pair is excluded whichever row names the other
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = i + 1; j < n; ++j)
            if ((out & Mask(m[i].bit)) && (out & Mask(m[j].bit)) && ((m[i].excludes & Mask(m[j].bit)) || (m[j].excludes & Mask(m[i].bit)))) out &= ~Mask(m[j].bit);
    return out;
}

// FUN (SCN1 type 23, 32 bytes): the 8-byte header, u32 modes, u32 epoch, u32 seed, u8 rope length m, u8 strength, u8 flags (1
// stumble), u8 0, u8 pace %, u8 pain share %, u8 0, u8 moon gravity %, u32 0. An unknown mode bit, a flag
// this build does not know, a reserved byte that is not 0 or an epoch of 0: refused. The options go into their ranges.
inline constexpr std::uint8_t kScnFun = scenerules::kScnFun;
inline constexpr std::size_t kScnFunSize = scenerules::kScnFunSize;
inline constexpr std::uint8_t kFunFlagStumble = 1;

inline std::size_t EncodeRule(std::uint16_t seq, const Rule& r, std::uint8_t* out, std::size_t cap) noexcept {
    namespace D = scenerules::detail;
    if (!out || cap < kScnFunSize || (r.modes & ~kAllModes) || r.epoch == 0) return 0;
    std::size_t at = D::Head(out, kScnFun, seq);
    D::P32(out, at, r.modes);
    D::P32(out, at, r.epoch);
    D::P32(out, at, r.seed);
    D::P8(out, at, r.rope_m);
    D::P8(out, at, r.strength);
    D::P8(out, at, r.stumble ? kFunFlagStumble : std::uint8_t{0});
    D::P8(out, at, 0);
    D::P8(out, at, r.pace_pct);
    D::P8(out, at, r.pain_pct);
    D::P8(out, at, 0);
    D::P8(out, at, r.moon_pct);
    D::P32(out, at, 0);
    return at;
}
inline bool DecodeRule(const std::uint8_t* d, std::size_t size, Rule& out) noexcept {
    namespace D = scenerules::detail;
    scenerules::ScnHeader h;
    if (!scenerules::DecodeScnHeader(d, size, h) || h.type != kScnFun) return false;
    std::size_t at = scenerules::kScnHeader;
    Rule r;
    r.modes = D::G32(d, at);
    r.epoch = D::G32(d, at);
    r.seed = D::G32(d, at);
    const int rope = D::G8(d, at), strength = D::G8(d, at), flags = D::G8(d, at), zero1 = D::G8(d, at);
    const int pace = D::G8(d, at), pain = D::G8(d, at), zero2 = D::G8(d, at), moon = D::G8(d, at);
    if ((r.modes & ~kAllModes) || r.epoch == 0 || (flags & ~kFunFlagStumble) || zero1 || zero2 || D::G32(d, at) != 0) return false;
    SetKey(r, "fun_tether_length", rope);
    SetKey(r, "fun_tether_strength", strength);
    SetKey(r, "fun_tether_stumble", flags & kFunFlagStumble);
    SetKey(r, "fun_speed_pace", pace);
    SetKey(r, "fun_pain_share", pain);
    SetKey(r, "fun_moon_gravity", moon);
    out = r;
    return true;
}

// ---------------------------------------------------------------- the state frame (STF1)
enum StfState : std::uint16_t {
    kStfGrounded = 1, kStfBraced = 2, kStfHung = 4, kStfHeldPrev = 8, kStfHeldNext = 0x10, kStfSuspended = 0x20, kStfMenu = 0x40, kStfVehicle = 0x80, kStfDown = 0x100,
    kStfAway = 0x200,  // the private room or a load
    kStfCutscene = 0x400,
    kStfSwim = 0x1000,
};
inline constexpr std::uint16_t kStfStateKnown = 0x17FF;

enum class EvKind : std::uint8_t {
    none = 0,
    bonk = 1,  // {target p, a = the punch's direction x 100 (world, Z up)}
    pain = 2,  // {target 0xFF, arg = the health lost x 10000 of the full bar}
};
inline constexpr std::uint8_t kEvKindMax = 2;
inline constexpr std::uint8_t kEveryone = 0xFF;
inline constexpr unsigned kMaxPlayers = 8;  // p: 0 the host, 1..7 the guests

struct StfEvent {
    std::uint16_t id = 0;
    EvKind kind = EvKind::none;
    std::uint8_t target = kEveryone;
    std::int16_t a[4] = {};
    std::uint32_t arg = 0;
};
// Toward one neighbour on the rope.
struct StfSide {
    std::uint16_t exert = 0, resist = 0;  // 0.1 kg
    std::uint16_t len_cm = 0;             // the rope's effective length
    std::uint8_t link = 0;                // tether_rules.hpp's link state
    std::uint8_t e = 0;                   // x 255
};
inline constexpr unsigned kStfEvents = 4;
struct StfFrame {
    std::uint16_t seq = 0;
    std::uint32_t epoch = 0;
    std::uint16_t state = 0;
    std::uint16_t mass = 0;       // 0.1 kg
    StfSide prev, next;           // toward the previous / the next player in the line
    std::int16_t wrap[3] = {};    // the wrap point minus the sender's hips, cm
    std::uint8_t wrap_side = 0;   // 0 none, 1 toward prev, 2 toward next
    std::uint8_t event_count = 0;
    StfEvent events[kStfEvents];
};
// Header 48 bytes: "STF1", u8 version 1, u8 events, u16 seq, u32 epoch, u16 state, u16 mass, the two sides (8 each), i16 wrap[3],
// u8 wrap side, 9 bytes 0; then 16 bytes per event: u16 id, u8 kind, u8 target, i16 a[4], u32 arg. All little endian, no float.
inline constexpr std::size_t kStfHeader = 48, kStfEventSize = 16, kStfMax = kStfHeader + kStfEvents * kStfEventSize;

inline bool EventOk(const StfEvent& e) noexcept {
    const std::uint8_t k = static_cast<std::uint8_t>(e.kind);
    return e.id != 0 && k != 0 && k <= kEvKindMax && (e.target < kMaxPlayers || e.target == kEveryone) && (e.kind != EvKind::pain || (e.arg >= 1 && e.arg <= 10000));
}
inline std::size_t EncodeStf(const StfFrame& f, std::uint8_t* out, std::size_t cap) noexcept {
    namespace D = scenerules::detail;
    if (!out || f.event_count > kStfEvents || cap < kStfHeader + f.event_count * kStfEventSize || (f.state & ~kStfStateKnown) || f.wrap_side > 2 || f.epoch == 0) return 0;
    for (unsigned i = 0; i < f.event_count; ++i)
        if (!EventOk(f.events[i])) return 0;
    std::size_t at = 0;
    out[at++] = 'S', out[at++] = 'T', out[at++] = 'F', out[at++] = '1';
    D::P8(out, at, 1);
    D::P8(out, at, f.event_count);
    D::P16(out, at, f.seq);
    D::P32(out, at, f.epoch);
    D::P16(out, at, f.state);
    D::P16(out, at, f.mass);
    for (const StfSide* s : {&f.prev, &f.next}) {
        D::P16(out, at, s->exert);
        D::P16(out, at, s->resist);
        D::P16(out, at, s->len_cm);
        D::P8(out, at, s->link);
        D::P8(out, at, s->e);
    }
    for (std::int16_t w : f.wrap) D::P16(out, at, static_cast<std::uint16_t>(w));
    D::P8(out, at, f.wrap_side);
    while (at < kStfHeader) D::P8(out, at, 0);
    for (unsigned i = 0; i < f.event_count; ++i) {
        const StfEvent& e = f.events[i];
        D::P16(out, at, e.id);
        D::P8(out, at, static_cast<std::uint8_t>(e.kind));
        D::P8(out, at, e.target);
        for (std::int16_t a : e.a) D::P16(out, at, static_cast<std::uint16_t>(a));
        D::P32(out, at, e.arg);
    }
    return at;
}
inline bool DecodeStf(const std::uint8_t* d, std::size_t size, StfFrame& out) noexcept {
    namespace D = scenerules::detail;
    if (!d || size < kStfHeader || size > kStfMax || d[0] != 'S' || d[1] != 'T' || d[2] != 'F' || d[3] != '1' || d[4] != 1) return false;
    if (d[5] > kStfEvents || size != kStfHeader + d[5] * kStfEventSize) return false;
    StfFrame f;
    f.event_count = d[5];
    std::size_t at = 6;
    f.seq = D::G16(d, at);
    f.epoch = D::G32(d, at);
    f.state = D::G16(d, at);
    f.mass = D::G16(d, at);
    for (StfSide* s : {&f.prev, &f.next}) {
        s->exert = D::G16(d, at);
        s->resist = D::G16(d, at);
        s->len_cm = D::G16(d, at);
        s->link = D::G8(d, at);
        s->e = D::G8(d, at);
    }
    for (std::int16_t& w : f.wrap) w = static_cast<std::int16_t>(D::G16(d, at));
    f.wrap_side = D::G8(d, at);
    if (f.epoch == 0 || (f.state & ~kStfStateKnown) || f.wrap_side > 2) return false;
    while (at < kStfHeader)
        if (D::G8(d, at) != 0) return false;
    for (unsigned i = 0; i < f.event_count; ++i) {
        StfEvent& e = f.events[i];
        e.id = D::G16(d, at);
        e.kind = static_cast<EvKind>(D::G8(d, at));
        e.target = D::G8(d, at);
        for (std::int16_t& a : e.a) a = static_cast<std::int16_t>(D::G16(d, at));
        e.arg = D::G32(d, at);
        if (!EventOk(e)) return false;
    }
    out = f;
    return true;
}

// How often it goes out: the rope needs every pose's rate; the other modes only say "I am here, under this rule" and what happened.
inline double SendPeriodMs(bool tether, bool event_pending) noexcept { return tether ? 1000.0 / 30.0 : event_pending ? 100.0 : 500.0; }
// A peer's newest frame still counts for this long (the rope lets go after it), and a peer is in the session for this long.
inline double FreshMs(bool tether) noexcept { return tether ? 500.0 : 1500.0; }
inline constexpr double kPresentMs = 3000.0;

// ---------------------------------------------------------------- events: sent for 2 s, taken once
inline constexpr double kEventRepeatMs = 2000.0;
class EventOut {
public:
    static constexpr unsigned kCap = 8;
    // False: not a valid event, or 8 are still on their way.
    bool Post(EvKind kind, std::uint8_t target, const std::int16_t (&a)[4], std::uint32_t arg, double now) noexcept {
        Expire(now);
        StfEvent e;
        e.id = next_;
        e.kind = kind;
        e.target = target;
        std::memcpy(e.a, a, sizeof(e.a));
        e.arg = arg;
        if (n_ == kCap || !EventOk(e)) return false;
        next_ = static_cast<std::uint16_t>(next_ == 0xFFFF ? 1 : next_ + 1);
        q_[n_].e = e;
        q_[n_].until = now + kEventRepeatMs;
        ++n_;
        return true;
    }
    // The events of the next frame: all of them, or four in turn when more wait.
    void Fill(StfFrame& f, double now) noexcept {
        Expire(now);
        f.event_count = static_cast<std::uint8_t>(n_ < kStfEvents ? n_ : kStfEvents);
        if (n_) turn_ %= n_;
        for (unsigned i = 0; i < f.event_count; ++i) f.events[i] = q_[(turn_ + i) % n_].e;
        if (n_ > kStfEvents) turn_ += kStfEvents;
        else turn_ = 0;
    }
    bool Pending(double now) noexcept {
        Expire(now);
        return n_ != 0;
    }
    void Clear() noexcept { n_ = turn_ = 0; }  // a new rule or link; the ids go on

private:
    void Expire(double now) noexcept {
        unsigned k = 0;
        for (unsigned i = 0; i < n_; ++i)
            if (now < q_[i].until) q_[k++] = q_[i];
        n_ = k;
    }
    struct Item {
        StfEvent e;
        double until = 0;
    };
    Item q_[kCap];
    unsigned n_ = 0, turn_ = 0;
    std::uint16_t next_ = 1;
};
// One origin's events, as the receiver sees them: the last 32 ids of this link generation.
class EventIn {
public:
    bool Take(std::uint32_t gen, std::uint16_t id) noexcept {
        if (!have_ || gen != gen_) have_ = true, gen_ = gen, n_ = at_ = 0;
        for (unsigned i = 0; i < n_; ++i)
            if (ids_[i] == id) return false;
        ids_[at_] = id;
        at_ = (at_ + 1) % kIds;
        if (n_ < kIds) ++n_;
        return true;
    }

private:
    static constexpr unsigned kIds = 32;
    std::uint16_t ids_[kIds] = {};
    unsigned n_ = 0, at_ = 0;
    std::uint32_t gen_ = 0;
    bool have_ = false;
};
// A frame newer than the last one taken from this origin (its seq starts over with a new link generation).
inline bool NewerFrame(bool have, std::uint32_t last_gen, std::uint16_t last_seq, std::uint32_t gen, std::uint16_t seq) noexcept {
    return !have || gen != last_gen || static_cast<std::int16_t>(static_cast<std::uint16_t>(seq - last_seq)) > 0;
}

// ---------------------------------------------------------------- the gate every mode shares
struct GateIn {
    bool partner = false;   // another player of this session is there, under the same rule (kPresentMs)
    bool sam = false;       // our own Sam is up
    bool visit = false;     // a friendly visit is set up or running
    bool load = false, cutscene = false, room = false, menu = false, photo = false, down = false, boss = false, vehicle = false;
};
// nullptr: open; otherwise why the mode rests. A mode ends its effect at once when this says why.
inline const char* GateBlock(unsigned bit, const GateIn& in) noexcept {
    if (in.visit) return "a friendly visit";
    if (!in.partner) return "no partner under this rule";
    if (!in.sam) return "no Sam";
    if (in.load) return "a load";
    if (in.cutscene) return "a cutscene";
    if (in.room) return "the private room";
    if (in.photo) return "photo mode";
    if (in.menu) return "a menu";
    if (in.down) return "down";
    if (in.boss) return "a boss battle";
    if (in.vehicle && (bit == kBitTether || bit == kBitBonk || bit == kBitMoon)) return "a vehicle";
    return nullptr;
}

// ---------------------------------------------------------------- bonk
// The puncher's game sees his own punch or kick land on a partner's body and says so (EvKind::bonk); the struck player's game knocks
// its own Sam down with the game's own vehicle tackle, and keeps his health meanwhile. He lies and gets up for about 5 s, so he is
// safe from the next one until he has stood for a moment.
inline constexpr std::uint16_t kBonkAttack = 0x157;
inline constexpr double kBonkReachM = 4.0, kBonkRestMs = 8000.0, kBonkAgainMs = 1000.0, kBonkGuardMs = 2500.0;
// The puncher: one per player and second (a combo is three punches).
class BonkLimit {
public:
    bool Allow(unsigned p, double now) noexcept {
        if (p >= kMaxPlayers || now - last_[p] < kBonkAgainMs) return false;
        last_[p] = now;
        return true;
    }
    void Clear() noexcept { *this = BonkLimit{}; }

private:
    double last_[kMaxPlayers] = {-1e18, -1e18, -1e18, -1e18, -1e18, -1e18, -1e18, -1e18};
};
struct BonkIn {
    double since_ms = 1e18;  // our last one
    double dist_m = -1;      // the puncher's body to our Sam; below 0: no such body here
    bool on_rope = false;    // he hangs or is let down
    bool carried = false;    // he rides as a passenger
};
// nullptr: he is knocked down; otherwise why not. (The mode's own gate was asked before.)
inline const char* BonkBlock(const BonkIn& in) noexcept {
    if (in.carried) return "our Sam rides as the passenger";
    if (in.on_rope) return "our Sam hangs on the rope";
    if (in.since_ms < kBonkRestMs) return "he was knocked down a moment ago";
    if (!(in.dist_m >= 0)) return "the puncher is not here";
    if (in.dist_m > kBonkReachM) return "too far away by now";
    return nullptr;
}
// A direction along the ground for the event (x 100); false: the two stand in one place.
inline bool BonkWay(double dx, double dy, std::int16_t (&a)[4]) noexcept {
    const double n2 = dx * dx + dy * dy;
    if (!(n2 > 1e-4) || !(n2 < 1e6)) return false;
    const double n = std::sqrt(n2);
    a[0] = static_cast<std::int16_t>(dx / n * 100.0);
    a[1] = static_cast<std::int16_t>(dy / n * 100.0);
    a[2] = a[3] = 0;
    return true;
}

// ---------------------------------------------------------------- shared pain
// Each game watches its own health as a fraction of the full bar. What it loses within 250 ms is one event; losses of 1 % or less
// are not worth one. What we took ourselves for a partner's event is not sent back (the echo guard).
inline constexpr double kPainWindowMs = 250.0, kPainMin = 0.01, kPainEchoMs = 1000.0, kPainFloor = 0.10;
class PainWatch {
public:
    // `health` 0..1, below 0: unknown now. The loss to tell the others, or 0.
    double Step(double health, double now) noexcept {
        if (!(health >= 0.0)) return Reset(), 0.0;
        if (now >= echo_until_) echo_ = 0.0;
        if (last_ >= 0.0 && health < last_) {
            double d = last_ - health;
            const double ours = d < echo_ ? d : echo_;
            echo_ -= ours;
            d -= ours;
            if (d > 1e-9) {
                if (lost_ <= 0.0) since_ = now;
                lost_ += d;
            }
        }
        last_ = health;
        if (lost_ <= 0.0 || now - since_ < kPainWindowMs) return 0.0;
        const double r = lost_;
        lost_ = 0.0;
        return r > kPainMin ? r : 0.0;
    }
    // We took this much for a partner's event: the next second's losses up to it are not ours.
    void Applied(double amount, double now) noexcept {
        if (now >= echo_until_) echo_ = 0.0;
        echo_ += amount;
        echo_until_ = now + kPainEchoMs;
    }
    void Reset() noexcept { last_ = -1.0, lost_ = 0.0, echo_ = 0.0, echo_until_ = 0.0; }

private:
    double last_ = -1.0, lost_ = 0.0, since_ = 0.0, echo_ = 0.0, echo_until_ = 0.0;
};
inline std::uint32_t PainArg(double loss) noexcept {
    const double v = loss * 10000.0 + 0.5;
    return v < 1.0 ? 1u : v > 10000.0 ? 10000u : static_cast<std::uint32_t>(v);
}
// What we take of a partner's loss: his loss x the share, never below a tenth of the bar (shared pain kills nobody).
inline double PainTake(double health, std::uint32_t arg, int share_pct) noexcept {
    const double want = static_cast<double>(arg) / 10000.0 * share_pct / 100.0;
    const double room = health - kPainFloor;
    if (!(room > 0.0) || !(want > 0.0)) return 0.0;
    return want < room ? want : room;
}

}  // namespace st::fun
