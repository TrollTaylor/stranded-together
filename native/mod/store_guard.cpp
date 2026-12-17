// Round 43 (M9 G70 + G72 phase 1): the host_save=1 guest's lockers, postboxes, MULE posts and recycling refused in her sandbox
// (store_guard.hpp; the pure part in store_guard_rules.hpp; docs/coop-session.md "Lockers, posts and recycling").
#include "store_guard.hpp"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "MinHook.h"
#include "automation.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "game_api.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "ride_together.hpp"
#include "store_guard_rules.hpp"
#include "vehicle_cargo.hpp"

namespace st::storeguard {
namespace {
namespace S = sgrules;
namespace mem = partner::mem;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the game's cargo menu move (RE'd, round 43)
// 0x142D1A590 (list*, dst slot*, extra*) -> u32 reason: the cargo menu's (DSUIDeviceBaggageMenuFunction, its model [0x147BF5148])
// move of a list of pieces to a slot, 0 moved, 3 refused (its own early-outs: the model's +0x11B9 bit 6, an empty list, a MULE
// post as the destination, the player's state, a piece already there), else the core mover's reason (0x142CD34D0 -> 0x142CD2390).
// Only the menu calls it: its take / store / swap actions 0x14317F100 / 0x14317FBF0 / 0x1431822D0 / 0x143184AF0 through the
// single-piece wrapper 0x142D1A710, the swap 0x142CF6B00; the terminal's Recycle (its top menu's Top_Recycle, the screen
// 0x14341D180, and the cargo menu's own) moves the pieces onto the terminal shelf's TerminalShelfDonation slot (0x1E) the same
// way, and the terminal turns that shelf into materials when the menu closes (0x1433BBEA0, then the material upload 0x142C6D470).
// The list: +0 i32 n, +0x10 the pieces (DSBaggage2*, at most 7832). A slot: +0 its carrier type, +1 its slot type
// (EDSBaggage2CarrierType / SlotType; store_guard_rules.hpp). A piece: +0x90 the slot it lies in.
constexpr std::uintptr_t kMove = 0x142D1A590;
constexpr std::uintptr_t kSlotLookup = 0x142C52010;  // (carrier, u8 slot type) -> slot or 0 (partner_gear.cpp's)
constexpr std::uintptr_t kMgrGlobal = 0x147BF4968, kMenuModel = 0x147BF5148;
constexpr std::uintptr_t kListPieces = 0x10, kPieceSlot = 0x90, kModelShelf = 0x98;
// DSBaggage2 (handover.cpp's verified fields): [0x147BF4968] + 0x20 + i * 0x240; +0x21 the state, +0x28 the list item (+0x34
// NameCode). The local player's carrier: the entity's +0x54D0 component, its +0x50 carrier (partner_gear.cpp's).
constexpr std::uintptr_t kArray = 0x20, kStride = 0x240, kUse = 0x21, kItem = 0x28, kLiCode = 0x34, kPCarrier = 0x54D0, kCarrierObj = 0x50;
constexpr unsigned kBagMax = S::kListMax;

struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
};
// clang-format off
constexpr Site kSites[] = {
    {kMove, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 20 48 8B 05 ?? ?? ?? ?? 4D 8B E0 "
            "48 8B F2 4C 8B F9 F6 80 B9 11 00 00 40 0F 85 ?? ?? ?? ?? 83 39 00 75 07 33 C0 E9 ?? ?? ?? ?? 48 85 F6 0F 84 ?? ?? ?? ?? 80 3A 09",
     "the cargo menu's move 0x142D1A590"},
    {kSlotLookup, "48 8B 41 18 48 63 49 10 4C 8D 04 C8 49 3B C0 74 11 48 8B 08 38 51 01", "the carrier's slot lookup 0x142C52010"},
};
// clang-format on

using FnMove = std::uint64_t (*)(void*, void*, void*);
using FnSlot = std::uintptr_t (*)(std::uintptr_t, std::uint8_t);
FnMove o_move = nullptr;

