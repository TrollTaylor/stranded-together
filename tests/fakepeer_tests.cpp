// The pure part of the fake guests (tools/fakepeer/fake_rules.hpp): options, characters, ways, actions, the Fun state frame, counts.
// The guest itself against the mod's own link: st_fakepeer --selftest.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "fake_rules.hpp"
// The Fun modes' own codec, once it is in this tree: the tool's frame must be the one the game reads.
#if __has_include("fun_rules.hpp")
#include "fun_rules.hpp"
#define ST_HAVE_FUN 1
#endif

using namespace st::fake;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        ++g_checks;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

bool Near(double a, double b, double eps = 1e-4) { return std::fabs(a - b) < eps; }
bool Parse(const std::vector<std::string>& a, Options* o) {
    *o = Options{};
    std::string why;
    const bool ok = ParseOptions(a, o, &why);
    CHECK(ok == why.empty());
    return ok;
}

void TestOptions() {
    Options o;
    // The old command line (docs/testing.md, tools/deploy.ps1).
    CHECK(Parse({"--role", "guest", "--local", "27556", "--remote", "27555", "--seconds", "20", "--radius", "3"}, &o));
    CHECK(o.role == "guest" && o.local == 27556 && o.remote == 27555 && o.seconds == 20 && o.path.radius == 3 && o.count == 1 && o.of == 1);
    CHECK(Parse({}, &o) && o.remote == 27555 && o.local == 0 && o.joints && o.world && !o.gear && o.fun == Effort::off && o.path.path == Path::orbit);
    CHECK(Parse({"--count", "6", "--first", "2", "--name", "Porter", "--body", "sam,12"}, &o));
    CHECK(o.of == 7 && NameOf(o, 2) == "Porter 2" && BodyOf(o, 1) == 1 && BodyOf(o, 2) == 12 && BodyOf(o, 3) == 1);
    CHECK(Parse({"--count", "2", "--of", "6"}, &o) && o.of == 6 && NameOf(o, 3) == "Fake 3");
    CHECK(Parse({"--name", "Sam"}, &o) && NameOf(o, 1) == "Sam");
    CHECK(Parse({"--offset", "4,-2", "--gap", "1.5"}, &o) && o.path.path == Path::stand && o.path.have_offset && o.path.offset[1] == -2);
    CHECK(Parse({"--path", "walk", "--offset", "4,-2"}, &o) && o.path.path == Path::walk);
    CHECK(Parse({"--fun", "brace", "--mass", "120", "--joints", "off", "--gear", "echo", "--no-world", "--report", "--hz", "10"}, &o));
    CHECK(o.fun == Effort::brace && o.mass == 120 && !o.joints && o.gear && !o.world && o.report && o.hz == 10);
    CHECK(Parse({"--selftest"}, &o) && o.selftest == 1);
    CHECK(Parse({"--selftest", "7"}, &o) && o.selftest == 7);
    CHECK(Parse({"--script", "0 hello; 2.5@3 build 11 1 2; 4 pain 20"}, &o) && o.script.size() == 3);
    CHECK(o.script[1].at_s == 2.5 && o.script[1].who == 3 && o.script[1].verb == "build" && o.script[1].args.size() == 3 && o.script[0].who == 0);
    for (const std::vector<std::string>& bad : std::vector<std::vector<std::string>>{
             {"--count", "8"}, {"--count", "0"}, {"--count", "4", "--first", "5"}, {"--count", "1.5"}, {"--count"}, {"--body", "nobody"}, {"--body", "20"}, {"--body"},
             {"--path", "fly"}, {"--fun", "run"}, {"--role", "both"}, {"--offset", "3"}, {"--joints", "on"}, {"--what"}, {"--remote", "70000"}, {"--script", "hello"},
             {"--script", "1 dance"}, {"--script", "1 build"}, {"--script", "1@9 hello"}, {"--hz", "nan"}})
        CHECK(!Parse(bad, &o));
    // The secret and the port of the host's own session.ini; a later line wins, a remark is none.
    const HostIni h = ReadHostIni("role=host\r\n# secret=NO\r\nudp_port_local = 27555\r\nsecret=AAAA\r\nsecret = ABCDEFGHJKMNPQRSTVWX\r\nudp_port_local=27600\r\n");
    CHECK(h.port == 27600 && h.secret == "ABCDEFGHJKMNPQRSTVWX");
    CHECK(ReadHostIni("").port == 27555 && ReadHostIni("").secret.empty());
}

void TestBodies() {
    const Options o;
    const std::uint8_t host = BodyId("fragile_suit"), guest = BodyId("porter");
    CHECK(host && guest && host != guest);
    for (unsigned a = 1; a <= kMaxFakes; ++a) {
        CHECK(BodyOf(o, a) && BodyOf(o, a) != host && BodyOf(o, a) != guest);
        for (unsigned b = 1; b < a; ++b) CHECK(BodyOf(o, a) != BodyOf(o, b));
    }
    CHECK(BodyId("higgs") == 12 && BodyId("12") == 12 && !BodyId("20") && !BodyId("") && !BodyId("x"));
}

