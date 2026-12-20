// Round 43 (M9 G69): one of the host's pieces carried by the guest as a proxy (handover.hpp; the pure part in handover_rules.hpp;
// docs/coop-session.md "Hand-over").
#include "handover.hpp"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "automation.hpp"
#include "cargo_rules.hpp"
#include "cargo_strip.hpp"
#include "coop_session.hpp"
#include "cut_diff.hpp"
#include "delivery_rules.hpp"
#include "game_api.hpp"
#include "guest_kit.hpp"
#include "handover_rules.hpp"
#include "link.hpp"
#include "log.hpp"
#include "native_ui.hpp"
#include "partner_source.hpp"
#include "scene_sync.hpp"
#include "vehicle_cargo.hpp"
#include "world_cargo.hpp"

namespace st::handover {
namespace {
namespace H = handrules;
namespace D = dlvrules;
namespace W = wcargorules;
namespace mem = partner::mem;

// ---------------------------------------------------------------- the baggage manager (world_cargo.cpp's verified fields)
// [0x147BF4968]: DSBaggage2 at +0x20 + i * 0x240, 7832 slots: +0x21 the state, +0x28 the list item (+0x34 NameCode, +0x3A
// attribute, +0x3B case, +0x3C contents, +0x54 ContentsDurability, +0x58 CaseDurability), +0x30 the coating, +0x34 the contents
// life, +0x38 the place (3 doubles), +0x80 held (1: on Sam), +0x90 the holder, +0xB0 the order, +0xD8 the entity index, +0x100 the
// amount. world_cargo checks the array's bytes at its Install (this module runs only when it is on).
constexpr std::uintptr_t kMgrGlobal = 0x7BF4968;
constexpr std::uintptr_t kArray = 0x20, kStride = 0x240, kUse = 0x21, kItem = 0x28, kCoat = 0x30, kLife = 0x34, kPos = 0x38, kHeld = 0x80, kHolder = 0x90,
                         kMission = 0xB0, kEntity = 0xD8, kAmount = 0x100, kCargoId = 0x18, kC0 = 0xC0;
constexpr std::uintptr_t kLiCode = 0x34, kLiAttr = 0x3A, kLiLifeDur = 0x54, kLiCoatDur = 0x58;
constexpr unsigned kBagMax = 7832;
// The game's condition getters (dev_tools.cpp's cargo wear, partner_gear's condition reads): their bytes say the fields.
constexpr std::uintptr_t kCoatGetter = 0x2CD1F90, kLifeGetter = 0x2CD1FE0;
constexpr const char* kCoatSig = "48 8B 41 28 C5 E8 57 D2 C5 F8 57 C0 8B 50 58 C4 E1 EA 2A D2 C5 F8 2E D0 7A 02 74 1B C5 FA 10 49 30";
constexpr const char* kLifeSig = "48 8B 41 28 C5 E8 57 D2 C5 F8 57 C0 8B 50 54 C4 E1 EA 2A D2 C5 F8 2E D0 7A 02 74 1B C5 FA 10 49 34";

// ---------------------------------------------------------------- state (game thread)
int g_role = 0;  // 1 host, 2 guest
H::Gate g_gate = H::Gate::off_solo;
bool g_on = false, g_checked = false, g_cond_ok = false;
H::Holds g_holds;      // host
H::Proxies g_px;       // guest
bool g_peer = false;   // the partner takes the hand-over now
unsigned g_rx_hand = 0, g_rx_proxy = 0, g_rx_bad = 0, g_tx = 0, g_tx_fail = 0, g_lines = 0, g_stale = 0, g_not_removed = 0;
bool (*g_delivering_fn)(std::uint16_t) noexcept = nullptr;  // round 43 (G67): delivery.cpp's pending deliveries
double g_now = 0;

std::uintptr_t B(std::uintptr_t rva) { return mem::Base() + rva; }
const char* RoleName() { return g_role == 1 ? "host" : g_role == 2 ? "guest" : "solo"; }

void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}

void Check() {
    if (g_checked) return;
    g_checked = true;
    g_cond_ok = mem::CodeMatches(B(kCoatGetter), kCoatSig) && mem::CodeMatches(B(kLifeGetter), kLifeSig);
    Log("[hand] %s: the game's condition getters (0x142CD1F90 coating +0x30 / +0x58, 0x142CD1FE0 contents life +0x34 / +0x54) %s", RoleName(),
        g_cond_ok ? "verified: the proxy gets the host's piece's condition" : "do NOT match: the condition is not read or set (the proxy keeps the game's own)");
}

// A list item that is a DSGameBaggageListItem (its vtable's verdict cached).
bool ListItemOk(std::uintptr_t li) {
    static std::uintptr_t ok_vt[8] = {}, bad_vt[8] = {};
    static unsigned n_ok = 0, n_bad = 0;
    const std::uintptr_t vt = li ? mem::Q(li) : 0;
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

bool LocalSam(double out[3]) {
    game::Entity* e = nullptr;
    game::WorldTransform t{};
    if (!game::TryGetLocalPlayer(&e) || !e || !game::TryGetTransform(e, &t)) return false;
    out[0] = t.pos.x, out[1] = t.pos.y, out[2] = t.pos.z;
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}

// ---------------------------------------------------------------- one piece, read now
struct Slot {
    bool read = false;
    std::uintptr_t bag = 0;
    std::uint8_t use = 0, held = 0;
    std::uint64_t holder = 0, mission = 0;
    std::uint64_t cid = 0;  // +0x18 the cargo id (an order's piece: its order id, its cargo slot in bits 48..53)
    std::int32_t c0 = 0;    // +0xC0 (the terminal's request builder takes only pieces with 0 there)
    std::int32_t entity = -1;
    float coat = 0, life = 0, amount = 0;
    double pos[3] = {};
    bool item_ok = false;
    std::uint32_t code = 0, life_dur = 0, coat_dur = 0;
    std::uint8_t attr = 0, kase = 0, contents = 0;
};
bool ValidState(std::uint8_t t) { return t && (static_cast<std::uint8_t>(t - 1) < 8 || t > 10); }
bool ReadSlot(int idx, Slot& s) {
    s = Slot{};
    if (idx < 0 || static_cast<unsigned>(idx) >= kBagMax) return false;
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return false;
    s.bag = mgr + kArray + kStride * static_cast<unsigned>(idx);
    std::uint8_t b[kAmount + 4];
    if (!mem::Read(s.bag, b, sizeof(b))) return false;
    s.read = true;
    s.use = b[kUse], s.held = b[kHeld];
    std::uintptr_t li = 0;
    std::memcpy(&li, b + kItem, 8);
    std::memcpy(&s.holder, b + kHolder, 8);
    std::memcpy(&s.mission, b + kMission, 8);
    std::memcpy(&s.cid, b + kCargoId, 8);
    std::memcpy(&s.c0, b + kC0, 4);
    std::memcpy(&s.entity, b + kEntity, 4);
    std::memcpy(&s.coat, b + kCoat, 4);
    std::memcpy(&s.life, b + kLife, 4);
    std::memcpy(&s.amount, b + kAmount, 4);
    std::memcpy(s.pos, b + kPos, sizeof(s.pos));
    std::uint8_t f[0x28] = {};  // list item +0x34 .. +0x5C
    if (s.use && ListItemOk(li) && mem::Read(li + kLiCode, f, sizeof(f))) {
        s.item_ok = true;
        std::memcpy(&s.code, f, 4);
        s.attr = f[kLiAttr - kLiCode], s.kase = f[kLiAttr - kLiCode + 1], s.contents = f[kLiAttr - kLiCode + 2];
        std::memcpy(&s.life_dur, f + (kLiLifeDur - kLiCode), 4);
        std::memcpy(&s.coat_dur, f + (kLiCoatDur - kLiCode), 4);
    }
    return true;
}
bool Ground(const Slot& s) { return ValidState(s.use) && !s.holder && s.held != 1 && s.entity >= 0; }

// The pieces of NameCode `code` in this world now: on this Sam, on the ground, elsewhere (a vehicle, a post, a carrier).
struct Count {
    bool read = false;
    unsigned on_sam = 0, ground = 0, other = 0;
    unsigned All() const { return on_sam + ground + other; }
};
Count CountCode(std::uint32_t code) {
    Count c;
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    if (!mgr) return c;
    constexpr unsigned kChunk = 256;
    static std::uint8_t buf[kChunk * kStride];
    for (unsigned base = 0; base < kBagMax; base += kChunk) {
        const unsigned cnt = kBagMax - base < kChunk ? kBagMax - base : kChunk;
        if (!mem::Read(mgr + kArray + kStride * base, buf, kStride * cnt)) continue;
        c.read = true;
        for (unsigned j = 0; j < cnt; ++j) {
            const std::uint8_t* b = buf + kStride * j;
            if (!ValidState(b[kUse])) continue;
            std::uintptr_t li = 0;
            std::memcpy(&li, b + kItem, 8);
            std::uint32_t k = 0;
            if (!li || !mem::Rd(li + kLiCode, k) || k != code || !ListItemOk(li)) continue;
            std::uint64_t holder = 0;
            std::int32_t ent = -1;
            std::memcpy(&holder, b + kHolder, 8);
            std::memcpy(&ent, b + kEntity, 4);
            if (b[kHeld] == 1) ++c.on_sam;
            else if (!holder && ent >= 0) ++c.ground;
            else ++c.other;
        }
    }
    return c;
}

void Post(H::Line l) {
    char name[64] = {};
    link::PeerName(name, sizeof(name), nullptr, nullptr);
    char line[160];
    H::LineText(l, name, line, sizeof(line));
    const bool q = nativeui::Post(line);
    Log("[hand] %s: native info log: \"%s\"%s", RoleName(), line, q ? " (queued)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)");
}

bool SendRaw(const std::uint8_t* b, std::size_t n, const char* what) {
    if (!n) {
        ++g_tx_fail;
        Log("[hand] %s: a %s did NOT encode", RoleName(), what);
        return false;
    }
    if (!wcargo::SendBag(b, n, what)) {
        ++g_tx_fail;
        Log("[hand] %s: a %s was not sent (the partner does not take BAG1 now)", RoleName(), what);
        return false;
    }
    ++g_tx;
    return true;
}

// ---------------------------------------------------------------- the host: his pieces granted to her
void SendHand(const H::Hold& h) {
    H::Hand m;
    m.kind = h.kind, m.flags = h.her_copy ? H::kHandHerCopy : 0, m.req = h.req, m.sid = h.sid;
    m.host_slot = h.host_slot >= 0 ? static_cast<std::uint16_t>(h.host_slot) : 0xFFFF;
    m.code = h.code, m.order = h.order, m.life = h.life, m.coat = h.coat;
    // round 43 (G67 review fix): his piece's cargo slot within its order, so her proxy can be that cargo in her sandbox
    Slot s;
    if (h.host_slot >= 0 && ReadSlot(h.host_slot, s) && s.item_ok && s.code == h.code && cargorules::OrderIdOf(s.mission) == h.order)
        m.cargo = H::CargoSlotOf(s.cid, h.order);
    std::uint8_t b[H::kHandSize];
    if (SendRaw(b, H::EncodeHand(m, b, sizeof(b)), "BAG1 hand-over"))
        Log("[hand] host: piece sid %u (NameCode 0x%08X, order %u) handed over to the guest (request #%u%s, try %u): her game makes its proxy; his piece stays where it "
            "lies in his world (his cargo slot %d of the order)",
            h.sid, h.code, h.order, h.req, h.her_copy ? ", her own copy" : "", h.hand_sent, m.cargo ? m.cargo - 1 : -1);
}

void Return(H::Hold& h, H::Back why) {
    if (!H::GiveBack(h, why)) {  // never handed (an offer the table did not grant): nothing was hers
        Log("[hand] host: piece sid %u: the offer ends (%s): never handed over", h.sid, H::BackText(why));
        return;
    }
    ++g_holds.returns;
    const bool released = wcargo::ReleaseGrant(h.sid, H::BackText(why));
    const bool told = g_peer && wcargo::SendRevoke(h.sid, h.code);
    Slot s;
    const bool there = ReadSlot(h.host_slot, s) && s.item_ok && s.code == h.code;
    const Count c = CountCode(h.code);
    Log("[hand] host: piece sid %u (NameCode 0x%08X) returned to the host (%s): exactly once (this hand-over's return 1 of 1, %u in all); the table's grant %s; "
        "the guest %s; his piece %s; in his world: %u piece(s) of that NameCode (%u on his Sam, %u on the ground, %u elsewhere)%s",
        h.sid, h.code, H::BackText(why), g_holds.returns, released ? "released" : "had already ended", told ? "told (a revoke)" : "not told (no link)",
        there ? (Ground(s) ? "lies where it lay" : vcargo::InSharedCarrier(static_cast<std::uint32_t>(h.host_slot), h.code) ? "is in his shared vehicle" : s.held == 1 ? "is on his Sam" : "is in his world") : "was not read at its slot", c.All(), c.on_sam, c.ground,
        c.other, c.read ? "" : " (NOT read)");
    Post(H::Line::host_back);
}

// world_cargo's grant handler: would the hand-over carry this piece to her now?
bool OnGrantAsk(const W::Entry& x) noexcept {
    if (!g_on || g_role != 1) return false;
    Check();
    const double now = link::NowMsPrecise();  // round 43 review fix: the tick's clock (HostTick compares t_offer with it)
    Slot s;
    const int slot = x.idx[W::kHostW];
    const bool rd = ReadSlot(slot, s) && s.item_ok && s.code == x.code && ValidState(s.use);
    H::PieceInfo pi;
    pi.item_ok = rd, pi.attr = s.attr, pi.kase = s.kase, pi.contents = s.contents, pi.order = cargorules::OrderIdOf(s.mission), pi.amount = s.amount,
    pi.code = x.code;
    H::GrantIn in;
    in.peer_takes = scene::PeerTakesHandover();
    in.kind = H::KindOf(pi);
    in.holds_active = g_holds.Active();
    in.piece_read = rd;
    // round 43 (G71): a piece in his shared vehicle's carrier is handed over as one on the ground is. Review fix: decided by a LIVE
    // read of the piece (its holder's carrier and type; Sam's carrier wins), not the 1 Hz vehicle census: a piece he just
    // unloaded onto his Sam is his, never granted
    const W::Where where = rd ? wcargo::LiveWhere(slot, x.code) : W::Where::unknown;
    const bool in_vehicle = rd && !Ground(s) && where == W::Where::shared_vehicle;
    in.piece_on_ground = rd && (Ground(s) || in_vehicle);
    in.already_held = g_holds.Find(x.sid) != nullptr;
    const H::GrantWhy w = H::DecideGrant(in);
    std::uint8_t life = cargorules::kCondUnknown, coat = cargorules::kCondUnknown;
    if (rd && g_cond_ok) life = cargorules::CondByte(s.life, s.life_dur), coat = cargorules::CondByte(s.coat, s.coat_dur);
    if (w != H::GrantWhy::ok) {
        ++g_holds.refused;
        Log("[hand] host: piece sid %u (NameCode 0x%08X, %s): not handed over: %s (read now: %s)", x.sid, x.code, H::KindText(in.kind), H::GrantWhyText(w),
            rd ? (Ground(s) ? "on the ground" : W::WhereText(where)) : "not readable");
        return false;
    }
    H::Hold* h = g_holds.Offer(x.sid, x.code, slot, in.kind, pi.order, life, coat, now);
    if (!h) return false;
    Log("[hand] host: piece sid %u (NameCode 0x%08X, %s, order %u, contents %.1f%%, coating %.1f%%) at his slot #%d %s: granted to the guest (the hand-over "
        "carries it)",
        x.sid, x.code, H::KindText(in.kind), pi.order, cargorules::CondPercent(life), cargorules::CondPercent(coat), slot,
        in_vehicle ? "in his shared vehicle" : "on the ground");
    return true;
}

void OnProxy(const H::ProxyMsg& m) {
    ++g_rx_proxy;
    H::Hold* h = g_holds.Find(m.sid);
    if (!h) {
        ++g_stale;
        Log("[hand] host: the guest's proxy of piece sid %u: %s: no hand-over of it is open (returned before): nothing changes", m.sid, H::PStateText(m.state));
        return;
    }
    const H::HoldState was = h->st;
    const H::HoldStep st = H::OnProxyMsg(*h, m.state, g_now);
    if (m.slot != 0xFFFF) h->her_slot = m.slot;
    Log("[hand] host: the guest's proxy of piece sid %u (NameCode 0x%08X): %s (her slot %d, at (%.2f, %.2f, %.2f))", m.sid, m.code, H::PStateText(m.state), h->her_slot,
        static_cast<double>(m.pos[0]), static_cast<double>(m.pos[1]), static_cast<double>(m.pos[2]));
    if (was == H::HoldState::handed && h->st == H::HoldState::carried) {
        ++g_holds.handed;
        Log("[hand] host: piece sid %u: the guest carries its proxy; the table's owner: the guest; his piece stays in his world", m.sid);
        Post(H::Line::host_given);
    }
    if (st.act == H::HoldAct::give_back) Return(*h, st.why);
}

void HostTick(double now) {
    for (H::Hold& h : g_holds.h) {
        if (h.st == H::HoldState::free || h.st == H::HoldState::returned) continue;
        W::Entry e;
        H::Seen seen = H::Seen::missing;
        if (wcargo::TableEntry(h.sid, &e)) {
            seen = e.owner == W::Owner::guest ? H::Seen::owner_guest : e.owner == W::Owner::host ? H::Seen::owner_host : H::Seen::owner_none;
            if (seen == H::Seen::owner_guest && h.st == H::HoldState::offered) {
                h.req = e.owner_req;
                h.her_copy = e.owner_req >= 0x80000000u;  // world_cargo's synthetic request: her own copy picked up in her world
            }
        }
        const H::HoldStep st = H::StepHold(h, seen, g_peer, now);
        switch (st.act) {
            case H::HoldAct::none: break;
            case H::HoldAct::send_hand: SendHand(h); break;
            case H::HoldAct::give_back: Return(h, st.why); break;
            case H::HoldAct::cancel:
                ++g_holds.cancels;
                Log("[hand] host: piece sid %u: the offer ends (%s): never handed over", h.sid, H::BackText(st.why));
                h.st = H::HoldState::free;
                break;
        }
    }
}

// ---------------------------------------------------------------- the guest: her proxies
void SendProxy(const H::Proxy& p, H::PState s, const double* pos) {
    H::ProxyMsg m;
    m.state = s, m.req = p.req, m.sid = p.sid, m.code = p.code;
    m.slot = p.slot >= 0 ? static_cast<std::uint16_t>(p.slot) : 0xFFFF;
    if (pos) m.pos[0] = static_cast<float>(pos[0]), m.pos[1] = static_cast<float>(pos[1]), m.pos[2] = static_cast<float>(pos[2]);
    if (!W::Finite3(m.pos)) m.pos[0] = m.pos[1] = m.pos[2] = 0;
    std::uint8_t b[H::kProxySize];
    SendRaw(b, H::EncodeProxy(m, b, sizeof(b)), "BAG1 proxy state");
}

// Her held slots of NameCode `code` (cargo_strip's read of what her Sam holds).
unsigned HeldSlots(std::uint32_t code, std::uint32_t* out, unsigned cap, bool* read) {
    static cargostrip::HeldPiece buf[96];
    int n = 0, total = 0;
    *read = cargostrip::ReadSamPieces(buf, 96, &n, &total);
    unsigned k = 0;
    for (int i = 0; i < n && k < cap; ++i)
        if (buf[i].code == code) out[k++] = buf[i].idx;
    return k;
}

// The proxy's condition: the host's piece's (the game's own fields; the getters verified).
void SetCondition(const H::Proxy& p) {
    if (!g_cond_ok) {
        Log("[hand] guest: proxy of piece sid %u: its condition is the game's own (the condition getters did not match)", p.sid);
        return;
    }
    Slot s;
    if (!ReadSlot(p.slot, s) || !s.item_ok || s.code != p.code) return;
    const double life = H::ValueOf(p.life, s.life_dur), coat = H::ValueOf(p.coat, s.coat_dur);
    unsigned set = 0;
    SIZE_T put = 0;
    if (life >= 0) {
        const float v = static_cast<float>(life);
        set += WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(s.bag + kLife), &v, 4, &put) && put == 4 ? 1u : 0u;
    }
    if (coat >= 0) {
        const float v = static_cast<float>(coat);
        set += WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(s.bag + kCoat), &v, 4, &put) && put == 4 ? 1u : 0u;
    }
    Slot a;
    ReadSlot(p.slot, a);
    Log("[hand] guest: proxy of piece sid %u: condition set from the host's piece (%u field(s)): contents %.1f%% -> %.1f%%, coating %.1f%% -> %.1f%% (the host's: %.1f%% / "
        "%.1f%%)",
        p.sid, set, cargorules::CondPercent(cargorules::CondByte(s.life, s.life_dur)), cargorules::CondPercent(cargorules::CondByte(a.life, a.life_dur)),
        cargorules::CondPercent(cargorules::CondByte(s.coat, s.coat_dur)), cargorules::CondPercent(cargorules::CondByte(a.coat, a.coat_dur)),
        cargorules::CondPercent(p.life), cargorules::CondPercent(p.coat));
}

