// st_fakepeer: console stand-ins for the other players, over the real link v2 protocol (UDP). The whole pipeline (handshake, the
// host's save, bodies, names, the relay) can be tested against ONE running copy of Death Stranding:
//
//   game  session.ini:  role=host  transport=udp  udp_port_local=27555
//   here:  st_fakepeer --count 3 --remote 27555
//
// A host with max_players=N takes N - 1 of them. Each is a player in his world (fake_guest.hpp): it takes his save, has its own
// character and name, and moves with his own animation, so his game (and every other real game he has) gives it a body. `--role host`
// is the other way round: one fake host for a real guest's game, without a save. `--selftest [N]` runs the mod's own link as a host
// against N fakes in this process.
#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "config.hpp"
#include "fake_guest.hpp"
#include "fun_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "stcoop/link_crypto.hpp"

namespace lk = stcoop::link;
namespace fake = st::fake;

namespace {

int Usage() {
    std::printf(
        "usage: st_fakepeer [--role guest] [--count 1..7] [--remote PORT] [--peer IPv4] [--secret 20CHARS | --host-ini FILE]\n"
        "  who     --name TEXT  --body A,B,...  --first N --of N (these fakes are number N and up, of so many)\n"
        "  where   --path orbit|stand|walk|follow  --radius M  --lap S  --walk M  --speed M/S  --gap M  --offset X,Y\n"
        "  what    --joints echo|off  --gear echo|off  --no-world (no save handshake)  --load S  --hz N\n"
        "  Fun     --fun off|stand|walk|brace|hang  --mass KG\n"
        "  script  --script \"SECONDS[@N] ACTION; ...\"  --control FILE (a line is an action: [@N] ACTION)\n"
        "  other   --local PORT  --seconds N  --report\n"
        "       st_fakepeer --role host [--local PORT] [--remote PORT] [--radius M] [--seconds N]\n"
        "       st_fakepeer --selftest [1..7]\n"
        "actions:\n");
    for (const fake::VerbRow& r : fake::kVerbs) std::printf("  %s\n", r.usage);
    return 2;
}

bool ReadFile(const std::string& path, std::string* out) {
    const HANDLE f = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    out->clear();
    char b[4096];
    DWORD n = 0;
    while (::ReadFile(f, b, sizeof(b), &n, nullptr) && n && out->size() < (1u << 20)) out->append(b, n);
    CloseHandle(f);
    return true;
}

bool ParseIp(const std::string& s, std::uint32_t* out) {
    const std::vector<std::string> p = fake::Split(s, '.');
    if (p.size() != 4) return false;
    std::uint32_t ip = 0;
    for (const std::string& x : p) {
        double v = 0;
        if (!fake::Number(x, 0, 255, &v)) return false;
        ip = ip << 8 | static_cast<std::uint32_t>(v);
    }
    *out = ip;
    return true;
}

// The loop's clock: a steady rate, not Sleep's.
class Beat {
public:
    explicit Beat(double hz) : step_(1000.0 / hz), next_(st::link::NowMsPrecise()) { timeBeginPeriod(1); }
    ~Beat() { timeEndPeriod(1); }
    Beat(const Beat&) = delete;
    Beat& operator=(const Beat&) = delete;
    void Wait() {
        next_ += step_;
        const double now = st::link::NowMsPrecise();
        if (next_ < now - 5 * step_) next_ = now;
        if (next_ > now) Sleep(static_cast<DWORD>(next_ - now + 0.5));
    }

private:
    double step_, next_;
};

// ---------------------------------------------------------------- the fakes
int RunGuests(const fake::Options& o) {
    unsigned port = o.remote;
    std::string secret_text = o.secret;
    if (!o.host_ini.empty()) {
        std::string text;
        if (!ReadFile(o.host_ini, &text)) {
            std::printf("[fakes] cannot read %s\n", o.host_ini.c_str());
            return 3;
        }
        const fake::HostIni h = fake::ReadHostIni(text);
        port = h.port;
        if (secret_text.empty()) secret_text = h.secret;
    }
    char secret[lk::kSecretChars];
    std::memcpy(secret, lk::kLabSecret, sizeof(secret));
    if (!secret_text.empty() && lk::ParseSecretText(secret_text.data(), secret_text.size(), secret) != lk::SecretStatus::ok) {
        std::printf("[fakes] the secret is not 20 Crockford characters\n");
        return 3;
    }
    std::uint32_t ip = 0;
    if (!ParseIp(o.peer, &ip)) return Usage();

    std::vector<std::unique_ptr<fake::FakeGuest>> g;
    for (unsigned i = 0; i < o.count; ++i)
        g.push_back(std::make_unique<fake::FakeGuest>(o, o.first + i, ip, static_cast<std::uint16_t>(port), static_cast<std::uint16_t>(o.local ? o.local + i : 0), secret));
    std::printf("[fakes] %u fake guest%s (number %u to %u of %u) for the host at %s:%u, path %s, %s\n", o.count, o.count == 1 ? "" : "s", o.first, o.first + o.count - 1, o.of,
                o.peer.c_str(), port, fake::PathName(o.path.path), ST_BUILD_ID);
    std::fflush(stdout);

    const std::uint64_t t0 = GetTickCount64();
    std::uint64_t next_line = t0 + 1000, last_line = t0, next_start = t0, next_messages = t0 + 10000, end = 0;
    unsigned started = 0, up_told = ~0u;
    std::size_t control_at = 0;
    bool ok = true;
    Beat beat(o.hz);
    for (;;) {
        const std::uint64_t now = GetTickCount64();
        // One after the other, so that fake 1 gets the first free place, fake 2 the next, ...
        if (started < g.size() && (started == 0 || g[started - 1]->Connected() || now >= next_start)) {
            if (!g[started]->Start()) {
                std::printf("[fakes] fake %u: no UDP socket (port %u)\n", g[started]->number(), o.local ? o.local + started : 0);
                return 3;
            }
            ++started;
            next_start = now + 5000;
        }
        unsigned playing = 0;
        for (unsigned i = 0; i < started; ++i) {
            g[i]->Tick(now);
            playing += g[i]->Playing() && g[i]->Connected() ? 1u : 0u;
        }
        if (playing != up_told) {
            up_told = playing;
            std::printf("[fakes] %u of %u in the world (%.1f s)\n", playing, o.count, static_cast<double>(now - t0) / 1000.0);
            std::fflush(stdout);
        }
        if (!o.control.empty()) {
            std::string text;
            if (ReadFile(o.control, &text) && text.size() > control_at)
                for (std::size_t nl; (nl = text.find('\n', control_at)) != std::string::npos; control_at = nl + 1) {  // whole lines only
                    const std::string line = fake::Trim(text.substr(control_at, nl - control_at));
                    fake::Action a;
                    std::string why;
                    if (line.empty()) continue;
                    if (!fake::ParseAction(line, false, &a, &why)) std::printf("[fakes] control: %s\n", why.c_str());
                    else if (a.verb == "quit") end = now;
                    else
                        for (unsigned i = 0; i < started; ++i)
                            if (a.who == 0 || a.who == g[i]->number()) g[i]->Do(a, now);
                    std::fflush(stdout);
                }
        }
        if (now >= next_line) {
            const double s = static_cast<double>(now - last_line) / 1000.0;
            const bool all = o.report || o.count == 1;
            for (unsigned i = 0; i < started && (all || now >= next_messages); ++i) std::printf("%s\n", g[i]->StatusLine(all ? s : 10.0, now).c_str());
            if (now >= next_messages) {
                next_messages = now + 10000;
                for (unsigned i = 0; i < started; ++i) std::printf("[fake %u] messages so far: %s\n", g[i]->number(), g[i]->Messages().c_str());
            }
            std::fflush(stdout);
            last_line = now, next_line = now + 1000;
        }
        if (end || (o.seconds > 0 && static_cast<double>(now - t0) / 1000.0 >= o.seconds)) break;
        beat.Wait();
    }
    for (auto& x : g) {
        const bool good = x->poses_sent() >= 10 && x->report().of(0).poses_ever >= 10;
        ok = ok && good;
        std::printf("[fake %u] done: %llu poses and %llu joint frames sent, %llu poses of the host heard, %u save%s loaded -> %s\n", x->number(),
                    static_cast<unsigned long long>(x->poses_sent()), static_cast<unsigned long long>(x->joints_sent()),
                    static_cast<unsigned long long>(x->report().of(0).poses_ever), x->saves_loaded(), x->saves_loaded() == 1 ? "" : "s", good ? "OK" : "FAIL");
        x->Close();
    }
    std::fflush(stdout);
    return ok ? 0 : 1;
}

// ---------------------------------------------------------------- a fake host for a real guest's game: poses only
int RunHost(const fake::Options& o) {
    st::Config c;
    c.present = true;
    c.role = st::Role::host;
    c.transport = st::Transport::udp;
    c.udp_peer = o.peer;
    c.udp_port_local = static_cast<std::uint16_t>(o.local ? o.local : 27555);
    c.udp_port_peer = static_cast<std::uint16_t>(o.remote == 27555 ? 27556 : o.remote);
    c.secret = o.secret;
    if (!st::link::Start(c)) return 3;
    const ULONGLONG t0 = st::link::NowMs();
    ULONGLONG next_print = t0 + 1000;
    std::uint32_t seq = 0;
    unsigned received = 0;
    double cx = 0, cy = 0, cz = 0;
    Beat beat(o.hz);
    for (;;) {
        const ULONGLONG now = st::link::NowMs();
        st::wire::Pose in;
        std::uint64_t recv = 0;
        std::uint32_t gen = 0;
        while (st::link::PopPose(in, recv, gen)) ++received, cx = in.x, cy = in.y, cz = in.z;
        const fake::Place p = fake::PlaceAt(o.path, 0, 1, static_cast<double>(now - t0) / 1000.0, cx, cy, cz);
        st::wire::Pose out;
        out.seq = ++seq;
        out.sender_ms = static_cast<std::uint32_t>(now);
        out.flags = st::wire::kPoseValid;
        out.x = p.x, out.y = p.y, out.z = p.z;
        out.rot = fake::Facing(p.heading);
        out.speed = static_cast<float>(p.speed);
        st::link::SendPose(out);
        if (now >= next_print) {
            next_print = now + 1000;
            const st::link::Info i = st::link::GetInfo();
            std::printf("[fake host] link=%s peer=%s rtt=%ums rx=%llu tx=%llu partner_at=(%.1f, %.1f, %.1f)%s\n", i.state, i.peer, i.rtt_ms,
                        static_cast<unsigned long long>(i.rx_frames), static_cast<unsigned long long>(i.tx_frames), cx, cy, cz, received ? "" : " (no poses yet)");
            std::fflush(stdout);
        }
        if (o.seconds > 0 && static_cast<double>(now - t0) / 1000.0 >= o.seconds) break;
        beat.Wait();
    }
    st::link::Shutdown();
    Sleep(50);
    std::printf("[fake host] done: %u poses received -> %s\n", received, received >= 10 ? "OK" : "FAIL");
    return received >= 10 ? 0 : 1;
}

// ---------------------------------------------------------------- the self-test
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                       \
    do {                                                               \
        ++g_checks;                                                    \
        if (!(c)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);   \
            std::fflush(stdout);                                       \
            ++g_fail;                                                  \
        }                                                              \
    } while (0)