// Which way a character with this turn faces: his own y axis (row 1), as the game's matrices have it.
void Faces(const Place& p, double* x, double* y) {
    float m[3][3];
    st::wire::MatrixFromQuat(Facing(p.heading), m);
    *x = m[1][0], *y = m[1][1];
}

void TestPaths() {
    double fx = 0, fy = 0;
    for (double h : {0.0, 1.0, 3.0, -2.0}) {
        Place p;
        p.heading = h;
        Faces(p, &fx, &fy);
        CHECK(Near(fx, std::cos(h)) && Near(fy, std::sin(h)));
    }
    PathOpt o;
    o.radius = 5;
    // Orbit: on the circle, evenly spread, facing the way he moves.
    const Place a = PlaceAt(o, 0, 4, 1.0, 10, 20, 3), b = PlaceAt(o, 1, 4, 1.0, 10, 20, 3), a2 = PlaceAt(o, 0, 4, 1.01, 10, 20, 3);
    CHECK(Near(std::hypot(a.x - 10, a.y - 20), 5) && a.z == 3 && Near(std::hypot(a.x - b.x, a.y - b.y), 5 * std::sqrt(2.0)));
    Faces(a, &fx, &fy);
    const double step = std::hypot(a2.x - a.x, a2.y - a.y);
    CHECK((a2.x - a.x) / step * fx + (a2.y - a.y) / step * fy > 0.999 && Near(step / 0.01, a.speed, 0.01));
    // Standing: still, facing the host.
    o.path = Path::stand;
    const Place s = PlaceAt(o, 2, 6, 5.0, 10, 20, 3), s2 = PlaceAt(o, 2, 6, 9.0, 10, 20, 3);
    CHECK(s.x == s2.x && s.y == s2.y && s.speed == 0);
    Faces(s, &fx, &fy);
    CHECK(Near(s.x + 5 * fx, 10, 1e-3) && Near(s.y + 5 * fy, 20, 1e-3));
    // Walking: out and back, no jumps, facing the way he moves.
    o.path = Path::walk, o.walk_m = 6, o.speed = 2;
    double far_m = 0;
    for (double t = 0; t < 12; t += 0.1) {
        const Place p = PlaceAt(o, 1, 6, t, 0, 0, 0), q = PlaceAt(o, 1, 6, t + 0.001, 0, 0, 0);
        CHECK(std::hypot(q.x - p.x, q.y - p.y) < 0.0021);
        Faces(p, &fx, &fy);
        const double turn = std::fmod(t, 3.0);
        if (turn > 0.01 && turn < 2.98) CHECK((q.x - p.x) * fx + (q.y - p.y) * fy > 0.0019);
        far_m = std::fmax(far_m, std::hypot(p.x, p.y));
    }
    CHECK(Near(far_m, 11, 0.01));
    // An offset puts them side by side.
    o.path = Path::stand, o.have_offset = true, o.offset[0] = 2, o.offset[1] = -3, o.gap_m = 1.5;
    CHECK(Near(PlaceAt(o, 0, 3, 0, 0, 0, 0).x, 2) && Near(PlaceAt(o, 2, 3, 0, 0, 0, 0).x, 5) && Near(PlaceAt(o, 2, 3, 0, 0, 0, 0).y, -3));

    // Following: on the host's own way, corner and height included.
    Trail t;
    Place p;
    CHECK(!t.At(1, &p));
    for (double x = 0; x <= 10.001; x += 0.05) t.Add(x, 0, x * 0.1);
    for (double y = 0.05; y <= 5.001; y += 0.05) t.Add(10, y, 1.0);
    CHECK(t.At(2, &p) && Near(p.x, 10, 0.01) && Near(p.y, 3, 0.02) && Near(p.heading, kPi / 2, 0.01));
    CHECK(t.At(8, &p) && Near(p.y, 0, 0.01) && Near(p.x, 7, 0.3) && Near(p.z, 0.7, 0.05) && Near(p.heading, 0, 0.02));
    CHECK(t.At(20, &p) && p.x < 0);  // before he set out: straight on back
    t.Add(500, 500, 0);              // a load
    CHECK(t.size() == 1 && t.At(2, &p) && Near(p.x, 500) && Near(p.y, 498));
}

void TestActions() {
    Action a;
    std::string why;
    CHECK(ParseAction("@2 hide 5", false, &a, &why) && a.who == 2 && a.verb == "hide" && a.args[0] == "5" && a.text == "@2 hide 5");
    CHECK(ParseAction("leave", false, &a, &why) && a.who == 0 && a.args.empty());
    CHECK(ParseAction("name Two Words", false, &a, &why) && a.args.size() == 2);
    CHECK(!ParseAction("@0 leave", false, &a, &why) && !ParseAction("leave now", false, &a, &why) && !ParseAction("", false, &a, &why));
    std::vector<std::uint8_t> b;
    CHECK(ParseHex("00fFa1", &b) && b.size() == 3 && b[1] == 0xFF && b[2] == 0xA1 && !ParseHex("0", &b) && !ParseHex("zz", &b) && !ParseHex("", &b));
}