// Round 43 (G67 review fix): her proxy becomes his order's cargo in HER sandbox (its order key +0xB0 and its cargo id +0x18, his
// piece's), so her terminal's own request builder 0x1433BD3B0 puts it in that order's entry and her evaluation detour
// (delivery.cpp) takes it out and asks his game. Only with the delivery on (it set the delivering fn), on a redirected save (OnHand
// checks), for a made proxy (not her own copy: it is that cargo already), and only when no other piece of her world is that cargo
// (the game's cargo-id lookups would find two). Nothing in her world completes his order with it: the detour takes the entry out
// (her main and sub order successes are refused by the G41 lock too); G50 and G62 know the proxy by its slot, not its order.
// r15 B3 (F9): tried at Made and then every second until made (her terminal lists the proxy only then). Another piece of her world
// with that cargo id: its +0x18 cleared first when it is not on her Sam (a locker / shelf copy, a mirrored start's cargo, a
// copy the strip broke); one on her Sam is her own copy of that cargo (F10: her delivery group joins it), so the tag waits.
// True: done (tagged, or nothing to tag, or no cargo slot from an older host); false: tried again later.
bool TagOrder(H::Proxy& p) {
    if (!g_delivering_fn || (p.her_copy && !p.untagged) || !p.order) return p.tagged = true, true;  // her own copy is that cargo already
    const std::uint64_t cid = H::CargoIdOf(p.order, p.cargo);
    Slot s;
    const bool rd = ReadSlot(p.slot, s) && s.item_ok && s.code == p.code;
    const std::uintptr_t mgr = mem::Q(B(kMgrGlobal));
    int other = -1;
    bool other_sam = false;
    for (unsigned i = 0; cid && rd && mgr && i < kBagMax && other < 0; ++i) {
        if (static_cast<int>(i) == p.slot) continue;
        const std::uintptr_t b = mgr + kArray + kStride * i;
        std::uint8_t use = 0, held = 0;
        std::uint64_t id = 0;
        if (mem::Rd(b + kUse, use) && ValidState(use) && mem::Rd(b + kCargoId, id) && id == cid) {
            other = static_cast<int>(i);
            other_sam = mem::Rd(b + kHeld, held) && held == 1;
        }
    }
    const D::TagDo d = D::DecideTag(rd && mgr, cid != 0, other, other_sam);
    ++p.tag_tries;
    const bool log = p.tag_tries <= 2 || p.tag_tries % 30 == 0;  // the first tries, then every 30 s
    switch (d) {
        case D::TagDo::no_cargo_slot:
            Log("[hand] guest: proxy of piece sid %u: the host sent no cargo slot of his order %u (an older build): her terminal does not list it (no order key)", p.sid, p.order);
            return p.tagged = true, true;
        case D::TagDo::unread:
            if (log) Log("[hand] guest: proxy of piece sid %u: not read at her slot #%d: no order key yet (try %u)", p.sid, p.slot, p.tag_tries);
            return false;
        case D::TagDo::wait_other_on_sam:
            if (log)
                Log("[hand] guest: proxy of piece sid %u (order %u, cargo slot %u): her own piece #%d on her Sam is that cargo already: no order key yet (try %u; her "
                    "delivery group joins her copy)", p.sid, p.order, p.cargo - 1u, other, p.tag_tries);
            return false;
        case D::TagDo::clear_other_then_tag: {
            const std::uintptr_t ob = mgr + kArray + kStride * static_cast<unsigned>(other);
            const std::uint64_t zero = 0;
            SIZE_T put = 0;
            const bool cleared = WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(ob + kCargoId), &zero, 8, &put) && put == 8;
            Log("[hand] guest: proxy of piece sid %u (order %u, cargo slot %u): her world's piece #%d (not on her Sam) had that cargo id: %s", p.sid, p.order, p.cargo - 1u,
                other, cleared ? "cleared (+0x18 = 0: her terminal lists the proxy alone)" : "could NOT be cleared (tried again)");
            if (!cleared) return false;
            break;
        }
        case D::TagDo::tag: break;
    }
    const std::uint64_t key = p.order;
    SIZE_T put = 0, put2 = 0;
    const bool ok = WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(s.bag + kMission), &key, 8, &put) && put == 8 &&
                    WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(s.bag + kCargoId), &cid, 8, &put2) && put2 == 8;
    Slot a;
    ReadSlot(p.slot, a);
    Log("[hand] guest: proxy of piece sid %u (her slot #%d): %s his order %u's cargo slot %u in her sandbox (order key %llu -> %llu, cargo id 0x%llX -> 0x%llX, +0xC0 %d%s): her "
        "terminal lists it for that order, her detour asks his game",
        p.sid, p.slot, ok ? "made" : "could NOT be made", p.order, p.cargo - 1u, static_cast<unsigned long long>(s.mission), static_cast<unsigned long long>(a.mission),
        static_cast<unsigned long long>(s.cid), static_cast<unsigned long long>(a.cid), a.c0, p.tag_tries > 1 ? "; a retry" : "");
    if (ok) p.tagged = true;
    return ok;
}

