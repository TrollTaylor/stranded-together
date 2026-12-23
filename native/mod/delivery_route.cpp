// r23: the game's route recorder: the guard on its compaction and the erase of a lost job's route (delivery_route.hpp).
#include "delivery_route.hpp"

#include <windows.h>

#include <atomic>
#include <cstdlib>

#include "MinHook.h"
#include "delivery_route_rules.hpp"
#include "log.hpp"
#include "partner_source.hpp"

namespace st::route {
namespace {
namespace R = routerules;
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// The recorder P = [holder], holder = [[DSMissionSystem 0x147C0AFF8] + 8] + 0x28 (read from the callers 0x1433A5030 and 0x1433469A0):
// +0 its SRW lock, +0x48 the entries (i32 count, i32 capacity, +0x50 the array, 0x18 each: delivery_route_rules.hpp Entry), +0x58 the
// nodes (i32 count, i32 capacity, +0x60 the array, 0x20 each), +0x68 the callbacks {fn, order key} its next job runs. Everybody
// but the job takes the lock AND waits for the job first: the job owns the arrays while it runs, and must never take the lock.
constexpr std::uintptr_t kMissionSystem = 0x147C0AFF8, kMsHolder = 8, kHolder = 0x28;
constexpr std::uintptr_t kEntries = 0x48, kQueue = 0x68;
constexpr std::uintptr_t kCompact = 0x143409F20, kCompactCall = 0x143410977;  // void (arrays = P + 0x48); its only call, in the erase
constexpr const char* kCompactSig = "40 53 55 56 41 54 41 56 48 83 EC 40 4C 8B 49 08 48 8B D9 48 63 01 48 8D 14 40 4D 8D 14 D1";
constexpr const char* kCompactCallSig = "E8 A4 95 FF FF";
// void (holder, order*): queues the erase of the order's route; it reads the order's key (+0x38) and nothing else of it
constexpr std::uintptr_t kErase = 0x14340A3C0;
constexpr const char* kEraseSig = "48 83 EC 38 48 85 D2 74 4F 48 89 5C 24 40 48 8B 5A 38 48 89 7C 24 30 48 8B 39 48 8B CF";
// the dev plant only: the queue's push, the job's callbacks add and erase
constexpr std::uintptr_t kPush = 0x141A31A50, kAddCb = 0x1433FE220, kEraseCb = 0x1434108E0;
constexpr const char* kPushSig = "48 89 5C 24 20 41 56 48 83 EC 20 48 89 7C 24 40 48 8B D9 8B 39 4C 8B F2 48 8B 49 08";
constexpr const char* kAddSig = "40 53 48 83 EC 40 4C 63 11 45 33 C0 4C 8B CA 48 8B D9 45 85 D2 7E 24 48 8B 41 08 41 8B D0";
constexpr const char* kEraseCbSig = "40 53 48 83 EC 30 4C 63 11 45 33 C9 48 8B D9 45 85 D2 0F 8E 89 00 00 00 48 89 7C 24 48";

using FnCompact = void (*)(std::uintptr_t);
using FnErase = void (*)(std::uintptr_t, std::uintptr_t);
struct Cb {
    std::uintptr_t fn;
    std::uint64_t key;
};
using FnPush = int (*)(std::uintptr_t, const Cb*);
FnCompact o_compact = nullptr;

struct Head {  // the arrays' head at P + 0x48
    std::int32_t n = 0, cap = 0;
    std::uintptr_t entries = 0;
    std::int32_t nodes = 0, nodes_cap = 0;
    std::uintptr_t node_data = 0;
};
static_assert(sizeof(Head) == 0x20);

std::atomic<bool> g_guard{true}, g_erase{true};
bool g_hook = false;
int g_erase_ok = -1;  // -1 not checked, 0 off (byte check or a fault), 1 ok
// written on the Worker (one job at a time), read by the tick; g_acts is raised last
std::atomic<unsigned> g_acts{0}, g_dropped{0}, g_bad{0}, g_odd{0}, g_failed{0};
std::atomic<std::uint64_t> g_key{0};
std::atomic<std::int32_t> g_begin{0}, g_end{0}, g_nodes{0}, g_kept{0}, g_odd_n{0}, g_odd_nodes{0};

bool Write(std::uintptr_t a, const void* p, std::size_t n) noexcept {
    SIZE_T put = 0;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(a), p, n, &put) && put == n;
}

// The Worker, inside the recorder's job: no lock, no log, no game call.
void HealArrays(std::uintptr_t arrays) noexcept {
    Head h;
    if (!arrays || !mem::Rd(arrays, h) || h.n == 0) return;
    if (!R::CountsOk(h.n, h.nodes) || !h.entries) {
        g_odd_n = h.n, g_odd_nodes = h.nodes, ++g_odd;
        return;
    }
    R::Entry few[64];
    const std::size_t bytes = sizeof(R::Entry) * static_cast<std::size_t>(h.n);
    R::Entry* e = h.n <= 64 ? few : static_cast<R::Entry*>(std::malloc(bytes));
    if (!e) return;
    if (mem::Read(h.entries, e, bytes)) {
        const R::Heal r = R::HealRanges(e, h.n, h.nodes);
        if (r.changed) {
            // the entries first, in one write: a failed one leaves the arrays as they were
            const bool ok = (r.kept == 0 || Write(h.entries, e, sizeof(R::Entry) * static_cast<std::size_t>(r.kept))) &&
                            (r.kept == h.n || Write(arrays, &r.kept, sizeof(r.kept)));
            if (ok) {
                g_key = r.first.key, g_begin = r.first.begin, g_end = r.first.end, g_nodes = h.nodes, g_kept = r.kept;
                g_dropped += r.dropped, g_bad += r.out_of_range;
                ++g_acts;
            } else {
                ++g_failed;
            }
        }
    }
    if (e != few) std::free(e);
}
void H_Compact(std::uintptr_t arrays) {
    if (g_guard) HealArrays(arrays);
    o_compact(arrays);
}

std::uintptr_t Holder() noexcept {
    const std::uintptr_t ms = mem::Q(A(kMissionSystem)), x = ms ? mem::Q(ms + kMsHolder) : 0, holder = x ? mem::Q(x + kHolder) : 0;
    return holder && mem::Q(holder) ? holder : 0;
}
bool EraseRaw(std::uintptr_t holder, std::uintptr_t order) noexcept {
    __try {
        reinterpret_cast<FnErase>(A(kErase))(holder, order);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------- the dev plant (control runs)
std::atomic<std::int32_t> g_plant{0};
// One of the job's callbacks, ours: `key`'s entry gets the planted range and is closed.
void PlantCb(std::uintptr_t arrays, std::uint64_t key) {
    Head h;
    if (!mem::Rd(arrays, h) || !R::CountsOk(h.n, h.nodes)) return;
    for (std::int32_t i = 0; i < h.n; ++i) {
        const std::uintptr_t at = h.entries + sizeof(R::Entry) * static_cast<unsigned>(i);
        R::Entry e;
        if (!mem::Rd(at, e) || e.key != key) continue;
        e.begin = e.end = g_plant, e.closed = 1;
        Write(at, &e, sizeof(e));
        return;
    }
}
bool PushRaw(std::uintptr_t p, const Cb* cb, unsigned n) noexcept {
    bool ok = true;
    AcquireSRWLockExclusive(reinterpret_cast<PSRWLOCK>(p));
    __try {
        for (unsigned i = 0; i < n; ++i) reinterpret_cast<FnPush>(A(kPush))(p + kQueue, &cb[i]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    ReleaseSRWLockExclusive(reinterpret_cast<PSRWLOCK>(p));
    return ok;
}
}  // namespace

void Install() noexcept {
    if (!mem::CodeMatches(A(kCompact), kCompactSig) || !mem::CodeMatches(A(kCompactCall), kCompactCallSig)) {
        Log("[route] the route recorder's compaction 0x143409F20: byte check FAILED: the guard is OFF");
        return;
    }
    void* target = reinterpret_cast<void*>(A(kCompact));
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&H_Compact), reinterpret_cast<void**>(&o_compact));
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
        Log("[route] the detour on the route recorder's compaction 0x143409F20 failed (%s): the guard is OFF", MH_StatusToString(st));
        return;
    }
    g_hook = true;
    Log("[route] guard on (2/2 byte checks ok): an order's route range outside the recorder's list is put in order before the game reads through it");
}

void Tick() noexcept {
    static unsigned acts = 0, odd = 0, failed = 0;
    if (const unsigned a = g_acts; a != acts) {
        acts = a;
        if (a <= 50)
            Log("[route] guard: act %u: order 0x%llX's route range [%d, %d) of %d node(s) was empty or outside the list (the crash at ds.exe+0x3409FEB comes from such a "
                "range); so far %u empty closed route(s) left out, %u range(s) outside the list; %d route(s) stay",
                a, static_cast<unsigned long long>(g_key.load()), g_begin.load(), g_end.load(), g_nodes.load(), g_dropped.load(), g_bad.load(), g_kept.load());
    }
    if (const unsigned o = g_odd; o != odd) {
        odd = o;
        if (o <= 10) Log("[route] guard: the recorder's counts look wrong (%d route(s), %d node(s)): nothing changed (%u time(s))", g_odd_n.load(), g_odd_nodes.load(), o);
    }
    if (const unsigned f = g_failed; f != failed) {
        failed = f;
        if (f <= 10) Log("[route] guard: a write FAILED: the game's own list stays (%u time(s))", f);
    }
}

bool Erase(std::uint64_t key) noexcept {
    if (!g_erase || !key) return false;
    if (g_erase_ok < 0) {
        g_erase_ok = mem::CodeMatches(A(kErase), kEraseSig) ? 1 : 0;
        if (!g_erase_ok) Log("[route] the route erase 0x14340A3C0: byte check FAILED: a lost job's route stays until the guard drops it");
    }
    const std::uintptr_t holder = g_erase_ok ? Holder() : 0;
    if (!holder) return false;
    alignas(8) std::uint8_t order[0x40] = {};
    *reinterpret_cast<std::uint64_t*>(order + 0x38) = key;
    if (EraseRaw(holder, reinterpret_cast<std::uintptr_t>(order))) return true;
    g_erase_ok = 0;  // it takes the recorder's lock: never again after a fault
    Log("[route] the route erase 0x14340A3C0 FAULTED (caught): not called again in this session");
    return false;
}

void Dump(const char* who) noexcept {
    const std::uintptr_t holder = Holder(), p = holder ? mem::Q(holder) : 0;
    Head h;
    if (!p || !mem::Rd(p + kEntries, h)) return Log("[route] %s: the route recorder was not read", who);
    Log("[route] %s: %d route(s), %d node(s) (guard %s, erase %s)", who, h.n, h.nodes, !g_hook ? "not installed" : g_guard ? "on" : "OFF (dev)", g_erase ? "on" : "OFF (dev)");
    for (std::int32_t i = 0; i < h.n && i < 64; ++i) {
        R::Entry e;
        if (!mem::Rd(h.entries + sizeof(R::Entry) * static_cast<unsigned>(i), e)) break;
        Log("[route] %s:   order 0x%llX: [%d, %d)%s%s", who, static_cast<unsigned long long>(e.key), e.begin, e.end, e.closed ? " closed" : " open",
            e.begin < 0 || e.end > h.nodes || e.begin > e.end ? " OUTSIDE" : e.begin == e.end ? " empty" : "");
    }
}

bool Plant(std::int32_t bad) noexcept {
    const std::uintptr_t holder = Holder(), p = holder ? mem::Q(holder) : 0;
    if (!p || !mem::CodeMatches(A(kPush), kPushSig) || !mem::CodeMatches(A(kAddCb), kAddSig) || !mem::CodeMatches(A(kEraseCb), kEraseCbSig)) return false;
    g_plant = bad;
    constexpr std::uint64_t kBad = 0x2000000000FFFF01ull, kGone = 0x2000000000FFFF02ull;  // lost-cargo keys no order has
    const Cb cb[] = {{A(kAddCb), kBad}, {A(kAddCb), kGone}, {reinterpret_cast<std::uintptr_t>(&PlantCb), kBad}, {A(kEraseCb), kGone}};
    return PushRaw(p, cb, 4);
}
void SetGuard(bool on) noexcept { g_guard = on; }
void SetErase(bool on) noexcept { g_erase = on; }

}  // namespace st::route
