// The fake guests of st_fakepeer, the pure part: their options, which character each one is, where each one stands or walks, the
// scripted actions, the Fun state frame (STF1) and the counts of what the host sends. No sockets, no Windows: unit-tested in
// tests/fakepeer_tests.cpp. The guest itself: fake_guest.hpp.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "body_table.hpp"
#include "pose_wire.hpp"

namespace st::fake {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr unsigned kMaxFakes = 7;  // a host takes seven guests at most (stcoop::link::kMaxGuests)

// ---------------------------------------------------------------- small text helpers
inline std::string Trim(const std::string& s) {
    const std::size_t a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}
inline std::vector<std::string> Split(const std::string& s, char by) {
    std::vector<std::string> out;
    std::size_t at = 0;
    for (;;) {
        const std::size_t e = s.find(by, at);
        const std::string part = Trim(s.substr(at, e == std::string::npos ? std::string::npos : e - at));
        if (!part.empty()) out.push_back(part);
        if (e == std::string::npos) return out;
        at = e + 1;
    }
}
inline bool Number(const std::string& s, double lo, double hi, double* out) {
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (s.empty() || !end || *end || !std::isfinite(v) || v < lo || v > hi) return false;
    *out = v;
    return true;
}

// ---------------------------------------------------------------- characters
// One per fake, all different, and none of the two the launcher's Local test gives its real players (fragile_suit and porter).
inline constexpr const char* kDefaultBodies[kMaxFakes] = {"sam", "guard", "higgs", "medic", "deadman", "fragile", "cliff"};
// "higgs" or "12" (body_table.hpp); 0: no such character, or one the launcher does not offer.
inline std::uint8_t BodyId(const std::string& word) {
    const bodies::Body* b = bodies::FindByKey(word.c_str());
    double n = 0;
    if (!b && Number(word, 1, 255, &n) && n == std::floor(n)) b = bodies::FindById(static_cast<std::uint8_t>(n));
    return b && b->offered ? b->id : std::uint8_t{0};
}
inline const char* BodyKey(std::uint8_t id) {
    const bodies::Body* b = bodies::FindById(id);
    return b ? b->key : "?";
}

// ---------------------------------------------------------------- where a fake is
enum class Path : std::uint8_t {
    orbit,   // round the host, evenly spread
    stand,   // on that ring, still, facing him
    walk,    // from that place outward and back, in a straight line
    follow,  // behind him on his own way (his steps, so his ground)
};
inline bool ParsePath(const std::string& s, Path* out) {
    if (s == "orbit") return *out = Path::orbit, true;
    if (s == "stand") return *out = Path::stand, true;
    if (s == "walk") return *out = Path::walk, true;
    if (s == "follow") return *out = Path::follow, true;
    return false;
}
inline const char* PathName(Path p) { return p == Path::orbit ? "orbit" : p == Path::stand ? "stand" : p == Path::walk ? "walk" : "follow"; }

struct PathOpt {
    Path path = Path::orbit;
    double radius = 3.0;   // orbit, stand and where a walk starts; m
    double lap_s = 8.0;    // orbit
    double walk_m = 6.0;   // a walk's length
    double speed = 1.4;    // a walk's, m/s
    double gap_m = 2.5;    // follow: between one fake and the next
    bool have_offset = false;
    double offset[2] = {};  // instead of the ring: this far from the host (world x, y), the fakes gap_m apart along x
};
struct Place {
    double x = 0, y = 0, z = 0;
    double heading = 0;  // the way he faces, radians from world x to world y
    double speed = 0;
};
// The game's characters face along their own y axis, which is row 1 of their matrix; MatrixFromQuat's row 1 for a turn `a` about z
// is (sin a, cos a).
inline wire::Quat Facing(double heading) {
    const double a = (kPi / 2.0 - heading) / 2.0;
    return wire::Quat{0, 0, static_cast<float>(std::sin(a)), static_cast<float>(std::cos(a))};
}
// Fake `i` of `n` at `t` seconds, for every path but follow (Trail).
inline Place PlaceAt(const PathOpt& o, unsigned i, unsigned n, double t, double hx, double hy, double hz) {
    Place p;
    p.z = hz;
    const double slot = n ? 2.0 * kPi * i / n : 0.0;
    if (o.path == Path::orbit) {
        const double lap = o.lap_s > 0.1 ? o.lap_s : 0.1, a = slot + 2.0 * kPi * t / lap;
        p.x = hx + o.radius * std::cos(a);
        p.y = hy + o.radius * std::sin(a);
        p.heading = a + kPi / 2.0;
        p.speed = 2.0 * kPi * o.radius / lap;
        return p;
    }
    double dx = o.radius * std::cos(slot), dy = o.radius * std::sin(slot);
    if (o.have_offset) dx = o.offset[0] + o.gap_m * i, dy = o.offset[1];
    const double d = std::sqrt(dx * dx + dy * dy), ux = d > 0.01 ? dx / d : 1.0, uy = d > 0.01 ? dy / d : 0.0;
    double out = 0, way = -1.0;  // standing: he looks at the host
    if (o.path == Path::walk && o.walk_m > 0.0 && o.speed > 0.0) {
        const double leg = o.walk_m / o.speed, u = std::fmod(t, 2.0 * leg);
        way = u < leg ? 1.0 : -1.0;
        out = u < leg ? u * o.speed : o.walk_m - (u - leg) * o.speed;
        p.speed = o.speed;
    }
    p.x = hx + dx + ux * out;
    p.y = hy + dy + uy * out;
    p.heading = std::atan2(uy * way, ux * way);
    return p;
}

// The host's own way, for the fakes that follow him: one point every 25 cm. A jump (a load, a teleport) starts it over.
class Trail {
public:
    void Add(double x, double y, double z) {
        if (!pts_.empty()) {
            const double dx = x - pts_.back().x, dy = y - pts_.back().y, dz = z - pts_.back().z, d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d > kJump) pts_.clear();
            else if (d < kStep) return void(tip_ = Pt{x, y, z});
        }
        pts_.push_back(Pt{x, y, z});
        tip_ = pts_.back();
        if (pts_.size() > kMax) pts_.pop_front();
    }
    // `back` metres behind him on his way. Before he has walked that far: on from the oldest point, straight back.
    bool At(double back, Place* out) const {
        if (pts_.empty()) return false;
        Pt a = tip_;
        double ux = 0, uy = -1.0;
        for (std::size_t i = pts_.size(); i-- > 0;) {
            const Pt b = pts_[i];
            const double dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z, d = std::sqrt(dx * dx + dy * dy + dz * dz), flat = std::sqrt(dx * dx + dy * dy);
            if (flat > 0.02) ux = dx / flat, uy = dy / flat;
            if (d > 1e-6 && back <= d) {
                const double k = back / d;
                *out = Place{a.x + dx * k, a.y + dy * k, a.z + dz * k, std::atan2(-uy, -ux), 0};
                return true;
            }
            back -= d;
            a = b;
        }
        *out = Place{a.x + ux * back, a.y + uy * back, a.z, std::atan2(-uy, -ux), 0};
        return true;
    }
    void Clear() { pts_.clear(); }
    std::size_t size() const { return pts_.size(); }

private:
    struct Pt {
        double x, y, z;
    };
    static constexpr double kStep = 0.25, kJump = 20.0;
    static constexpr std::size_t kMax = 400;
    std::deque<Pt> pts_;
    Pt tip_{};
};

