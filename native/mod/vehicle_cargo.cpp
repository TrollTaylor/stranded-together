// Round 43 (M9 G71): cargo in shared vehicles (vehicle_cargo.hpp; the pure part in vehicle_cargo_rules.hpp; docs/coop-session.md
// "Vehicle cargo").
#include "vehicle_cargo.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "bag_model.hpp"
#include "cargo_strip.hpp"
#include "coop_session.hpp"
#include "dev_tools.hpp"
#include "game_api.hpp"
#include "handover.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_gear.hpp"
#include "partner_holo.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "store_guard.hpp"
#include "vehicle_cargo_rules.hpp"
#include "vehicle_drive.hpp"
#include "vehicle_share.hpp"
#include "vehicle_sync.hpp"
#include "world_cargo.hpp"

namespace st::vcargo {
namespace {
namespace R = vcargorules;
namespace W = wcargorules;
namespace mem = partner::mem;
using game::WorldTransform;

constexpr std::uintptr_t kImage = 0x140000000ull;
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- the game's data (verified in world_cargo / handover / store_guard)
// DSBaggage2: [0x147BF4968] + 0x20 + i * 0x240, 7832 slots; +0x21 state, +0x28 list item (+0x34 NameCode, +0x3A attribute, +0x3B
// case), +0x38 place (3 doubles), +0x50 rotation rows (9 floats), +0x80 held flag, +0x90 its holder slot, +0xB0 order. A slot:
// +0 carrier type, +1 slot type, +0x28 its carrier. A carrier: +0x10 slot count, +0x18 slots; a slot +0x18 stack count, +0x20
// stacks; a stack +0x10 count, +0x18 pieces (vehicle_sync.cpp's WalkCarrier). A vehicle's carrier: its DSBaggage2CarrierComponent
// (+0x48 the vehicle, +0x50 the carrier).
constexpr std::uintptr_t kMgrGlobal = 0x147BF4968;
constexpr std::uintptr_t kArray = 0x20, kStride = 0x240, kUse = 0x21, kItem = 0x28, kPos = 0x38, kRot = 0x50, kHeld = 0x80, kHolder = 0x90,
                         kMission = 0xB0;
constexpr std::uintptr_t kLiCode = 0x34, kLiAttr = 0x3A, kLiCase = 0x3B;
constexpr std::uintptr_t kSlotCarrier = 0x28;
constexpr unsigned kBagMax = 7832;
constexpr std::uint8_t kCarSam = 1;
// The host's dev load (op 3): the cargo menu's move and the slot lookup (store_guard.cpp's sites, RE'd round 43).
constexpr std::uintptr_t kMove = 0x142D1A590, kSlotLookup = 0x142C52010, kMenuModel = 0x147BF5148;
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

constexpr double kCensusMs = 1000, kStaleMs = 15000;
constexpr unsigned kCarPieces = 64;  // pieces read per carrier
constexpr unsigned kUnits = 16;

// ---------------------------------------------------------------- state
int g_role = 0;  // 1 host, 2 guest
R::Gate g_gate = R::Gate::off_solo;
bool g_seat = false;  // round 50 (r14) vehicle_cargo_seat: slot type 69 is the driver's own pack, not vehicle cargo
unsigned g_seat_skipped = 0, g_seat_last = 0, g_seat_her = 0, g_seat_leftover = 0;
std::uint32_t g_seat_logged_vehicle = 0;  // the guest: her pack in slot 69 of this vehicle logged (0: none, while she drives)
bool g_on = false, g_sites_ok = false, g_checked = false;
bool g_peer = false, g_peer_said_no = false;
double g_next_census = 0, g_peer_wait_since = 0;
std::uint32_t g_world = 0;
bool g_world_known = false;
std::uint8_t g_skip[kBagMax / 8 + 1] = {};  // pieces in a shared carrier now (this world)

// the host
R::Vcar g_sent;
bool g_have_sent = false;
double g_sent_ms = -1e18;
std::uint32_t g_seq = 0;
struct HostPiece {
    bool used = false;
    std::uint16_t idx = 0;
    std::uint32_t code = 0, vehicle = 0;
};
HostPiece g_hp[kCarPieces];

// the guest
R::Vcar g_rx;
bool g_have_rx = false;
double g_rx_ms = 0;
R::Memo g_memo;
R::Throttle g_throttle;
struct Car {
    std::uintptr_t car = 0, entity = 0;
    std::uint32_t host_id = 0;
};
Car g_cars[kUnits];  // her copies of the shared vehicles (bound, live) at the last census
unsigned g_n_cars = 0;
struct HerPiece {  // her copy's pieces at the last census (for the props' "her copy still there")
    std::uint32_t host_id = 0;
    std::uint16_t idx = 0;
    std::uint32_t code = 0;
};
HerPiece g_her[kCarPieces];
unsigned g_n_her = 0;

struct Prop {
    bool used = false;
    std::uint32_t host_id = 0;
    std::uint16_t sid = 0, idx = 0;
    std::uint32_t code = 0;
    std::uint8_t model = W::kModelNone;
    float t[3] = {};
    float r[3][3] = {};
    holo::Spawn sp;
    bool live = false, checked = false;
    double live_ms = 0, coll_next_ms = 0;
    int coll_again = 0;
};
Prop g_props[R::kMaxPieces];
bool g_props_off = false;
bool g_model_refused[W::kDrawModels] = {};

// counters
unsigned g_census = 0, g_sent_n = 0, g_rx_n = 0, g_rx_bad = 0, g_cleared = 0, g_clear_failed = 0, g_kept = 0, g_props_made = 0, g_props_removed = 0,
         g_refused_load = 0, g_refused_take = 0, g_lines = 0, g_requests = 0, g_dev_loads = 0, g_left = 0;

const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }
const char* KindName(std::uint8_t k) { return k == 1 ? "roadster" : k == 2 ? "truck" : k == 3 ? "trike" : "vehicle"; }
void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}
double g_now_ms = 0;  // the Tick's clock (player_sync's now): every time here is on it
double NowMs() { return g_now_ms; }
std::uintptr_t Mgr() { return mem::Q(A(kMgrGlobal)); }
int IndexOf(std::uintptr_t mgr, std::uintptr_t bag) {
    if (!mgr || bag < mgr + kArray) return -1;
    const std::uintptr_t off = bag - (mgr + kArray);
    if (off % kStride || off / kStride >= kBagMax) return -1;
    return static_cast<int>(off / kStride);
}
bool ListItemOk(std::uintptr_t li) {  // world_cargo.cpp's check: a DSGameBaggageListItem (vtables cached)
    static std::uintptr_t ok_vt[8] = {}, bad_vt[8] = {};
    static unsigned n_ok = 0, n_bad = 0;
    if (!li) return false;
    const std::uintptr_t vt = mem::Q(li);
    if (!vt) return false;
    for (unsigned i = 0; i < n_ok; ++i)
        if (ok_vt[i] == vt) return true;
    for (unsigned i = 0; i < n_bad; ++i)
        if (bad_vt[i] == vt) return false;
    const char* n = partner::TypeName(reinterpret_cast<const void*>(li));
    const bool ok = n && std::strcmp(n, "DSGameBaggageListItem") == 0;
    if (ok && n_ok < 8) ok_vt[n_ok++] = vt;
    else if (!ok && n_bad < 8) bad_vt[n_bad++] = vt;
    return ok;
}
void SkipClear() { std::memset(g_skip, 0, sizeof(g_skip)); }
void SkipSet(int idx) {
    if (idx >= 0 && static_cast<unsigned>(idx) < kBagMax) g_skip[idx >> 3] = static_cast<std::uint8_t>(g_skip[idx >> 3] | (1u << (idx & 7)));
}
bool SkipHas(unsigned idx) { return idx < kBagMax && (g_skip[idx >> 3] >> (idx & 7)) & 1u; }
// round 50 (r14): world_cargo's LiveWhere asks whether a shared carrier's slot type is the driver's own pack
bool SeatPack(std::uint8_t slot_type) noexcept { return R::SeatSlot(slot_type, g_seat); }