void Made(H::Proxy& p, double now) {
    p.st = H::ProxyState::on_sam, p.t_made = now;
    ++g_px.made;
    SetCondition(p);
    if (!TagOrder(p)) p.t_tag = now + 1000;
    Slot s;
    ReadSlot(p.slot, s);
    Log("[hand] guest: the host's piece sid %u (NameCode 0x%08X, order %u on his side) is on her Sam as a proxy (her slot #%d%s): she carries it", p.sid, p.code, p.order,
        p.slot, p.her_copy ? ", her own copy" : ", made by the game's CreateAndAddBaggageToPlayer");
    SendProxy(p, H::PState::made, s.read ? s.pos : nullptr);
    Post(H::Line::her_received);
}

void Fail(H::Proxy& p, const char* why) {
    ++g_px.failed;
    Log("[hand] guest: the host's piece sid %u (NameCode 0x%08X): its proxy was NOT made (%s): the piece stays the host's", p.sid, p.code, why);
    SendProxy(p, H::PState::failed, nullptr);
    p = H::Proxy{};
}

// The grant ends on her side: her proxy deleted (the game's own DeleteBaggage), the piece the host's again.
void Remove(H::Proxy& p, const char* why, bool tell) {
    const char* w = nullptr;
    const bool ok = p.slot >= 0 && cargostrip::ProxyDelete(static_cast<std::uint32_t>(p.slot), p.code, &w);
    if (ok) ++g_px.removed;
    else ++g_not_removed;
    Log("[hand] guest: proxy of the host's piece sid %u (NameCode 0x%08X, her slot #%d): %s (%s)%s", p.sid, p.code, p.slot,
        ok ? "removed from her world with the game's DeleteBaggage" : "could NOT be removed", ok ? why : (w ? w : "no slot"), ok ? cargostrip::DeferredSuffix(w) : "");
    if (tell && ok) SendProxy(p, H::PState::removed, nullptr);
    Post(H::Line::her_back);
    p = H::Proxy{};
}