// ---------------------------------------------------------------- state
int g_role = 0;  // 1 host, 2 guest
S::Gate g_gate = S::Gate::off_solo;
bool g_on = false, g_sites_ok = false;
// round 50 (r14) ride_cargo_guard: the carried passenger's moves refused (both games; the hook goes in for this alone on the host)
bool g_ride_cfg = false, g_ride_on = false, g_hooked = false;
unsigned g_ride_refused = 0, g_ride_lines = 0, g_ride_dev = 0;
S::RideMove g_ride_last = S::RideMove::none;
S::Counts g_counts;
S::Throttle g_throttle;
S::Verdict g_last;
unsigned g_logged = 0, g_dev_calls = 0;
bool g_fault_logged = false;

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}
double NowMs() { return link::NowMsPrecise(); }  // round 43 review fix: one clock (the tick's) in every M9 module
bool ValidState(std::uint8_t t) { return t && (static_cast<std::uint8_t>(t - 1) < 8 || t > 10); }  // handover.cpp's
std::uintptr_t Mgr() { return mem::Q(A(kMgrGlobal)); }
int IndexOf(std::uintptr_t mgr, std::uintptr_t bag) {
    if (!mgr || bag < mgr + kArray) return -1;
    const std::uintptr_t off = bag - (mgr + kArray);
    if (off % kStride || off / kStride >= kBagMax) return -1;
    return static_cast<int>(off / kStride);
}
std::uint32_t CodeOf(std::uintptr_t bag) {
    const std::uintptr_t li = bag ? mem::Q(bag + kItem) : 0;
    std::uint32_t c = 0;
    if (li) mem::Rd(li + kLiCode, c);
    return c;
}

// ---------------------------------------------------------------- the detour
struct MoveRead {
    S::Verdict v;
    S::Loc dst;
    std::int32_t n = 0;
    std::uintptr_t piece = 0;  // the piece that decided it (a take), else the first
};
// Every read of the game's list, pieces and slots here (the menu's own data; a bad pointer must not reach the game's VEH).
// r15 (B2, step 0): mem::Rd / mem::Q (ReadProcessMemory on our own process) instead of raw reads under __try: ds.exe's own VEH
// crash-reports a first-chance access violation even when SEH would catch it. False: a read failed (the game's own move then).
bool ReadMove(std::uintptr_t list, std::uintptr_t dst, MoveRead* out) noexcept {
    if (!mem::Rd(list, out->n)) return false;
    if (out->n <= 0 || out->n > static_cast<std::int32_t>(S::kListMax) || !dst) return true;
    if (!mem::Rd(dst, out->dst.carrier) || !mem::Rd(dst + 1, out->dst.slot)) return false;
    if (!mem::Rd(list + kListPieces, out->piece)) return false;
    out->v = S::Classify(nullptr, 0, out->dst);
    if (out->v.Refused()) return true;
    for (std::int32_t i = 0; i < out->n; ++i) {
        std::uintptr_t p = 0;
        if (!mem::Rd(list + kListPieces + static_cast<std::uintptr_t>(i) * sizeof(std::uintptr_t), p)) return false;
        if (!p) continue;
        std::uintptr_t s = 0;
        if (!mem::Rd(p + kPieceSlot, s)) return false;
        if (!s) continue;
        S::Loc at;
        if (!mem::Rd(s, at.carrier) || !mem::Rd(s + 1, at.slot)) return false;
        const S::Verdict v = S::Classify(&at, 1, out->dst);
        if (v.Refused()) {
            out->v = v, out->piece = p;
            return true;
        }
    }
    return true;
}