R::Xf XfOf(const WorldTransform& w) {
    R::Xf x;
    x.p[0] = w.pos.x, x.p[1] = w.pos.y, x.p[2] = w.pos.z;
    std::memcpy(x.r, w.rot.m, sizeof(x.r));
    return x;
}
WorldTransform WtOf(const R::Xf& x) {
    WorldTransform w{};
    w.pos.x = x.p[0], w.pos.y = x.p[1], w.pos.z = x.p[2];
    std::memcpy(w.rot.m, x.r, sizeof(x.r));
    return w;
}

// ---------------------------------------------------------------- a vehicle's carrier, read (fault-free reads only)
std::uintptr_t CarrierOf(std::uintptr_t vehicle) {
    if (!vehicle) return 0;
    const std::uintptr_t comp = partner::FindComponentByName(reinterpret_cast<game::Entity*>(vehicle), "DSBaggage2CarrierComponent");
    return comp && mem::Q(comp + 0x48) == vehicle ? mem::Q(comp + 0x50) : 0;
}
// Round 43 review fix: `car` (a slot's +0x28) is the carrier of a shared vehicle of this world, read now: each shared unit of the
// newest pool poll checked live (vshare::UnitLive) and its carrier component read now. world_cargo's LiveWhere asks it (the
// host's grant decisions), so his piece's place is never taken from the 1 Hz census.
bool LiveSharedCarrier(std::uintptr_t car) noexcept {
    if (!g_on || !car) return false;
    vshare::Unit units[kUnits];
    const std::size_t nu = vshare::SharedUnits(units, kUnits);
    for (std::size_t i = 0; i < nu; ++i)
        if (units[i].entity && vshare::UnitLive(units[i]) && CarrierOf(units[i].entity) == car) return true;
    return false;
}
struct CPiece {
    std::uintptr_t bag = 0, slot = 0;
    int idx = -1;
    std::uint8_t slot_type = 0, use = 0, held = 0, attr = 0, kase = 0, model = W::kModelNone;
    std::uint32_t code = 0;
    std::uint64_t mission = 0;
    bool item_ok = false, placed = false;
    R::Xf xf;
};
unsigned WalkCarrier(std::uintptr_t car, std::uintptr_t mgr, CPiece* out, unsigned cap, unsigned* seen_out) {
    unsigned n = 0, seen = 0;
    std::int32_t slots = -1;
    if (car && mem::Rd(car + 0x10, slots) && slots >= 0 && slots <= 64) {
        const std::uintptr_t slot_arr = mem::Q(car + 0x18);
        unsigned walked = 0;
        for (std::int32_t si = 0; si < slots && walked < 256; ++si) {
            const std::uintptr_t s = mem::Q(slot_arr + 8ull * static_cast<unsigned>(si));
            std::int32_t nstack = 0;
            if (!s || !mem::Rd(s + 0x18, nstack) || nstack < 0 || nstack > 64) continue;
            std::uint8_t st = 0;
            mem::Rd(s + 1, st);
            const std::uintptr_t st_arr = mem::Q(s + 0x20);
            for (std::int32_t ti = 0; ti < nstack && walked < 256; ++ti, ++walked) {
                const std::uintptr_t t = mem::Q(st_arr + 8ull * static_cast<unsigned>(ti));
                std::int32_t k = 0;
                if (!t || !mem::Rd(t + 0x10, k) || k < 0 || k > 64) continue;
                const std::uintptr_t items = mem::Q(t + 0x18);
                for (std::int32_t bi = 0; bi < k && walked < 256; ++bi, ++walked) {
                    const std::uintptr_t bag = mem::Q(items + 8ull * static_cast<unsigned>(bi));
                    if (!bag) continue;
                    ++seen;
                    if (n >= cap) continue;
                    CPiece& p = out[n++];
                    p = CPiece{};
                    p.bag = bag, p.slot = s, p.slot_type = st, p.idx = IndexOf(mgr, bag);
                    std::uint8_t b[kMission + 8];
                    if (!mem::Read(bag, b, sizeof(b))) continue;
                    p.use = b[kUse], p.held = b[kHeld];
                    std::memcpy(&p.mission, b + kMission, 8);
                    double pos[3];
                    std::memcpy(pos, b + kPos, sizeof(pos));
                    std::memcpy(p.xf.r, b + kRot, sizeof(p.xf.r));
                    p.placed = std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2]);
                    std::memcpy(p.xf.p, pos, sizeof(pos));
                    std::uintptr_t li = 0;
                    std::memcpy(&li, b + kItem, 8);
                    std::uint8_t f[8] = {};
                    if (ListItemOk(li) && mem::Read(li + kLiCode, f, sizeof(f))) {
                        p.item_ok = true;
                        std::memcpy(&p.code, f, 4);
                        p.attr = f[kLiAttr - kLiCode], p.kase = f[kLiCase - kLiCode];
                    }
                    const std::uint8_t m = gear::CargoModelOf(bag);
                    p.model = m < W::kDrawModels ? m : W::kModelNone;
                }
            }
        }
    }
    if (seen_out) *seen_out = seen;
    return n;
}