void OnHand(const H::Hand& m, double now) {
    ++g_rx_hand;
    if (H::Proxy* p = g_px.Find(m.sid)) {  // a resent HAND: the same proxy
        if (p->st != H::ProxyState::making) SendProxy(*p, H::PState::made, nullptr);
        Log("[hand] guest: the host's hand-over of piece sid %u again (try): the proxy %s", m.sid, p->st == H::ProxyState::making ? "is being made" : "exists (told again)");
        return;
    }
    H::Proxy tmp;
    tmp.sid = m.sid, tmp.code = m.code, tmp.req = m.req;
    if (!automation::SavesRedirected()) return Fail(tmp, "her saves are not redirected: no piece is made on a real save");
    if (!coop::WorldReady(nullptr)) return Fail(tmp, "her world is not ready");
    if (!H::Proxyable(m.kind)) return Fail(tmp, H::KindText(m.kind));
    H::Proxy* p = g_px.New(m.sid);
    if (!p) return Fail(tmp, "32 proxies on her already");
    p->code = m.code, p->req = m.req, p->order = m.order, p->kind = m.kind, p->life = m.life, p->coat = m.coat, p->cargo = m.cargo;
    p->her_copy = (m.flags & H::kHandHerCopy) != 0;
    p->serial = coop::LocalWorldSerial();
    bool read = false;
    std::uint32_t slots[H::kBefore];
    const unsigned n = HeldSlots(m.code, slots, H::kBefore, &read);
    if (!read) return Fail(*p, "her Sam's pieces were not read");
    if (p->her_copy) {  // her own copy of it, picked up in her world: it is the proxy
        int best = -1;
        for (unsigned i = 0; i < n; ++i) best = static_cast<int>(slots[i]) > best ? static_cast<int>(slots[i]) : best;
        if (best < 0) return Fail(*p, "her copy is not on her Sam");
        p->slot = best;
        Slot hs;  // world_cargo's cargo_spawn made it: no order key of its own (a copy from her save has his order's)
        p->untagged = p->order && ReadSlot(best, hs) && hs.item_ok && hs.code == p->code && hs.mission == 0;
        Log("[hand] guest: the host grants her own copy of his piece sid %u (NameCode 0x%08X, her slot #%d%s): it is the proxy", p->sid, p->code, best,
            p->untagged ? "; made in her world: no order key of its own" : "");
        return Made(*p, now);
    }
    std::memcpy(p->before, slots, sizeof(std::uint32_t) * n);
    p->n_before = n;
    const char* why = nullptr;
    if (!guestkit::GiveToSam(m.code, &why)) return Fail(*p, why ? why : "the create was not requested");
    p->st = H::ProxyState::making, p->t_make = now, p->tries = 0;
    Log("[hand] guest: the host hands over his piece sid %u (NameCode 0x%08X, order %u on his side, contents %.1f%%, coating %.1f%%): its proxy requested on her Sam "
        "(the game's CreateAndAddBaggageToPlayer; %u of that NameCode on her Sam before)",
        p->sid, p->code, p->order, cargorules::CondPercent(p->life), cargorules::CondPercent(p->coat), n);
}

