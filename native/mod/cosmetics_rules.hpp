// GitHub issue #29 (docs/coop-session.md "Her own cosmetics across loads"): the pure part of guest_cosmetics.cpp, unit-tested in
// tests/cosmetics_rules_tests.cpp.
//
// What a "look" is: the player inventory's outfit bytes (+0x4BDC glasses A lens, +0x4BDD B lens, +0x4BDE A frame, +0x4BDF B
// frame, +0x4BE0 cap colour, +0x4BE1 suit colour; the inventory restore 0x1427E70C0 copies them from the game state +0x5608 at
// every load) and the worn flag of each cosmetic accessory in the inventory's accessory list (64 entries of 0x40 bytes at
// +0x37F9: the EDSSuitPartsId type at +0, the worn flag at +0x1D). Only head cosmetics: GlassesA 0x0D, GlassesB 0x0E, Cap 0x0F,
// SantaCap 0x24, the headcrab 0x31, the hair ornament 0x32, the cyphead 0x35. Never equipment (skeletons, shields, the
// Odradek, the otter hood, the harmonica, the power glove: they change play) and never the unnamed 0x33 / 0x34.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace st::cosmetics {

inline constexpr int kBytes = 6;  // inventory +0x4BDC..+0x4BE1
inline constexpr int kSuitByte = 5;
inline constexpr std::uint8_t kTypes[] = {0x0D, 0x0E, 0x0F, 0x24, 0x31, 0x32, 0x35};
inline constexpr int kTypeCount = static_cast<int>(sizeof(kTypes));
inline constexpr int kFields = kBytes + kTypeCount;
// The largest value the game gives each byte (glasses colours 0..63, cap colour 0..24, suit colour 0..16 with 15 / 16 silver
// and gold). A byte outside is never written (nor taken into a snapshot).
inline constexpr std::uint8_t kByteMax[kBytes] = {63, 63, 63, 63, 24, 16};
inline constexpr std::uint32_t kSuitMask = 1u << kSuitByte;

inline const char* FieldName(int f) noexcept {
    static const char* const k[kFields] = {"glasses A lens", "glasses B lens", "glasses A frame", "glasses B frame", "cap colour", "suit colour",
                                           "glasses A",      "glasses B",      "Bridges cap",     "Santa hat",       "headcrab",   "hair ornament",
                                           "cyphead"};
    return f >= 0 && f < kFields ? k[f] : "?";
}

// The kTypes index of an accessory type, -1 when it is not a cosmetic.
inline int TypeIndex(std::uint8_t type) noexcept {
    for (int i = 0; i < kTypeCount; ++i)
        if (kTypes[i] == type) return i;
    return -1;
}

inline bool ByteOk(int i, std::uint8_t v) noexcept { return i >= 0 && i < kBytes && v <= kByteMax[i]; }

struct Look {
    std::uint8_t b[kBytes] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};  // 0xFF unknown
    std::uint16_t have = 0;  // bit i: the accessory list has an entry of kTypes[i]
    std::uint16_t worn = 0;  // bit i: that entry is worn
    bool valid = false;
};

// A field's value: a byte (0xFF unknown), or an accessory: 1 worn, 0 not, 0xFF no entry of that type here.
inline std::uint8_t Field(const Look& l, int f) noexcept {
    if (f < 0 || f >= kFields) return 0xFF;
    if (f < kBytes) return l.b[f];
    const int i = f - kBytes;
    if (!(l.have & (1u << i))) return 0xFF;
    return (l.worn & (1u << i)) ? 1 : 0;
}

inline bool Equal(const Look& a, const Look& b) noexcept {
    for (int f = 0; f < kFields; ++f)
        if (Field(a, f) != Field(b, f)) return false;
    return true;
}

// ---------------------------------------------------------------- who
enum class Mode : int { off = 0, restore = 1, log_only = 2 };
inline Mode ModeOf(int v) noexcept { return v == 1 ? Mode::restore : v == 2 ? Mode::log_only : Mode::off; }
inline const char* ModeName(Mode m) noexcept { return m == Mode::restore ? "restore" : m == Mode::log_only ? "logged only (the control)" : "off"; }

// Only the host_save=1 guest whose saves are redirected: her world is a sandboxed copy of the host's save and is never kept. Any
// character (Sam, Fragile, every body): the role decides, never the body key. nullptr = on, else why off.
inline const char* Gate(int role, bool host_save, bool saves_redirected, Mode m) noexcept {
    if (m == Mode::off) return "guest_cosmetics=0";
    if (role == 1) return "the host: his cosmetics are his save's";
    if (role != 2) return "not a co-op guest";
    if (!host_save) return "host_save=0: her own save keeps her cosmetics";
    if (!saves_redirected) return "her saves are not redirected (never on a real save)";
    return nullptr;
}

// ---------------------------------------------------------------- the restore
struct Write {
    int field = -1;
    std::uint8_t value = 0;
};
struct Plan {
    Write w[kFields];
    int n = 0;
    std::uint32_t missing = 0;  // accessory fields she wears with no entry of that type in this world (cannot be put on)
};