void PostLine(const char* line) {
    const bool q = nativeui::Post(line);
    ++g_lines;
    Log("[vcargo] %s: native info log: \"%s\"%s", RoleName(), line, q ? " (queued)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
}

// ---------------------------------------------------------------- the host: the census of his shared vehicles' carriers
CPiece g_buf[kCarPieces];

void HostCensus(double now) {
    vshare::Unit units[kUnits];
    const std::size_t nu = vshare::SharedUnits(units, kUnits);
    const std::uintptr_t mgr = Mgr();
    if (!mgr) return;
    SkipClear();
    R::Vcar m;
    m.world = coop::LocalWorldSerial();
    HostPiece now_hp[kCarPieces];
    unsigned n_now = 0, unread = 0, left_out = 0, seat = 0;
    std::uint32_t walked[kUnits] = {};
    unsigned n_walked = 0;
    for (std::size_t i = 0; i < nu; ++i) {
        const vshare::Unit& u = units[i];
        WorldTransform vx{};
        if (!u.entity || !vshare::UnitLive(u) || !game::TryGetTransform(reinterpret_cast<game::Entity*>(u.entity), &vx)) continue;
        const std::uintptr_t car = CarrierOf(u.entity);
        if (!car) continue;
        const std::uint32_t hid = u.key.id;
        walked[n_walked++] = hid;
        unsigned seen = 0;
        const unsigned n = WalkCarrier(car, mgr, g_buf, kCarPieces, &seen);
        if (!n) continue;
        const R::Xf vxf = XfOf(vx);
        R::Vehicle* veh = nullptr;
        if (m.nv < R::kMaxVehicles) {
            veh = &m.v[m.nv++];
            veh->host_id = hid, veh->kind = u.key.kind;
        }
        for (unsigned k = 0; k < n; ++k) {
            const CPiece& p = g_buf[k];
            if (!R::HostLists(p.slot_type, g_seat)) {  // round 50 (r14): his own pack while he drives (slot type 69): not vehicle cargo
                ++seat;  // no sid, no VCAR entry, not in the skip set (world_cargo's own on-Sam logic keeps it)
                continue;
            }
            SkipSet(p.idx);
            if (!p.item_ok || p.idx < 0 || !p.placed) {
                ++unread;
                continue;
            }
            if (n_now < kCarPieces) {
                HostPiece& h = now_hp[n_now++];
                h.used = true, h.idx = static_cast<std::uint16_t>(p.idx), h.code = p.code, h.vehicle = hid;
            }
            const float wpos[3] = {static_cast<float>(p.xf.p[0]), static_cast<float>(p.xf.p[1]), static_cast<float>(p.xf.p[2])};
            bool granted = false;
            const std::uint16_t sid = wcargo::PlaceVehicle(static_cast<std::uint16_t>(p.idx), p.code, wpos, p.model, p.kase, hid, &granted);
            R::Piece q;
            q.sid = sid, q.idx = static_cast<std::uint16_t>(p.idx), q.code = p.code, q.model = p.model, q.kase = p.kase, q.slot = p.slot_type;
            q.flags = static_cast<std::uint8_t>((granted ? R::kPfGranted : 0) | (p.mission ? R::kPfOrder : 0) | (p.attr == 1 ? R::kPfPersonal : 0));
            q.order = static_cast<std::uint16_t>(p.mission & 0xFFFF);
            float r[3][3];
            R::LocalOf(vxf, p.xf, q.t, r);
            W::QuatFromRows(r, q.q);
            if (!veh || m.np >= R::kMaxPieces || !R::Fits(q.t)) {
                ++left_out;
                if (veh && veh->dropped < 255) ++veh->dropped;
                continue;
            }
            m.p[m.np++] = q;
            ++veh->n;
        }
        if (veh && !veh->n && !veh->dropped) --m.nv;  // nothing of it fits: not listed
    }
    // his pieces that left a carrier walked now (and are not in another one): they leave the table's vehicle binding
    for (const HostPiece& h : g_hp) {
        if (!h.used) continue;
        bool walked_now = false, still = false;
        for (unsigned k = 0; k < n_walked; ++k) walked_now = walked_now || walked[k] == h.vehicle;
        for (unsigned k = 0; k < n_now; ++k) still = still || (now_hp[k].idx == h.idx && now_hp[k].code == h.code);
        if (!walked_now || still) {
            if (!walked_now && !still && n_now < kCarPieces) now_hp[n_now++] = h;  // that vehicle not read now (despawned): kept
            continue;
        }
        ++g_left;
        const bool unbound = wcargo::LeftVehicle(h.idx, h.code, "out of the shared vehicle's carrier");
        Log("[vcargo] host: his piece #%u (NameCode 0x%08X) left his %s 0x%X's carrier%s", h.idx, h.code, "vehicle", h.vehicle,
            unbound ? ": out of the table's vehicle binding (a hand-over of it returns)" : " (on the ground or on his Sam: the ground census has it)");
    }
    for (unsigned k = 0; k < kCarPieces; ++k) g_hp[k] = k < n_now ? now_hp[k] : HostPiece{};
    ++g_census;
    const bool changed = !g_have_sent || !R::SameCensus(m, g_sent);
    const bool seat_changed = seat != g_seat_last;
    g_seat_last = seat;
    if (seat_changed && seat) ++g_seat_skipped;
    static unsigned logs = 0;
    if ((changed || seat_changed) && ++logs <= 40) {
        char seat_txt[96] = "";
        if (g_seat) std::snprintf(seat_txt, sizeof(seat_txt), "; %u seat piece(s) left out (slot type 69: the driver's own pack)", seat);
        Log("[vcargo] host: census #%u: %u shared vehicle(s) read, %u with cargo, %u piece(s) listed (%u left out, %u unread)%s", g_census, n_walked, m.nv, m.np,
            left_out, unread, seat_txt);
        for (unsigned v = 0; v < m.nv; ++v) {
            const unsigned f = m.First(v);
            for (unsigned k = f; k < f + m.v[v].n; ++k) {
                const R::Piece& p = m.p[k];
                Log("[vcargo] host:   his %s 0x%X: piece #%u NameCode 0x%08X sid %u model %u case %u slot type %u%s%s at (%.2f, %.2f, %.2f) in its frame",
                    KindName(m.v[v].kind), m.v[v].host_id, p.idx, p.code, p.sid, p.model, p.kase, p.slot, (p.flags & R::kPfOrder) ? ", order cargo" : "",
                    (p.flags & R::kPfGranted) ? ", granted to the guest" : "", static_cast<double>(p.t[0]), static_cast<double>(p.t[1]), static_cast<double>(p.t[2]));
            }
        }
    }
    if (!g_peer || !R::SendNow(changed, now, g_sent_ms)) return;
    m.seq = ++g_seq;
    std::uint8_t b[R::kMaxSize];
    const std::size_t n = R::EncodeVcar(m, b, sizeof(b));
    if (!wcargo::SendBag(b, n, "BAG1 vehicle cargo")) {
        static unsigned fails = 0;
        if (++fails <= 5) Log("[vcargo] host: VCAR #%u was NOT sent (%s)", m.seq, n ? "the world cargo's link refused it" : "it did not encode");
        return;
    }
    ++g_sent_n;
    g_sent = m, g_have_sent = true, g_sent_ms = now;
    if (changed && g_sent_n <= 40) Log("[vcargo] host: VCAR #%u sent: %u vehicle(s) with cargo, %u piece(s)", m.seq, m.nv, m.np);
}

// ---------------------------------------------------------------- the guest: her copies of his vehicles' carriers
bool IsSharedCarrier(std::uintptr_t car) {
    if (!car) return false;
    for (unsigned i = 0; i < g_n_cars; ++i)
        if (g_cars[i].car == car) return true;
    return false;
}
const Car* CarOf(std::uint32_t host_id) {
    for (unsigned i = 0; i < g_n_cars; ++i)
        if (g_cars[i].host_id == host_id) return &g_cars[i];
    return nullptr;
}

void GuestCensus() {
    vshare::Unit units[kUnits];
    const std::size_t nu = vshare::SharedUnits(units, kUnits);
    const std::uintptr_t mgr = Mgr();
    if (!mgr) return;
    SkipClear();
    g_n_cars = 0, g_n_her = 0;
    const bool sandbox = automation::SavesRedirected();
    for (std::size_t i = 0; i < nu && g_n_cars < kUnits; ++i) {
        const vshare::Unit& u = units[i];
        if (!u.bound || !u.entity || !vshare::UnitLive(u)) continue;
        const std::uintptr_t car = CarrierOf(u.entity);
        if (!car) continue;
        const std::uint32_t hid = u.key.id;
        g_cars[g_n_cars++] = Car{car, u.entity, hid};
        unsigned seen = 0;
        const unsigned n = WalkCarrier(car, mgr, g_buf, kCarPieces, &seen);
        const bool first = !g_memo.Seen(hid);
        // round 50 (r14): she drives this vehicle now (slot type 69 then holds her own pack)
        vdrive::DrivenView dv;
        const bool she_drives = g_seat && vdrive::LocalDriving(&dv) && (dv.entity == u.entity || dv.key.id == hid);
        unsigned seat_n = 0;
        for (unsigned k = 0; k < n; ++k) seat_n += R::SeatSlot(g_buf[k].slot_type, g_seat) ? 1u : 0u;
        if (first) {
            unsigned added = 0, proxies = 0, her_pack = 0, leftover = 0;
            for (unsigned k = 0; k < n; ++k) {
                const CPiece& p = g_buf[k];
                if (p.idx < 0 || !p.item_ok) continue;
                if (handover::IsProxy(static_cast<std::uint32_t>(p.idx), p.code)) {
                    ++proxies;
                    continue;
                }
                const R::FirstSight fs = R::FirstSightOf(p.slot_type, she_drives, g_seat);
                if (fs == R::FirstSight::her_pack) {
                    ++her_pack;
                    continue;
                }
                if (fs == R::FirstSight::leftover) ++leftover;
                if (g_memo.Add(hid, static_cast<std::uint16_t>(p.idx), p.code)) ++added;
            }
            g_memo.MarkSeen(hid);
            g_seat_her += her_pack, g_seat_leftover += leftover;
            Log("[vcargo] guest: her copy of the host's %s 0x%X (carrier %p): %u piece(s) in it (%u read) when first seen bound in this world: %u came with his "
                "save (the host's: cleared from her copy)%s",
                KindName(u.key.kind), hid, reinterpret_cast<void*>(car), seen, n, added, proxies ? ", her proxies kept" : "");
            if (her_pack) Log("[vcargo] guest: ... %u of them: %s", her_pack, R::FirstSightText(R::FirstSight::her_pack));
            if (leftover) Log("[vcargo] guest: ... %u of them: %s", leftover, R::FirstSightText(R::FirstSight::leftover));
        }
        // round 50 (r14): her own pack in slot 69 of the vehicle she drives, logged once per drive (never memo'd, never cleared)
        if (she_drives && seat_n && g_seat_logged_vehicle != hid) {
            g_seat_logged_vehicle = hid;
            Log("[vcargo] guest: she drives the host's %s 0x%X: %u piece(s) in its slot type 69 = her own backpack (not his vehicle cargo: never cleared)",
                KindName(u.key.kind), hid, seat_n);
        } else if (!she_drives && g_seat_logged_vehicle == hid) {
            g_seat_logged_vehicle = 0;
        }
        for (unsigned k = 0; k < n; ++k) {
            const CPiece& p = g_buf[k];
            if (!R::SeatSlot(p.slot_type, g_seat)) SkipSet(p.idx);  // round 50: a seat piece is a driver's pack (world_cargo's on-Sam logic)
            if (p.idx < 0 || !p.item_ok) continue;
            R::MemoEntry* e = g_memo.Find(static_cast<std::uint16_t>(p.idx), p.code);
            if (e && !e->cleared && g_n_her < kCarPieces) g_her[g_n_her++] = HerPiece{hid, static_cast<std::uint16_t>(p.idx), p.code};
            if (!e) continue;
            if (e->cleared) {  // a delete went out and it is still there: again (up to kClearTries)
                e->cleared = false;
                Log("[vcargo] guest: her copy's piece #%d (NameCode 0x%08X) is still in the host's %s 0x%X after the delete (try %u)", p.idx, p.code, KindName(u.key.kind),
                    hid, e->tries);
            }
            R::ClearIn in;
            in.in_memo = true;
            in.proxy = handover::IsProxy(static_cast<std::uint32_t>(p.idx), p.code);
            in.state_ok = p.use == 1 || p.use == 2 || p.use == 8;
            in.holder_flag = p.held != 0;
            in.in_this_carrier = mem::Q(p.bag + kHolder) == p.slot && mem::Q(p.slot + kSlotCarrier) == car;
            in.tries = e->tries;
            const R::ClearWhy w = R::DecideClear(in);
            if (w != R::ClearWhy::clear) {
                if (e->tries < 250 && (w == R::ClearWhy::state || w == R::ClearWhy::not_held || w == R::ClearWhy::gave_up)) {
                    if (e->tries < R::kClearTries) ++g_clear_failed;
                    if (e->tries <= R::kClearTries)
                        Log("[vcargo] guest: her copy's piece #%d (NameCode 0x%08X, state %u, +0x80 %u) in the host's %s 0x%X: %s; a take of it is refused", p.idx, p.code,
                            p.use, p.held, KindName(u.key.kind), hid, R::ClearWhyText(w));
                    e->tries = static_cast<std::uint8_t>(R::kClearTries + 1);
                }
                continue;
            }
            if (!sandbox) {  // never on a real save (her game plays the host's save copy in a sandbox)
                if (!e->tries) Log("[vcargo] guest: her copy's piece #%d: NOT cleared (her saves are not redirected)", p.idx);
                e->tries = static_cast<std::uint8_t>(R::kClearTries + 1);
                continue;
            }
            const char* why = nullptr;
            ++e->tries;
            const bool ok = cargostrip::CarrierDelete(static_cast<std::uint32_t>(p.idx), p.code, car, &why);
            if (ok) {
                e->cleared = true;
                ++g_cleared;
            }
            Log("[vcargo] guest: her copy's piece #%d (NameCode 0x%08X, case %u, model %u, slot type %u, +0x80 %u) in the host's %s 0x%X: %s%s%s", p.idx, p.code, p.kase,
                p.model, p.slot_type, p.held, KindName(u.key.kind), hid, ok ? "cleared with the game's DeleteBaggage (her sandbox only)" : "NOT cleared",
                why ? ": " : "", why ? why : "");
        }
    }
}

// ---------------------------------------------------------------- the guest: props of the host's pieces in her copies of his vehicles
void RemoveProp(Prop& p, const char* why) {
    if (!p.used) return;
    char step[96] = {};
    if (p.sp.e || p.sp.sp) holo::SpawnTeardown(p.sp, why, step, sizeof(step));
    ++g_props_removed;
    if (g_props_removed <= 40) Log("[vcargo] guest: prop of the host's piece #%u (sid %u) in his vehicle 0x%X removed: %s", p.idx, p.sid, p.host_id, why);
    p = Prop{};
}
void ClearProps(const char* why) {
    for (Prop& p : g_props) RemoveProp(p, why);
}
void PropsOff(const char* why) {
    g_props_off = true;
    Log("[vcargo] guest: props of the host's vehicle cargo off for this game run: %s", why);
    ClearProps("props off");
}
bool ProxyHere(std::uint16_t sid) {
    handover::ProxyView pv[8];
    const unsigned n = handover::ProxiesNow(pv, 8);
    for (unsigned i = 0; i < n; ++i)
        if (pv[i].sid == sid) return true;
    return false;
}
bool HerCopyThere(std::uint32_t host_id, std::uint32_t code) {
    for (unsigned i = 0; i < g_n_her; ++i)
        if (g_her[i].host_id == host_id && g_her[i].code == code) return true;
    return false;
}
bool VehicleXf(std::uint32_t host_id, R::Xf* out) {
    const Car* c = CarOf(host_id);
    WorldTransform w{};
    if (!c || !game::TryGetTransform(reinterpret_cast<game::Entity*>(c->entity), &w)) return false;
    *out = XfOf(w);
    return true;
}

void MakeProp(std::uint32_t host_id, const R::Piece& p, const R::Xf& vx, double now) {
    if (p.model >= W::kDrawModels || g_model_refused[p.model]) return;
    Prop* slot = nullptr;
    for (Prop& x : g_props)
        if (!x.used) {
            slot = &x;
            break;
        }
    if (!slot) return;
    float r[3][3];
    W::RowsFromQuat(p.q, r);
    R::Xf at;
    R::Compose(vx, p.t, r, at);
    game::Entity* e = nullptr;
    char why[200] = {};
    if (!gear::MakeBagProp(p.model, WtOf(at), &e, why, sizeof(why)) || !e) {
        g_model_refused[p.model] = true;
        Log("[vcargo] guest: prop of the host's piece #%u (model %u) NOT made: %s (that model is not tried again this game run)", p.idx, p.model, why[0] ? why : "no entity");
        return;
    }
    Prop& s = *slot;
    s = Prop{};
    s.used = true, s.host_id = host_id, s.sid = p.sid, s.idx = p.idx, s.code = p.code, s.model = p.model;
    std::memcpy(s.t, p.t, sizeof(s.t));
    std::memcpy(s.r, r, sizeof(s.r));
    s.sp.direct = true, s.sp.realized = true, s.sp.e = e;
    partner::ReadVtable(e, &s.sp.vt);
    partner::ReadGuid(e, &s.sp.guid);
    partner::SetVisible(e, false);
    partner::WakeIfAsleep(e);
    if (!vsync::CopyCollisionOff(e, "vehicle cargo prop")) {
        RemoveProp(s, "its collision could not be turned off");
        PropsOff("a prop's collision could not be turned off");
        return;
    }
    if (!game::TrySetTransform(e, WtOf(at))) {
        RemoveProp(s, "set transform fault");
        PropsOff("a transform could not be set");
        return;
    }
    partner::SetVisible(e, true);
    s.live = true, s.live_ms = now, s.coll_next_ms = now + 1000;
    ++g_props_made;
    if (g_props_made <= 40)
        Log("[vcargo] guest: prop of the host's piece #%u NameCode 0x%08X sid %u made in his vehicle 0x%X: model %u at (%.2f, %.2f, %.2f) in its frame, collision off",
            p.idx, p.code, p.sid, host_id, p.model, static_cast<double>(p.t[0]), static_cast<double>(p.t[1]), static_cast<double>(p.t[2]));
}

void PropsTick(double now) {
    if (g_props_off) return;
    const bool have = g_have_rx && g_peer && now - g_rx_ms < kStaleMs;
    bool want[R::kMaxPieces] = {};
    R::Xf vx[R::kMaxVehicles];
    bool vx_ok[R::kMaxVehicles] = {};
    if (have)
        for (unsigned v = 0; v < g_rx.nv; ++v) vx_ok[v] = VehicleXf(g_rx.v[v].host_id, &vx[v]);
    for (unsigned i = 0; i < g_rx.np && have; ++i) {
        const R::Piece& p = g_rx.p[i];
        const int v = g_rx.VehicleOf(i);
        R::PropIn in;
        in.vehicle_here = v >= 0 && vx_ok[v];
        in.model_ok = p.model < W::kDrawModels && !g_model_refused[p.model];
        in.granted = (p.flags & R::kPfGranted) != 0;
        in.proxy_here = in.granted && p.sid && ProxyHere(p.sid);
        in.her_copy = v >= 0 && HerCopyThere(g_rx.v[v].host_id, p.code);
        want[i] = R::PropFor(in) == R::PropWhy::draw;
    }
    for (Prop& s : g_props) {
        if (!s.used) continue;
        int match = -1;
        for (unsigned i = 0; i < g_rx.np && have; ++i) {
            const int v = g_rx.VehicleOf(i);
            if (want[i] && v >= 0 && g_rx.v[v].host_id == s.host_id && g_rx.p[i].idx == s.idx && g_rx.p[i].code == s.code) match = static_cast<int>(i);
        }
        if (match < 0) {
            RemoveProp(s, have ? "no longer in his vehicle (unloaded, granted to her, delivered) or her copy is drawn" : "the host's vehicle census went stale");
            continue;
        }
        want[match] = false;
        const R::Piece& p = g_rx.p[match];
        s.sid = p.sid;
        if (!holo::SpawnAlive(s.sp)) {
            s.sp = holo::Spawn{};
            RemoveProp(s, "destroyed by the game");
            continue;
        }
        const int v = g_rx.VehicleOf(static_cast<unsigned>(match));
        std::memcpy(s.t, p.t, sizeof(s.t));
        W::RowsFromQuat(p.q, s.r);
        R::Xf at;
        R::Compose(vx[v], s.t, s.r, at);
        if (!game::TrySetTransform(s.sp.e, WtOf(at))) {  // every tick: the vehicle moves
            RemoveProp(s, "set transform fault");
            PropsOff("a transform could not be set");
            return;
        }
        if (now >= s.coll_next_ms) {
            s.coll_next_ms = now + 1000;
            const int k = vsync::CopyCollisionKeepOff(s.sp.e, "vehicle cargo prop");
            if (k == 0) ++s.coll_again;
            if (k < 0 || s.coll_again > 3) {
                RemoveProp(s, k < 0 ? "its collision could not be kept off" : "its collision kept coming back");
                PropsOff("a prop's collision would not stay off");
                return;
            }
        }
        if (!s.checked && now - s.live_ms >= 1000) {
            s.checked = true;
            WorldTransform back{};
            if (game::TryGetTransform(s.sp.e, &back)) {
                const double dx = back.pos.x - at.p[0], dy = back.pos.y - at.p[1], dz = back.pos.z - at.p[2];
                Log("[vcargo] guest: prop of the host's piece #%u sid %u read back %.3f m from its place in her copy of his vehicle 0x%X", s.idx, s.sid,
                    std::sqrt(dx * dx + dy * dy + dz * dz), s.host_id);
            }
        }
    }
    unsigned made = 0;
    for (unsigned i = 0; i < g_rx.np && have && made < 2; ++i) {
        if (!want[i]) continue;
        const int v = g_rx.VehicleOf(i);
        MakeProp(g_rx.v[v].host_id, g_rx.p[i], vx[v], now), ++made;
    }
}

bool OnBag(const std::uint8_t* b, std::size_t n, double now) noexcept {
    if (!g_on || W::TypeOf(b, n) != R::kTypeVcar) return false;
    R::Vcar m;
    if (g_role != 2 || !R::DecodeVcar(b, n, m)) {
        ++g_rx_bad;
        return true;
    }
    const bool changed = !g_have_rx || !R::SameCensus(m, g_rx);
    g_rx = m, g_have_rx = true, g_rx_ms = now;
    ++g_rx_n;
    static unsigned logs = 0;
    if (changed && ++logs <= 40) {
        Log("[vcargo] guest: the host's VCAR #%u: %u vehicle(s) with cargo, %u piece(s) (his world serial %u)", m.seq, m.nv, m.np, m.world);
        for (unsigned i = 0; i < m.np; ++i) {
            const int v = m.VehicleOf(i);
            Log("[vcargo] guest:   his %s 0x%X: piece #%u NameCode 0x%08X sid %u model %u%s%s", KindName(m.v[v].kind), m.v[v].host_id, m.p[i].idx, m.p[i].code, m.p[i].sid,
                m.p[i].model, (m.p[i].flags & R::kPfOrder) ? ", order cargo" : "", (m.p[i].flags & R::kPfGranted) ? ", granted to her" : "");
        }
    }
    return true;
}

// ---------------------------------------------------------------- dev ops
void Check() {
    if (g_checked) return;
    g_checked = true;
    g_sites_ok = true;
    for (const Site& s : kSites) {
        // the store guard detours the move (its own byte check passed before it hooked; r14 fixer: on the host too, for the ride
        // guard): the call goes through the detour
        if (s.va == kMove && storeguard::Hooked()) continue;
        if (mem::CodeMatches(A(s.va), s.sig)) continue;
        g_sites_ok = false;
        Log("[vcargo] %s: %s (0x%llX) byte check FAILED: the dev load is off", RoleName(), s.name, static_cast<unsigned long long>(s.va));
    }
}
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
#pragma pack(push, 8)
struct List {
    std::int32_t n = 0, cap = 0;
    std::uint64_t pad = 0;
    std::uintptr_t pieces[2] = {};
};
#pragma pack(pop)
static_assert(offsetof(List, pieces) == 0x10, "the menu's list: the pieces at +0x10");

bool LocalSam(double out[3]) {
    game::Entity* e = nullptr;
    WorldTransform w{};
    if (!game::TryGetLocalPlayer(&e) || !e || !game::TryGetTransform(e, &w)) return false;
    out[0] = w.pos.x, out[1] = w.pos.y, out[2] = w.pos.z;
    return true;
}
// The nearest shared vehicle (live) within max_m of Sam: its unit and carrier.
bool NearestShared(double max_m, vshare::Unit* out, std::uintptr_t* car, double* dist) {
    double sam[3];
    if (!LocalSam(sam)) return false;
    vshare::Unit units[kUnits];
    const std::size_t nu = vshare::SharedUnits(units, kUnits);
    bool found = false;
    double best = max_m;
    for (std::size_t i = 0; i < nu; ++i) {
        WorldTransform w{};
        if (!units[i].entity || !vshare::UnitLive(units[i]) || !game::TryGetTransform(reinterpret_cast<game::Entity*>(units[i].entity), &w)) continue;
        const double dx = w.pos.x - sam[0], dy = w.pos.y - sam[1], dz = w.pos.z - sam[2];
        const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
        const std::uintptr_t c = CarrierOf(units[i].entity);
        if (d > best || !c) continue;
        best = d, *out = units[i], *car = c, found = true;
    }
    if (dist) *dist = best;
    return found;
}
// A destination slot of that carrier: the slot of type `want` (69 PassengerSeat: the mover's generic path, which moves; type 0
// Default goes through the vehicle branch 0x142CE30A0, a capacity check only), else its Default slot, else its first.
std::uintptr_t DstSlot(std::uintptr_t car, std::uint8_t want, std::uint8_t* type) {
    std::uintptr_t s = 0;
    if (!CallSlot(car, want, &s) || !s) CallSlot(car, 0, &s);
    if (!s) s = mem::Q(mem::Q(car + 0x18));
    if (s && type) mem::Rd(s + 1, *type);
    return s && mem::Q(s + kSlotCarrier) == car ? s : 0;
}

struct DevCheck {
    bool on = false;
    int idx = -1;
    std::uint32_t code = 0;
    std::uintptr_t car = 0, before = 0;
    double due = 0;
};
DevCheck g_check;
void DevCheckTick(double now) {
    if (!g_check.on || now < g_check.due) return;
    g_check.on = false;
    const std::uintptr_t mgr = Mgr();
    const std::uintptr_t bag = mgr ? mgr + kArray + kStride * static_cast<unsigned>(g_check.idx) : 0;
    const std::uintptr_t after = bag ? mem::Q(bag + kHolder) : 0;
    std::uint8_t held = 0;
    if (bag) mem::Rd(bag + kHeld, held);
    const bool in_car = after && mem::Q(after + kSlotCarrier) == g_check.car;
    Log("[vcargo] host: dev load check: piece #%d (NameCode 0x%08X) is %s (+0x80 %u)", g_check.idx, g_check.code,
        in_car ? "in the vehicle's carrier: loaded" : after == g_check.before ? "NOT loaded (still where it was)" : "NOT loaded (somewhere else)", held);
}

bool DevLoad(std::uint32_t want_code, std::uint8_t want_slot, char* msg, std::size_t cap) {
    if (g_role != 1) return Put(msg, cap, "vehicle_cargo 3: the host only (the guest's load is refused)"), false;
    if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "vehicle_cargo 3: dev tools and sandboxed saves only"), false;
    Check();
    if (!g_sites_ok) return Put(msg, cap, "vehicle_cargo 3: the byte checks failed"), false;
    if (!coop::WorldReady(nullptr)) return Put(msg, cap, "vehicle_cargo 3: not in the world"), false;
    if (!mem::Q(A(kMenuModel))) return Put(msg, cap, "vehicle_cargo 3: the cargo menu's model [0x147BF5148] is not there"), false;
    vshare::Unit u;
    std::uintptr_t car = 0;
    double d = 0;
    if (!NearestShared(15.0, &u, &car, &d)) return Put(msg, cap, "vehicle_cargo 3: no shared vehicle with a carrier within 15 m"), false;
    // the piece: on Sam (held, his carrier type 1), not Personal, with that NameCode (0: any delivery case), the highest slot
    const std::uintptr_t mgr = Mgr();
    std::uintptr_t bag = 0;
    int idx = -1;
    std::uint32_t code = 0;
    for (unsigned i = 0; mgr && i < kBagMax; ++i) {
        const std::uintptr_t b = mgr + kArray + kStride * i;
        std::uint8_t use = 0, held = 0, ct = 0, attr = 0;
        if (!mem::Rd(b + kUse, use) || !use || !mem::Rd(b + kHeld, held) || held != 1) continue;
        const std::uintptr_t s = mem::Q(b + kHolder);
        if (!s || !mem::Rd(s, ct) || ct != kCarSam) continue;
        const std::uintptr_t li = mem::Q(b + kItem);
        std::uint32_t c = 0;
        if (!ListItemOk(li) || !mem::Rd(li + kLiCode, c) || !mem::Rd(li + kLiAttr, attr) || attr == 1) continue;
        if (want_code ? c != want_code : gear::CargoModelOf(b) >= W::kDrawModels) continue;
        bag = b, idx = static_cast<int>(i), code = c;
    }
    if (!bag) return Put(msg, cap, "vehicle_cargo 3: no such piece on Sam (not Personal%s)", want_code ? ", that NameCode" : ", a drawn case"), false;
    std::uint8_t dst_type = 0;
    const std::uintptr_t dst = DstSlot(car, want_slot, &dst_type);
    if (!dst) return Put(msg, cap, "vehicle_cargo 3: the vehicle's carrier slot was not found"), false;
    const std::uintptr_t before = mem::Q(bag + kHolder);
    List list;
    list.n = 1, list.cap = 2, list.pieces[0] = bag;
    std::uint64_t r = 0;
    ++g_dev_loads;
    const bool ok = CallMove(&list, reinterpret_cast<void*>(dst), &r);
    const std::uintptr_t after = mem::Q(bag + kHolder);
    const bool in_car = after && mem::Q(after + kSlotCarrier) == car;
    std::uint8_t car_type = 0xFF;
    mem::Rd(dst, car_type);
    Log("[vcargo] host: dev load: piece #%d (NameCode 0x%08X) from his Sam -> his %s 0x%X (%.1f m; carrier %p, carrier type %u, slot type %u) through the game's "
        "cargo menu move 0x142D1A590: returned %llu%s; the piece is %s now (this world only, a sandboxed save)",
        idx, code, KindName(u.key.kind), u.key.id, d, reinterpret_cast<void*>(car), car_type, dst_type, static_cast<unsigned long long>(r), ok ? "" : " (FAULT)",
        in_car ? "in the vehicle's carrier" : after == before ? "still where it was" : "somewhere else");
    if (!ok) return Put(msg, cap, "vehicle_cargo 3: the move faulted"), false;
    g_check = DevCheck{true, idx, code, car, before, NowMs() + 1500};  // (on the Tick's clock)  // the game may apply the move on a later frame
    Put(msg, cap, "vehicle_cargo 3: piece #%d move asked (returned %llu); checked in 1.5 s", idx, static_cast<unsigned long long>(r));
    return true;
}