// ---------------------------------------------------------------- the Fun modes (docs/coop-session.md "Fun modes")
// The host's rule is SCN1 type 23, 32 bytes: u32 modes at 8, u32 epoch at 12, u8 rope length at 20. A player's state is the STF1
// frame. Both are written out here because this tool must not depend on the modes being built in: tests/fakepeer_tests.cpp
// compares them with fun_rules.hpp where that file exists.
struct FunRule {
    std::uint32_t modes = 0, epoch = 0;
    std::uint8_t rope_m = 0;
};
inline constexpr std::uint32_t kFunTether = 1u, kFunKnown = 0x3Fu;
inline std::uint32_t Get32(const std::uint8_t* b) {
    return static_cast<std::uint32_t>(b[0]) | (static_cast<std::uint32_t>(b[1]) << 8) | (static_cast<std::uint32_t>(b[2]) << 16) | (static_cast<std::uint32_t>(b[3]) << 24);
}
inline bool ReadFunRule(const std::uint8_t* d, std::size_t n, FunRule* out) {
    if (!d || n != 32 || std::memcmp(d, "SCN1", 4) != 0 || d[4] != 1 || d[5] != 23 || Get32(d + 12) == 0) return false;
    *out = FunRule{Get32(d + 8), Get32(d + 12), d[20]};
    return true;
}

