// Who is in the session, and in which order (docs/coop-session.md "More than two players"): p is 0 for the host and 1..7 for the
// guests' link slots. Pure (no game memory, no Windows): unit-tested in tests/player_roster_tests.cpp. The game side, and the
// host's message to his guests, are player_roster.cpp's.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st::roster {

inline constexpr unsigned kMaxPlayers = 8;
inline constexpr std::uint8_t kNobody = 0xFF;

struct View {
    unsigned me = 0;                    // our own p
    unsigned max = 2;                   // the session's max_players
    std::uint8_t connected = 0;         // bit p; bit 0 always
    std::uint8_t in_world = 0;          // bit p
    std::uint8_t order[kMaxPlayers] = {kNobody, kNobody, kNobody, kNobody, kNobody, kNobody, kNobody, kNobody};  // in line order, 0 first
    std::uint32_t epoch = 0;            // moves with any change
    bool known = false;                 // from the host's message (a two-player session needs none)
};

// A two-player session as each side sees it without any message.
inline View TwoPlayers(bool host) noexcept {
    View v;
    v.me = host ? 0u : 1u;
    v.connected = v.in_world = 3;
    v.order[0] = 0, v.order[1] = 1;
    return v;
}
inline unsigned Count(const View& v) noexcept {
    unsigned n = 0;
    for (unsigned p = 0; p < kMaxPlayers; ++p) n += (v.connected >> p) & 1u;
    return n;
}
// The players beside `p` in the line (-1: none). False: `p` is not in it.
inline bool NeighboursIn(const View& v, unsigned p, int* before, int* after) noexcept {
    if (before) *before = -1;
    if (after) *after = -1;
    for (unsigned i = 0; i < kMaxPlayers; ++i) {
        if (v.order[i] == kNobody) return false;
        if (v.order[i] != p) continue;
        if (before && i > 0) *before = v.order[i - 1];
        if (after && i + 1 < kMaxPlayers && v.order[i + 1] != kNobody) *after = v.order[i + 1];
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- more than two players: the host's view of everybody
// The players connected now, `max` of them at most. The line is the order in which they joined: whoever leaves is taken out and the
// others close up, whoever comes back goes to the end. True when anything changed (the epoch moved). A first call always changes it.
inline bool Update(View& v, unsigned max, std::uint8_t connected, std::uint8_t in_world) noexcept {
    connected = static_cast<std::uint8_t>((connected | 1u) & (max >= kMaxPlayers ? 0xFFu : (1u << max) - 1u));
    in_world = static_cast<std::uint8_t>(in_world & connected);
    if (v.known && v.max == max && v.connected == connected && v.in_world == in_world) return false;
    std::uint8_t order[kMaxPlayers];
    std::memset(order, kNobody, sizeof(order));
    unsigned n = 0;
    std::uint8_t in = 0;
    const auto add = [&](unsigned p) {
        if (p >= kMaxPlayers || !(connected >> p & 1u) || (in >> p & 1u)) return;
        order[n++] = static_cast<std::uint8_t>(p);
        in = static_cast<std::uint8_t>(in | (1u << p));
    };
    add(0);
    if (v.known)
        for (const std::uint8_t p : v.order) add(p);
    for (unsigned p = 1; p < kMaxPlayers; ++p) add(p);  // who joined just now
    std::memcpy(v.order, order, sizeof(order));
    v.me = 0;
    v.max = max;
    v.connected = connected;
    v.in_world = in_world;
    v.known = true;
    ++v.epoch;
    return true;
}

// ROSTER (SCN1 type 24, channel 6): the host to one guest. "SCN1", u8 1, u8 24, u16 seq; at 8 u8 your number (1..7), u8 max_players,
// u8 connected (bit p), u8 in the world (bit p), at 12 u8[8] the line (0 first, 0xFF after the last), at 20 u32 epoch.
inline constexpr std::uint8_t kScnType = 24;  // scene_rules.hpp kScnRoster
inline constexpr std::size_t kWireSize = 24;
// The guest's own checks and the sender's: nothing half right is ever used (the rope ties whoever stands in the line).
inline bool Valid(const View& v) noexcept {
    if (v.max < 3 || v.max > kMaxPlayers || v.me < 1 || v.me >= v.max || !v.epoch) return false;
    if (!(v.connected & 1u) || !(v.connected >> v.me & 1u) || (v.in_world & ~v.connected)) return false;
    if (v.max < kMaxPlayers && (v.connected >> v.max)) return false;
    std::uint8_t in = 0;
    bool end = false;
    for (unsigned i = 0; i < kMaxPlayers; ++i) {
        const std::uint8_t p = v.order[i];
        if (p == kNobody) {
            end = true;
            continue;
        }
        if (end || p >= kMaxPlayers || (i == 0) != (p == 0) || (in >> p & 1u)) return false;
        in = static_cast<std::uint8_t>(in | (1u << p));
    }
    return in == v.connected;
}
inline std::size_t Encode(std::uint16_t seq, const View& v, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || cap < kWireSize || !Valid(v)) return 0;
    std::memcpy(out, "SCN1", 4);
    out[4] = 1;
    out[5] = kScnType;
    out[6] = static_cast<std::uint8_t>(seq);
    out[7] = static_cast<std::uint8_t>(seq >> 8);
    out[8] = static_cast<std::uint8_t>(v.me);
    out[9] = static_cast<std::uint8_t>(v.max);
    out[10] = v.connected;
    out[11] = v.in_world;
    std::memcpy(out + 12, v.order, kMaxPlayers);
    for (int i = 0; i < 4; ++i) out[20 + i] = static_cast<std::uint8_t>(v.epoch >> (8 * i));
    return kWireSize;
}
inline bool Decode(const std::uint8_t* b, std::size_t n, View& out) noexcept {
    if (!b || n != kWireSize || std::memcmp(b, "SCN1", 4) != 0 || b[4] != 1 || b[5] != kScnType) return false;
    View v;
    v.me = b[8];
    v.max = b[9];
    v.connected = b[10];
    v.in_world = b[11];
    std::memcpy(v.order, b + 12, kMaxPlayers);
    for (int i = 0; i < 4; ++i) v.epoch |= static_cast<std::uint32_t>(b[20 + i]) << (8 * i);
    v.known = true;
    if (!Valid(v)) return false;
    out = v;
    return true;
}

// Game thread (player_roster.cpp).
void Install(bool host) noexcept;  // dllmain
View Get() noexcept;
bool Neighbours(unsigned p, int* before, int* after) noexcept;  // NeighboursIn on Get()
// Every tick. A host of more than two players: who is there now, and the ROSTER to every guest on a change, at the start of her link
// session and every 5 s. A guest: a new link session makes it a two-player one until the host's ROSTER says more.
void Tick(double now_ms) noexcept;
// A guest: a ROSTER of link session `generation` (scene_sync.cpp's drain). False: not taken.
bool OnMessage(const std::uint8_t* bytes, std::size_t size, std::uint32_t generation) noexcept;

}  // namespace st::roster