bool GuestRequest(unsigned k, std::uint32_t vehicle, char* msg, std::size_t cap) {
    if (g_role != 2) return Put(msg, cap, "vehicle_cargo 2: the guest only"), false;
    if (!g_peer || !g_have_rx) return Put(msg, cap, "vehicle_cargo 2: no VCAR from the host"), false;
    const int i = R::PickUnload(g_rx, k ? k : 1, vehicle);
    if (i < 0) return Put(msg, cap, "vehicle_cargo 2: no such piece of the host's in his vehicles"), false;
    const R::Piece& p = g_rx.p[i];
    const int v = g_rx.VehicleOf(static_cast<unsigned>(i));
    R::Xf vx, at;
    float pos[3] = {};
    if (VehicleXf(g_rx.v[v].host_id, &vx)) {
        float r[3][3];
        W::RowsFromQuat(p.q, r);
        R::Compose(vx, p.t, r, at);
        for (int a = 0; a < 3; ++a) pos[a] = static_cast<float>(at.p[a]);
    }
    std::uint32_t req = 0;
    const bool ok = wcargo::RequestPickup(p.sid, p.code, pos, &req);
    ++g_requests;
    Log("[vcargo] guest: unload request%s for the host's piece #%u sid %u (NameCode 0x%08X) in his %s 0x%X: %s", ok ? "" : " NOT sent", p.idx, p.sid, p.code,
        KindName(g_rx.v[v].kind), g_rx.v[v].host_id, ok ? "sent as a pick-up request (the host's hand-over answers: a grant makes her proxy)" : "the world cargo refused it");
    Put(msg, cap, "vehicle_cargo 2: request %s for sid %u", ok ? "sent" : "NOT sent", p.sid);
    return ok;
}