void TestFun() {
    std::uint8_t rule[32] = {'S', 'C', 'N', '1', 1, 23};
    FunRule r;
    CHECK(!ReadFunRule(rule, sizeof(rule), &r));  // no epoch
    rule[8] = 0x05, rule[12] = 0x78, rule[13] = 0x56, rule[14] = 0x34, rule[15] = 0x12, rule[20] = 6;
    CHECK(ReadFunRule(rule, sizeof(rule), &r) && r.modes == 5 && r.epoch == 0x12345678 && r.rope_m == 6);
    CHECK(!ReadFunRule(rule, 31, &r));
    FunState s;
    s.seq = 7;
    s.effort = Effort::walk;
    s.pull = PullOf(Effort::walk, 80);
    s.gap_m = 6.75;  // half of the band past the rope's length
    std::uint8_t f[kStfHeader + kStfEvent];
    CHECK(EncodeStf(s, r, nullptr, f) == 48);
    CHECK(std::memcmp(f, "STF1", 4) == 0 && f[4] == 1 && f[5] == 0 && f[6] == 7 && f[8] == 0x78 && f[12] == 1 && f[14] == 800 % 256 && f[15] == 800 / 256);
    for (std::size_t at : {std::size_t{16}, std::size_t{24}}) {
        const auto u16 = [&](std::size_t i) { return f[i] | f[i + 1] << 8; };
        CHECK(u16(at) == 1280 && u16(at + 2) == 1280 && u16(at + 4) == 600 && f[at + 6] == 3 && f[at + 7] == 128);
    }
    for (std::size_t i = 32; i < 48; ++i) CHECK(f[i] == 0);
    FunEvent e;
    e.id = 3, e.kind = 2, e.arg = 2000;
    CHECK(EncodeStf(s, r, &e, f) == 64 && f[5] == 1 && f[48] == 3 && f[50] == 2 && f[51] == 0xFF && f[60] == (2000 & 0xFF) && f[61] == 2000 / 256);
    s.effort = Effort::off;
    CHECK(EncodeStf(s, r, nullptr, f) == 0);
    s.effort = Effort::stand;
    CHECK(EncodeStf(s, FunRule{}, nullptr, f) == 0);
    CHECK(Near(PullOf(Effort::stand, 80).resist, 56) && PullOf(Effort::stand, 80).exert == 0 && Near(PullOf(Effort::brace, 100).resist, 200) && PullOf(Effort::hang, 80).exert == 80);
    CHECK(FunPeriodMs(FunRule{1, 1, 6}) < 34 && FunPeriodMs(FunRule{4, 1, 0}) == 500);
#ifdef ST_HAVE_FUN
    // What the game's own reader makes of it, for every effort and both events.
    for (unsigned k = 1; k < 5; ++k)
        for (unsigned ev = 0; ev < 3; ++ev) {
            s.effort = static_cast<Effort>(k), s.pull = PullOf(s.effort, 80);
            e.id = 9, e.kind = static_cast<std::uint8_t>(ev), e.target = ev == 1 ? 0 : 0xFF, e.a[0] = 100, e.arg = ev == 2 ? 2000 : 0;
            const std::size_t n = EncodeStf(s, r, ev ? &e : nullptr, f);
            st::fun::StfFrame g;
            CHECK(n && st::fun::DecodeStf(f, n, g) && g.prev.exert == s.pull.exert * 10 && g.next.len_cm == 600 && g.event_count == (ev ? 1 : 0));
        }
#endif
}

void TestReport() {
    Report r;
    const std::uint8_t pose[] = "STP1", joints[] = "STJ1", gear[] = "STC1", fun[] = "STF1";
    CHECK(r.Line(1, 0) == "nobody heard" && r.Messages() == "none");
    r.Frame(0, pose, 4, 1000), r.Frame(0, pose, 4, 1040), r.Frame(0, joints, 4, 1040), r.Frame(0, gear, 4, 1041);
    r.Frame(3, pose, 4, 1050), r.Frame(3, fun, 4, 1050), r.Frame(8, pose, 4, 1050), r.Frame(0, pose, 3, 1050);
    CHECK(r.Line(1, 1060) == "p0 2/1 gap 40 gear 1 | p3 1/0 gap 10 gear 0 fun 1");
    CHECK(r.Line(1, 2060) == "p0 0/0 gap 1020 gear 0 | p3 0/0 gap 1010 gear 0");  // silence shows
    CHECK(r.of(0).poses_ever == 2 && r.of(0).joints_ever == 1);
    const std::uint8_t scn[] = {'S', 'C', 'N', '1', 1, 23}, sws[] = {'S', 'W', 'S', '1', 3};
    r.Message(6, scn, 6), r.Message(6, scn, 6), r.Message(1, sws, 5), r.Message(4, sws, 2);
    CHECK(r.count("6:SCN1/23") == 2 && r.Messages() == "1:SWS1/3 x1, 4:? x1, 6:SCN1/23 x2");
}
}  // namespace

int main() {
    TestOptions();
    TestBodies();
    TestPaths();
    TestActions();
    TestFun();
    TestReport();
    std::printf("fakepeer_tests: %d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