void OnAnswer(const W::Answer& a) noexcept {
    if (!g_on || g_role != 2) return;
    H::Proxy* p = g_px.Find(a.sid);
    if (a.verdict == W::Verdict::granted) {
        Log("[hand] guest: the host granted piece sid %u: its hand-over follows", a.sid);
        return;
    }
    if (!p) return;
    if (a.verdict == W::Verdict::revoked && a.req == 0) Remove(*p, "the host revoked the grant", true);
}

void GuestTick(double now) {
    const std::uint32_t serial = coop::LocalWorldSerial();
    const bool ready = coop::WorldReady(nullptr);
    // GitHub issue #2 r5 stage 3: a followed cutscene's diverged copy is contained (cut_diff.cpp): her proxies' states (dropped,
    // picked, gone) are not watched, so none is sent, until its end + 10 s (then read and sent as they are; a load of the host's
    // save in between takes them with her world as any load does)
    const bool held = cutdiff::RelaysHeld();
    double sam[3] = {};
    const bool have_sam = ready && LocalSam(sam);
    for (H::Proxy& p : g_px.p) {
        if (p.st == H::ProxyState::free) continue;
        if (p.serial != serial) {  // her world was loaded again: the proxy went with the world it lived in
            ++g_px.left;
            Log("[hand] guest: proxy of the host's piece sid %u: her world was loaded again (load #%u -> #%u): it went with that world (nothing to delete)", p.sid, p.serial,
                serial);
            if (g_peer) SendProxy(p, H::PState::left, nullptr);
            Post(H::Line::her_back);
            p = H::Proxy{};
            continue;
        }
        if (!g_peer) {
            Remove(p, "the link went (the host no longer takes the hand-over)", false);
            continue;
        }
        if (!ready) continue;
        if (held && p.st != H::ProxyState::making) continue;
        if (p.st == H::ProxyState::making) {
            if (now - p.t_make < H::kArriveMs * (p.tries + 1)) continue;
            ++p.tries;
            bool read = false;
            std::uint32_t slots[H::kBefore];
            const unsigned n = HeldSlots(p.code, slots, H::kBefore, &read);
            const int slot = read ? H::NewSlot(p.before, p.n_before, slots, n) : -1;
            if (slot >= 0) {
                p.slot = slot;
                Made(p, now);
            } else if (p.tries >= H::kArriveTries) {
                Fail(p, "no new piece of that NameCode on her Sam after the create");
            }
            continue;
        }
        if (!p.tagged && now >= p.t_tag && !TagOrder(p)) p.t_tag = now + 1000;  // r15 B3 (F9)
        Slot s;
        H::SlotRead r;
        r.read = ReadSlot(p.slot, s);
        r.use = ValidState(s.use) ? s.use : 0, r.same_code = s.item_ok && s.code == p.code, r.held = s.held, r.holder = s.holder != 0, r.entity = s.entity >= 0;
        if (have_sam) {
            const double dx = s.pos[0] - sam[0], dy = s.pos[1] - sam[1], dz = s.pos[2] - sam[2];
            r.dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        } else if (s.held == 1) {
            r.dist = 0;
        }
        const H::Where w = H::WhereOf(r);
        if (w == H::Where::gone) {
            ++g_px.gone;
            Log("[hand] guest: proxy of the host's piece sid %u (her slot #%d): gone from her world (delivered, destroyed or taken by the game)", p.sid, p.slot);
            SendProxy(p, H::PState::gone, nullptr);
            Post(H::Line::her_back);
            p = H::Proxy{};
            continue;
        }
        if (w == H::Where::on_ground && p.st != H::ProxyState::on_ground) {
            p.st = H::ProxyState::on_ground;
            Log("[hand] guest: proxy of the host's piece sid %u: put on the ground in her world at (%.2f, %.2f, %.2f)", p.sid, s.pos[0], s.pos[1], s.pos[2]);
            SendProxy(p, H::PState::dropped, s.pos);
        } else if (w == H::Where::on_sam && p.st != H::ProxyState::on_sam) {
            p.st = H::ProxyState::on_sam;
            Log("[hand] guest: proxy of the host's piece sid %u: on her Sam again", p.sid);
            SendProxy(p, H::PState::picked, s.pos);
        }
        double rx = 0;
        const int g = wcargo::HostGranted(p.sid, &rx);
        if (H::CensusRevokes(g, rx, p.t_made) && !(g_delivering_fn && g_delivering_fn(p.sid)))
            Remove(p, "the host's census says the grant ended", true);
    }
}