R::MoveKind Verdict(std::uintptr_t list, std::uintptr_t dst, std::int32_t* n_out, std::uintptr_t* first_out);
bool GuestLoadTest(char* msg, std::size_t cap) {
    if (g_role != 2) return Put(msg, cap, "vehicle_cargo 4: the guest only"), false;
    if (!dev::Enabled() || dev::RealSaveRefusal() || !automation::SavesRedirected()) return Put(msg, cap, "vehicle_cargo 4: dev tools and sandboxed saves only"), false;
    if (!storeguard::On()) return Put(msg, cap, "vehicle_cargo 4: the store guard's detour is off (the move would not be refused): not called"), false;
    Check();
    if (!g_sites_ok) return Put(msg, cap, "vehicle_cargo 4: the byte checks failed"), false;
    handover::ProxyView pv[4];
    const unsigned np = handover::ProxiesNow(pv, 4);
    int slot = -1;
    for (unsigned i = 0; i < np && slot < 0; ++i) slot = pv[i].slot;
    if (slot < 0) return Put(msg, cap, "vehicle_cargo 4: she carries no proxy"), false;
    vshare::Unit u;
    std::uintptr_t car = 0;
    double d = 0;
    if (!NearestShared(30.0, &u, &car, &d)) return Put(msg, cap, "vehicle_cargo 4: no shared vehicle within 30 m"), false;
    const std::uintptr_t mgr = Mgr();
    const std::uintptr_t bag = mgr ? mgr + kArray + kStride * static_cast<unsigned>(slot) : 0;
    const std::uintptr_t dst = DstSlot(car, 69, nullptr);
    if (!bag || !dst) return Put(msg, cap, "vehicle_cargo 4: the slot or the piece was not read"), false;
    if (!IsSharedCarrier(car)) return Put(msg, cap, "vehicle_cargo 4: that vehicle's carrier is not in the last census yet"), false;
    // this guard's own verdict first: the game's move is called only when the detour refuses it (nothing can move)
    List list;
    list.n = 1, list.cap = 2, list.pieces[0] = bag;
    if (Verdict(reinterpret_cast<std::uintptr_t>(&list), dst, nullptr, nullptr) != R::MoveKind::load_refused)
        return Put(msg, cap, "vehicle_cargo 4: the move would not be refused: not called"), false;
    const std::uintptr_t before = mem::Q(bag + kHolder);
    std::uint64_t r = 0;
    const bool ok = CallMove(&list, reinterpret_cast<void*>(dst), &r);
    const bool same = mem::Q(bag + kHolder) == before;
    Log("[vcargo] guest: dev load test: her proxy #%d -> the host's %s 0x%X (%.1f m) through the game's cargo menu move (the store guard's detour first): returned %llu%s; "
        "the piece %s",
        slot, KindName(u.key.kind), u.key.id, d, static_cast<unsigned long long>(r), ok ? "" : " (FAULT)", same ? "did not move" : "MOVED");
    Put(msg, cap, "vehicle_cargo 4: %s", same && r == 3 ? "refused, nothing moved" : "NOT refused");
    return ok && same && r == 3;
}