// How a fake pulls on the rope. Kilograms, as a real player's game works them out for a man of `mass_kg` on flat ground.
enum class Effort : std::uint8_t { off, stand, walk, brace, hang };
inline bool ParseEffort(const std::string& s, Effort* out) {
    static constexpr const char* kNames[] = {"off", "stand", "walk", "brace", "hang"};
    for (unsigned i = 0; i < 5; ++i)
        if (s == kNames[i]) return *out = static_cast<Effort>(i), true;
    return false;
}
inline const char* EffortName(Effort e) {
    static constexpr const char* kNames[] = {"off", "stand", "walk", "brace", "hang"};
    return kNames[static_cast<unsigned>(e)];
}
struct Pull {
    double mass = 80, exert = 0, resist = 0;  // kg
};
inline Pull PullOf(Effort e, double mass_kg) {
    Pull p;
    p.mass = mass_kg;
    p.exert = e == Effort::walk ? 1.6 * mass_kg : e == Effort::hang ? mass_kg : 0.0;
    p.resist = (e == Effort::walk ? 1.6 : e == Effort::brace ? 2.0 : e == Effort::hang ? 1.0 : 0.7) * mass_kg;
    return p;
}

struct FunEvent {
    std::uint16_t id = 0;
    std::uint8_t kind = 0;       // 1 bonk, 2 pain
    std::uint8_t target = 0xFF;  // a player number, 0xFF everybody
    std::int16_t a[3] = {};      // a bonk's direction x 100
    std::uint32_t arg = 0;       // the health lost x 10000
};
inline constexpr std::size_t kStfHeader = 48, kStfEvent = 16;
struct FunState {
    std::uint16_t seq = 0;
    Effort effort = Effort::stand;
    Pull pull;
    double gap_m = 0;  // from him to the host
};
// STF1: 48 bytes and 16 for an event. Both neighbours in the line get the same: a fake pulls everybody it is tied to.
inline std::size_t EncodeStf(const FunState& s, const FunRule& r, const FunEvent* ev, std::uint8_t (&out)[kStfHeader + kStfEvent]) {
    if (!r.epoch || s.effort == Effort::off) return 0;
    std::memset(out, 0, sizeof(out));
    const auto p16 = [&](std::size_t at, double v) {
        const std::uint16_t w = v <= 0 ? std::uint16_t{0} : v >= 65535.0 ? std::uint16_t{65535} : static_cast<std::uint16_t>(v + 0.5);
        out[at] = static_cast<std::uint8_t>(w), out[at + 1] = static_cast<std::uint8_t>(w >> 8);
    };
    const auto p32 = [&](std::size_t at, std::uint32_t v) {
        for (std::size_t i = 0; i < 4; ++i) out[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
    };
    std::memcpy(out, "STF1", 4);
    out[4] = 1;
    out[5] = ev ? 1 : 0;
    p16(6, s.seq);
    p32(8, r.epoch);
    p16(12, s.effort == Effort::hang ? 4 : s.effort == Effort::brace ? 1 | 2 : 1);  // grounded 1, braced 2, hung 4
    p16(14, s.pull.mass * 10.0);
    const double band = r.rope_m * 0.25 > 1.0 ? r.rope_m * 0.25 : 1.0;
    double taut = (s.gap_m - r.rope_m) / band;
    taut = taut < 0 ? 0 : taut > 1 ? 1 : taut;
    if (r.modes & kFunTether)
        for (std::size_t at : {std::size_t{16}, std::size_t{24}}) {
            p16(at, s.pull.exert * 10.0);
            p16(at + 2, s.pull.resist * 10.0);
            p16(at + 4, r.rope_m * 100.0);
            out[at + 6] = s.effort == Effort::hang ? 4 : taut > 0 ? 3 : 2;  // the link: hang, taut, slack
            out[at + 7] = static_cast<std::uint8_t>(taut * 255.0 + 0.5);
        }
    if (!ev) return kStfHeader;
    p16(48, ev->id);
    out[50] = ev->kind;
    out[51] = ev->target;
    for (std::size_t i = 0; i < 3; ++i) {
        const std::uint16_t w = static_cast<std::uint16_t>(ev->a[i]);
        out[52 + 2 * i] = static_cast<std::uint8_t>(w), out[53 + 2 * i] = static_cast<std::uint8_t>(w >> 8);
    }
    p32(60, ev->arg);
    return kStfHeader + kStfEvent;
}
inline double FunPeriodMs(const FunRule& r) { return r.modes & kFunTether ? 1000.0 / 30.0 : 500.0; }

// ---------------------------------------------------------------- actions
// "[@<fake>] <verb> <arguments>": at a time (--script "<seconds>[@<fake>] <verb> ...; ...", counted from when the fake is in the
// world) or at once (a line of the control file). No @: every fake.
struct Action {
    double at_s = 0;
    unsigned who = 0;  // 1..kMaxFakes, 0 everybody
    std::string verb;
    std::vector<std::string> args;
    std::string text;  // as written, for the log
};
struct VerbRow {
    const char* verb;
    unsigned min_args, max_args;
    const char* usage;
};
inline constexpr VerbRow kVerbs[] = {
    {"hello", 0, 0, "hello                              the world sync's HELLO and SNAP_REQ (SWS1)"},
    {"build", 1, 3, "build <type 0..45> [dx dy]         a structure where he stands (SWS1 GBUILD), after hello"},
    {"spend", 2, 2, "spend <resource 0..6> <amount>     the host pays for it (LDG1)"},
    {"hit", 2, 2, "hit <actor id, hex> <damage>       a hit on an enemy (SCB1)"},
    {"hide", 1, 1, "hide <seconds>                     as in his private room: no body for that long"},
    {"leave", 0, 0, "leave                              says goodbye and goes"},
    {"vanish", 0, 0, "vanish                             goes without a word, as a cut line"},
    {"join", 0, 0, "join                               comes back"},
    {"body", 1, 1, "body <character>                   changes his character"},
    {"name", 1, 6, "name <text>                        changes his name"},
    {"path", 1, 1, "path orbit|stand|walk|follow       changes his way"},
    {"fun", 1, 1, "fun off|stand|walk|brace|hang      how he pulls on the rope"},
    {"bonk", 1, 1, "bonk <player 0..7>                 a punch, for the Fun mode (STF1 event)"},
    {"pain", 1, 1, "pain <1..100 %>                    he lost that much health (STF1 event)"},
    {"raw", 2, 2, "raw <channel 0..6> <hex bytes>     any message; 0: a frame"},
    {"quit", 0, 0, "quit                               every fake says goodbye and the program ends"},
};
inline bool ParseAction(const std::string& line, bool timed, Action* out, std::string* why) {
    Action a;
    a.text = Trim(line);
    std::string rest = a.text;
    const auto cut = [&rest]() {
        const std::size_t e = rest.find_first_of(" \t");
        const std::string w = rest.substr(0, e);
        rest = e == std::string::npos ? std::string() : Trim(rest.substr(e));
        return w;
    };
    if (timed) {
        std::string w = cut();
        const std::size_t at = w.find('@');
        if (at != std::string::npos) {
            rest = w.substr(at) + " " + rest;
            w = w.substr(0, at);
        }
        if (!Number(w, 0, 100000, &a.at_s)) return *why = "'" + a.text + "': starts with the seconds, then the action", false;
    }
    if (!rest.empty() && rest[0] == '@') {
        double n = 0;
        if (!Number(cut().substr(1), 1, kMaxFakes, &n) || n != std::floor(n)) return *why = "'" + a.text + "': @1..@7", false;
        a.who = static_cast<unsigned>(n);
    }
    a.verb = cut();
    a.args = Split(rest, ' ');
    for (const VerbRow& r : kVerbs)
        if (a.verb == r.verb) {
            if (a.args.size() < r.min_args || a.args.size() > r.max_args) return *why = "'" + a.text + "': " + r.usage, false;
            *out = a;
            return true;
        }
    return *why = "'" + a.text + "': no such action", false;
}
inline bool ParseScript(const std::string& text, std::vector<Action>* out, std::string* why) {
    for (const std::string& part : Split(text, ';')) {
        Action a;
        if (!ParseAction(part, true, &a, why)) return false;
        out->push_back(a);
    }
    return true;
}
inline bool ParseHex(const std::string& s, std::vector<std::uint8_t>* out) {
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    out->clear();
    if (s.empty() || s.size() % 2) return false;
    for (std::size_t i = 0; i < s.size(); i += 2) {
        const int a = digit(s[i]), b = digit(s[i + 1]);
        if (a < 0 || b < 0) return false;
        out->push_back(static_cast<std::uint8_t>(a * 16 + b));
    }
    return true;
}

// ---------------------------------------------------------------- the options
struct Options {
    std::string role = "guest", peer = "127.0.0.1", secret, host_ini;
    unsigned local = 0;        // 0: any free port; else fake i uses local + i
    unsigned remote = 27555;
    double seconds = 0;        // 0: until it is ended
    unsigned count = 1, first = 1;  // the numbers of these fakes: first .. first + count - 1
    unsigned of = 0;                // how many there will be in all (the spacing on the ring); 0: count
    std::string name;               // "": Fake 1, Fake 2, ...
    std::vector<std::uint8_t> bodies;  // in turn; empty: kDefaultBodies
    bool joints = true, gear = false, world = true;
    PathOpt path;
    Effort fun = Effort::off;
    double mass = 80;
    std::vector<Action> script;
    std::string control;
    double hz = 30;
    double load_s = 2;       // how long his "load" of the host's save takes
    bool report = false;
    unsigned selftest = 0;   // the fakes of the self-test
};
inline bool ParseOptions(const std::vector<std::string>& a, Options* o, std::string* why) {
    for (std::size_t i = 0; i < a.size(); ++i) {
        const std::string& k = a[i];
        double v = 0;
        const bool more = i + 1 < a.size();
        const auto word = [&]() { return more ? a[++i] : std::string(); };
        const auto number = [&](double lo, double hi) { return more && Number(a[++i], lo, hi, &v); };
        const auto whole = [&](double lo, double hi) { return number(lo, hi) && v == std::floor(v); };
        bool ok = true;
        if (k == "--role") ok = (o->role = word()) == "host" || o->role == "guest";
        else if (k == "--peer") ok = !(o->peer = word()).empty();
        else if (k == "--secret") ok = !(o->secret = word()).empty();
        else if (k == "--host-ini") ok = !(o->host_ini = word()).empty();
        else if (k == "--local") ok = whole(0, 65535 - kMaxFakes), o->local = static_cast<unsigned>(v);
        else if (k == "--remote") ok = whole(1, 65535), o->remote = static_cast<unsigned>(v);
        else if (k == "--seconds") ok = number(0, 1e6), o->seconds = v;
        else if (k == "--count") ok = whole(1, kMaxFakes), o->count = static_cast<unsigned>(v);
        else if (k == "--first") ok = whole(1, kMaxFakes), o->first = static_cast<unsigned>(v);
        else if (k == "--of") ok = whole(1, kMaxFakes), o->of = static_cast<unsigned>(v);
        else if (k == "--name") ok = !(o->name = word()).empty();
        else if (k == "--body") {
            o->bodies.clear();
            for (const std::string& b : Split(word(), ',')) {
                o->bodies.push_back(BodyId(b));
                if (!o->bodies.back()) return *why = "--body: '" + b + "' is not a character the launcher offers", false;
            }
            ok = !o->bodies.empty();
        } else if (k == "--joints") {
            const std::string w = word();
            ok = w == "echo" || w == "off";
            o->joints = w == "echo";
        } else if (k == "--gear") {
            const std::string w = word();
            ok = w == "echo" || w == "off";
            o->gear = w == "echo";
        } else if (k == "--no-world") o->world = false;
        else if (k == "--path") ok = ParsePath(word(), &o->path.path);
        else if (k == "--radius") ok = number(0, 1000), o->path.radius = v;
        else if (k == "--lap") ok = number(0.1, 3600), o->path.lap_s = v;
        else if (k == "--walk") ok = number(0.1, 1000), o->path.walk_m = v;
        else if (k == "--speed") ok = number(0.05, 50), o->path.speed = v;
        else if (k == "--gap") ok = number(0, 100), o->path.gap_m = v;
        else if (k == "--offset") {
            const std::vector<std::string> xy = Split(word(), ',');
            ok = xy.size() == 2 && Number(xy[0], -1000, 1000, &o->path.offset[0]) && Number(xy[1], -1000, 1000, &o->path.offset[1]);
            o->path.have_offset = true;
            if (o->path.path == Path::orbit) o->path.path = Path::stand;
        } else if (k == "--fun") ok = ParseEffort(word(), &o->fun);
        else if (k == "--mass") ok = number(30, 1000), o->mass = v;
        else if (k == "--script") {
            if (!ParseScript(word(), &o->script, why)) return false;
        } else if (k == "--control") ok = !(o->control = word()).empty();
        else if (k == "--hz") ok = number(1, 120), o->hz = v;
        else if (k == "--load") ok = number(0, 600), o->load_s = v;
        else if (k == "--report") o->report = true;
        else if (k == "--selftest") {
            o->selftest = 1;
            if (more && Number(a[i + 1], 1, kMaxFakes, &v)) o->selftest = static_cast<unsigned>(v), ++i;
        } else return *why = "unknown option " + k, false;
        if (!ok) return *why = k + ": a missing or bad value", false;
    }
    if (o->first + o->count - 1 > kMaxFakes) return *why = "--first and --count: a host takes seven guests at most", false;
    if (o->of < o->first + o->count - 1) o->of = o->first + o->count - 1;
    return true;
}
// Fake number `n` (1..): his name and character.
inline std::string NameOf(const Options& o, unsigned n) {
    if (o.name.empty()) return "Fake " + std::to_string(n);
    return o.of > 1 ? o.name + " " + std::to_string(n) : o.name;
}
inline std::uint8_t BodyOf(const Options& o, unsigned n) {
    return o.bodies.empty() ? BodyId(kDefaultBodies[(n - 1) % kMaxFakes]) : o.bodies[(n - 1) % o.bodies.size()];
}
// What a host's session.ini says about the link: his port and the session's secret ("" none, so the lab one).
struct HostIni {
    unsigned port = 27555;
    std::string secret;
};
inline HostIni ReadHostIni(const std::string& text) {
    HostIni h;
    for (const std::string& line : Split(text, '\n')) {
        const std::size_t eq = line.find('=');
        if (line[0] == '#' || line[0] == ';' || eq == std::string::npos) continue;
        const std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        double n = 0;
        if (k == "secret") h.secret = v;
        else if (k == "udp_port_local" && Number(v, 1, 65535, &n)) h.port = static_cast<unsigned>(n);
    }
    return h;
}

// ---------------------------------------------------------------- what he hears
// Per player (0 the host, 1..7 the guests he relays): the presence frames of the last second and the longest wait between two poses.
struct Heard {
    unsigned pose = 0, joints = 0, name = 0, gear = 0, fun = 0, other = 0;
    std::uint64_t last_pose_ms = 0;
    unsigned gap_ms = 0;
    std::uint64_t poses_ever = 0, joints_ever = 0;
    std::string called;  // his newest name
};
class Report {
public:
    static constexpr unsigned kPlayers = kMaxFakes + 1;
    void Frame(unsigned origin, const std::uint8_t* d, std::size_t n, std::uint64_t now) {
        if (origin >= kPlayers || !d || n < 4) return;
        Heard& h = p_[origin];
        const bool st = d[0] == 'S' && d[1] == 'T' && d[3] == '1';
        const char k = st ? static_cast<char>(d[2]) : '?';
        if (k == 'P') {
            if (h.last_pose_ms && now > h.last_pose_ms && now - h.last_pose_ms > h.gap_ms) h.gap_ms = static_cast<unsigned>(now - h.last_pose_ms);
            h.last_pose_ms = now;
            ++h.pose, ++h.poses_ever;
        } else if (k == 'J') ++h.joints, ++h.joints_ever;
        else if (k == 'N') {
            wire::NameFrame f;
            if (wire::DecodeName(d, n, f)) h.called = f.name;
            ++h.name;
        } else if (k == 'C' || k == 'R' || k == 'V' || k == 'K') ++h.gear;
        else if (k == 'F') ++h.fun;
        else ++h.other;
    }
    // Reliable messages: counted by channel, magic and the type byte (SCN1 has it at 5, the others at 4).
    void Message(unsigned ch, const std::uint8_t* d, std::size_t n) {
        std::string key = std::to_string(ch) + ":";
        if (n >= 6 && d[0] == 'S' && d[1] == 'C' && d[2] == 'N') key += "SCN1/" + std::to_string(d[5]);
        else if (n >= 5 && d[0] >= 'A' && d[0] <= 'Z' && d[1] >= 'A' && d[1] <= 'Z') key += std::string(reinterpret_cast<const char*>(d), 4) + "/" + std::to_string(d[4]);
        else if (n >= 3 && d[0] == 0x53) key += "STX1/" + std::to_string(d[2]);
        else key += "?";
        ++messages_[key];
    }
    const Heard& of(unsigned p) const { return p_[p < kPlayers ? p : 0]; }
    unsigned count(const std::string& key) const {
        const auto it = messages_.find(key);
        return it == messages_.end() ? 0 : it->second;
    }
    // "p0 30/30 gap 40 gear 1 | p2 30/15 gap 48" (poses / joint frames in `seconds`, per second); then the second starts over.
    std::string Line(double seconds, std::uint64_t now) {
        std::string s;
        const double k = seconds > 0.01 ? 1.0 / seconds : 1.0;
        for (unsigned i = 0; i < kPlayers; ++i) {
            Heard& h = p_[i];
            if (!h.poses_ever && !h.joints_ever && h.called.empty()) continue;
            const unsigned silent = h.last_pose_ms && now > h.last_pose_ms ? static_cast<unsigned>(now - h.last_pose_ms) : 0;
            char b[160];
            std::snprintf(b, sizeof(b), "%sp%u %.0f/%.0f gap %u gear %.0f", s.empty() ? "" : " | ", i, h.pose * k, h.joints * k, silent > h.gap_ms ? silent : h.gap_ms, h.gear * k);
            s += b;
            if (h.fun) std::snprintf(b, sizeof(b), " fun %.0f", h.fun * k), s += b;
            h.pose = h.joints = h.name = h.gear = h.fun = h.other = h.gap_ms = 0;
        }
        return s.empty() ? "nobody heard" : s;
    }
    std::string Messages() const {
        std::string s;
        for (const auto& [k, n] : messages_) s += (s.empty() ? "" : ", ") + k + " x" + std::to_string(n);
        return s.empty() ? "none" : s;
    }
    void Restart() {
        for (Heard& h : p_) h = Heard{};
    }

private:
    Heard p_[kPlayers];
    std::map<std::string, unsigned> messages_;
};

}  // namespace st::fake