bool OnBag(const std::uint8_t* b, std::size_t n, double now) noexcept {
    if (!g_on) return false;
    const std::uint8_t t = W::TypeOf(b, n);
    if (t == H::kTypeHand) {
        H::Hand m;
        if (g_role != 2 || !H::DecodeHand(b, n, m)) return ++g_rx_bad, false;
        OnHand(m, now);
        return true;
    }
    if (t == H::kTypeProxy) {
        H::ProxyMsg m;
        if (g_role != 1 || !H::DecodeProxy(b, n, m)) return ++g_rx_bad, false;
        g_now = now;
        OnProxy(m);
        return true;
    }
    return false;
}

std::uint16_t ProxySid(std::uint16_t idx, std::uint32_t code) noexcept {
    if (g_role != 2) return 0;
    if (idx == 0xFFFF) {  // world_cargo's "does she carry a proxy of sid `code`"
        const H::Proxy* p = g_px.Find(static_cast<std::uint16_t>(code));
        return p && p->st != H::ProxyState::making ? p->sid : 0;
    }
    const H::Proxy* p = g_px.BySlot(idx, code);
    return p ? p->sid : 0;
}

}  // namespace

void Install(const Config& cfg) noexcept {
    g_role = cfg.role == Role::host ? 1 : cfg.role == Role::guest ? 2 : 0;
    g_gate = H::GateOf(g_role, cfg.host_save, cfg.handover, wcargo::Takes());
    if (g_role == 0) return;
    g_on = g_gate == H::Gate::on;
    if (g_on) {
        wcargo::SetHandHandler(&OnBag);
        if (g_role == 1) wcargo::SetGrantHandler(&OnGrantAsk);
        else wcargo::SetAnswerHandler(&OnAnswer), wcargo::SetProxySidFn(&ProxySid);
    }
    Log("[hand] %s: hand-over %s%s", RoleName(), H::GateText(g_gate),
        !g_on ? "" : g_role == 1 ? " (his order cargo lying on the ground can be granted to the guest; his piece stays in his world, she carries a proxy)"
                                 : " (a piece the host grants her is a proxy on her Sam, removed when the grant ends; never on a real save)");
}