void Status(char* msg, std::size_t cap) {
    Log("[vcargo] status (%s: %s; partner %s): census %u, VCAR sent %u / received %u (%u bad); her copies: %u memo, %u cleared, %u delete(s) failed; props %u made, %u "
        "removed%s; refused %u load(s), %u take(s); %u info-log line(s); %u unload request(s); %u dev load(s); %u left a carrier",
        RoleName(), g_on ? "on" : R::GateText(g_gate), g_peer ? "takes VCAR" : "does not take VCAR", g_census, g_sent_n, g_rx_n, g_rx_bad, g_memo.Count(false) + g_memo.Count(true),
        g_cleared, g_clear_failed, g_props_made, g_props_removed, g_props_off ? " (OFF)" : "", g_refused_load, g_refused_take, g_lines, g_requests, g_dev_loads, g_left);
    Log("[vcargo] status (%s): seat slot (69) %s: %u census change(s) with seat pieces left out (now %u), her pack kept %u, leftover copies cleared %u", RoleName(),
        g_seat ? "the driver's pack" : "vehicle cargo (vehicle_cargo_seat=0)", g_seat_skipped, g_seat_last, g_seat_her, g_seat_leftover);
    Put(msg, cap, "vehicle cargo: %s; %u cleared, %u props", g_on ? "on" : R::GateText(g_gate), g_cleared, g_props_made);
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = R::GateOf(g_role, cfg.host_save, cfg.vehicle_cargo, wcargo::Takes());
    if (g_role == 0) return;
    g_on = g_gate == R::Gate::on;
    g_seat = g_on && cfg.vehicle_cargo_seat;
    if (g_on) {
        wcargo::SetVehicleHandler(&OnBag);
        wcargo::SetCarrierSkipFn(&SkipInCensus);
        wcargo::SetSharedCarrierFn(&LiveSharedCarrier);
        if (g_seat) wcargo::SetSeatPackFn(&SeatPack);
    }
    if (g_on)
        Log("[vcargo] %s: the vehicles' slot type 69 (PassengerSeat) %s", RoleName(),
            g_seat ? "is the driver's own pack, not vehicle cargo (vehicle_cargo_seat=1: left out of the census, never a hand-over, never cleared from the guest's "
                     "vehicle she drives)"
                   : "is listed as vehicle cargo (vehicle_cargo_seat=0, as before)");
    Log("[vcargo] %s: vehicle cargo %s%s", RoleName(), R::GateText(g_gate),
        !g_on ? ""
        : g_role == 1 ? " (his shared vehicles' carriers read every second: his pieces there get session ids and go to the guest as VCAR; her unload request is a "
                        "hand-over)"
                      : " (her copy of his shared vehicles' carriers cleared of his pieces, drawn as props; her load of his piece into his vehicle refused)");
}

