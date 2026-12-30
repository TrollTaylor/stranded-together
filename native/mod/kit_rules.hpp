// Round 42 (M8 G62, docs/coop-session.md "Her own kit across loads"): the guest's own loadout across loads of the host's save,
// the pure part. No game memory, no Windows: unit-tested in tests/kit_rules_tests.cpp. The game side is guest_kit.cpp.
//
// The guest (host_save=1) plays a copy of the host's world: every load of his save (a story follow, her late join, a rejoin,
// her Game Over's reload) puts on her Sam a copy of what HIS Sam carried at save time, so her weapons, gadgets, grenades and
// PCCs reverted to his at every load. The user's cargo model: she keeps her own pack; only order cargo is the host's (M6 G50
// strips her copy of it). So her kit is snapshotted before each load and, after the load and after G50's strip pass, the
// difference is put back: the missing pieces through the game's own CreateAndAddBaggageToPlayer (dev_give's path), the
// surplus CONSUMABLES (she threw a grenade, built with a PCC) through the game's own DeleteBaggage (G50's verified path).
// Her kit counts only the pieces on dev give's allow list (give_rules.hpp kAllowed: weapons, grenades, tools, equipment,
// boots, blood bags, spare magazines) that are not the host's (cargorules::HostOwned: order cargo, body bags, bombs).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include "cargo_rules.hpp"
#include "give_rules.hpp"

