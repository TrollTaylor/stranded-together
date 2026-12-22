// The session's players (player_roster.hpp): two of them are known without a message; a host of more tells every guest.
#include "player_roster.hpp"

#include <cstdio>

#include "coop_session.hpp"
#include "link.hpp"
#include "log.hpp"
#include "scene_rules.hpp"

namespace st::roster {
namespace {

static_assert(kMaxPlayers == link::kMaxPlayers && kScnType == scenerules::kScnRoster && kWireSize == scenerules::kScnRosterSize);
constexpr double kRepeatMs = 5000, kRetryMs = 200;

View g_view = TwoPlayers(true);
bool g_host = true;
std::uint32_t g_gen = 0;    // a guest: the link session the view belongs to
std::uint16_t g_seq = 0;
struct Sent {
    std::uint32_t gen = 0, epoch = 0;  // epoch 0: her last one was refused
    double next_ms = 0;
};
Sent g_sent[link::kMaxGuests];
unsigned g_bad = 0;

void LogView(const char* what) noexcept {
    char line[64] = {};
    std::size_t at = 0;
    for (const std::uint8_t p : g_view.order)
        if (p != kNobody && at + 4 < sizeof(line)) at += static_cast<std::size_t>(std::snprintf(line + at, sizeof(line) - at, at ? " %u" : "%u", p));
    Log("[roster] %s: %u of %u players, this game is p%u, line %s, in the world 0x%02X (epoch %u)", what, Count(g_view), g_view.max, g_view.me, line,
        g_view.in_world, g_view.epoch);
}

void HostTick(double now) noexcept {
    std::uint8_t up = 1, world = 0;
    const bool session = coop::Active();
    if (coop::WorldReady(nullptr) || !session) world = 1;
    for (unsigned k = 0; k < link::Slots(); ++k) {
        if (!link::SlotUp(k)) continue;
        up = static_cast<std::uint8_t>(up | (2u << k));
        // without the host-held save nobody says when she is in a world
        if (!session || coop::GuestInWorld(k)) world = static_cast<std::uint8_t>(world | (2u << k));
    }
    if (Update(g_view, link::Players(), up, world)) LogView("the session");
    for (unsigned k = 0; k < link::Slots(); ++k) {
        if (!(up >> (k + 1) & 1u)) continue;
        Sent& s = g_sent[k];
        const std::uint32_t gen = link::SlotGeneration(k);
        // now: her new link session, a change, or the 5 s are over; a refused one again after kRetryMs, not every frame
        if (gen == s.gen && now < s.next_ms && (!s.epoch || s.epoch == g_view.epoch)) continue;
        View v = g_view;
        v.me = k + 1;
        std::uint8_t b[kWireSize];
        const std::size_t n = Encode(++g_seq, v, b, sizeof(b));
        const bool ok = n && link::SendCombatTo(k, b, n);
        s.next_ms = now + (ok ? kRepeatMs : kRetryMs);
        s.gen = gen;
        s.epoch = ok ? g_view.epoch : 0;
    }
}

}  // namespace

void Install(bool host) noexcept {
    g_host = host;
    g_view = TwoPlayers(host);
}
View Get() noexcept { return g_view; }
bool Neighbours(unsigned p, int* before, int* after) noexcept { return NeighboursIn(g_view, p, before, after); }

void Tick(double now_ms) noexcept {
    if (g_host) {
        if (link::Players() > 2) HostTick(now_ms);
        return;
    }
    if (g_view.known && link::Generation() != g_gen) {
        g_view = TwoPlayers(false);
        Log("[roster] a new link session: two players until the host says more");
    }
}

bool OnMessage(const std::uint8_t* bytes, std::size_t size, std::uint32_t generation) noexcept {
    if (g_host) return false;
    View v;
    if (!Decode(bytes, size, v)) {
        if (++g_bad <= 4) Log("[roster] the host's list of players does not decode (%zu bytes): not taken", size);
        return false;
    }
    const bool same = g_view.known && g_gen == generation && g_view.epoch == v.epoch && g_view.me == v.me;
    g_view = v;
    g_gen = generation;
    if (!same) LogView("from the host");
    return true;
}

}  // namespace st::roster