bool Takes() noexcept { return g_on; }

void Tick(double now_ms) noexcept {
    if (!g_on) return;
    g_now = now_ms;
    Check();
    const bool peer = scene::PeerTakesHandover();
    if (peer != g_peer) {
        Log("[hand] %s: the partner %s the hand-over (scene CAPS kCap2Handover)", RoleName(), peer ? "takes" : "no longer takes");
        g_peer = peer;
    }
    if (g_role == 1) HostTick(now_ms);
    else GuestTick(now_ms);
}

bool IsProxy(std::uint32_t idx, std::uint32_t code) noexcept {
    if (!g_on || g_role != 2) return false;
    for (const H::Proxy& p : g_px.p) {
        if (p.st == H::ProxyState::free || p.code != code) continue;
        if (p.st != H::ProxyState::making && p.slot >= 0 && static_cast<std::uint32_t>(p.slot) == idx) return true;
        if (p.st == H::ProxyState::making) {  // the piece being made: a slot of that NameCode not held before the create
            bool before = false;
            for (unsigned k = 0; k < p.n_before; ++k) before = before || p.before[k] == idx;
            if (!before) return true;
        }
    }
    return false;
}

bool HoldOf(std::uint16_t sid, HoldView* out) noexcept {
    if (!g_on || g_role != 1 || !out) return false;
    const H::Hold* h = g_holds.Find(sid);
    if (!h) return false;
    out->carried = h->st == H::HoldState::carried, out->sid = h->sid, out->code = h->code, out->order = h->order, out->host_slot = h->host_slot;
    return true;
}

bool EndForDelivery(std::uint16_t sid) noexcept {
    if (!g_on || g_role != 1) return false;
    H::Hold* h = g_holds.Find(sid);
    if (!h || !H::GiveBack(*h, H::Back::delivered)) return false;
    ++g_holds.delivered;
    const bool released = wcargo::ReleaseGrant(h->sid, H::BackText(H::Back::delivered));
    const Count c = CountCode(h->code);
    Log("[hand] host: piece sid %u (NameCode 0x%08X): the hand-over ends exactly once: %s; nothing goes back (no revoke: her answer removes her proxy); the table's "
        "grant %s; in his world now: %u piece(s) of that NameCode (%u on his Sam, %u on the ground, %u elsewhere)%s",
        h->sid, h->code, H::BackText(H::Back::delivered), released ? "released" : "had already ended", c.All(), c.on_sam, c.ground, c.other, c.read ? "" : " (NOT read)");
    return true;
}

unsigned ProxiesNow(ProxyView* out, unsigned cap) noexcept {
    if (!g_on || g_role != 2 || !out) return 0;
    unsigned n = 0;
    for (const H::Proxy& p : g_px.p) {
        if (n >= cap || p.st == H::ProxyState::free || p.st == H::ProxyState::making || p.slot < 0) continue;
        ProxyView& v = out[n++];
        v.sid = p.sid, v.code = p.code, v.order = p.order, v.slot = p.slot, v.life = p.life, v.coat = p.coat;
    }
    return n;
}

std::uint16_t ProxySidAt(std::uint32_t idx, std::uint32_t code) noexcept {
    if (!g_on || g_role != 2) return 0;
    for (const H::Proxy& p : g_px.p)
        if (p.st != H::ProxyState::free && p.st != H::ProxyState::making && p.code == code && p.slot >= 0 && static_cast<std::uint32_t>(p.slot) == idx) return p.sid;
    return 0;
}

