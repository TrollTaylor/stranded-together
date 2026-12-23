// The mod's own link (native/mod/link.cpp) over loopback UDP, one process per player: this process is the host, its children the
// guests. The Fun modes' state frames (STF1, fun_rules.hpp) arrive as they were sent, from the right player, in a generation that is
// that player's, and nothing else is taken for one: with two players both ways, with three also from guest to guest (the host relays
// them). No game.
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "config.hpp"
#include "fun_rules.hpp"
#include "link.hpp"

// link.cpp posts one notice (another build's partner) in the game's info log; there is no game here.
namespace st::nativeui {
bool Post(const char*) noexcept { return false; }
}  // namespace st::nativeui

using namespace st;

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

constexpr std::uint16_t kPort = 27621;  // player p's own port: kPort + p
constexpr unsigned kMost = 3;
constexpr unsigned kEnough = 60;

// A frame whose every field follows from the player and the seq, so the receiver can check it byte for byte.
fun::StfFrame Made(unsigned p, std::uint16_t seq) {
    fun::StfFrame f;
    f.seq = seq;
    f.epoch = 0x11111111u * (p + 1);
    f.state = fun::kStfGrounded;
    f.mass = static_cast<std::uint16_t>(seq * 7);
    f.prev.len_cm = seq;
    f.wrap[1] = static_cast<std::int16_t>(-static_cast<int>(seq));
    f.event_count = static_cast<std::uint8_t>(seq % 5);
    for (unsigned i = 0; i < f.event_count; ++i) f.events[i].id = static_cast<std::uint16_t>(i + 1), f.events[i].kind = fun::EvKind::bonk, f.events[i].target = static_cast<std::uint8_t>(p ? 0 : 1);
    return f;
}

struct Child {
    PROCESS_INFORMATION pi{};
    bool started = false;
    void Start(unsigned me, unsigned players) {
        char exe[MAX_PATH] = {};
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        std::string cmd = std::string("\"") + exe + "\" --guest " + std::to_string(me) + " " + std::to_string(players);
        STARTUPINFOA si{sizeof(si)};
        started = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi) != 0;
        CHECK(started);
    }
    void End() {
        if (!started) return;
        CHECK(WaitForSingleObject(pi.hProcess, 25000) == WAIT_OBJECT_0);
        DWORD rc = 1;
        GetExitCodeProcess(pi.hProcess, &rc);
        CHECK(rc == 0);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
};

// The generation player `p`'s frames must carry at player `me`.
std::uint32_t GenOf(unsigned me, unsigned p) {
    if (me == 0) return link::SlotGeneration(p - 1);
    return p == 0 ? link::Generation() : link::GetExtraInfo(p).epoch;
}

int Run(unsigned me, unsigned players) {
    Config c;
    c.present = true;
    c.role = me == 0 ? Role::host : Role::guest;
    c.transport = Transport::udp;
    c.udp_port_local = static_cast<std::uint16_t>(kPort + me);
    c.udp_port_peer = me == 0 ? kPort + 1 : kPort;
    c.max_players = static_cast<int>(players);
    c.secret = "ABCDEFGHJKMNPQRSTVWX";  // a test session on loopback
    CHECK(link::Start(c));
    Child child[kMost];
    if (me == 0) child[1].Start(1, players);
    std::uint8_t b[fun::kStfMax] = {'S', 'T', 'F', '1', 1};
    CHECK(!link::SendFun(b, 47) && !link::SendFun(b, sizeof(b) + 1) && !link::SendFun(nullptr, 48));
    b[2] = 'X';
    CHECK(!link::SendFun(b, 48));
    const std::uint64_t t0 = link::NowMs();
    std::uint16_t seq = 0, last[kMost] = {};
    unsigned got[kMost] = {}, wrong = 0, sizes = 0;
    std::uint64_t enough = 0;
    // until everybody has plenty of everybody's, or 20 s; the first to finish goes on sending a moment for the others
    while (link::NowMs() - t0 < 20000 && !(enough && link::NowMs() - enough > 2500)) {
        if (me == 0 && players > 2 && !child[2].started && link::SlotUp(0)) child[2].Start(2, players);  // so she is player 2
        const std::size_t n = fun::EncodeStf(Made(me, static_cast<std::uint16_t>(seq + 1)), b, sizeof(b));
        if (link::SendFun(b, n)) ++seq;
        std::size_t size = 0;
        unsigned p = 99;
        std::uint32_t gen = 0;
        while (link::PopFun(b, sizeof(b), &size, &p, &gen)) {
            fun::StfFrame f;
            std::uint8_t want[fun::kStfMax];
            const bool ok = p < players && p != me && fun::DecodeStf(b, size, f) && fun::EncodeStf(Made(p, f.seq), want, sizeof(want)) == size && !std::memcmp(b, want, size);
            if (!ok || gen != GenOf(me, p) || gen == 0 || (got[p] && f.seq <= last[p])) ++wrong;
            else ++got[p], last[p] = f.seq, sizes |= 1u << f.event_count;
        }
        bool all = true;
        for (unsigned q = 0; q < players; ++q) all = all && (q == me || got[q] >= kEnough);
        if (!enough && all) enough = link::NowMs();
        Sleep(10);
    }
    std::printf("fun_link_tests player %u of %u: %u / %u / %u frames in, %u wrong, sizes 0x%X, %u out\n", me, players, got[0], got[1], got[2], wrong, sizes,
                static_cast<unsigned>(seq));
    for (unsigned q = 0; q < players; ++q) CHECK(q == me || got[q] >= kEnough);
    CHECK(wrong == 0);
    CHECK(sizes == 0x1F);  // every size of the frame, 48 to 112 bytes
    CHECK(!link::PopFun(b, 48, nullptr, nullptr, nullptr));
    link::Shutdown();
    Sleep(50);
    for (Child& k : child) k.End();
    return g_fail ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) {
    const auto num = [&](int i, unsigned most) { const int v = argc > i ? std::atoi(argv[i]) : 0; return v > 0 && static_cast<unsigned>(v) <= most ? static_cast<unsigned>(v) : 0u; };
    if (argc > 1 && !std::strcmp(argv[1], "--guest")) return num(2, kMost - 1) && num(3, kMost) ? Run(num(2, kMost - 1), num(3, kMost)) : 2;
    const unsigned players = num(1, kMost) >= 2 ? num(1, kMost) : 2;
    Run(0, players);
    std::printf("fun_link_tests (%u players): %d checks, %d failed\n", players, g_checks, g_fail);
    return g_fail ? 1 : 0;
}
