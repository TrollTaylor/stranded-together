// The mod's own link (native/mod/link.cpp) over loopback UDP, one process per player: this process is the host, a child of it the
// guest. Two players: the Fun modes' state frames (STF1, fun_rules.hpp) arrive both ways as they were sent, from the right player, in
// the link session's generation, and nothing else is taken for one. No game.
#include <windows.h>

#include <cstdio>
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

constexpr std::uint16_t kHostPort = 27621, kGuestPort = 27622;
constexpr std::uint32_t kEpochHost = 0x11111111u, kEpochGuest = 0x22222222u;

// A frame whose every field follows from its seq, so the receiver can check it byte for byte.
fun::StfFrame Made(bool host, std::uint16_t seq) {
    fun::StfFrame f;
    f.seq = seq;
    f.epoch = host ? kEpochHost : kEpochGuest;
    f.state = fun::kStfGrounded;
    f.mass = static_cast<std::uint16_t>(seq * 7);
    f.prev.len_cm = seq;
    f.wrap[1] = static_cast<std::int16_t>(-static_cast<int>(seq));
    f.event_count = static_cast<std::uint8_t>(seq % 5);
    for (unsigned i = 0; i < f.event_count; ++i) f.events[i].id = static_cast<std::uint16_t>(i + 1), f.events[i].kind = fun::EvKind::bonk, f.events[i].target = host ? 1 : 0;
    return f;
}

int Run(bool host) {
    Config c;
    c.present = true;
    c.role = host ? Role::host : Role::guest;
    c.transport = Transport::udp;
    c.udp_port_local = host ? kHostPort : kGuestPort;
    c.udp_port_peer = host ? kGuestPort : kHostPort;
    c.secret = "ABCDEFGHJKMNPQRSTVWX";  // a test session on loopback
    CHECK(link::Start(c));
    std::uint8_t b[fun::kStfMax] = {'S', 'T', 'F', '1', 1};
    CHECK(!link::SendFun(b, 47) && !link::SendFun(b, sizeof(b) + 1) && !link::SendFun(nullptr, 48));
    b[2] = 'X';
    CHECK(!link::SendFun(b, 48));
    const std::uint64_t t0 = link::NowMs();
    std::uint16_t seq = 0, last = 0;
    unsigned got = 0, wrong = 0, sizes = 0;
    std::uint64_t enough = 0;
    // until both have plenty, or 15 s; the first to finish goes on sending a moment for the other
    while (link::NowMs() - t0 < 15000 && !(enough && link::NowMs() - enough > 1500)) {
        const std::size_t n = fun::EncodeStf(Made(host, static_cast<std::uint16_t>(seq + 1)), b, sizeof(b));
        if (link::SendFun(b, n)) ++seq;
        std::size_t size = 0;
        unsigned p = 99;
        std::uint32_t gen = 0;
        while (link::PopFun(b, sizeof(b), &size, &p, &gen)) {
            fun::StfFrame f;
            std::uint8_t want[fun::kStfMax];
            const bool ok = fun::DecodeStf(b, size, f) && fun::EncodeStf(Made(!host, f.seq), want, sizeof(want)) == size && !std::memcmp(b, want, size);
            if (!ok || p != (host ? 1u : 0u) || gen != link::Generation() || gen == 0 || (got && f.seq <= last)) ++wrong;
            else ++got, last = f.seq, sizes |= 1u << f.event_count;
        }
        if (!enough && got >= 60) enough = link::NowMs();
        Sleep(10);
    }
    std::printf("link_star_tests %s: %u frames in, %u wrong, sizes 0x%X, %u out\n", host ? "host" : "guest", got, wrong, sizes, static_cast<unsigned>(seq));
    CHECK(got >= 60);
    CHECK(wrong == 0);
    CHECK(sizes == 0x1F);  // every size of the frame, 48 to 112 bytes
    CHECK(!link::PopFun(b, 48, nullptr, nullptr, nullptr));
    link::Shutdown();
    Sleep(50);
    return g_fail ? 1 : 0;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--guest")) return Run(false);
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string cmd = std::string("\"") + exe + "\" --guest";
    STARTUPINFOA si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        std::printf("FAIL: the guest process did not start\n");
        return 1;
    }
    Run(true);
    CHECK(WaitForSingleObject(pi.hProcess, 20000) == WAIT_OBJECT_0);
    DWORD rc = 1;
    GetExitCodeProcess(pi.hProcess, &rc);
    CHECK(rc == 0);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::printf("link_star_tests: %d checks, %d failed (guest %lu)\n", g_checks, g_fail, rc);
    return g_fail ? 1 : 0;
}