bool Takes() noexcept { return g_on; }

void Tick(double now_ms) noexcept {
    if (!g_on) return;
    g_now_ms = now_ms;
    const bool peer = scene::PeerTakesVehicleCargo();
    if (peer != g_peer) {
        Log("[vcargo] %s: the partner %s VCAR (scene CAPS kCap2VehicleCargo)", RoleName(), peer ? "takes" : "no longer takes");
        if (!peer && g_role == 2) ClearProps("the partner no longer sends VCAR");
        g_peer = peer;
        g_peer_said_no = false, g_peer_wait_since = 0;
        g_have_sent = false;
        if (!peer) g_have_rx = false;
    }
    if (!peer && !g_peer_said_no && scene::PeerHelloKnown()) {
        if (!g_peer_wait_since) g_peer_wait_since = now_ms;
        if (now_ms - g_peer_wait_since > 10000) {
            g_peer_said_no = true;
            Log("[vcargo] %s: the partner's build does not take VCAR (no kCap2VehicleCargo in its scene CAPS): nothing is sent to it%s", RoleName(),
                g_role == 2 ? "; her copies of his vehicles are still cleared of his pieces (no props)" : "");
        }
    }
    if (!coop::WorldReady(nullptr)) {
        if (g_role == 2) ClearProps("this game left the world");
        g_n_cars = 0;
        return;
    }
    const std::uint32_t world = coop::LocalWorldSerial();
    if (g_world_known && world != g_world) {
        Log("[vcargo] %s: this game's world was loaded again: %s", RoleName(), g_role == 2 ? "her copies are read again (a new memo)" : "his census starts again");
        if (g_role == 2) ClearProps("her world was loaded again");
        g_memo.Clear();
        g_n_cars = 0;
        for (HostPiece& h : g_hp) h = HostPiece{};
        g_have_sent = false;
    }
    g_world = world, g_world_known = true;
    if (g_role == 1) DevCheckTick(now_ms);
    if (now_ms >= g_next_census) {
        g_next_census = now_ms + kCensusMs;
        if (g_role == 1) HostCensus(now_ms);
        else GuestCensus();
    }
    if (g_role == 2) PropsTick(now_ms);
}