// A save file as the game writes it, small: three sizes, the [Slot] text, a picture, the data (docs/coop-session.md).
std::vector<std::uint8_t> SmallSave() {
    const std::string ini = "[Slot]\r\nTitle                           = Order 79\r\nSubTitle                        = Auto Save\r\n"
                            "ModificationTime                = 63865424165000000\r\n";
    const std::uint8_t png[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 1, 2, 3, 4};
    std::vector<std::uint8_t> data = {0x1D, 0x1E, 0x39, 0xC0};
    for (unsigned i = 0; i < 30000; ++i) data.push_back(static_cast<std::uint8_t>(i * 31));
    std::vector<std::uint8_t> out(24, 0);
    const auto size = [&out](std::size_t at, std::size_t v) {
        const std::string s = std::to_string(v);
        std::memcpy(out.data() + at, s.data(), s.size());
    };
    size(0, ini.size()), size(8, sizeof(png)), size(16, data.size());
    out.insert(out.end(), ini.begin(), ini.end());
    out.insert(out.end(), png, png + sizeof(png));
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

// The host's game as the mod's link sees it: poses, joints, a name, the save for every guest.
class TestHost {
public:
    explicit TestHost(unsigned guests) : guests_(guests), save_(SmallSave()) {
        joints_.joint_count = 77;
        joints_.flags = st::wire::kJointsValid;
        joints_.body_id = 16;
        st::stx::SetBuild(version_, "dsq 179/4027081");
        version_.savegame_version = 67;
    }
    void Tick(std::uint64_t now) {
        namespace L = st::link;
        namespace X = st::stx;
        st::wire::Pose p;
        p.seq = ++seq_;
        p.sender_ms = static_cast<std::uint32_t>(now);
        p.flags = st::wire::kPoseValid;
        p.x = 100, p.y = 200, p.z = 30;
        joints_.seq = p.seq, joints_.sender_ms = p.sender_ms;
        L::SendPoseAndJoints(p, joints_);
        std::uint8_t b[X::kMaxMessage];
        for (unsigned s = 0; s < guests_; ++s) {
            To& t = to_[s];
            std::uint32_t gen = 0;
            const bool up = s ? L::GuestSlotConnected(s, &gen) : L::GetInfo().connected;
            if (!s) gen = L::Generation();
            if (!up) {
                t.offered = false;
                continue;
            }
            if (gen != t.gen) t = To{}, t.gen = gen;
            std::size_t n = 0;
            std::uint32_t g = 0;
            while (s ? L::PopSaveFrom(s, b, sizeof(b), n, g) : L::PopSave(b, sizeof(b), n, g)) {
                X::Message m;
                CHECK(X::Decode(b, n, m));
                t.sender.OnMessage(m);
                if (m.h.kind == X::Kind::gstate) t.phase = m.gstate.phase, t.loaded = m.gstate.loaded_load_counter;
                if (m.h.kind == X::Kind::state) t.same_game = X::SameVersion(m.state.version, version_);
                if (m.h.kind == X::Kind::result) t.result_ok = m.result.ok;
            }
            if (!t.offered) {  // as his game: his STATE, then the newest save
                X::State st;
                st.phase = X::HostPhase::world;
                st.version = version_;
                n = X::EncodeState(st, b, sizeof(b));
                X::Offer o;
                o.load_counter = 7;
                o.slot_type = 4;
                o.version = version_;
                o.reason = X::Reason::late_join;
                X::SetSlotName(o, "autosave3");
                t.offered = (s ? L::SendSaveTo(s, b, n) : L::SendSave(b, n)) && t.sender.Offer(o, save_.data(), save_.size());
            }
            while ((s ? L::SaveQueuedTo(s) : L::SaveQueued()) < lk::kReliableWindow && (n = t.sender.Build(b, sizeof(b))) != 0 && (s ? L::SendSaveTo(s, b, n) : L::SendSave(b, n)))
                t.sender.Advance();
        }
        for (unsigned pl = 1; pl <= guests_; ++pl) {
            st::wire::Pose in;
            st::wire::JointFrame jf;
            std::uint64_t ms = 0;
            std::uint32_t gen = 0;
            while (pl == 1 ? L::PopPose(in, ms, gen) : L::PopExtraPose(pl, in, ms, gen)) {
                if (in.flags & st::wire::kPoseHidden) ++seen_[pl].hidden;
                else ++seen_[pl].poses, seen_[pl].at = in;
            }
            while (pl == 1 ? L::PopJoints(jf, ms, gen) : L::PopExtraJoints(pl, jf, ms, gen)) ++seen_[pl].joints, seen_[pl].body = jf.body_id, seen_[pl].joint_count = jf.joint_count;
        }
        std::uint8_t l[256];
        std::size_t n = 0;
        std::uint32_t g = 0;
        while (st::link::PopLedger(l, sizeof(l), n, g)) ++spends_;
    }
    struct Seen {
        unsigned poses = 0, joints = 0, hidden = 0, joint_count = 0;
        std::uint8_t body = 0;
        st::wire::Pose at;
    };
    struct To {
        st::stx::Sender sender;
        std::uint32_t gen = 0, loaded = 0;
        bool offered = false, same_game = false, result_ok = false;
        st::stx::GuestPhase phase = st::stx::GuestPhase::waiting;
    };
    Seen seen_[fake::kMaxFakes + 1];
    To to_[fake::kMaxFakes];
    unsigned spends_ = 0;

private:
    unsigned guests_;
    std::vector<std::uint8_t> save_;
    st::wire::JointFrame joints_;
    st::stx::GameVersion version_;
    std::uint32_t seq_ = 0;
};

// A port nobody has: several of these tests may run at once.
std::uint16_t FreePort() {
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    int len = sizeof(a);
    std::uint16_t port = 0;
    if (s != INVALID_SOCKET && bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0 && getsockname(s, reinterpret_cast<sockaddr*>(&a), &len) == 0) port = ntohs(a.sin_port);
    if (s != INVALID_SOCKET) closesocket(s);
    return port;
}

int SelfTest(unsigned n) {
    namespace L = st::link;
    const std::uint16_t port = FreePort();
    CHECK(port != 0);
    st::Config c;
    c.present = true;
    c.role = st::Role::host;
    c.transport = st::Transport::udp;
    c.udp_port_local = port;
    c.udp_port_peer = 1;
    c.max_players = static_cast<int>(n) + 1;
    CHECK(L::Start(c));
    L::SetLocalName("The host", true);
    char secret[lk::kSecretChars];
    std::memcpy(secret, lk::kLabSecret, sizeof(secret));

    fake::Options o;
    std::string why;
    CHECK(fake::ParseOptions({"--count", std::to_string(n), "--load", "0.2", "--fun", "walk", "--radius", "5", "--script", "0@1 spend 0 25; 0@1 build 11"}, &o, &why));
    std::vector<std::unique_ptr<fake::FakeGuest>> g;
    TestHost host(n);
    const auto run = [&](unsigned ms, const auto& until) {
        const std::uint64_t end = GetTickCount64() + ms;
        for (;;) {
            const std::uint64_t now = GetTickCount64();
            host.Tick(now);
            for (auto& x : g) x->Tick(now);
            if (until()) return true;
            if (now >= end) return false;
            Sleep(15);
        }
    };
    for (unsigned i = 0; i < n; ++i) {
        g.push_back(std::make_unique<fake::FakeGuest>(o, i + 1, 0x7F000001, port, std::uint16_t{0}, secret));
        CHECK(g.back()->Start());
        CHECK(run(5000, [&] { return g.back()->Connected() && (i ? L::GuestSlotConnected(i) : L::GetInfo().connected); }));
    }
    // Everybody is in the host's world: he knows it from them, sees them, and they see each other.
    CHECK(run(15000, [&] {
        for (unsigned p = 1; p <= n; ++p) {
            if (host.seen_[p].poses < 20 || host.seen_[p].joints < 20 || !g[p - 1]->Playing() || host.to_[p - 1].phase != st::stx::GuestPhase::world) return false;
            if (!g[p - 1]->report().of(0).poses_ever) return false;
            for (unsigned q = 1; q <= n; ++q)
                if (q != p && (g[p - 1]->report().of(q).poses_ever < 20 || g[p - 1]->report().of(q).called != fake::NameOf(o, q))) return false;
        }
        return true;
    }));
    for (unsigned p = 1; p <= n; ++p) {
        const TestHost::Seen& s = host.seen_[p];
        const TestHost::To& t = host.to_[p - 1];
        CHECK(t.result_ok && t.loaded == 7 && t.same_game && t.sender.phase() == st::stx::Sender::Phase::done && g[p - 1]->saves_loaded() == 1);
        CHECK(s.joint_count == 77 && s.body == fake::BodyOf(o, p));
        for (unsigned q = 1; q < p; ++q) CHECK(host.seen_[q].body != s.body);
        const double dx = s.at.x - 100, dy = s.at.y - 200;
        CHECK(std::fabs(std::sqrt(dx * dx + dy * dy) - 5.0) < 0.05 && std::fabs(s.at.z - 30) < 0.01);
        char name[80] = {};
        CHECK(L::PeerName(p - 1, name, sizeof(name)) && fake::NameOf(o, p) == name);
        CHECK(g[p - 1]->report().of(0).called == "The host" && g[p - 1]->dropped() == 0);
    }
    // The first guest's script reached the host's game; his Fun rule makes them all pull on the rope.
    CHECK(run(3000, [&] { return host.spends_ == 1; }));
    std::uint8_t w[1200];
    std::size_t size = 0;
    std::uint32_t gen = 0;
    unsigned builds = 0;
    CHECK(run(3000, [&] {
        while (L::PopWorldEvent(w, sizeof(w), size, gen)) builds += size > 4 && w[4] == 8 ? 1u : 0u;
        return builds == 1;
    }));
    std::uint8_t rule[32] = {'S', 'C', 'N', '1', 1, 23, 1, 0, 1, 0, 0, 0, 9, 0, 0, 0, 0, 0, 0, 0, 6, 1};
    CHECK(L::SendCombat(rule, sizeof(rule)));
    unsigned pulls[fake::kMaxFakes + 1] = {}, bad_fun = 0;
    CHECK(run(5000, [&] {
        std::uint8_t f[st::fun::kStfMax];
        std::size_t fn = 0;
        unsigned p = 0;
        std::uint32_t fgen = 0;
        while (L::PopFun(f, sizeof(f), &fn, &p, &fgen)) {
            st::fun::StfFrame x;
            if (st::fun::DecodeStf(f, fn, x) && x.epoch == 9 && x.prev.exert == 1280 && p <= n) ++pulls[p];
            else ++bad_fun;
        }
        for (unsigned q = 1; q <= n; ++q)
            if (pulls[q] < 20) return false;
        return true;
    }));
    CHECK(bad_fun == 0 && pulls[0] == 0);
    // The last one hides, then goes and comes back: a new link session, and the save again.
    fake::FakeGuest& last = *g.back();
    fake::Action a;
    CHECK(fake::ParseAction("hide 0.5", false, &a, &why));
    const unsigned hidden = host.seen_[n].hidden;
    last.Do(a, GetTickCount64());
    CHECK(run(3000, [&] { return host.seen_[n].hidden > hidden; }));
    CHECK(fake::ParseAction("leave", false, &a, &why));
    last.Do(a, GetTickCount64());
    CHECK(run(5000, [&] { return n > 1 ? !L::GuestSlotConnected(n - 1) : !L::GetInfo().connected; }));
    CHECK(fake::ParseAction("join", false, &a, &why));
    last.Do(a, GetTickCount64());
    const unsigned poses = host.seen_[n].poses;
    CHECK(run(10000, [&] { return host.seen_[n].poses > poses + 10 && host.to_[n - 1].phase == st::stx::GuestPhase::world; }));
    for (auto& x : g) std::printf("%s\n", x->StatusLine(1.0, GetTickCount64()).c_str()), x->Close();
    L::Shutdown();
    Sleep(50);
    std::printf("fakepeer self-test, %u fake guest%s: %d checks, %d failures\n", n, n == 1 ? "" : "s", g_checks, g_fail);
    return g_fail ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    fake::Options o;
    std::string why;
    if (!fake::ParseOptions(std::vector<std::string>(argv + 1, argv + argc), &o, &why)) {
        std::printf("%s\n", why.c_str());
        return Usage();
    }
    st::LogToStdout(true);
    if (o.selftest) return SelfTest(o.selftest);
    return o.role == "host" ? RunHost(o) : RunGuests(o);
}

// Round 49 (M15 G131): link.cpp tells a rejection in the game's own info log; the fake peer has no game UI.
namespace st::nativeui {
bool Post(const char*) noexcept { return false; }
}  // namespace st::nativeui