// What brings `cur` (this world) to `snap` (hers). `skip`: fields left alone (bit f). A byte is written when both values are
// valid and differ. An accessory with an entry here gets her worn flag (an accessory she has no entry of is taken off: it is
// the host's, not hers). Every take-off comes before every put-on (never two hats for a frame).
inline Plan MakePlan(const Look& snap, const Look& cur, std::uint32_t skip) noexcept {
    Plan p;
    if (!snap.valid || !cur.valid) return p;
    for (int f = 0; f < kBytes; ++f) {
        if (skip & (1u << f)) continue;
        if (ByteOk(f, snap.b[f]) && ByteOk(f, cur.b[f]) && snap.b[f] != cur.b[f]) p.w[p.n++] = Write{f, snap.b[f]};
    }
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < kTypeCount; ++i) {
            const int f = kBytes + i;
            if (skip & (1u << f)) continue;
            const std::uint16_t bit = static_cast<std::uint16_t>(1u << i);
            const bool want = (snap.have & bit) && (snap.worn & bit);
            if (!(cur.have & bit)) {
                if (pass == 0 && want) p.missing |= 1u << f;
                continue;
            }
            const bool is = (cur.worn & bit) != 0;
            if (want == is) continue;
            if ((pass == 0) == !want) p.w[p.n++] = Write{f, static_cast<std::uint8_t>(want ? 1 : 0)};
        }
    }
    return p;
}

// The snapshot refreshed from `cur` (her world, steady). `hold` (bit f): a field the last restore could not bring back; it keeps
// the snapshot's value while the world still shows `at_done`'s (the host's), and is taken (and released) once it changes (she
// changed it herself). An accessory with no entry here keeps the snapshot's state (she still has it). Bytes outside their range
// are not taken. Returns the fields that changed; `hold` is updated.
inline std::uint32_t Refresh(Look& snap, const Look& cur, std::uint32_t& hold, const Look& at_done) noexcept {
    if (!cur.valid) return 0;
    Look out = snap;
    if (!snap.valid) {
        out = Look{};
        hold = 0;
    }
    std::uint32_t changed = 0;
    for (int f = 0; f < kFields; ++f) {
        const std::uint32_t fb = 1u << f;
        const std::uint8_t now = Field(cur, f);
        if ((hold & fb) && snap.valid) {
            if (now == Field(at_done, f)) continue;
            hold &= ~fb;
        }
        if (f < kBytes) {
            if (!ByteOk(f, now)) continue;
            out.b[f] = now;
        } else {
            const int i = f - kBytes;
            const std::uint16_t bit = static_cast<std::uint16_t>(1u << i);
            if (now == 0xFF) continue;  // no entry in this world: hers stays as it was
            out.have |= bit;
            if (now) out.worn |= bit;
            else out.worn &= static_cast<std::uint16_t>(~bit);
        }
    }
    out.valid = true;
    for (int f = 0; f < kFields; ++f)
        if (Field(out, f) != Field(snap, f) || !snap.valid) changed |= 1u << f;
    snap = out;
    return changed;
}

// ---------------------------------------------------------------- when
// One world key: this game's own world serial and the local player (a respawn without a new serial: the private room, a
// flashback, a Game Over's reload; the inventory restore runs again there).
enum class Act { none, restore, verify, snapshot };
struct Watch {
    static constexpr double kSettleMs = 3000;    // after her world is ready (the game's own re-dress and the suit alignment first)
    static constexpr double kVerifyMs = 1500;    // between a restore and its check
    static constexpr double kSnapEveryMs = 2000;
    static constexpr int kRounds = 3;            // write rounds per world at most (then the fields that differ are held)
    enum class Phase { waiting, restoring, steady };
    Phase phase = Phase::waiting;
    bool any = false;
    std::uint32_t serial = 0;
    std::uintptr_t player = 0;
    double ready_since = -1;
    double next = 0;
    int round = 0;
    double snap_due = -1;  // a snapshot asked for (the wardrobe's close), at this time
    // `busy`: a menu that edits the look is open (no write, no snapshot meanwhile).
    Act Step(bool ready, std::uint32_t s, std::uintptr_t p, bool busy, double now) noexcept {
        if (!ready || !p) {
            ready_since = -1;
            return Act::none;
        }
        if (!any || s != serial || p != player) {
            any = true;
            serial = s;
            player = p;
            phase = Phase::waiting;
            ready_since = now;
            round = 0;
            snap_due = -1;
        }
        if (ready_since < 0) ready_since = now;
        if (busy) return Act::none;
        switch (phase) {
            case Phase::waiting:
                if (now - ready_since < kSettleMs) return Act::none;
                phase = Phase::restoring;
                round = 1;
                next = now + kVerifyMs;
                return Act::restore;
            case Phase::restoring:
                if (now < next) return Act::none;
                ++round;
                next = now + kVerifyMs;
                return Act::verify;
            case Phase::steady:
                if (snap_due >= 0 && now >= snap_due) {
                    snap_due = -1;
                    next = now + kSnapEveryMs;
                    return Act::snapshot;
                }
                if (now < next) return Act::none;
                next = now + kSnapEveryMs;
                return Act::snapshot;
        }
        return Act::none;
    }
    // The restore is over (nothing left to write, or the rounds ran out): snapshots from now on.
    void Done(double now) noexcept {
        phase = Phase::steady;
        next = now + kSnapEveryMs;
    }
    bool MoreRounds() const noexcept { return round < kRounds; }
    bool Steady(std::uint32_t s, std::uintptr_t p) const noexcept { return any && phase == Phase::steady && s == serial && p == player; }
    void AskSnapshot(double at) noexcept {
        if (phase == Phase::steady) snap_due = at;
    }
};