bool ProxyDelivered(std::uint16_t sid, bool* removed) noexcept {
    if (removed) *removed = false;
    if (!g_on || g_role != 2) return false;
    H::Proxy* p = g_px.Find(sid);
    if (!p || p->st == H::ProxyState::making) return false;
    const char* w = nullptr;
    const bool ok = p->slot >= 0 && cargostrip::ProxyDelete(static_cast<std::uint32_t>(p->slot), p->code, &w);
    if (ok) ++g_px.delivered;
    else ++g_not_removed;
    if (removed) *removed = ok;
    Log("[hand] guest: proxy of the host's piece sid %u (NameCode 0x%08X, her slot #%d): %s (the host's game delivered his piece: it left the hand-over)%s", p->sid,
        p->code, p->slot, ok ? "removed from her world with the game's DeleteBaggage" : w ? w : "could NOT be removed", ok ? cargostrip::DeferredSuffix(w) : "");
    *p = H::Proxy{};
    return true;
}

void SetDeliveringFn(bool (*fn)(std::uint16_t sid) noexcept) noexcept { g_delivering_fn = fn; }

unsigned CarriedNow(CarriedView* out, unsigned cap) noexcept {
    if (!g_on || g_role != 1 || !out) return 0;
    unsigned n = 0;
    for (const H::Hold& h : g_holds.h) {
        if (n >= cap || h.st != H::HoldState::carried) continue;
        CarriedView& v = out[n++];
        v.sid = h.sid, v.code = h.code, v.host_slot = h.host_slot, v.dropped = h.dropped;
    }
    return n;
}

bool EndForTheft(std::uint16_t sid) noexcept {
    if (!g_on || g_role != 1) return false;
    H::Hold* h = g_holds.Find(sid);
    if (!h || !H::GiveBack(*h, H::Back::stolen)) return false;
    ++g_holds.stolen;
    const bool released = wcargo::ReleaseGrant(h->sid, H::BackText(H::Back::stolen));
    const Count c = CountCode(h->code);
    Log("[hand] host: piece sid %u (NameCode 0x%08X): the hand-over ends exactly once: %s; no give-back, no revoke (the THEFT message removes her proxy); the "
        "table's grant %s; in his world now: %u piece(s) of that NameCode (%u on his Sam, %u on the ground, %u elsewhere)%s",
        h->sid, h->code, H::BackText(H::Back::stolen), released ? "released" : "had already ended", c.All(), c.on_sam, c.ground, c.other, c.read ? "" : " (NOT read)");
    return true;
}

bool ProxyStolen(std::uint16_t sid, bool* removed) noexcept {
    if (removed) *removed = false;
    if (!g_on || g_role != 2) return false;
    H::Proxy* p = g_px.Find(sid);
    if (!p || p->st == H::ProxyState::making) return false;
    const char* w = nullptr;
    const bool ok = p->slot >= 0 && cargostrip::ProxyDelete(static_cast<std::uint32_t>(p->slot), p->code, &w);
    if (ok) ++g_px.stolen;
    else ++g_not_removed;
    if (removed) *removed = ok;
    Log("[hand] guest: proxy of the host's piece sid %u (NameCode 0x%08X, her slot #%d): %s (a MULE stole it: his piece is in his MULE post)%s", p->sid, p->code,
        p->slot, ok ? "removed from her world with the game's DeleteBaggage" : w ? w : "could NOT be removed", ok ? cargostrip::DeferredSuffix(w) : "");
    *p = H::Proxy{};
    return true;
}

bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const int op = static_cast<int>(v[0]);
    if (op == 0) {
        Log("[hand] status (%s: %s; partner takes the hand-over: %s; condition getters %s): host holds %u active, %u offer(s), %u handed, %u returned, %u cancelled, %u "
            "refused, %u delivered, %u stolen; guest proxies %u active, %u made, %u failed, %u removed, %u removal(s) failed, %u gone, %u left with her world, %u delivered, %u "
            "stolen; rx %u "
            "hand-over(s), %u proxy state(s), %u bad, %u stale; tx %u (%u failed)",
            RoleName(), H::GateText(g_gate), g_peer ? "yes" : "no", g_cond_ok ? "verified" : "not verified", g_holds.Active(), g_holds.offers, g_holds.handed,
            g_holds.returns, g_holds.cancels, g_holds.refused, g_holds.delivered, g_holds.stolen, g_px.Active(), g_px.made, g_px.failed, g_px.removed, g_not_removed, g_px.gone,
            g_px.left, g_px.delivered, g_px.stolen, g_rx_hand, g_rx_proxy, g_rx_bad, g_stale, g_tx, g_tx_fail);
        for (const H::Hold& h : g_holds.h)
            if (h.st != H::HoldState::free)
                Log("[hand] status:   hold sid %u NameCode 0x%08X state %u (%s), her slot %d", h.sid, h.code, static_cast<unsigned>(h.st),
                    h.st == H::HoldState::returned ? H::BackText(h.back) : "open", h.her_slot);
        for (const H::Proxy& p : g_px.p)
            if (p.st != H::ProxyState::free)
                Log("[hand] status:   proxy sid %u NameCode 0x%08X state %u, her slot %d", p.sid, p.code, static_cast<unsigned>(p.st), p.slot);
        Put(msg, cap, "hand-over: %s; holds %u, returned %u; proxies %u", H::GateText(g_gate), g_holds.Active(), g_holds.returns, g_px.Active());
        return true;
    }
    if (op == 1) {
        if (!(v[1] >= 1 && v[1] <= 4294967295.0)) return Put(msg, cap, "handover 1 <NameCode>"), false;
        const std::uint32_t code = static_cast<std::uint32_t>(v[1]);
        if (!coop::WorldReady(nullptr)) return Put(msg, cap, "handover 1: not in the world"), false;
        const Count c = CountCode(code);
        if (!c.read) return Put(msg, cap, "handover 1: the baggage manager was not read"), false;
        Log("[hand] %s: count: NameCode %u (0x%08X) in this world: %u piece(s) (%u on Sam, %u on the ground, %u elsewhere)", RoleName(), code, code, c.All(), c.on_sam,
            c.ground, c.other);
        Put(msg, cap, "hand-over count: %u piece(s) of 0x%08X", c.All(), code);
        return true;
    }
    Put(msg, cap, "handover: 0 status, 1 <NameCode> count the pieces of that NameCode in this world");
    return false;
}

}  // namespace st::handover