namespace st::kitrules {

// ---------------------------------------------------------------- session.ini guest_kit
// 1 (default): restore (missing pieces added, surplus consumables removed); 2: the difference logged only (the control);
// 0: off (nothing snapshotted).
enum class Mode : int { off = 0, restore = 1, log = 2 };
inline Mode ModeOf(int v) noexcept { return v == 0 ? Mode::off : v == 2 ? Mode::log : Mode::restore; }
inline const char* ModeName(Mode m) noexcept {
    return m == Mode::off ? "off" : m == Mode::log ? "logged only (the control)" : "restore";
}
// "0" / "1" / "2" -> the value; anything else keeps `keep` (and the caller logs it).
inline bool ParseMode(const std::string& v, int* out) noexcept {
    if (v.size() != 1 || v[0] < '0' || v[0] > '2') return false;
    if (out) *out = v[0] - '0';
    return true;
}

// Who keeps her kit: only the host_save=1 guest, whose game runs on its redirected sandbox (her world is a copy of the host's
// save and is never kept). Never the host (his world is his real save), never a host_save=0 guest (her own real save).
// nullptr = on, else why off.
inline const char* Gate(int role, bool host_save, bool saves_redirected, Mode m) noexcept {
    if (m == Mode::off) return "guest_kit=0";
    if (role == 1) return "the host: his kit is his save's (nothing is added or removed here)";
    if (role != 2) return "not a co-op guest";
    if (!host_save) return "host_save=0: her own save, her own kit";
    if (!saves_redirected) return "her saves are not redirected (never on a real save)";
    return nullptr;
}

// ---------------------------------------------------------------- what counts
// A consumable: a piece the game uses up (thrown, placed, built with, drunk, loaded). Only these are removed when her copy of
// the host's Sam holds more of them than her snapshot: a weapon, equipment or boots surplus stays (logged), since deleting a
// worn or equipped piece is not verified.
// clang-format off
inline constexpr std::uint32_t kConsumable[] = {
    // grenades and throwables
    796556776u, 1706476718u, 400377773u, 1994798938u, 687147902u, 1354087217u, 584988722u, 908617418u, 75489242u, 388967470u,
    1884694227u, 37594576u, 445344244u, 1312886047u,
    // tools: ladders, climbing anchors, PCCs, the container repair spray
    1458972140u, 1575196008u, 614311663u, 2056166091u, 1006809425u, 386219546u, 1701756185u, 64582358u,
    // blood bags, spare magazines
    336212924u, 1717678271u, 1221065158u,
};
// clang-format on
inline bool Consumable(std::uint32_t code) noexcept {
    for (std::uint32_t c : kConsumable)
        if (c == code) return true;
    return false;
}

// A held piece is part of her kit: its list item read, its NameCode on the allow list, and not the host's (order cargo, a body
// bag or bomb: cargorules::HostOwned). Anything else she holds (her own non-order cargo, materials) is "other": counted, not
// restored.
inline bool InKit(bool item_ok, std::uint32_t code, std::uint8_t attr, std::uint8_t kase, std::uint64_t mission_raw,
                  std::uint8_t contents) noexcept {
    if (!item_ok || !giverules::Find(code)) return false;
    return !cargorules::HostOwned(cargorules::Classify(attr, kase, mission_raw, contents));
}

// ---------------------------------------------------------------- the kit
inline constexpr int kMaxCodes = 96;       // the allow list has 79 codes
inline constexpr int kMaxAdd = 24;         // pieces one restore adds at most (the rest: logged as cut)
inline constexpr int kMaxRemove = 24;      // pieces one restore removes at most
inline constexpr int kDropGuard = 3;       // a read with no kit piece after one with this many is not taken as her snapshot

struct Count {
    std::uint32_t code = 0;
    int n = 0;
};
struct Kit {
    Count c[kMaxCodes] = {};
    int codes = 0;   // distinct codes
    int pieces = 0;  // kit pieces
    int other = 0;   // held pieces not in her kit (not on the list, or the host's)
    bool read = false;
};
inline void Add(Kit& k, std::uint32_t code) noexcept {
    for (int i = 0; i < k.codes; ++i)
        if (k.c[i].code == code) {
            ++k.c[i].n;
            ++k.pieces;
            return;
        }
    if (k.codes >= kMaxCodes) {
        ++k.other;
        return;
    }
    k.c[k.codes].code = code;
    k.c[k.codes].n = 1;
    ++k.codes;
    ++k.pieces;
}
inline int CountOf(const Kit& k, std::uint32_t code) noexcept {
    for (int i = 0; i < k.codes; ++i)
        if (k.c[i].code == code) return k.c[i].n;
    return 0;
}
// One piece of `code` out of a snapshot (false: none in it).
inline bool Remove(Kit& k, std::uint32_t code) noexcept {
    for (int i = 0; i < k.codes; ++i)
        if (k.c[i].code == code && k.c[i].n > 0) {
            --k.c[i].n;
            --k.pieces;
            if (k.c[i].n == 0) k.c[i] = k.c[k.codes - 1], k.c[k.codes - 1] = Count{}, --k.codes;
            return true;
        }
    return false;
}
// Review fix (round 12, GitHub issue #36 cargo_give): a piece she put down went to the host (his pick-up of the real piece made
// or moved for it; her game deleted hers). When her snapshot still counts more of that NameCode than her Sam holds now (the drop
// guard kept an old snapshot: she put her last kit pieces down), one comes out of it, so the next load's restore never gives it
// back to her (and she could give it again). A snapshot that already followed her drop is left as it is. Pure.
inline bool ForgetGiven(Kit& snap, const Kit& have, std::uint32_t code) noexcept {
    if (CountOf(snap, code) <= CountOf(have, code)) return false;
    return Remove(snap, code);
}
inline bool Same(const Kit& a, const Kit& b) noexcept {
    if (a.pieces != b.pieces || a.codes != b.codes) return false;
    for (int i = 0; i < a.codes; ++i)
        if (CountOf(b, a.c[i].code) != a.c[i].n) return false;
    return true;
}

// A new read replaces her snapshot unless it is not plausible: not read, or suddenly no kit piece at all while the last
// snapshot held kDropGuard or more (a world being torn down, a private room's empty Sam): kept, logged.
inline bool SnapshotPlausible(const Kit& last, bool have_last, const Kit& now) noexcept {
    if (!now.read) return false;
    if (have_last && now.pieces == 0 && last.pieces >= kDropGuard) return false;
    return true;
}

// r25 (docs/coop-session.md "Her kit after a lost load, and an emptied Sam (r25)"): she put down everything herself. The guard above
// kept her old snapshot then, so the next load of the host's save gave her all of it again (and what she had put down still lay
// there). An empty Sam is hers when her last pieces went while a terminal or the cargo menu was up and the game has been played
// for kEmptyClearMs since; never in a private room, a cutscene, a load. One step each tick with a ready world.
inline constexpr std::uint64_t kCargoScreenGs = (1ull << 0) | (1ull << 1) | (1ull << 4) | (1ull << 21);  // the terminal, BaggageSelect, RelocateBaggage
inline constexpr double kEmptyClearMs = 2000;
struct EmptyWatch {
    bool screen = false;     // a cargo screen was up since the last read with a kit piece
    double clear_since = 0;  // no screen, cutscene, load or room since (0: one is up)
};
inline void EmptyStep(EmptyWatch& w, double now_ms, bool gs_ok, std::uint64_t gs) noexcept {
    if (!gs_ok || (gs & cargorules::kBagRoomGs)) {
        w = EmptyWatch{};
        return;
    }
    if (gs & kCargoScreenGs) w.screen = true;
    if (gs & (cargorules::kBagPassGs | (1ull << 8) | (1ull << 9))) w.clear_since = 0;  // Subspace and KnotSpace too: another Sam
    else if (w.clear_since <= 0) w.clear_since = now_ms;
}
inline bool EmptiedByHer(const EmptyWatch& w, double now_ms) noexcept {
    return w.screen && w.clear_since > 0 && now_ms - w.clear_since >= kEmptyClearMs;
}

// ---------------------------------------------------------------- the difference
struct Step {
    std::uint32_t code = 0;
    int n = 0;
};
struct Diff {
    Step add[kMaxCodes] = {};      // missing from her Sam: given
    int n_add = 0, add_pieces = 0, add_cut = 0;  // add_cut: over kMaxAdd (not given this pass)
    double add_kg = 0;
    Step remove[kMaxCodes] = {};   // surplus consumables: deleted
    int n_remove = 0, remove_pieces = 0, remove_cut = 0;
    Step extra[kMaxCodes] = {};    // surplus kept (not a consumable, or removing is off): logged
    int n_extra = 0, extra_pieces = 0;
};
// `want`: her snapshot before the load; `have`: her Sam after the load (and after G50's strip). `remove_ok`: the delete path
// is verified and the mode restores. Codes in `want` order first, then the ones only `have` holds.
inline Diff Compute(const Kit& want, const Kit& have, bool remove_ok, int max_add = kMaxAdd, int max_remove = kMaxRemove) noexcept {
    Diff d;
    for (int i = 0; i < want.codes; ++i) {
        const std::uint32_t code = want.c[i].code;
        const int miss = want.c[i].n - CountOf(have, code);
        if (miss <= 0) continue;
        const int room = max_add - d.add_pieces;
        const int take = miss < room ? miss : (room > 0 ? room : 0);
        d.add_cut += miss - take;
        if (take <= 0) continue;
        d.add[d.n_add++] = Step{code, take};
        d.add_pieces += take;
        if (const giverules::Entry* e = giverules::Find(code)) d.add_kg += static_cast<double>(e->kg) * take;
    }
    for (int i = 0; i < have.codes; ++i) {
        const std::uint32_t code = have.c[i].code;
        const int over = have.c[i].n - CountOf(want, code);
        if (over <= 0) continue;
        if (remove_ok && Consumable(code)) {
            const int room = max_remove - d.remove_pieces;
            const int take = over < room ? over : (room > 0 ? room : 0);
            d.remove_cut += over - take;
            if (take > 0) {
                d.remove[d.n_remove++] = Step{code, take};
                d.remove_pieces += take;
            }
        } else {
            d.extra[d.n_extra++] = Step{code, over};
            d.extra_pieces += over;
        }
    }
    return d;
}
// After the restore: her Sam holds her snapshot again (every missing piece back, every surplus consumable gone). Extras that
// are kept by design (not consumables) do not count against it.
inline bool Restored(const Kit& want, const Kit& have) noexcept {
    const Diff d = Compute(want, have, true, 1 << 20, 1 << 20);
    return d.add_pieces == 0 && d.remove_pieces == 0;
}

// ---------------------------------------------------------------- GitHub issue #37: her pack (session.ini follow_keep_pack)
// A load of the host's save (a story follow, a down-rejoin, a late join) gave her Sam a copy of HIS pack: her own carried cargo
// (her lost cargo, her non-order cargo, her materials) was gone and his was hers. With follow_keep_pack=1 her pack is
// snapshotted with her kit and, after the load, put back like her kit: the missing pieces added (CreateAndAddBaggageToPlayer),
// and every surplus pack piece (his cargo and materials she never carried) removed (DeleteBaggage). Her pack: the pieces she
// holds that are NOT on dev give's allow list (that is her kit), not the host's (order cargo, body bags, bombs: G50 and the
// order guard), not personal gear (attribute not 0) and not in a gear case: cargorules::Verdict::no_order. A proxy of his piece
// is never part of it (the caller). A material piece's amount is not kept (a piece of that NameCode comes back as the game
// makes it).
inline bool InPack(bool item_ok, std::uint32_t code, std::uint8_t attr, std::uint8_t kase, std::uint64_t mission_raw,
                   std::uint8_t contents) noexcept {
    if (!item_ok || giverules::Find(code)) return false;
    return cargorules::Classify(attr, kase, mission_raw, contents) == cargorules::Verdict::no_order;
}
// Her pack before the load (`want`) against her Sam after it (`have`): every missing piece added, every surplus removed.
inline Diff ComputePack(const Kit& want, const Kit& have, int max_add = kMaxAdd, int max_remove = kMaxRemove) noexcept {
    Diff d;
    for (int i = 0; i < want.codes; ++i) {
        const int miss = want.c[i].n - CountOf(have, want.c[i].code);
        if (miss <= 0) continue;
        const int room = max_add - d.add_pieces;
        const int take = miss < room ? miss : (room > 0 ? room : 0);
        d.add_cut += miss - take;
        if (take <= 0) continue;
        d.add[d.n_add++] = Step{want.c[i].code, take};
        d.add_pieces += take;
    }
    for (int i = 0; i < have.codes; ++i) {
        const int over = have.c[i].n - CountOf(want, have.c[i].code);
        if (over <= 0) continue;
        const int room = max_remove - d.remove_pieces;
        const int take = over < room ? over : (room > 0 ? room : 0);
        d.remove_cut += over - take;
        if (take <= 0) continue;
        d.remove[d.n_remove++] = Step{have.c[i].code, take};
        d.remove_pieces += take;
    }
    return d;
}
inline bool PackRestored(const Kit& want, const Kit& have) noexcept {
    const Diff d = ComputePack(want, have, 1 << 20, 1 << 20);
    return d.add_pieces == 0 && d.remove_pieces == 0;
}
// "0x5A2B1C3D x2, 0x00001234 x1" ("-" when empty): pack pieces are not on the allow list (no names).
inline void PackSummary(const Step* s, int n, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    out[0] = 0;
    if (n <= 0) {
        std::snprintf(out, cap, "-");
        return;
    }
    std::size_t at = 0;
    for (int i = 0; i < n; ++i) {
        char one[40];
        const int len = std::snprintf(one, sizeof(one), "%s0x%08X x%d", i ? ", " : "", static_cast<unsigned>(s[i].code), s[i].n);
        if (len < 0 || at + static_cast<std::size_t>(len) + 6 >= cap) {
            std::snprintf(out + at, cap - at, ", ...");
            return;
        }
        std::snprintf(out + at, cap - at, "%s", one);
        at += static_cast<std::size_t>(len);
    }
}
inline void PackSummary(const Kit& k, char* out, std::size_t cap) noexcept {
    Step s[kMaxCodes];
    for (int i = 0; i < k.codes; ++i) s[i] = Step{k.c[i].code, k.c[i].n};
    PackSummary(s, k.codes, out, cap);
}

// r16 (B1, critique C12): a piece the host holds for her (lost_take; world_cargo HeldForHer: her slot and NameCode) is never one
// of the kit or pack pass's surplus removes (ReadKit leaves it out of the counts, but the "newest of each surplus NameCode" pick
// could still choose it: a later re-pass in the same world would delete a piece cargo_hold_keep took back onto her Sam).
inline bool HeldSlot(std::uint32_t idx, std::uint32_t code, const std::uint32_t* held_idx, const std::uint32_t* held_codes, int nh) noexcept {
    if (!held_idx || !held_codes) return false;
    for (int h = 0; h < nh; ++h)
        if (held_idx[h] == idx && held_codes[h] == code) return true;
    return false;
}

// ---------------------------------------------------------------- log text
inline const char* NameOf(std::uint32_t code) noexcept {
    const giverules::Entry* e = giverules::Find(code);
    return e ? e->name : "?";
}
// "Sticky Gun x1, Hematic Grenade (Lv. 1) x2" ("-" when empty); cut with ", ..." when it does not fit.
inline void Summary(const Step* s, int n, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return;
    out[0] = 0;
    if (n <= 0) {
        std::snprintf(out, cap, "-");
        return;
    }
    std::size_t at = 0;
    for (int i = 0; i < n; ++i) {
        char one[96];
        std::snprintf(one, sizeof(one), "%s%s x%d", i ? ", " : "", NameOf(s[i].code), s[i].n);
        std::size_t len = 0;
        while (one[len]) ++len;
        if (at + len + 6 >= cap) {
            std::snprintf(out + at, cap - at, ", ...");
            return;
        }
        std::snprintf(out + at, cap - at, "%s", one);
        at += len;
    }
}
inline void Summary(const Kit& k, char* out, std::size_t cap) noexcept {
    Step s[kMaxCodes];
    for (int i = 0; i < k.codes; ++i) s[i] = Step{k.c[i].code, k.c[i].n};
    Summary(s, k.codes, out, cap);
}

}  // namespace st::kitrules