// ---------------------------------------------------------------- the file (her own folder: guest_cosmetics.txt)
// "cosmetics v1 <b0> <b1> <b2> <b3> <b4> <b5> <have> <worn>"
inline int Encode(const Look& l, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    return std::snprintf(out, cap, "cosmetics v1 %u %u %u %u %u %u %u %u\r\n", l.b[0], l.b[1], l.b[2], l.b[3], l.b[4], l.b[5],
                         static_cast<unsigned>(l.have), static_cast<unsigned>(l.worn));
}
inline bool Decode(const char* s, Look* out) noexcept {
    if (!s || !out) return false;
    unsigned v[8] = {};
    if (std::sscanf(s, "cosmetics v1 %u %u %u %u %u %u %u %u", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) != 8) return false;
    Look l;
    for (int i = 0; i < kBytes; ++i) {
        if (v[i] > 0xFF) return false;
        l.b[i] = static_cast<std::uint8_t>(v[i]);
    }
    const unsigned all = (1u << kTypeCount) - 1u;
    if ((v[6] & ~all) || (v[7] & ~all) || (v[7] & ~v[6])) return false;
    l.have = static_cast<std::uint16_t>(v[6]);
    l.worn = static_cast<std::uint16_t>(v[7]);
    l.valid = true;
    *out = l;
    return true;
}

// "glasses A lens 5 frame 3, B lens 4 frame 23, cap colour 9, suit colour 4; worn: glasses A, Bridges cap (7 of 7 entries)"
inline const char* Describe(const Look& l, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return "";
    if (!l.valid) {
        std::snprintf(out, cap, "none");
        return out;
    }
    char worn[160] = "";
    std::size_t k = 0;
    int entries = 0;
    for (int i = 0; i < kTypeCount; ++i) {
        if (l.have & (1u << i)) ++entries;
        if (!(l.have & l.worn & (1u << i))) continue;
        const int w = std::snprintf(worn + k, sizeof(worn) - k, "%s%s", k ? ", " : "", FieldName(kBytes + i));
        if (w > 0) k += static_cast<std::size_t>(w) < sizeof(worn) - k ? static_cast<std::size_t>(w) : sizeof(worn) - k - 1;
    }
    std::snprintf(out, cap, "glasses A lens %u frame %u, B lens %u frame %u, cap colour %u, suit colour %u; worn: %s (%d of %d entries)", l.b[0], l.b[2],
                  l.b[1], l.b[3], l.b[4], l.b[5], k ? worn : "none", entries, kTypeCount);
    return out;
}

// "cap colour 9, Bridges cap on" (the plan's writes)
inline const char* DescribePlan(const Plan& p, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return "";
    out[0] = 0;
    std::size_t k = 0;
    for (int i = 0; i < p.n && k + 1 < cap; ++i) {
        const int f = p.w[i].field;
        int w = 0;
        if (f < kBytes) w = std::snprintf(out + k, cap - k, "%s%s %u", k ? ", " : "", FieldName(f), p.w[i].value);
        else w = std::snprintf(out + k, cap - k, "%s%s %s", k ? ", " : "", FieldName(f), p.w[i].value ? "on" : "off");
        if (w <= 0) break;
        k += static_cast<std::size_t>(w) < cap - k ? static_cast<std::size_t>(w) : cap - k - 1;
    }
    if (!k) std::snprintf(out, cap, "nothing");
    return out;
}

// The field names of a mask: "suit colour, Santa hat" ("none")
inline const char* DescribeMask(std::uint32_t m, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return "";
    out[0] = 0;
    std::size_t k = 0;
    for (int f = 0; f < kFields && k + 1 < cap; ++f) {
        if (!(m & (1u << f))) continue;
        const int w = std::snprintf(out + k, cap - k, "%s%s", k ? ", " : "", FieldName(f));
        if (w <= 0) break;
        k += static_cast<std::size_t>(w) < cap - k ? static_cast<std::size_t>(w) : cap - k - 1;
    }
    if (!k) std::snprintf(out, cap, "none");
    return out;
}

}  // namespace st::cosmetics
