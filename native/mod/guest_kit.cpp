// Round 42 (M8 G62): the guest's own kit across loads of the host's save. See guest_kit.hpp; the pure part (Gate, InKit, Kit,
// Compute, Restored, Summary) is kit_rules.hpp, unit-tested in tests/kit_rules_tests.cpp.
#include "guest_kit.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "cargo_rules.hpp"
#include "cargo_strip.hpp"
#include "coop_session.hpp"
#include "game_actions.hpp"
#include "guest_state.hpp"
#include "guest_state_rules.hpp"
#include "handover.hpp"
#include "kit_rules.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "world_cargo.hpp"

namespace st::guestkit {
namespace {
namespace mem = partner::mem;
namespace K = kitrules;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the add (dev_tools.cpp's give: round 22, run 20261125-130606)
// The DSBaggage2Manager script export CreateAndAddBaggageToPlayer(u32 nameCode, u8 slot) is the thunk 0x142CD1440 (jmp
// 0x142CD6A60). Its body builds a 0x90-byte request on the stack (+0 u8 type 3, +4 the code, +0x10 the u8) and pushes it with
// 0x142C2A9C0 onto the manager's request array ([0x147BF4968] +0x46D9F0; no lock: the game thread only); the manager's update
// reads that array (0x142C95564) and creates the baggage, slot 1 = on Sam (give_rules.hpp Slot). The body reads the manager
// global without a null check: checked first. The catalogue check is GetBaggageListItemByName(u32) 0x1433C8CE0 (a read-only
// hash map lookup): a code the game does not know is never requested.
constexpr std::uintptr_t kGiveThunk = 0x142CD1440, kGiveBody = 0x142CD6A60, kGivePushSite = 0x142CD6ACF, kGiveMgrLoad = 0x142CD6AD3,
                         kGivePush = 0x142C2A9C0, kGiveConsume = 0x142C95564, kBagLookup = 0x1433C8CE0, kBagLookupBody = 0x143439DF0;
constexpr std::uintptr_t kBagMgrGlobal = 0x147BF4968, kBagListGlobal = 0x147C0DD98;
constexpr std::uint8_t kSlotSam = 1;
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kGiveThunk,    "E9 1B 56 00 00", "CreateAndAddBaggageToPlayer export thunk"},
    {kGiveBody,     "4C 8B DC 48 81 EC E8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4", "CreateAndAddBaggageToPlayer body"},
    {kGivePushSite, "89 4C 24 44 48 8B 0D ?? ?? ?? ?? 88 54 24 50 48 81 C1 F0 D9 46 00 C6 44 24 40 03 48 8D 54 24 40 C5 F8 77 E8 C9 3E F5 FF",
                    "CreateAndAddBaggageToPlayer: the request (type 3, the code +4, the slot +0x10) pushed to the manager +0x46D9F0"},
    {kGivePush,     "48 89 5C 24 20 56 48 83 EC 20 4C 8B 41 08 48 8B F2", "baggage request array push"},
    {kGiveConsume,  "4D 8B BE F8 D9 46 00 48 8B F8 49 63 96 F0 D9 46 00", "baggage manager update reads the requests (+0x46D9F8 / +0x46D9F0)"},
    {kBagLookup,    "8B D1 48 8B 0D ?? ?? ?? ?? E9 02 11 07 00", "GetBaggageListItemByName"},
    {kBagLookupBody,"40 53 4C 8B 81 58 01 00 00 48 8B D9 48 89 74 24 10 8B F2", "baggage list lookup (map +0x158)"},
};
// clang-format on

// ---------------------------------------------------------------- state (game thread unless noted)
bool g_on = false;      // the gate passed at Install (the redirect is checked again at each pass)
bool g_dev = false;     // dev_tools=1 or a hidden run: the debug action's 1 / 2
int g_role = 0;
K::Mode g_mode = K::Mode::restore;
bool g_checked = false, g_give_ok = false;
double g_now = 0;

constexpr double kSettleMs = 5000.0;     // after her world is ready (G50's pass runs at 4 s)
constexpr double kStripWaitMs = 20000.0; // G50's pass and its check, at most (then the pass runs anyway, logged)
constexpr double kSnapEveryMs = 2000.0;
constexpr double kVerifyMs = 3000.0, kVerify2Ms = 5000.0;
constexpr int kPerTick = 4;
constexpr int kMaxHeld = 96;

K::Kit g_snap;               // her kit: the newest plausible snapshot
bool g_have_snap = false;
// GitHub issue #37 (follow_keep_pack): her pack (K::InPack: her own non-order cargo and materials), snapshotted with her kit
bool g_keep_pack = false;
K::Kit g_pack_snap;
unsigned g_pack_added = 0, g_pack_removed = 0;
std::uint32_t g_snap_serial = 0;
double g_snap_at = 0;
bool g_snap_guard_told = false;
K::EmptyWatch g_empty;            // r25: whether an empty Sam is her own doing
bool g_lost = false;              // r25 (LoadLost): the world of serial g_lost_serial may be the host's copy: no snapshot of it
std::uint32_t g_lost_serial = 0;
// Round 50 (r14, guest_state.cpp): her saved state's kit seeded as her snapshot (Seed). g_pack_unset: the pack was not seeded
// (an earlier save: her stored pack stays in the file), so this world's pass takes the pack her Sam has as hers (not removed).
bool g_pack_unset = false;
bool g_repass = false;  // a seed came while this world's pass ran: the pass again once it is over

cargorules::LoadWatch g_watch;
bool g_pass_due = false;
std::uint32_t g_pass_serial = 0;
double g_pass_since = 0;
double g_blk_at = -1;            // round 19 (B1): the newest tick the baggage-edit gate held the pass or the gives
std::uint32_t g_blk_told = 0xFFFFFFFFu;  // the load whose wait was logged
int g_pass_tries = 0;
std::uint32_t g_pack_wait_told = 0;  // r15 (B4): the load whose pass waited for her pack's apply (logged once)
double g_pass_retry_at = 0;
double g_next_snap = 0;

struct Job {
    bool active = false;
    std::uint32_t serial = 0;
    std::uint32_t codes[K::kMaxAdd] = {};
    int n = 0, next = 0, sent = 0, deleted = 0, delete_failed = 0;
};
Job g_job;
struct VerifyState {
    std::uint32_t serial = 0;
    double at = 0, t0 = 0;
    int round = 0;  // 1 the 3 s check, 2 the 5 s one after a miss
};
VerifyState g_verify;

unsigned g_passes = 0, g_added = 0, g_removed = 0, g_kept = 0, g_faults = 0;

void Check() {
    if (g_checked) return;
    g_checked = true;
    int ok = 0, total = 0;
    for (const Site& s : kSites) {
        ++total;
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else Log("[kit] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
    }
    struct Rip {
        std::uintptr_t insn;
        unsigned off, len;
        std::uintptr_t want;
        const char* name;
    };
    const Rip rips[] = {
        {kGiveThunk, 1, 5, kGiveBody, "the CreateAndAddBaggageToPlayer thunk jumps to its body"},
        {kGiveMgrLoad, 3, 7, kBagMgrGlobal, "CreateAndAddBaggageToPlayer reads the baggage manager global"},
        {kGivePushSite + 0x23, 1, 5, kGivePush, "CreateAndAddBaggageToPlayer pushes with the manager's request push"},
        {kBagLookup + 2, 3, 7, kBagListGlobal, "GetBaggageListItemByName reads the baggage list map global"},
        {kBagLookup + 9, 1, 5, kBagLookupBody, "GetBaggageListItemByName jumps to the lookup"},
    };
    for (const Rip& r : rips) {
        ++total;
        if (mem::RipTarget(A(r.insn), r.off, r.len) == A(r.want)) ++ok;
        else Log("[kit] byte check FAILED: %s", r.name);
    }
    g_give_ok = ok == total;
    Log("[kit] byte checks: CreateAndAddBaggageToPlayer and the baggage list lookup %d/%d (%s); the removes use cargo_strip's DeleteBaggage checks",
        ok, total, g_give_ok ? "ok" : "OFF: nothing is added");
}

bool CallLookup(std::uint32_t code, std::uintptr_t* out) noexcept {
    __try {
        *out = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(A(kBagLookup))(code);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallGive(std::uint32_t code, std::uint8_t slot) noexcept {
    __try {
        reinterpret_cast<void (*)(std::uint32_t, std::uint8_t)>(A(kGiveBody))(code, slot);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The game knows this code (its baggage list has a DSGameBaggageListItem for it).
bool Known(std::uint32_t code) {
    std::uintptr_t li = 0;
    if (!mem::Q(A(kBagListGlobal))) return false;
    if (!CallLookup(code, &li)) {
        ++g_faults;
        g_give_ok = false;
        Log("[kit] GetBaggageListItemByName(%u) FAULTED: adds off for this run", code);
        return false;
    }
    const char* t = li ? partner::TypeName(reinterpret_cast<const void*>(li)) : nullptr;
    return t && std::strcmp(t, "DSGameBaggageListItem") == 0;
}

// Her kit as her Sam holds it now (and, optionally, the pieces).
bool ReadKit(K::Kit* kit, cargostrip::HeldPiece* pieces, int* n_pieces, int* total, K::Kit* pack = nullptr) {
    static cargostrip::HeldPiece buf[kMaxHeld];
    cargostrip::HeldPiece* p = pieces ? pieces : buf;
    int n = 0, t = 0;
    *kit = K::Kit{};
    if (pack) *pack = K::Kit{};
    if (!cargostrip::ReadSamPieces(p, kMaxHeld, &n, &t)) return false;
    kit->read = true;
    if (pack) pack->read = true;
    // r15 (B1, lost_take on by default): a piece the host holds for her (his piece hidden in his world) is never her kit or her pack
    // (her snapshots never have it, so no restore after a load gives her a second copy of it: his is shown again by then)
    std::uint32_t held_codes[32], held_idx[32];
    const int nh = wcargo::HeldForHer(held_codes, held_idx, 32);
    for (int i = 0; i < n; ++i) {
        if (handover::IsProxy(p[i].idx, p[i].code)) {  // round 43 (G69): a proxy of the host's piece is never her kit (never restored)
            ++kit->other;
            continue;
        }
        bool held_for_her = false;
        for (int h = 0; h < nh && !held_for_her; ++h) held_for_her = held_idx[h] == p[i].idx && held_codes[h] == p[i].code;
        if (held_for_her) {
            ++kit->other;
            continue;
        }
        if (K::InKit(p[i].item_ok, p[i].code, p[i].attr, p[i].kase, p[i].mission, p[i].contents)) K::Add(*kit, p[i].code);
        else {
            ++kit->other;
            if (pack && K::InPack(p[i].item_ok, p[i].code, p[i].attr, p[i].kase, p[i].mission, p[i].contents)) K::Add(*pack, p[i].code);  // GitHub issue #37
        }
    }
    kit->other += t - n;  // pieces past the read's cap
    if (n_pieces) *n_pieces = n;
    if (total) *total = t;
    return true;
}

bool Steady(std::uint32_t serial) {
    return !(g_lost && g_lost_serial == serial) && g_watch.any && g_watch.done == serial && !g_pass_due && !g_job.active && g_verify.at == 0 && !g_repass;
}

// Her kit now becomes her snapshot (when plausible). `why`: nullptr for the 2 s refresh (logged only when it changed).
void Snapshot(double now, std::uint32_t serial, const char* why) {
    K::Kit k, pk;
    if (!ReadKit(&k, nullptr, nullptr, nullptr, &pk)) {
        if (why) Log("[kit] guest: snapshot (%s): her Sam's pieces not read; the snapshot from load #%u is kept", why, g_snap_serial);
        return;
    }
    const bool emptied = k.read && k.pieces == 0 && K::EmptiedByHer(g_empty, now);
    if (k.pieces > 0) g_empty.screen = false;
    if (!emptied && !K::SnapshotPlausible(g_snap, g_have_snap, k)) {
        if (why || !g_snap_guard_told)
            Log("[kit] guest: snapshot (%s): her Sam holds no kit piece now (her snapshot has %d): not taken, the snapshot from load #%u is kept",
                why ? why : "2 s refresh", g_snap.pieces, g_snap_serial);
        g_snap_guard_told = true;
        return;
    }
    if (emptied && g_snap.pieces > 0)
        Log("[kit] guest: her Sam holds no kit piece after a cargo screen (her snapshot had %d): she put them down herself: taken", g_snap.pieces);
    g_snap_guard_told = false;
    const bool changed = !g_have_snap || !K::Same(k, g_snap);
    if (g_keep_pack) {  // GitHub issue #37: her pack with her kit
        if (why || !K::Same(pk, g_pack_snap)) {
            char ps[400];
            K::PackSummary(pk, ps, sizeof(ps));
            Log("[kit] guest: her pack %s%s (load #%u): %d piece(s): %s", why ? "snapshot " : "changed", why ? why : "", serial, pk.pieces, ps);
        }
        g_pack_snap = pk;
    }
    g_snap = k;
    g_have_snap = true;
    g_snap_serial = serial;
    g_snap_at = now;
    if (why || changed) {
        char s[400];
        K::Summary(k, s, sizeof(s));
        Log("[kit] guest: %s%s (load #%u): her kit %d piece(s): %s; other pieces %d", why ? "snapshot " : "her kit changed", why ? why : "", serial,
            k.pieces, s, k.other);
    }
}

void StartVerify(double now, std::uint32_t serial, double in_ms) {
    g_verify.serial = serial;
    g_verify.at = now + in_ms;
    if (g_verify.round == 0) g_verify.t0 = now;
    g_verify.round = g_verify.round ? g_verify.round : 1;
}

// The after-load pass: her Sam (a copy of the host's) against her snapshot.
void Pass(double now, const char* why_now) {
    Check();
    const std::uint32_t serial = coop::LocalWorldSerial();
    if (!automation::SavesRedirected()) {
        Log("[kit] guest: load #%u: her saves are not redirected: nothing is added or removed (never on a real save)", serial);
        return;
    }
    ++g_passes;
    static cargostrip::HeldPiece pieces[kMaxHeld];
    int n = 0, total = 0;
    K::Kit have, have_pack;
    if (!ReadKit(&have, pieces, &n, &total, &have_pack)) {
        if (++g_pass_tries <= 5) {
            Log("[kit] guest: load #%u (%s): her Sam's pieces not read; again in 2 s (%d/5)", serial, why_now, g_pass_tries);
            g_pass_due = true;
            g_pass_retry_at = now + 2000;
        } else {
            Log("[kit] guest: load #%u (%s): her Sam's pieces not read 5 times: no restore for this load (the snapshot from load #%u is kept)", serial,
                why_now, g_snap_serial);
        }
        return;
    }
    g_pass_tries = 0;
    if (g_have_snap && g_pack_unset) {  // round 50 (r14): a seeded kit without its pack: this world's pack is hers
        g_pack_unset = false;
        if (g_keep_pack) g_pack_snap = have_pack;
        char ps[400];
        K::PackSummary(have_pack, ps, sizeof(ps));
        Log("[kit] guest: load #%u: her pack is this world's (her saved pack was not put back here): %d piece(s): %s", serial, have_pack.pieces, ps);
    }
    if (!g_have_snap) {
        g_snap = have;
        if (g_keep_pack) g_pack_snap = have_pack;
        g_have_snap = true;
        g_snap_serial = serial;
        g_snap_at = now;
        char s[400];
        K::Summary(have, s, sizeof(s));
        Log("[kit] guest: load #%u (%s): no snapshot yet (her first world in this game): nothing to restore; her kit from now on: %d piece(s): %s",
            serial, why_now, have.pieces, s);
        return;
    }
    const bool restore = g_mode == K::Mode::restore;
    const K::Diff d = K::Compute(g_snap, have, restore);
    // GitHub issue #37 (follow_keep_pack): her pack against the copy of his the load gave her
    const K::Diff pd = g_keep_pack ? K::ComputePack(g_pack_snap, have_pack) : K::Diff{};
    if (g_keep_pack) {
        char miss[400], over[400];
        K::PackSummary(pd.add, pd.n_add, miss, sizeof(miss));
        K::PackSummary(pd.remove, pd.n_remove, over, sizeof(over));
        Log("[kit] guest: load #%u: her pack (follow_keep_pack=1): her snapshot has %d piece(s), her Sam %d now: %d to add (%s), %d of the host's to "
            "remove (%s)%s",
            serial, g_pack_snap.pieces, have_pack.pieces, pd.add_pieces, miss, pd.remove_pieces, over,
            pd.add_cut || pd.remove_cut ? " (some over the cap: left for now)" : "");
    }
    Log("[kit] guest: load #%u (%s): her Sam carries %d piece(s), %d of her kit list; her snapshot (load #%u, %.1f s before this pass) has %d: "
        "%d to add (%.1f kg), %d surplus consumable(s) to remove, %d surplus kept; guest_kit=%d (%s)",
        serial, why_now, total, have.pieces, g_snap_serial, (now - g_snap_at) / 1000.0, g_snap.pieces, d.add_pieces, d.add_kg, d.remove_pieces,
        d.extra_pieces, static_cast<int>(g_mode), K::ModeName(g_mode));
    char s[400];
    for (int i = 0; i < d.n_add; ++i) Log("[kit] guest:   + %s x%d", K::NameOf(d.add[i].code), d.add[i].n);
    for (int i = 0; i < d.n_remove; ++i) Log("[kit] guest:   - %s x%d (a surplus consumable)", K::NameOf(d.remove[i].code), d.remove[i].n);
    for (int i = 0; i < d.n_extra; ++i)
        Log("[kit] guest:   = %s x%d kept (%s)", K::NameOf(d.extra[i].code), d.extra[i].n,
            K::Consumable(d.extra[i].code) ? "removing is off" : "not a consumable: never deleted");
    if (d.add_cut || d.remove_cut) Log("[kit] guest: load #%u: %d add(s) and %d remove(s) over the cap of %d each: left for now", serial, d.add_cut, d.remove_cut, K::kMaxAdd);
    g_kept += static_cast<unsigned>(d.extra_pieces);
    if (!restore) {
        Log("[kit] guest: load #%u: logged only (guest_kit=2): nothing added or removed", serial);
        return;
    }
    if (d.add_pieces == 0 && d.remove_pieces == 0 && pd.add_pieces == 0 && pd.remove_pieces == 0) {
        K::Summary(have, s, sizeof(s));
        Log("[kit] guest: load #%u: her kit is already hers (nothing to add or remove): %s", serial, s);
        return;
    }
    Job j;
    j.serial = serial;
    // r16 (B1, C12): a piece the host holds for her (cargo_hold_keep may have taken it back onto her Sam) is never removed
    std::uint32_t keep_codes[32], keep_idx[32];
    const int nkeep = wcargo::HeldForHer(keep_codes, keep_idx, 32);
    // the removes: the newest pieces of each surplus code (highest baggage index), each re-read right before its delete
    for (int i = 0; i < d.n_remove; ++i) {
        int left = d.remove[i].n;
        while (left > 0) {
            int best = -1;
            for (int k = 0; k < n; ++k)
                if (pieces[k].code == d.remove[i].code && pieces[k].item_ok && !K::HeldSlot(pieces[k].idx, pieces[k].code, keep_idx, keep_codes, nkeep) &&
                    K::InKit(true, pieces[k].code, pieces[k].attr, pieces[k].kase, pieces[k].mission, pieces[k].contents) &&
                    (best < 0 || pieces[k].idx > pieces[best].idx))
                    best = k;
            if (best < 0) break;
            const char* why = nullptr;
            const std::uint32_t idx = pieces[best].idx;
            pieces[best].code = 0;  // taken
            if (cargostrip::KitDelete(idx, d.remove[i].code, &why)) {
                ++j.deleted;
                Log("[kit] guest:   #%u %s: DeleteBaggage requested%s", idx, K::NameOf(d.remove[i].code), cargostrip::DeferredSuffix(why));
            } else {
                ++j.delete_failed;
                Log("[kit] guest:   #%u %s: not removed (%s): kept", idx, K::NameOf(d.remove[i].code), why ? why : "?");
                if (why && std::strstr(why, "faulted")) ++g_faults;
            }
            --left;
        }
    }
    // GitHub issue #37: the pack's surplus (his pieces she never carried): the newest of each code, re-read right before its delete
    for (int i = 0; i < pd.n_remove; ++i) {
        int left = pd.remove[i].n;
        while (left > 0) {
            int best = -1;
            for (int k = 0; k < n; ++k)
                if (pieces[k].code == pd.remove[i].code && !handover::IsProxy(pieces[k].idx, pieces[k].code) &&
                    !K::HeldSlot(pieces[k].idx, pieces[k].code, keep_idx, keep_codes, nkeep) &&
                    K::InPack(pieces[k].item_ok, pieces[k].code, pieces[k].attr, pieces[k].kase, pieces[k].mission, pieces[k].contents) &&
                    (best < 0 || pieces[k].idx > pieces[best].idx))
                    best = k;
            if (best < 0) break;
            const char* why = nullptr;
            const std::uint32_t idx = pieces[best].idx;
            pieces[best].code = 0;  // taken
            if (cargostrip::KitDelete(idx, pd.remove[i].code, &why)) {
                ++j.deleted, ++g_pack_removed;
                Log("[kit] guest:   #%u 0x%08X (the host's pack piece): DeleteBaggage requested%s", idx, pd.remove[i].code, cargostrip::DeferredSuffix(why));
            } else {
                ++j.delete_failed;
                Log("[kit] guest:   #%u 0x%08X (the host's pack piece): not removed (%s): kept", idx, pd.remove[i].code, why ? why : "?");
                if (why && std::strstr(why, "faulted")) ++g_faults;
            }
            --left;
        }
    }
    for (int i = 0; i < pd.n_add && g_give_ok; ++i) {
        if (!Known(pd.add[i].code)) {
            Log("[kit] guest:   0x%08X (her pack): not in the game's baggage list: not added", pd.add[i].code);
            continue;
        }
        for (int k = 0; k < pd.add[i].n && j.n < K::kMaxAdd; ++k) j.codes[j.n++] = pd.add[i].code, ++g_pack_added;
    }
    // the adds: each code the game knows, queued (kPerTick a tick)
    int unknown = 0;
    for (int i = 0; i < d.n_add; ++i) {
        if (!g_give_ok) break;
        if (!Known(d.add[i].code)) {
            ++unknown;
            Log("[kit] guest:   %s (code %u): not in the game's baggage list: not added", K::NameOf(d.add[i].code), d.add[i].code);
            continue;
        }
        for (int k = 0; k < d.add[i].n && j.n < K::kMaxAdd; ++k) j.codes[j.n++] = d.add[i].code;
    }
    if (d.add_pieces && !g_give_ok) Log("[kit] guest: load #%u: %d piece(s) NOT added: the add path's byte checks failed", serial, d.add_pieces);
    g_removed += static_cast<unsigned>(j.deleted);
    (void)unknown;
    if (j.n > 0) {
        j.active = true;
        g_job = j;
        return;
    }
    Log("[kit] guest: load #%u: 0 piece(s) given, %d deleted through DeleteBaggage (%d not); the check in %.1f s", serial, j.deleted, j.delete_failed,
        kVerifyMs / 1000.0);
    g_verify = VerifyState{};
    StartVerify(now, serial, kVerifyMs);
}

void JobTick(double now) {
    Job& j = g_job;
    for (int k = 0; k < kPerTick && j.next < j.n; ++k) {
        if (!mem::Q(A(kBagMgrGlobal))) {
            Log("[kit] guest: load #%u: the baggage manager went away: %d of %d not given", j.serial, j.n - j.next, j.n);
            j.n = j.next;
            break;
        }
        if (!CallGive(j.codes[j.next], kSlotSam)) {
            ++g_faults;
            g_give_ok = false;
            Log("[kit] guest: CreateAndAddBaggageToPlayer(%u) FAULTED: adds off for this run", j.codes[j.next]);
            j.n = j.next;
            break;
        }
        ++j.next, ++j.sent;
    }
    if (j.next < j.n) return;
    g_added += static_cast<unsigned>(j.sent);
    Log("[kit] guest: load #%u: %d piece(s) given through CreateAndAddBaggageToPlayer, %d deleted through DeleteBaggage (%d not); the check in %.1f s",
        j.serial, j.sent, j.deleted, j.delete_failed, kVerifyMs / 1000.0);
    const std::uint32_t serial = j.serial;
    j.active = false;
    g_verify = VerifyState{};
    StartVerify(now, serial, kVerifyMs);
}

void Verify(double now) {
    K::Kit have, have_pack;
    int total = 0;
    if (!ReadKit(&have, nullptr, nullptr, &total, &have_pack)) {
        Log("[kit] guest: after the restore (load #%u): her Sam's pieces not read", g_verify.serial);
        g_verify = VerifyState{};
        return;
    }
    const bool kit_ok = K::Restored(g_snap, have);
    const bool pack_ok = !g_keep_pack || K::PackRestored(g_pack_snap, have_pack);
    const bool ok = kit_ok && pack_ok;
    const K::Diff d = K::Compute(g_snap, have, true, 1 << 20, 1 << 20);
    char s[400];
    K::Summary(have, s, sizeof(s));
    if (g_keep_pack && (ok || g_verify.round != 1)) {  // GitHub issue #37
        const K::Diff pd = K::ComputePack(g_pack_snap, have_pack, 1 << 20, 1 << 20);
        char ps[400], miss[300], over[300];
        K::PackSummary(have_pack, ps, sizeof(ps));
        K::PackSummary(pd.add, pd.n_add, miss, sizeof(miss));
        K::PackSummary(pd.remove, pd.n_remove, over, sizeof(over));
        Log("[kit] guest: after the restore (load #%u, +%.1f s): her pack %d piece(s): %s; %s", g_verify.serial, (now - g_verify.t0) / 1000.0, have_pack.pieces, ps,
            pack_ok ? "hers again (ok)" : "NOT restored");
        if (!pack_ok) Log("[kit] guest:   her pack still missing %s; the host's still on her %s", miss, over);
    }
    if (ok) {
        Log("[kit] guest: after the restore (load #%u, +%.1f s): her Sam carries %d piece(s); her kit %d piece(s): %s; %d surplus kept (ok)", g_verify.serial,
            (now - g_verify.t0) / 1000.0, total, have.pieces, s, d.extra_pieces);
        g_verify = VerifyState{};
        return;
    }
    char miss[300], over[300];
    K::Summary(d.add, d.n_add, miss, sizeof(miss));
    K::Summary(d.remove, d.n_remove, over, sizeof(over));
    if (g_verify.round == 1) {
        Log("[kit] guest: after the restore (load #%u, +%.1f s): not yet: missing %s; surplus %s; again in %.1f s", g_verify.serial,
            (now - g_verify.t0) / 1000.0, miss, over, kVerify2Ms / 1000.0);
        g_verify.round = 2;
        g_verify.at = now + kVerify2Ms;
        return;
    }
    Log("[kit] guest: after the restore (load #%u, +%.1f s): her kit is NOT restored: missing %s; surplus %s (her Sam: %s)", g_verify.serial,
        (now - g_verify.t0) / 1000.0, miss, over, s);
    g_verify = VerifyState{};
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_mode = K::ModeOf(cfg.guest_kit);
    g_dev = cfg.dev_tools || automation::Enabled();
    if (g_role == 0) return;
    // the redirect is checked again at each pass (automation::SavesRedirected); here the role, host_save and the switch
    const char* off = K::Gate(g_role, cfg.host_save, true, g_mode);
    g_on = off == nullptr;
    if (g_on) Log("[kit] guest: her own kit across loads of the host's save: %s (guest_kit=%d)", K::ModeName(g_mode), cfg.guest_kit);
    g_keep_pack = g_on && cfg.follow_keep_pack;  // GitHub issue #37
    if (g_role == 2)
        Log("[kit] guest: her own pack across loads (issue #37, follow_keep_pack=%d): %s", cfg.follow_keep_pack ? 1 : 0,
            g_keep_pack ? "on (her own cargo and materials back after a load of the host's save, his removed)"
            : !cfg.follow_keep_pack ? "off (the load's copy of his pack stays, as before)"
                                    : "off (her kit is not kept: guest_kit)");
    else Log("[kit] %s: her kit is not kept across loads: %s", g_role == 1 ? "host" : "guest", off);
}

void Tick(double now_ms) noexcept {
    if (!g_on) return;
    g_now = now_ms;
    const bool ready = coop::Active() && coop::WorldReady(nullptr);
    const std::uint32_t serial = coop::LocalWorldSerial();
    if (g_job.active && (!ready || serial != g_job.serial)) {
        Log("[kit] guest: load #%u: the world changed before the restore finished: %d of %d given; the next load's pass compares again", g_job.serial,
            g_job.sent, g_job.n);
        g_added += static_cast<unsigned>(g_job.sent);
        g_job = Job{};
    }
    if (g_verify.at > 0 && (!ready || serial != g_verify.serial)) g_verify = VerifyState{};
    if (cargorules::LoadPassDue(g_watch, ready, serial, now_ms, kSettleMs)) {
        g_pass_due = true;
        g_pass_serial = serial;
        g_pass_since = now_ms;
        g_pass_tries = 0;
        g_pass_retry_at = 0;
        g_job = Job{};
        g_verify = VerifyState{};
    }
    if (!ready) {
        g_empty = K::EmptyWatch{};
        return;
    }
    {
        std::uint64_t cur = 0, req = 0;
        const bool ok = game::ReadGameState(&cur, &req);
        K::EmptyStep(g_empty, now_ms, ok, cur | req);
    }
    // round 19 (B1): no kit pass (its DeleteBaggage) and no gives while a screen that lists cargo, a cutscene or a load is up;
    // that time does not count toward kStripWaitMs (else the 20 s fallback would run the pass inside the terminal)
    const char* blk_why = nullptr;
    if ((g_pass_due || g_job.active) && cargostrip::BagEditBlocked(true, &blk_why)) {
        if (g_pass_due && g_blk_at >= 0) g_pass_since += now_ms - g_blk_at;
        g_blk_at = now_ms;
        if (g_pass_due && g_blk_told != serial) {
            g_blk_told = serial;
            Log("[kit] guest: load #%u: the kit pass waits: %s", serial, blk_why ? blk_why : "?");
        }
        return;
    }
    g_blk_at = -1;
    if (g_pass_due) {
        if (serial != g_pass_serial) {
            g_pass_due = false;  // a newer load: its own pass comes
        } else if (now_ms >= g_pass_retry_at) {
            const bool settled = cargostrip::PassSettled(serial);
            if (!settled && now_ms - g_pass_since < kStripWaitMs) return;
            // r15 (B4, critique 29): her pack's customization goes on first: its capacity recompute (bit 4) would move or delete the
            // grenades this pass puts back. 10 s at most (gstaterules::bp::KitWaits), then the pass runs anyway (logged).
            const bool pack_busy = gstate::PackBusy(serial);
            if (gstaterules::bp::KitWaits(pack_busy, now_ms - g_pass_since)) {
                if (g_pack_wait_told != serial) Log("[kit] guest: load #%u: her pass waits for her pack's customization to go on first", serial);
                g_pack_wait_told = serial;
                return;
            }
            if (pack_busy) Log("[kit] guest: load #%u: her pack's customization is still not on after %.0f s: her pass runs now", serial, (now_ms - g_pass_since) / 1000.0);
            else if (g_pack_wait_told == serial) Log("[kit] guest: load #%u: her pack's customization is done: her pass runs", serial), g_pack_wait_told = 0;
            g_pass_due = false;
            Pass(now_ms, settled ? "her world ready, G50's strip settled" : "her world ready, G50's strip NOT settled after 20 s");
        }
        return;
    }
    if (g_job.active) {
        JobTick(now_ms);
        return;
    }
    if (g_verify.at > 0) {
        if (now_ms >= g_verify.at) Verify(now_ms);
        return;
    }
    if (g_repass && g_watch.any && g_watch.done == serial) {  // round 50 (r14): a seed came during this world's pass
        g_repass = false;
        g_pass_due = true, g_pass_serial = serial, g_pass_since = now_ms, g_pass_tries = 0, g_pass_retry_at = 0;
        return;
    }
    if (Steady(serial) && now_ms >= g_next_snap) {
        g_next_snap = now_ms + kSnapEveryMs;
        Snapshot(now_ms, serial, nullptr);
    }
}

void LoadLost() noexcept {
    if (!g_on) return;
    g_lost = true;
    g_lost_serial = coop::LocalWorldSerial();
    Log("[kit] guest: that load was not seen to reach the world: what her Sam holds until the next load is not taken as hers (the snapshot from load #%u is "
        "kept: %d piece(s))",
        g_snap_serial, g_snap.pieces);
}

void BeforeLoad(const char* why) noexcept {
    if (!g_on) return;
    const std::uint32_t serial = coop::LocalWorldSerial();
    char w[96];
    std::snprintf(w, sizeof(w), "before the load (%s)", why && why[0] ? why : "a host save");
    if (!Steady(serial)) {
        Log("[kit] guest: %s: this world's restore had not settled: the snapshot from load #%u is kept (%d piece(s))", w, g_snap_serial, g_snap.pieces);
        return;
    }
    Snapshot(g_now, serial, w);
}

bool Current(K::Kit* kit, K::Kit* pack, bool* steady) noexcept {
    if (!g_on || !g_have_snap) return false;
    if (kit) *kit = g_snap;
    if (pack) *pack = g_pack_snap;
    if (steady) *steady = AfterLoadDone(coop::LocalWorldSerial());
    return true;
}

bool AfterLoadDone(std::uint32_t serial) noexcept {
    return g_on && Steady(serial);
}

bool KeepsPack() noexcept { return g_keep_pack; }

void Seed(const K::Kit& kit, const K::Kit* pack, const char* why) noexcept {
    if (!g_on) return;
    const std::uint32_t serial = coop::LocalWorldSerial();
    g_snap = kit;
    g_snap.read = true;
    g_have_snap = true;
    g_snap_serial = serial;
    g_snap_at = g_now;
    g_pack_unset = pack == nullptr;
    if (pack && g_keep_pack) g_pack_snap = *pack;
    char s[400], ps[400];
    K::Summary(g_snap, s, sizeof(s));
    K::PackSummary(pack ? *pack : K::Kit{}, ps, sizeof(ps));
    const bool ran = g_watch.any && g_watch.done == serial;
    const bool busy = g_pass_due || g_job.active || g_verify.at > 0;
    Log("[kit] guest: seeded from %s (load #%u): her kit %d piece(s): %s; her pack %s%s; %s", why ? why : "?", serial, g_snap.pieces, s,
        pack ? "" : "not seeded (this world's stays)", pack ? ps : "",
        !ran ? "this world's after-load pass puts it back" : busy ? "this world's pass runs: again after it" : "the after-load pass runs again now");
    if (ran && busy && !g_pass_due) g_repass = true;
    else if (ran && !busy) g_pass_due = true, g_pass_serial = serial, g_pass_since = g_now, g_pass_tries = 0, g_pass_retry_at = 0;
}

void GivenAway(std::uint32_t code) noexcept {
    if (!g_on || !g_have_snap) return;
    K::Kit have, have_pack;
    if (!ReadKit(&have, nullptr, nullptr, nullptr, &have_pack)) {
        Log("[kit] guest: NameCode 0x%08X went to the host: her Sam not read, her snapshot is left as it is", code);
        return;
    }
    const bool kit = K::ForgetGiven(g_snap, have, code);
    const bool pack = g_keep_pack && K::ForgetGiven(g_pack_snap, have_pack, code);
    Log("[kit] guest: NameCode 0x%08X went to the host (he picked up the real piece for her drop): %s (snapshot now %d kit / %d pack piece(s))", code,
        kit ? "one out of her kit snapshot" : pack ? "one out of her pack snapshot" : "her snapshot already follows her drop", g_snap.pieces, g_pack_snap.pieces);
}

bool GiveToSam(std::uint32_t code, const char** why) noexcept {
    if (why) *why = nullptr;
    Check();
    if (!g_give_ok) {
        if (why) *why = "the CreateAndAddBaggageToPlayer byte checks failed";
        return false;
    }
    if (!mem::Q(A(kBagMgrGlobal))) {
        if (why) *why = "no baggage manager (not in a world)";
        return false;
    }
    if (!Known(code)) {
        if (why) *why = "the game's baggage list does not know this NameCode";
        return false;
    }
    if (!CallGive(code, kSlotSam)) {
        ++g_faults;
        if (why) *why = "the CreateAndAddBaggageToPlayer call faulted";
        return false;
    }
    return true;
}

// r16 (B1, cargo_hold_keep): the pick-up by baggage index, dev_cargo's (dev_tools.cpp, the same byte signatures): the script
// export AddBaggageToPlayerByGameActorId(id, u8 slot, GGUUID*, u8 flags) (thunk 0x142CD1360 -> 0x142CD6400) pushes a type 1 request
// (+8 the id, +0xC 0 = the player holder, the slot) onto the manager's request array; the manager's update finds the piece by the
// id's low 13 bits (0x142C95B2B) and adds it to Sam when its +0x21 is 1, 2 or 8. No distance limit in the request itself.
namespace {
constexpr std::uintptr_t kTakeThunk = 0x142CD1360, kTakeBody = 0x142CD6400, kTakeReq = 0x142CD6462, kTakeMgrLoad = 0x142CD647F, kTakeConsume = 0x142C95B2B;
// clang-format off
constexpr Site kTakeSites[] = {
    {kTakeThunk,   "E9 9B 50 00 00", "AddBaggageToPlayerByGameActorId export thunk"},
    {kTakeBody,    "4C 8B DC 48 81 EC E8 00 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4", "AddBaggageToPlayerByGameActorId body"},
    {kTakeReq,     "89 4C 24 48 B9 0C 00 00 00 0F B6 C2 48 8D 54 24 40 0F 45 C8 C6 44 24 40 01 88 4C 24 50 48 8B 0D ?? ?? ?? ?? 41 0F B6 C1 48 81 C1 F0 D9 46 00 C7 44 24 4C 00 00 00 00",
                   "AddBaggageToPlayerByGameActorId: the type 1 request (+8 the id, +0xC 0, the slot)"},
    {kTakeConsume, "41 8B 47 08 3D FF FF 1F 00 0F 84 ?? ?? ?? ?? 25 FF 1F 00 00 48 8D 0C C0 48 C1 E1 06 49 03 CE 80 79 41 00",
                   "baggage request consumer: the piece by the id's low 13 bits"},
};
// clang-format on
int g_take_checked = 0;  // 0 not yet, 1 ok, -1 failed
bool CallTake(std::uint32_t idx, std::uint8_t slot) noexcept {
    __try {
        const std::uint64_t zero[2] = {};
        reinterpret_cast<void (*)(std::uint32_t, std::uint8_t, const std::uint64_t*, std::uint8_t)>(A(kTakeThunk))(idx, slot, zero, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace

bool TakeToSam(std::uint32_t idx, const char** why) noexcept {
    if (why) *why = nullptr;
    if (!g_take_checked) {
        int ok = 0, total = 0;
        for (const Site& s : kTakeSites) {
            ++total;
            if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
            else Log("[kit] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
        }
        total += 2;
        if (mem::RipTarget(A(kTakeThunk), 1, 5) == A(kTakeBody)) ++ok;
        else Log("[kit] byte check FAILED: the AddBaggageToPlayerByGameActorId thunk jumps to its body");
        if (mem::RipTarget(A(kTakeMgrLoad), 3, 7) == A(kBagMgrGlobal)) ++ok;
        else Log("[kit] byte check FAILED: AddBaggageToPlayerByGameActorId reads the baggage manager global");
        g_take_checked = ok == total ? 1 : -1;
        Log("[kit] byte checks: AddBaggageToPlayerByGameActorId (the take by index, cargo_hold_keep) %d/%d (%s)", ok, total,
            g_take_checked > 0 ? "ok" : "OFF: nothing is taken back by index");
    }
    if (g_take_checked < 0) {
        if (why) *why = "the AddBaggageToPlayerByGameActorId byte checks failed";
        return false;
    }
    if (!mem::Q(A(kBagMgrGlobal))) {
        if (why) *why = "no baggage manager (not in a world)";
        return false;
    }
    if (idx >= 7832) {
        if (why) *why = "not a baggage index";
        return false;
    }
    if (!CallTake(idx, kSlotSam)) {
        ++g_faults;
        g_take_checked = -1;
        if (why) *why = "the AddBaggageToPlayerByGameActorId call faulted (off for this run)";
        return false;
    }
    return true;
}

bool Enabled() noexcept { return g_on; }

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        Check();
        K::Kit k;
        int total = 0;
        const bool rd = ReadKit(&k, nullptr, nullptr, &total);
        char s[400], snap[400];
        K::Summary(k, s, sizeof(s));
        K::Summary(g_snap, snap, sizeof(snap));
        Log("[kit] status (%s): guest_kit=%d (%s), add path %s; %u pass(es): %u added, %u removed, %u surplus kept, %u fault(s); snapshot %s (load #%u): "
            "%d piece(s): %s",
            g_role == 2 ? (g_on ? "guest" : "guest, off") : g_role == 1 ? "host" : "solo", static_cast<int>(g_mode), K::ModeName(g_mode),
            g_give_ok ? "ok" : "OFF", g_passes, g_added, g_removed, g_kept, g_faults, g_have_snap ? "taken" : "none", g_snap_serial, g_snap.pieces, snap);
        if (!rd) return std::snprintf(msg, cap, "guest_kit: Sam's pieces not read"), true;
        Log("[kit] census: Sam carries %d piece(s); her kit %d piece(s): %s; other pieces %d", total, k.pieces, s, k.other);
        if (g_keep_pack) {  // GitHub issue #37
            K::Kit pk, kk;
            char ps[400], snap_ps[400];
            ReadKit(&kk, nullptr, nullptr, nullptr, &pk);
            K::PackSummary(pk, ps, sizeof(ps));
            K::PackSummary(g_pack_snap, snap_ps, sizeof(snap_ps));
            Log("[kit] census: her pack %d piece(s): %s; pack snapshot %d piece(s): %s; %u added, %u removed so far", pk.pieces, ps, g_pack_snap.pieces, snap_ps,
                g_pack_added, g_pack_removed);
        }
        return std::snprintf(msg, cap, "guest_kit: Sam carries %d piece(s), kit %d", total, k.pieces), true;
    }
    if (op != 1 && op != 2) return std::snprintf(msg, cap, "guest_kit: 0 status + census; 1 snapshot now; 2 the after-load pass now (guest)"), false;
    if (!g_on) return std::snprintf(msg, cap, "guest_kit %d: a host_save=1 guest with guest_kit=1|2 only", op), false;
    if (!g_dev) return std::snprintf(msg, cap, "guest_kit %d: dev_tools=1 or a hidden run only", op), false;
    if (!coop::Active() || !coop::WorldReady(nullptr)) return std::snprintf(msg, cap, "guest_kit %d: not in the host's world", op), false;
    const std::uint32_t serial = coop::LocalWorldSerial();
    if (op == 1) {
        Snapshot(g_now, serial, "(debug action)");
        return std::snprintf(msg, cap, "guest_kit: snapshot %d piece(s)", g_snap.pieces), true;
    }
    if (g_job.active || g_pass_due) return std::snprintf(msg, cap, "guest_kit 2: a pass is running"), false;
    Pass(g_now, "debug action");
    return std::snprintf(msg, cap, "guest_kit: pass #%u ran", g_passes), true;
}

}  // namespace st::guestkit
