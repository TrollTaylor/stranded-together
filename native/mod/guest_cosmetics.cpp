// GitHub issue #29: the guest's own cosmetics across loads of the host's save. See guest_cosmetics.hpp; the pure part (Gate,
// MakePlan, Refresh, Watch, Encode / Decode) is cosmetics_rules.hpp, unit-tested in tests/cosmetics_rules_tests.cpp.
#include "guest_cosmetics.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "coop_session.hpp"
#include "cosmetics_rules.hpp"
#include "game_api.hpp"
#include "log.hpp"
#include "partner_outfit.hpp"
#include "partner_source.hpp"
#include "suit_colour.hpp"
#include "suit_colour_math.hpp"
#include "wardrobe.hpp"

namespace st::guestcos {
namespace {
namespace mem = partner::mem;
namespace C = cosmetics;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- ds.exe
// The inventory update 0x1427EF... reads the accessory list: `lea rdi,[rsi+0x3816]` (the worn flag of entry 0: the list at
// +0x37F9, 0x40 a entry, the type at worn - 0x1D), then per type a 64-entry scan (`cmp byte [rax-0x1D],type; jne; cmp [rax],0`,
// `inc rdx; add rax,0x40; cmp rdx,0x40; jl`): GlassesA 0x0D at 0x1427F0FE6, the cap 0x0F at 0x1427F14B6. The cap colour is
// read from +0x4BE0 at 0x1427F18EB. The outfit bytes +0x4BDC..+0x4BE1 and the player / inventory checks: partner_outfit.cpp.
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {0x1427F0FD9, "48 8D BE 16 38 00 00",                   "inventory update: the accessory list's first worn flag (+0x3816)"},
    {0x1427F0FE6, "80 78 E3 0D 75 15 44 38 20",             "inventory update: GlassesA (0x0D) worn test (type at worn - 0x1D)"},
    {0x1427F1001, "48 FF C2 48 83 C0 40 48 83 FA 40 7C D8", "inventory update: 64 accessory entries of 0x40 bytes"},
    {0x1427F14B6, "80 78 E3 0F 75 19 44 38 20",             "inventory update: Cap (0x0F) worn test"},
    {0x1427F18EB, "0F B6 96 E0 4B 00 00",                   "inventory update: the cap colour (+0x4BE0)"},
};
// clang-format on
constexpr std::uintptr_t kInvOutfit = 0x4BDC;
constexpr std::uintptr_t kAccList = 0x37F9, kAccStride = 0x40, kAccWorn = 0x1D;
constexpr int kAccCount = 64;

// ---------------------------------------------------------------- state (game thread after Install)
bool g_on = false;
bool g_dev = false;
int g_role = 0;
C::Mode g_mode = C::Mode::off;
bool g_checked = false, g_sites_ok = false;
double g_now = 0;
std::wstring g_path;

C::Look g_snap;                 // her look (valid once taken or read from her file)
std::uint32_t g_world_skip = 0, g_world_skip_serial = 0;  // round 50 (r14): fields this world leaves alone (an earlier save's lock)
std::uint64_t g_snap_ft = 0;    // round 50 (r14, guest_state.cpp): when her look last changed (FILETIME; her file's write time)
std::uint32_t g_hold = 0;       // fields the last restore could not bring back (cosmetics_rules.hpp Refresh)
C::Look g_at_done;              // the world's look when that restore gave up
C::Watch g_watch;
suitcol::RewriteCap g_cap[C::kFields];
std::uint32_t g_cap_told = 0;
std::uint32_t g_key_serial = 0;
std::uintptr_t g_key_player = 0;
bool g_key_any = false;
bool g_ward_open = false;
bool g_read_told = false;
unsigned g_restores = 0, g_writes = 0, g_write_fails = 0, g_gave_up = 0, g_snaps = 0;

struct Entries {
    std::uint64_t of[C::kTypeCount] = {};  // bit e: entry e is of kTypes[i]
};

bool Check() {
    if (g_checked) return g_sites_ok;
    g_checked = true;
    int ok = 0, total = 0;
    for (const Site& s : kSites) {
        ++total;
        if (mem::CodeMatches(A(s.va), s.sig)) ++ok;
        else Log("[cosmetics] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
    }
    ++total;
    if (outfit::Available()) ++ok;
    else Log("[cosmetics] byte check FAILED: the outfit sites (partner_outfit.cpp: inventory +0x4BDC, the player's components)");
    g_sites_ok = ok == total;
    Log("[cosmetics] byte checks: the accessory list and the outfit bytes %d/%d (%s)", ok, total, g_sites_ok ? "ok" : "OFF: her look is not kept");
    return g_sites_ok;
}

// Her Sam's look now (fault-free reads). `ents` the accessory entries per cosmetic type.
bool ReadLook(std::uintptr_t inv, C::Look* out, Entries* ents) {
    if (!inv) return false;
    C::Look l;
    if (!mem::Read(inv + kInvOutfit, l.b, sizeof(l.b))) return false;
    static std::uint8_t blk[kAccCount * kAccStride];
    if (!mem::Read(inv + kAccList, blk, sizeof(blk))) return false;
    Entries e;
    for (int i = 0; i < kAccCount; ++i) {
        const std::uint8_t type = blk[i * kAccStride];
        const int t = C::TypeIndex(type);
        if (t < 0) continue;
        const std::uint16_t bit = static_cast<std::uint16_t>(1u << t);
        l.have |= bit;
        if (blk[i * kAccStride + kAccWorn]) l.worn |= bit;
        e.of[t] |= 1ull << i;
    }
    l.valid = true;
    *out = l;
    if (ents) *ents = e;
    return true;
}

bool WriteByte(std::uintptr_t addr, std::uint8_t v) {
    SIZE_T n = 0;
    return addr && WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(addr), &v, 1, &n) && n == 1;
}

std::uintptr_t LocalPlayer() {
    game::Entity* local = nullptr;
    if (!game::TryGetLocalPlayer(&local)) return 0;
    return reinterpret_cast<std::uintptr_t>(local);
}

void Save() {
    if (g_path.empty() || !g_snap.valid) return;
    char b[96];
    const int n = C::Encode(g_snap, b, sizeof(b));
    const HANDLE h = CreateFileW(g_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        Log("[cosmetics] guest: her look could not be remembered in her folder (error %lu)", GetLastError());
        return;
    }
    DWORD w = 0;
    WriteFile(h, b, static_cast<DWORD>(n > 0 ? n : 0), &w, nullptr);
    CloseHandle(h);
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    g_snap_ft = (static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

void Load() {
    if (g_path.empty()) return;
    char b[128] = {};
    DWORD got = 0;
    const HANDLE h = CreateFileW(g_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        Log("[cosmetics] guest: no remembered look yet (her first steady world's look is taken as hers)");
        return;
    }
    ReadFile(h, b, sizeof(b) - 1, &got, nullptr);
    FILETIME wt{};
    if (GetFileTime(h, nullptr, nullptr, &wt)) g_snap_ft = (static_cast<std::uint64_t>(wt.dwHighDateTime) << 32) | wt.dwLowDateTime;
    CloseHandle(h);
    C::Look l;
    char d[240];
    if (got && C::Decode(b, &l)) {
        g_snap = l;
        Log("[cosmetics] guest: her remembered look: %s", C::Describe(l, d, sizeof(d)));
    } else {
        Log("[cosmetics] guest: her remembered look file is not readable: taken again from her first steady world");
    }
}

// The plan's writes into her Sam's inventory (one byte each, the type of an accessory entry checked again right before).
int WritePlan(const C::Plan& p, std::uintptr_t inv, const Entries& e, double now) {
    int done = 0;
    for (int k = 0; k < p.n; ++k) {
        const int f = p.w[k].field;
        if (!g_cap[f].Allow(now)) {
            if (!(g_cap_told & (1u << f))) {
                g_cap_told |= 1u << f;
                Log("[cosmetics] guest: %s was put back more than %d times in %.0f s: not written again in this world (the game keeps setting it)",
                    C::FieldName(f), suitcol::RewriteCap::kMax, suitcol::RewriteCap::kWindowMs / 1000.0);
            }
            continue;
        }
        bool ok = false;
        if (f < C::kBytes) {
            ok = WriteByte(inv + kInvOutfit + static_cast<unsigned>(f), p.w[k].value);
        } else {
            const int t = f - C::kBytes;
            const std::uint8_t want_type = C::kTypes[t];
            ok = true;
            bool any = false;
            for (int i = 0; i < kAccCount; ++i) {
                if (!(e.of[t] & (1ull << i))) continue;
                const std::uintptr_t ent = inv + kAccList + kAccStride * static_cast<unsigned>(i);
                std::uint8_t type = 0;
                if (!mem::Rd(ent, type) || type != want_type) {
                    ok = false;
                    continue;
                }
                any = true;
                ok = WriteByte(ent + kAccWorn, p.w[k].value) && ok;
                if (p.w[k].value) break;  // put on: the first entry of the type; taken off: every one
            }
            ok = ok && any;
        }
        if (ok) ++done, ++g_writes;
        else ++g_write_fails;
    }
    return done;
}

// The restore of round `round` (1 the first; then the checks) for this world. Ends the watch's restoring phase when nothing is
// left to write or the rounds ran out.
void Restore(std::uintptr_t p, bool from_command) {
    const std::uintptr_t inv = outfit::LocalInventory(p);
    C::Look cur;
    Entries ents;
    char d[240], s[240], pl[300];
    if (!ReadLook(inv, &cur, &ents)) {
        if (!g_read_told) Log("[cosmetics] guest: world #%u: her Sam's look not read (the player or its inventory does not check out): nothing written", g_key_serial);
        g_read_told = true;
        g_watch.Done(g_now);
        return;
    }
    g_read_told = false;
    const int round = from_command ? 1 : g_watch.round;
    const std::uint32_t wskip = g_world_skip_serial == g_key_serial ? g_world_skip : 0u;  // round 50 (r14): not unlocked in this world
    if (!g_snap.valid) {
        g_hold = 0;
        C::Refresh(g_snap, cur, g_hold, g_at_done);
        Save();
        Log("[cosmetics] guest: world #%u: no look of hers yet: this world's is taken as hers: %s", g_key_serial, C::Describe(g_snap, d, sizeof(d)));
        g_watch.Done(g_now);
        return;
    }
    const std::uint32_t skip = (suitcol::GuestPickOn() ? C::kSuitMask : 0u) | wskip;
    const C::Plan plan = C::MakePlan(g_snap, cur, skip);
    char miss[160] = "";
    if (plan.missing) {
        char m[140];
        std::snprintf(miss, sizeof(miss), "; not in this world's accessory list: %s (not put on)", C::DescribeMask(plan.missing, m, sizeof(m)));
    }
    if (plan.n == 0) {
        if (round == 1)
            Log("[cosmetics] guest: world #%u: her look is this world's already: %s%s", g_key_serial, C::Describe(cur, d, sizeof(d)), miss);
        else
            Log("[cosmetics] guest: world #%u: after the restore (round %d): her look is back: %s%s (ok)", g_key_serial, round - 1,
                C::Describe(cur, d, sizeof(d)), miss);
        g_hold = wskip;  // round 50 (r14): a field this world has not unlocked stays hers in her snapshot
        if (wskip) g_at_done = cur;
        g_watch.Done(g_now);
        return;
    }
    std::uint32_t pmask = 0;
    for (int k = 0; k < plan.n; ++k) pmask |= 1u << plan.w[k].field;
    if (g_mode == C::Mode::log_only || (!from_command && round > C::Watch::kRounds)) {
        const bool control = g_mode == C::Mode::log_only;
        Log("[cosmetics] guest: world #%u: %s: %s differ%s; this world: %s; hers: %s%s", g_key_serial,
            control ? "guest_cosmetics=2 (logged only)" : "her look is NOT restored", C::DescribePlan(plan, pl, sizeof(pl)),
            control ? "" : " after 3 rounds (held: her snapshot keeps them)", C::Describe(cur, d, sizeof(d)), C::Describe(g_snap, s, sizeof(s)), miss);
        if (!control) ++g_gave_up;
        g_hold = pmask | wskip;
        g_at_done = cur;
        g_watch.Done(g_now);
        return;
    }
    if (round == 1) ++g_restores;
    const int n = WritePlan(plan, inv, ents, g_now);
    Log("[cosmetics] guest: world #%u: %s (round %d): %s: %d of %d written into her Sam's inventory (her sandbox only)%s; this world gave: %s",
        g_key_serial, from_command ? "restore (debug action)" : round == 1 ? "her look restored" : "her look written again", round,
        C::DescribePlan(plan, pl, sizeof(pl)), n, plan.n, miss, C::Describe(cur, d, sizeof(d)));
    if (from_command) g_watch.Done(g_now);
}

// Her look now becomes her snapshot (only while this world's restore is over). `why`: nullptr for the 2 s refresh (logged only
// when it changed).
void Snap(std::uintptr_t p, const char* why) {
    const std::uint32_t serial = coop::LocalWorldSerial();
    if (!g_watch.Steady(serial, p)) {
        char d[240];
        if (why) Log("[cosmetics] guest: snapshot (%s): this world's restore is not over: her look is kept: %s", why, C::Describe(g_snap, d, sizeof(d)));
        return;
    }
    C::Look cur;
    if (!ReadLook(outfit::LocalInventory(p), &cur, nullptr)) {
        if (why) Log("[cosmetics] guest: snapshot (%s): her Sam's look not read: kept", why);
        return;
    }
    const bool first = !g_snap.valid;
    const std::uint32_t held = g_hold;
    const std::uint32_t changed = C::Refresh(g_snap, cur, g_hold, g_at_done);
    ++g_snaps;
    char d[240], m[160];
    if (changed) {
        Save();
        Log("[cosmetics] guest: snapshot (%s): her look %s: %s (changed: %s)%s", why ? why : "2 s refresh", first ? "taken" : "changed",
            C::Describe(g_snap, d, sizeof(d)), C::DescribeMask(changed, m, sizeof(m)), held != g_hold ? "; a held field released (she changed it)" : "");
    } else if (why) {
        Log("[cosmetics] guest: snapshot (%s): her look: %s (unchanged)", why, C::Describe(g_snap, d, sizeof(d)));
    }
}

}  // namespace

void Install(const Config& cfg, const std::wstring& mod_dir) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_mode = C::ModeOf(cfg.guest_cosmetics);
    g_dev = cfg.dev_tools || automation::Enabled();
    if (g_role == 0) return;
    const char* off = C::Gate(g_role, cfg.host_save, true, g_mode);  // the redirect is checked at each tick
    g_on = off == nullptr;
    if (!g_on) {
        Log("[cosmetics] %s: her cosmetics are not kept across loads: %s", g_role == 1 ? "host" : "guest", off);
        return;
    }
    const std::wstring dir = automation::Enabled() ? automation::OutDir() : mod_dir;
    if (!dir.empty()) g_path = dir + L"\\guest_cosmetics.txt";
    Log("[cosmetics] guest: her own cosmetics across loads of the host's save: %s (guest_cosmetics=%d; glasses and cap colours, the suit colour%s, "
        "glasses / caps / hats worn)",
        C::ModeName(g_mode), cfg.guest_cosmetics, " unless Fragile's suit colour pick keeps it");
    Load();
}

void Tick(double now_ms) noexcept {
    if (!g_on) return;
    g_now = now_ms;
    if (!Check()) return;
    if (!automation::SavesRedirected()) return;  // never on a real save (the gate's backstop)
    const bool ready = coop::Active() && coop::WorldReady(nullptr);
    const std::uint32_t serial = coop::LocalWorldSerial();
    const std::uintptr_t p = ready ? LocalPlayer() : 0;
    wardrobe::State ws;
    const bool wr = wardrobe::Read(&ws);
    const bool busy = wr && ws.open == 1;
    if (g_ward_open && wr && ws.open == 0) g_watch.AskSnapshot(now_ms + 500);  // the wardrobe's close: her new look
    g_ward_open = busy;
    if (ready && p && (!g_key_any || serial != g_key_serial || p != g_key_player)) {
        g_key_any = true;
        g_key_serial = serial;
        g_key_player = p;
        for (suitcol::RewriteCap& c : g_cap) c.Reset();
        g_cap_told = 0;
    }
    switch (g_watch.Step(ready, serial, p, busy, now_ms)) {
        case C::Act::restore:
        case C::Act::verify:
            Restore(p, false);
            break;
        case C::Act::snapshot:
            Snap(p, nullptr);
            break;
        case C::Act::none:
            break;
    }
}

void BeforeLoad(const char* why) noexcept {
    if (!g_on || !g_sites_ok) return;
    char w[96];
    std::snprintf(w, sizeof(w), "before the load (%s)", why && why[0] ? why : "a host save");
    Snap(LocalPlayer(), w);
}

bool Current(C::Look* look, std::uint64_t* changed_ft) noexcept {
    if (!g_on || !g_snap.valid) return false;
    if (look) *look = g_snap;
    if (changed_ft) *changed_ft = g_snap_ft;
    return true;
}

void SkipThisWorld(std::uint32_t mask, const char* why) noexcept {
    if (!g_on) return;
    g_world_skip = mask;
    g_world_skip_serial = coop::LocalWorldSerial();
    if (!mask) return;
    char m[160];
    Log("[cosmetics] guest: world #%u: left as this world's (%s): %s", g_world_skip_serial, why ? why : "?", C::DescribeMask(mask, m, sizeof(m)));
    if (g_watch.phase == C::Watch::Phase::steady) g_watch = C::Watch{};  // this world's restore runs again with the mask
}

bool ReadNow(C::Look* look) noexcept {
    if (!g_on || !Check()) return false;
    return ReadLook(outfit::LocalInventory(LocalPlayer()), look, nullptr);
}

void Seed(const C::Look& look, std::uint64_t changed_ft, const char* why) noexcept {
    if (!g_on || !look.valid) return;
    char d[240];
    g_snap = look;
    g_hold = 0;
    Save();  // her own PC's file follows (the newer look)
    if (changed_ft) g_snap_ft = changed_ft;
    // this world's restore uses it: a restore already over runs again (a new round 1)
    const bool over = g_watch.phase == C::Watch::Phase::steady;
    if (over) g_watch = C::Watch{};
    Log("[cosmetics] guest: her look seeded from %s: %s%s", why ? why : "?", C::Describe(g_snap, d, sizeof(d)),
        over ? " (this world's restore runs again)" : "");
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    const std::uintptr_t p = LocalPlayer();
    if (op == 0) {
        Check();
        C::Look cur;
        const bool rd = g_sites_ok && ReadLook(outfit::LocalInventory(p), &cur, nullptr);
        char d[240], s[240], pl[300], h[160];
        const std::uint32_t skip = suitcol::GuestPickOn() ? C::kSuitMask : 0u;
        const C::Plan plan = C::MakePlan(g_snap, cur, skip);
        const char* phase = g_watch.phase == C::Watch::Phase::steady ? "steady" : g_watch.phase == C::Watch::Phase::restoring ? "restoring" : "waiting";
        Log("[cosmetics] status (%s): guest_cosmetics=%d (%s), sites %s; world #%u %s; %u restore(s), %u write(s) (%u failed), %u gave up, %u snapshot(s); "
            "held: %s",
            g_role == 2 ? (g_on ? "guest" : "guest, off") : g_role == 1 ? "host" : "solo", static_cast<int>(g_mode), C::ModeName(g_mode),
            g_sites_ok ? "ok" : "OFF", g_key_serial, phase, g_restores, g_writes, g_write_fails, g_gave_up, g_snaps, C::DescribeMask(g_hold, h, sizeof(h)));
        if (!rd) {
            std::snprintf(msg, cap, "guest_cosmetics: her Sam's look not read");
            Log("[cosmetics] %s", msg);
            return true;
        }
        Log("[cosmetics] now (read from her Sam's inventory): %s", C::Describe(cur, d, sizeof(d)));
        Log("[cosmetics] snapshot: %s", C::Describe(g_snap, s, sizeof(s)));
        if (g_snap.valid && plan.n == 0) Log("[cosmetics] now matches her snapshot%s: %s", skip ? " (the suit colour is Fragile's pick's)" : "", d);
        else if (g_snap.valid) Log("[cosmetics] now differs from her snapshot: %s", C::DescribePlan(plan, pl, sizeof(pl)));
        std::snprintf(msg, cap, "guest_cosmetics: %s", g_snap.valid ? (plan.n ? "differs from her snapshot" : "matches her snapshot") : "no snapshot");
        return true;
    }
    if (op != 1 && op != 2) return std::snprintf(msg, cap, "guest_cosmetics: 0 status; 1 snapshot now; 2 the restore now (guest)"), false;
    if (!g_on) return std::snprintf(msg, cap, "guest_cosmetics %d: a host_save=1 guest with guest_cosmetics=1|2 only", op), false;
    if (!g_dev) return std::snprintf(msg, cap, "guest_cosmetics %d: dev_tools=1 or a hidden run only", op), false;
    if (!Check() || !automation::SavesRedirected()) return std::snprintf(msg, cap, "guest_cosmetics %d: off (sites or redirect)", op), false;
    if (!coop::Active() || !coop::WorldReady(nullptr) || !p) return std::snprintf(msg, cap, "guest_cosmetics %d: not in the host's world", op), false;
    if (op == 1) {
        Snap(p, "debug action");
        return std::snprintf(msg, cap, "guest_cosmetics: snapshot"), true;
    }
    Restore(p, true);
    return std::snprintf(msg, cap, "guest_cosmetics: restore ran"), true;
}

}  // namespace st::guestcos