bool InSharedCarrier(std::uint32_t idx, std::uint32_t code) noexcept {
    if (!g_on || g_role != 1 || idx >= kBagMax) return false;
    // round 43 review fix: a live read of the piece (its holder's carrier, Sam's carrier wins), not the last census (g_hp, up to 1 s old)
    return wcargo::LiveWhere(static_cast<int>(idx), code) == W::Where::shared_vehicle;
}

bool SkipInCensus(std::uint16_t idx) noexcept { return g_on && SkipHas(idx); }

bool DrawsOn(std::uintptr_t vehicle_entity) noexcept {
    if (!g_on || g_role != 2 || !g_peer || !g_have_rx || g_props_off) return false;
    if (NowMs() - g_rx_ms >= kStaleMs) return false;
    // only a vehicle the host's VCAR lists (a piece of his in it): else vehicle_sync's own cargo props stay as before
    for (unsigned i = 0; i < g_n_cars; ++i) {
        if (g_cars[i].entity != vehicle_entity) continue;
        for (unsigned v = 0; v < g_rx.nv; ++v)
            if (g_rx.v[v].host_id == g_cars[i].host_id && g_rx.v[v].n) return true;
    }
    return false;
}

namespace {
// The verdict on a cargo menu move (list, destination slot) for the guest; *first the piece it is about.
R::MoveKind Verdict(std::uintptr_t list, std::uintptr_t dst, std::int32_t* n_out, std::uintptr_t* first_out) {
    std::int32_t n = 0;
    if (!mem::Rd(list, n) || n <= 0 || n > 64) return R::MoveKind::none;
    const std::uintptr_t mgr = Mgr();
    R::MoveIn in;
    in.dst_shared = dst && IsSharedCarrier(mem::Q(dst + kSlotCarrier));
    std::uintptr_t first = 0;
    for (std::int32_t i = 0; i < n; ++i) {
        const std::uintptr_t p = mem::Q(list + 0x10 + 8ull * static_cast<unsigned>(i));
        const int idx = IndexOf(mgr, p);
        if (idx < 0) continue;
        if (!first) first = p;
        const std::uintptr_t li = mem::Q(p + kItem);
        std::uint32_t code = 0;
        if (!li || !mem::Rd(li + kLiCode, code)) continue;
        if (handover::IsProxy(static_cast<std::uint32_t>(idx), code)) in.any_proxy = true, first = p;
        const std::uintptr_t s = mem::Q(p + kHolder);
        if (s && IsSharedCarrier(mem::Q(s + kSlotCarrier))) {
            const R::MemoEntry* e = g_memo.Find(static_cast<std::uint16_t>(idx), code);
            if (e && !e->cleared) in.src_host_copy = true, first = p;
        }
    }
    if (n_out) *n_out = n;
    if (first_out) *first_out = first;
    return R::DecideMove(in);
}
}  // namespace

int MoveCheck(std::uintptr_t list, std::uintptr_t dst) noexcept {
    if (!g_on || g_role != 2 || !list || !g_n_cars) return 0;
    std::int32_t n = 0;
    std::uintptr_t first = 0;
    const std::uintptr_t mgr = Mgr();
    const R::MoveKind k = Verdict(list, dst, &n, &first);
    if (k == R::MoveKind::none) return 0;
    if (k == R::MoveKind::load_refused) ++g_refused_load;
    else ++g_refused_take;
    const int idx = IndexOf(mgr, first);
    if (g_refused_load + g_refused_take <= 50)
        Log("[vcargo] guest: refused a %s (%d piece(s), #%d): nothing moved (%u load(s), %u take(s) refused)", R::MoveName(k), n, idx, g_refused_load, g_refused_take);
    if (g_throttle.Allow(k, NowMs())) PostLine(R::MoveLine(k));
    return k == R::MoveKind::load_refused ? 1 : 2;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    switch (op) {
        case 0: Status(msg, cap); return true;
        case 1:
            if (!g_on) return Put(msg, cap, "vehicle_cargo 1: %s", R::GateText(g_gate)), false;
            if (!coop::WorldReady(nullptr)) return Put(msg, cap, "vehicle_cargo 1: not in the world"), false;
            if (g_role == 1) {
                g_have_sent = false;  // log the census again
                HostCensus(NowMs());
            } else {
                GuestCensus();
                Log("[vcargo] guest: census: %u shared vehicle(s) of the host's bound here; memo %u (%u cleared); %u uncleared piece(s) of his in her copies", g_n_cars,
                    g_memo.Count(false) + g_memo.Count(true), g_memo.Count(true), g_n_her);
            }
            Put(msg, cap, "vehicle_cargo 1: census logged");
            return true;
        case 2: return g_on ? GuestRequest(static_cast<unsigned>(v[1]), static_cast<std::uint32_t>(v[2]), msg, cap) : (Put(msg, cap, "vehicle_cargo: off"), false);
        case 3: return g_on ? DevLoad(static_cast<std::uint32_t>(v[1]), static_cast<std::uint8_t>(v[2] > 0 ? v[2] : 69), msg, cap) : (Put(msg, cap, "vehicle_cargo: off"), false);
        case 4: return g_on ? GuestLoadTest(msg, cap) : (Put(msg, cap, "vehicle_cargo: off"), false);
        default: break;
    }
    Put(msg, cap, "vehicle_cargo <0 status | 1 census | 2 [k] [vehicle] unload request (guest) | 3 [code] dev load (host) | 4 load test (guest)>");
    return false;
}

}  // namespace st::vcargo