void PostLine(const char* line) {
    const bool q = nativeui::Post(line);
    ++g_counts.lines;
    Log("[store] %s: native info log: \"%s\"%s", RoleName(), line, q ? " (queued)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
}

void Refused(const MoveRead& m) {
    g_counts.Add(m.v.kind);
    g_last = m.v;
    const unsigned total = g_counts.Total();
    if (total <= 50 || total % 100 == 0) {
        const int idx = IndexOf(Mgr(), m.piece);
        Log("[store] guest: refused a %s (%s; %d piece(s), #%d NameCode 0x%08X; to carrier %u slot %u): nothing moved (%u refused: %u take, %u store, %u recycle)",
            S::KindName(m.v.kind), S::BoxName(m.v.box), m.n, idx, CodeOf(m.piece), m.dst.carrier, m.dst.slot, total, g_counts.take, g_counts.store, g_counts.recycle);
    }
    if (g_throttle.Allow(m.v, NowMs())) PostLine(S::Text(m.v));
}

// Round 50 (r14): the carried passenger's move read (the pieces' slots and the destination's carrier / slot type), fault-free.
struct RideRead {
    S::Loc src[8];
    std::size_t n_src = 0;
    S::Loc dst;
    std::int32_t n = 0;
    std::uintptr_t piece = 0;
};
bool ReadRide(std::uintptr_t list, std::uintptr_t dst, RideRead* out) noexcept {
    // mem::Rd (ReadProcessMemory on our own process): never raises, so the game's own VEH crash reporter never sees a fault here
    if (!mem::Rd(list, out->n)) return false;
    if (out->n <= 0 || out->n > static_cast<std::int32_t>(S::kListMax) || !dst) return true;
    if (!mem::Rd(dst, out->dst.carrier) || !mem::Rd(dst + 1, out->dst.slot)) return false;
    out->piece = mem::Q(list + kListPieces);
    for (std::int32_t i = 0; i < out->n && out->n_src < 8; ++i) {
        const std::uintptr_t p = mem::Q(list + kListPieces + static_cast<std::uintptr_t>(i) * sizeof(std::uintptr_t));
        const std::uintptr_t s = p ? mem::Q(p + kPieceSlot) : 0;
        if (!s) continue;
        S::Loc at;
        if (!mem::Rd(s, at.carrier) || !mem::Rd(s + 1, at.slot)) continue;
        out->src[out->n_src++] = at;
    }
    return true;
}
S::RideIn RideNow() noexcept {
    S::RideIn in;
    in.guard = g_ride_on;
    in.carried = g_ride_on && ride::Carried();
    return in;
}
S::RideMove RideVerdict(const RideRead& r) noexcept {
    if (r.n <= 0) return S::RideMove::none;
    return S::RideMoveOf(RideNow(), r.src, r.n_src, r.dst);
}
void RideRefused(const RideRead& r, S::RideMove m) {
    ++g_ride_refused;
    g_ride_last = m;
    if (g_ride_refused <= 50 || g_ride_refused % 100 == 0) {
        const int idx = IndexOf(Mgr(), r.piece);
        Log("[store] %s: ride guard: refused %s while carried as the passenger (%d piece(s), #%d NameCode 0x%08X from carrier %u slot %u; to carrier %u slot %u): "
            "nothing moved (%u refused)",
            RoleName(), S::RideMoveName(m), r.n, idx, CodeOf(r.piece), r.n_src ? r.src[0].carrier : 0u, r.n_src ? r.src[0].slot : 0u, r.dst.carrier, r.dst.slot,
            g_ride_refused);
    }
    const nativeui::PostVerdict pv = nativeui::PostFrom("ride-cargo", S::RideMoveText());
    if (pv == nativeui::PostVerdict::queued) ++g_ride_lines;
    if (pv != nativeui::PostVerdict::limited)
        Log("[store] %s: native info log: \"%s\" (%s)", RoleName(), S::RideMoveText(), nativeui::PostVerdictText(pv));
}

std::uint64_t H_Move(void* list, void* dst, void* extra) {
    if (g_ride_on && list && ride::Carried()) {  // round 50 (r14): first, on both games (the host has only this); read only while carried
        RideRead r;
        if (ReadRide(reinterpret_cast<std::uintptr_t>(list), reinterpret_cast<std::uintptr_t>(dst), &r)) {
            const S::RideMove m = RideVerdict(r);
            if (m != S::RideMove::none) {
                RideRefused(r, m);
                return S::kRefused;
            }
        }
    }
    if (g_on && list) {
        MoveRead m;
        if (!ReadMove(reinterpret_cast<std::uintptr_t>(list), reinterpret_cast<std::uintptr_t>(dst), &m)) {
            ++g_counts.faults;  // fail safe: the game's own move, as without the guard
            if (!g_fault_logged) g_fault_logged = true, Log("[store] guest: FAULT reading the cargo menu's move: this move left to the game (logged once)");
        } else if (m.v.Refused()) {
            Refused(m);
            return S::kRefused;
        }
    }
    // round 43 (G71): her load of a host-owned piece into his shared vehicle, or a take of his piece still in her copy of it
    if (list && vcargo::MoveCheck(reinterpret_cast<std::uintptr_t>(list), reinterpret_cast<std::uintptr_t>(dst))) return S::kRefused;
    return o_move(list, dst, extra);
}

bool Hook() {
    void* target = reinterpret_cast<void*>(A(kMove));
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&H_Move), reinterpret_cast<void**>(&o_move));
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) {
        if (st != MH_ERROR_ALREADY_CREATED) MH_RemoveHook(target);
        Log("[store] %s: the detour on the cargo menu's move 0x142D1A590 failed (%s): store guard and ride guard OFF", RoleName(), MH_StatusToString(st));
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- the census (read only)
struct Census {
    unsigned sam = 0, box[S::kBoxes] = {}, other = 0, faults = 0, on_mules = 0;  // on_mules: of the MULE box, on a MULE itself (carrier 8)
    std::uint32_t fp = S::kFnvSeed;
    // the first piece of each (for the dev op): on Sam, per box; one slot pointer per box and Sam's backpack slot
    std::uintptr_t first_sam = 0, first_box[S::kBoxes] = {}, slot_box[S::kBoxes] = {}, slot_sam_pack = 0;
    std::uintptr_t first_other = 0, first_mule_post = 0;  // a piece in a MULE post itself (carrier 9)
};
void TakeCensus(Census& c) {
    c = Census{};
    const std::uintptr_t mgr = Mgr();
    if (!mgr) return;
    for (unsigned i = 0; i < kBagMax; ++i) {
        const std::uintptr_t b = mgr + kArray + kStride * i;
        std::uint8_t use = 0;
        if (!mem::Rd(b + kUse, use) || !ValidState(use)) continue;
        const std::uintptr_t s = mem::Q(b + kPieceSlot);
        if (!s) continue;
        S::Loc at;
        if (!mem::Rd(s, at.carrier) || !mem::Rd(s + 1, at.slot)) {
            ++c.faults;
            continue;
        }
        const S::Box box = S::BoxOf(at);
        if (at.carrier == S::kCarSam) {
            ++c.sam;
            if (!c.first_sam) c.first_sam = b;
            if (at.slot == S::kSlotBackPack && !c.slot_sam_pack) c.slot_sam_pack = s;
        } else if (box != S::Box::none) {
            ++c.box[static_cast<unsigned>(box)];
            if (!c.first_box[static_cast<unsigned>(box)]) c.first_box[static_cast<unsigned>(box)] = b, c.slot_box[static_cast<unsigned>(box)] = s;
            if (at.carrier == S::kCarMule) ++c.on_mules;
            else if (at.carrier == S::kCarMulePost && !c.first_mule_post) c.first_mule_post = b;
            // only the private locker in the fingerprint: the shared locker, postboxes and MULE posts stream with the area (run
            // 20261205-014847: the host's MULE posts 262 -> 292 at the camp, nothing of his moved)
            if (box != S::Box::locker) continue;
        } else {
            ++c.other;
            if (!c.first_other && at.carrier == S::kCarGround) c.first_other = b;
            continue;  // not in the fingerprint (the ground and the world's other cargo change by themselves)
        }
        c.fp = S::Fnv(c.fp, i);
        c.fp = S::Fnv(c.fp, static_cast<std::uint32_t>(at.carrier) | static_cast<std::uint32_t>(at.slot) << 8);
        c.fp = S::Fnv(c.fp, static_cast<std::uint32_t>(s));
    }
}
Census g_first;
bool g_have_first = false;
void LogCensus(const Census& c, const char* when) {
    char cmp[96] = "";
    if (g_have_first)
        std::snprintf(cmp, sizeof(cmp), "; since the first census: %s", g_first.fp == c.fp && g_first.sam == c.sam && g_first.box[1] == c.box[1] ? "unchanged" : "CHANGED");
    Log("[store] %s: census%s: Sam %u, private locker %u, shared locker %u, postbox %u, MULE post %u, recycle shelf %u, donation shelf %u; "
        "other %u; %u of the MULE post count on MULEs themselves; fingerprint 0x%08X (Sam and private locker)%s%s",
        RoleName(), when, c.sam, c.box[1], c.box[2], c.box[3], c.box[4], c.box[5], c.box[6], c.other, c.on_mules, c.fp, cmp, c.faults ? " (some slots unreadable)" : "");
}

// ---------------------------------------------------------------- the dev op's move (through the detour)
bool CallSlot(std::uintptr_t car, std::uint8_t type, std::uintptr_t* out) noexcept {
    __try {
        *out = reinterpret_cast<FnSlot>(A(kSlotLookup))(car, type);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CallMove(void* list, void* dst, std::uint64_t* r) noexcept {
    __try {
        *r = reinterpret_cast<FnMove>(A(kMove))(list, dst, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// Sam's backpack slot from the local player's carrier (else 0).
std::uintptr_t SamPack() {
    game::Entity* e = nullptr;
    if (!game::TryGetLocalPlayer(&e) || !e) return 0;
    const std::uintptr_t comp = mem::Q(reinterpret_cast<std::uintptr_t>(e) + kPCarrier);
    const std::uintptr_t car = comp ? mem::Q(comp + kCarrierObj) : 0;
    std::uintptr_t s = 0;
    if (!car || !CallSlot(car, S::kSlotBackPack, &s) || !s) return 0;
    std::uint8_t c = 0, t = 0;
    return mem::Rd(s, c) && mem::Rd(s + 1, t) && c == S::kCarSam && t == S::kSlotBackPack ? s : 0;
}
// The terminal's recycle shelf: the menu model's shelf carrier (the last terminal's), else a piece's on it (else 0).
std::uintptr_t RecycleShelf(const Census& c) {
    const std::uintptr_t model = mem::Q(A(kMenuModel));
    const std::uintptr_t car = model ? mem::Q(model + kModelShelf) : 0;
    std::uintptr_t s = 0;
    if (car && CallSlot(car, S::kSlotShelfDonation, &s) && s) {
        std::uint8_t t = 0;
        if (mem::Rd(s + 1, t) && t == S::kSlotShelfDonation) return s;
    }
    return c.slot_box[static_cast<unsigned>(S::Box::recycle)];
}

#pragma pack(push, 8)
struct List {
    std::int32_t n = 0, cap = 0;
    std::uint64_t pad = 0;
    std::uintptr_t pieces[2] = {};
};
#pragma pack(pop)
static_assert(offsetof(List, pieces) == kListPieces, "the menu's list: the pieces at +0x10");

bool DevMove(int kind, char* msg, std::size_t cap) {
    if (g_role != 2) return Put(msg, cap, "store_guard 2: the guest only (the host's game is never touched)"), false;
    if (!g_on) return Put(msg, cap, "store_guard 2: the guard is %s", g_sites_ok || g_gate != S::Gate::on ? S::GateText(g_gate) : "OFF (byte checks)"), false;
    if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "store_guard 2: dev tools and redirected saves only"), false;
    if (!coop::WorldReady(nullptr)) return Put(msg, cap, "store_guard 2: not in the world"), false;
    Census before;
    TakeCensus(before);
    // stand-ins: a slot / piece of the kind wanted when this world has none now (the detour reads only their +0 / +1 / +0x90;
    // the game's move never runs for them: the detour refuses it first, checked below before the call)
    alignas(16) static std::uint8_t fake_slot[0x80];
    alignas(16) static std::uint8_t fake_piece[0x240];
    std::uintptr_t piece = 0, dst = 0;
    bool stand_piece = false, stand_dst = false;
    const char* what = "?";
    auto stand_slot = [&](std::uint8_t car, std::uint8_t type) {
        std::memset(fake_slot, 0, sizeof(fake_slot));
        fake_slot[0] = car, fake_slot[1] = type;
        return reinterpret_cast<std::uintptr_t>(fake_slot);
    };
    auto stand_in_piece = [&](std::uint8_t car, std::uint8_t type) {
        static std::uint8_t slot2[0x80];
        std::memset(slot2, 0, sizeof(slot2));
        slot2[0] = car, slot2[1] = type;
        std::memset(fake_piece, 0, sizeof(fake_piece));
        *reinterpret_cast<std::uintptr_t*>(fake_piece + kPieceSlot) = reinterpret_cast<std::uintptr_t>(slot2);
        stand_piece = true;
        return reinterpret_cast<std::uintptr_t>(fake_piece);
    };
    std::uintptr_t pack = SamPack();
    if (!pack) pack = before.slot_sam_pack;
    const unsigned kLocker = static_cast<unsigned>(S::Box::locker), kPost = static_cast<unsigned>(S::Box::post), kMule = static_cast<unsigned>(S::Box::mule);
    switch (kind) {
        case 1:
        case 4:
        case 5: {
            const unsigned b = kind == 1 ? kLocker : kind == 4 ? kPost : kMule;
            what = kind == 1 ? "a take from her private locker" : kind == 4 ? "a take from a postbox" : "a take from a MULE post";
            piece = kind == 5 && before.first_mule_post ? before.first_mule_post : before.first_box[b];  // a MULE post's own piece first
            if (!piece) piece = stand_in_piece(kind == 1 ? S::kCarTerminal : kind == 4 ? S::kCarPost : S::kCarMulePost, S::kSlotPrivate);
            dst = pack;
            if (!dst) dst = stand_slot(S::kCarSam, S::kSlotBackPack), stand_dst = true;
            break;
        }
        case 2:
            what = "a store into her private locker";
            piece = before.first_sam ? before.first_sam : before.first_other;
            if (!piece) piece = stand_in_piece(S::kCarSam, S::kSlotBackPack);
            dst = before.slot_box[kLocker];
            if (!dst) dst = stand_slot(S::kCarTerminal, S::kSlotPrivate), stand_dst = true;
            break;
        case 3:
            what = "a recycle (onto the terminal's recycle shelf)";
            piece = before.first_sam ? before.first_sam : before.first_box[kLocker];
            if (!piece) piece = stand_in_piece(S::kCarSam, S::kSlotBackPack);
            dst = RecycleShelf(before);
            if (!dst) dst = stand_slot(S::kCarTerminal, S::kSlotShelfDonation), stand_dst = true;
            break;
        default: return Put(msg, cap, "store_guard 2 <1 locker take | 2 locker store | 3 recycle | 4 postbox take | 5 MULE post take>"), false;
    }
    List list;
    list.n = 1, list.cap = 2, list.pieces[0] = piece;
    // the detour's own verdict first: the game's move is called only when the detour refuses it (nothing can move)
    MoveRead m;
    if (!ReadMove(reinterpret_cast<std::uintptr_t>(&list), dst, &m) || !m.v.Refused())
        return Put(msg, cap, "store_guard 2 %d: the move would not be refused (%s): not called", kind, S::KindName(m.v.kind)), false;
    const std::uintptr_t piece_slot = mem::Q(piece + kPieceSlot);
    S::Loc src;
    if (piece_slot) mem::Rd(piece_slot, src.carrier), mem::Rd(piece_slot + 1, src.slot);
    const int idx = stand_piece ? -1 : IndexOf(Mgr(), piece);
    Log("[store] guest: dev move %d: %s: %spiece #%d NameCode 0x%08X (carrier %u slot %u) -> %sslot (carrier %u slot %u) through the game's own menu move "
        "0x142D1A590",
        kind, what, stand_piece ? "a stand-in " : "", idx, stand_piece ? 0u : CodeOf(piece), src.carrier, src.slot, stand_dst ? "a stand-in " : "the real ",
        m.dst.carrier, m.dst.slot);
    std::uint64_t r = 0;
    ++g_dev_calls;
    const bool ok = CallMove(&list, reinterpret_cast<void*>(dst), &r);
    Census after;
    TakeCensus(after);
    const bool same_slot = mem::Q(piece + kPieceSlot) == piece_slot;
    Log("[store] guest: dev move %d: the game's move returned %llu%s (%s); the piece %s; census fingerprint 0x%08X -> 0x%08X (%s)", kind,
        static_cast<unsigned long long>(r), ok ? "" : " (FAULT)", r == S::kRefused ? "refused" : "NOT refused", same_slot ? "did not move" : "MOVED", before.fp, after.fp,
        before.fp == after.fp ? "unchanged" : "CHANGED");
    Put(msg, cap, "store_guard 2 %d: %s %s; fingerprint %s", kind, what, r == S::kRefused ? "refused" : "NOT refused", before.fp == after.fp ? "unchanged" : "CHANGED");
    return ok && r == S::kRefused && same_slot;
}

// Round 50 (r14): the carried passenger's move through the game's own menu move (hidden runs): the game's move is called only
// when the ride guard refuses it (nothing can move); otherwise only the verdict is logged ("not refused ... not called").
//   1 a piece on our Sam -> the ground (a stand-in ground slot, carrier 0xC)
//   2 a piece on our Sam -> the vehicle he rides (its carrier's PassengerSeat / first slot; a stand-in truck slot when none)
//   3 a piece in a vehicle (a stand-in truck slot) -> our Sam's backpack
//   4 a piece on our Sam -> his own backpack (rearranging: must stay allowed; never called)
std::uintptr_t RideVehicleSlot() {
    const std::uintptr_t veh = ride::RideVehicle();
    if (!veh) return 0;
    const std::uintptr_t comp = partner::FindComponentByName(reinterpret_cast<game::Entity*>(veh), "DSBaggage2CarrierComponent");
    const std::uintptr_t car = comp && mem::Q(comp + 0x48) == veh ? mem::Q(comp + 0x50) : 0;
    std::uintptr_t s = 0;
    if (!car || ((!CallSlot(car, 69, &s) || !s) && (!CallSlot(car, 0, &s) || !s))) return 0;
    return mem::Q(s + 0x28) == car ? s : 0;
}
bool RideDevMove(int kind, char* msg, std::size_t cap) {
    if (!g_ride_on) return Put(msg, cap, "store_guard 3: the ride guard is off"), false;
    if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "store_guard 3: dev tools and redirected saves only"), false;
    if (!coop::WorldReady(nullptr)) return Put(msg, cap, "store_guard 3: not in the world"), false;
    if (kind < 1 || kind > 4) return Put(msg, cap, "store_guard 3 <1 to the ground | 2 onto the vehicle | 3 from the vehicle | 4 inside his pack>"), false;
    Census before;
    TakeCensus(before);
    alignas(16) static std::uint8_t fake_slot[0x80], fake_src_slot[0x80], fake_piece[0x240];
    std::memset(fake_slot, 0, sizeof(fake_slot));
    std::uintptr_t pack = SamPack();
    if (!pack) pack = before.slot_sam_pack;
    std::uintptr_t piece = before.first_sam, dst = 0;
    bool stand_piece = false, stand_dst = false;
    const char* what = "?";
    switch (kind) {
        case 1:
            what = "a put-down of his piece to the ground";
            fake_slot[0] = S::kCarGround, dst = reinterpret_cast<std::uintptr_t>(fake_slot), stand_dst = true;
            break;
        case 2:
            what = "a move of his piece onto the vehicle he rides";
            dst = RideVehicleSlot();
            if (!dst) fake_slot[0] = 5, fake_slot[1] = 69, dst = reinterpret_cast<std::uintptr_t>(fake_slot), stand_dst = true;
            break;
        case 3:
            what = "a take of a vehicle piece onto his Sam";
            std::memset(fake_src_slot, 0, sizeof(fake_src_slot));
            std::memset(fake_piece, 0, sizeof(fake_piece));
            fake_src_slot[0] = 5, fake_src_slot[1] = 69;
            *reinterpret_cast<std::uintptr_t*>(fake_piece + kPieceSlot) = reinterpret_cast<std::uintptr_t>(fake_src_slot);
            piece = reinterpret_cast<std::uintptr_t>(fake_piece), stand_piece = true;
            dst = pack;
            break;
        default:
            what = "a move inside his own pack";
            dst = pack;
            break;
    }
    if (!piece) return Put(msg, cap, "store_guard 3 %d: no piece on our Sam", kind), false;
    if (!dst) return Put(msg, cap, "store_guard 3 %d: no backpack slot read", kind), false;
    List list;
    list.n = 1, list.cap = 2, list.pieces[0] = piece;
    RideRead r;
    if (!ReadRide(reinterpret_cast<std::uintptr_t>(&list), dst, &r)) return Put(msg, cap, "store_guard 3 %d: read FAULT", kind), false;
    const S::RideMove m = RideVerdict(r);
    const int idx = stand_piece ? -1 : IndexOf(Mgr(), piece);
    ++g_ride_dev;
    if (m == S::RideMove::none || kind == 4) {
        Log("[store] %s: ride dev move %d: %s: %spiece #%d (carrier %u slot %u) -> %sslot (carrier %u slot %u): %s (carried %d): not called", RoleName(), kind, what,
            stand_piece ? "a stand-in " : "", idx, r.n_src ? r.src[0].carrier : 0u, r.n_src ? r.src[0].slot : 0u, stand_dst ? "a stand-in " : "the real ", r.dst.carrier,
            r.dst.slot, m == S::RideMove::none ? "not refused (allowed)" : "WOULD BE REFUSED", ride::Carried() ? 1 : 0);
        Put(msg, cap, "store_guard 3 %d: %s", kind, m == S::RideMove::none ? "allowed (not called)" : "would be refused (not called)");
        return kind == 4 ? m == S::RideMove::none : true;
    }
    const std::uintptr_t piece_slot = mem::Q(piece + kPieceSlot);
    std::uint64_t res = 0;
    const bool ok = CallMove(&list, reinterpret_cast<void*>(dst), &res);
    const bool same = mem::Q(piece + kPieceSlot) == piece_slot;
    Census after;
    TakeCensus(after);
    Log("[store] %s: ride dev move %d: %s: %spiece #%d (carrier %u slot %u) -> %sslot (carrier %u slot %u) through the game's menu move 0x142D1A590: returned %llu%s "
        "(%s); the piece %s; census fingerprint %s",
        RoleName(), kind, what, stand_piece ? "a stand-in " : "", idx, r.n_src ? r.src[0].carrier : 0u, r.n_src ? r.src[0].slot : 0u, stand_dst ? "a stand-in " : "the real ",
        r.dst.carrier, r.dst.slot, static_cast<unsigned long long>(res), ok ? "" : " (FAULT)", res == S::kRefused ? "refused" : "NOT refused",
        same ? "did not move" : "MOVED", before.fp == after.fp && before.sam == after.sam ? "unchanged" : "CHANGED");
    Put(msg, cap, "store_guard 3 %d: %s", kind, res == S::kRefused && same ? "refused, nothing moved" : "NOT refused");
    return ok && res == S::kRefused && same;
}

}  // namespace

bool MenuTakeToPack(std::uintptr_t piece, std::uint64_t* res, bool* moved, const char** why) noexcept {
    *res = 0, *moved = false, *why = "";
    if (!g_sites_ok) return *why = "the cargo menu's move is not byte-checked in this game (store guard and ride guard off)", false;
    if (!piece) return *why = "no piece", false;
    const std::uintptr_t pack = SamPack();
    if (!pack) return *why = "no backpack slot read", false;
    List list;
    list.n = 1, list.cap = 2, list.pieces[0] = piece;
    const std::uintptr_t slot = mem::Q(piece + kPieceSlot);
    if (!CallMove(&list, reinterpret_cast<void*>(pack), res)) return *why = "the call faulted", false;
    *moved = mem::Q(piece + kPieceSlot) != slot;
    return true;
}

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = S::GateOf(g_role, cfg.host_save, cfg.store_guard);
    if (g_role == 0) return;
    g_ride_cfg = cfg.ride_cargo_guard && cfg.ride_together;
    if (g_gate == S::Gate::on || g_ride_cfg) {
        g_sites_ok = true;
        for (const Site& s : kSites) {
            if (mem::CodeMatches(A(s.va), s.sig)) continue;
            g_sites_ok = false;
            Log("[store] %s: %s (0x%llX) byte check FAILED: store guard and ride guard OFF", RoleName(), s.name, static_cast<unsigned long long>(s.va));
        }
        g_hooked = g_sites_ok && Hook();
        g_on = g_hooked && g_gate == S::Gate::on;
        g_ride_on = g_hooked && g_ride_cfg;
    }
    Log("[store] %s: ride guard %s", RoleName(),
        g_ride_on ? "on (ride_cargo_guard=1: while our Sam is carried as the passenger, the cargo menu's moves off his own carrier are refused)"
        : g_ride_cfg ? "OFF (see above)"
                     : "off (ride_cargo_guard=0)");
    Log("[store] %s: store guard %s%s", RoleName(), g_on ? "on" : g_gate == S::Gate::on ? "OFF (see above)" : S::GateText(g_gate),
        g_on ? " (2/2 byte checks ok; the detour on the cargo menu's move 0x142D1A590 refuses her private locker, shared locker, postbox and MULE post "
               "takes and stores and her recycling: one line in her info log)"
             : "");
}

bool On() noexcept { return g_on; }
bool Hooked() noexcept { return g_hooked; }

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        Log("[store] status (%s: %s): refused %u (%u take, %u store, %u recycle), last %s (%s), %u info-log line(s), %u read fault(s), %u dev move(s)", RoleName(),
            g_on ? "on" : S::GateText(g_gate), g_counts.Total(), g_counts.take, g_counts.store, g_counts.recycle, S::KindName(g_last.kind), S::BoxName(g_last.box),
            g_counts.lines, g_counts.faults, g_dev_calls);
        Log("[store] status (%s): ride guard %s: refused %u (last %s), %u info-log line(s), %u dev move(s); carried now %d", RoleName(), g_ride_on ? "on" : "off",
            g_ride_refused, S::RideMoveName(g_ride_last), g_ride_lines, g_ride_dev, ride::Carried() ? 1 : 0);
        Put(msg, cap, "store guard: %s; refused %u; ride guard %s, refused %u", g_on ? "on" : S::GateText(g_gate), g_counts.Total(), g_ride_on ? "on" : "off",
            g_ride_refused);
        return true;
    }
    if (op == 3) return RideDevMove(static_cast<int>(v[1]), msg, cap);
    if (op == 1) {
        if (g_role != 0 && !coop::WorldReady(nullptr)) return Put(msg, cap, "store_guard 1: not in the world"), false;
        Census c;
        TakeCensus(c);
        LogCensus(c, "");
        if (!g_have_first) g_first = c, g_have_first = true;  // the first census: the later ones compare with it
        Put(msg, cap, "store_guard 1: Sam %u, locker %u, post %u, MULE %u; fp 0x%08X", c.sam, c.box[1], c.box[3], c.box[4], c.fp);
        return true;
    }
    if (op == 2) return DevMove(static_cast<int>(v[1]), msg, cap);
    Put(msg, cap, "store_guard <0 status | 1 census | 2 <kind> the guest's refused move | 3 <kind> the carried passenger's move>");
    return false;
}

}  // namespace st::storeguard
