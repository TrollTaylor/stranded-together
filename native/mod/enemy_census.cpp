// Enemy census (enemy sync P0): see enemy_census.hpp and docs/enemy-sync.md section 3.
#include "enemy_census.hpp"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "actor_index.hpp"
#include "dev_tools.hpp"
#include "game_api.hpp"
#include "log.hpp"
#include "partner_source.hpp"
#include "vehicle_share.hpp"

namespace st::enemy {
namespace {

namespace mem = partner::mem;
using mem::Q;

constexpr std::uintptr_t kImage = 0x140000000ull;  // ds.exe VAs at its preferred base
std::uintptr_t A(std::uintptr_t va) noexcept { return mem::Base() + (va - kImage); }

// ---------------------------------------------------------------- game addresses (ds.exe Director's Cut; docs/enemy-sync.md 3.2)
constexpr std::uintptr_t kRegGlobal = 0x147BBB8C0;   // the game actor registry
constexpr std::uintptr_t kNpcGlobal = 0x147BF29B8;   // the NPC manager (GUID -> NPC record)
constexpr std::uintptr_t kMuleGlobal = 0x147BF09D8;  // the MULE manager
constexpr std::uintptr_t kActorXf = 0x141A87230;     // GameActor vfunc +0x18: lea rax, [rcx + 0x28]; ret
// the registry: +0x440 group count, +0x448 groups, +0x4B0 the type limit; a group: +0x30 first slot, +0x40 count, +0x48 actors
constexpr std::uintptr_t kRegGroupCount = 0x440, kRegGroups = 0x448, kRegTypeLimit = 0x4B0;
constexpr std::uintptr_t kGrpFirst = 0x30, kGrpCount = 0x40, kGrpActors = 0x48;
// an actor: +0x08 id, +0x20 in use, +0x24 state (2 = its entity is in the world), +0x28 transform, +0x68 entity ref (entity + 0x20)
constexpr std::uintptr_t kActId = 0x08, kActInUse = 0x20, kActState = 0x24, kActXf = 0x28, kActEntRef = 0x68, kActLowLod = 0x8D;
// DSMuleGameActor: +0x110 the alert it keeps while not in the world (3 / 5), +0x120 / +0x124 flags (+0x124 bit 12 sequence-only),
// +0xEA4 (bits 13 / 14: a sequence requires / occupies it)
constexpr std::uintptr_t kMuleAlert = 0x110, kMuleFlags120 = 0x120, kMuleFlags124 = 0x124, kMuleSeq = 0xEA4;
// the NPC manager: +0x78 the main GUID map (data, +0x80 count, +0x84 capacity), per-kind managers at +8 + kind * 8 (their map at
// +0x18, capacity +0x24), kind 6's map at +0x48 (capacity +0x54); a record: +0x00 kind, +0x20 actor id
constexpr std::uintptr_t kNpcMain = 0x78, kNpcMainCount = 0x80, kNpcMainCap = 0x84, kNpcSub = 0x08, kSubMap = 0x18, kNpcKind6 = 0x48;
constexpr std::uintptr_t kRecKind = 0x00, kRecActor = 0x20;
// the MULE manager: +0x30 member count, +0x38 members (member +0x20 = actor id); killed records: +0x1A0 data, +0x1A8 count,
// +0x1AC capacity, 0x28 each (u32 used at +0)
constexpr std::uintptr_t kMuleMemberCount = 0x30, kMuleMembers = 0x38, kMemberActor = 0x20;
constexpr std::uintptr_t kKilledData = 0x1A0, kKilledCount = 0x1A8, kKilledCap = 0x1AC;
constexpr std::size_t kKilledSlot = 0x28;
// an entity: +0x88 flags (bit 7 dead: Entity_ExportedIsDead 0x142362C80), +0xC8 position
constexpr std::uintptr_t kEntFlags = 0x88, kEntPos = 0xC8;

enum Group : unsigned {
    kCore = 1u,    // the registry and the NPC manager's maps: without them no census
    kMule = 2u,    // DSMuleGameActor fields (alert, flags)
    kDead = 4u,    // the entity's dead flag
    kXf = 8u,      // the actor's own transform
    kMgr = 16u,    // the MULE manager's members and killed records
};
struct Site {
    std::uintptr_t va;
    const char* sig;
    const char* name;
    unsigned group;
};
// clang-format off
constexpr Site kSites[] = {
    // GameActorRegistry lookup (reg, id): the type limit +0x4B0, groups +0x440 / +0x448, group vt+0x38 type, +0x30 first, +0x40 count,
    // +0x48 actors, in use +0x20 (read from Ghidra; split, CodeMatches compares at most 96 bytes)
    {0x1422FA980, "48 89 5C 24 10 48 89 6C 24 18 56 57 41 56 48 83 EC 20 3B 15 B8 67 7F 02 8B DA 0F 84 86 00 00 00 8B C2 C1 E8 0D 44 0F B6 F0 "
                  "44 3B B1 B0 04 00 00 73 74 48 8B B9 48 04 00 00 48 63 81 40 04 00 00 48 8D 2C C7 48 3B FD 74 5D 0F 1F 80 00 00 00 00 48 8B "
                  "37 48 8B CE 48 8B 06 FF", "actor registry lookup (groups)", kCore},
    {0x1422FA9DA, "50 38 41 3B C6 75 1B 44 8B 46 30 8B D3 81 E2 FF 1F 00 00 41 3B D0 72 0A 8B 4E 40 41 03 C8 3B D1 72 0B 48 83 C7 08 48 3B FD "
                  "75 CB EB 1F 48 8B 46 48 81 E3 FF 1F 00 00 41 2B D8 48 63 CB 48 8B 04 C8 48 85 C0 74 06 80 78 20 00 75 02 33 C0 48 8B 5C 24 "
                  "48 48 8B 6C 24 50", "actor registry lookup (slots, in use)", kCore},
    // a caller: the registry global, then actor +0x68 (the entity ref)
    {0x1422D6268, "48 8B 0D 51 56 8E 05 E8 0C 47 02 00 48 85 C0 74 1D 48 8B 48 68", "registry global, actor +0x68", kCore},
    // ForceLowLodNpc: the NPC manager global, record +0x20 = actor id, the registry, actor +0x8D
    {0x142BF7850, "40 53 48 83 EC 20 0F B6 DA 48 8B D1 48 8B 0D 55 B1 FF 04 E8 18 80 F8 FF 48 85 C0 74 25 8B 0D DD 98 EF 01 39 48 20 74 1A 8B 50 "
                  "20 48 8B 0D 3E 40 FC 04 E8 F9 30 70 FF 48 85 C0 74 06 88 98 8D 00 00 00", "ForceLowLodNpc (record +0x20, actor +0x8D)", kCore},
    // the NPC manager's GUID lookup 0x142B7F880: the main map +0x78 (0x18 slots, kind +0x14, capacity +0x84), kind 6 -> +0x48,
    // else [mgr + 8 + kind * 8] +0x18; 0x20 slots, the record at +0x18
    {0x142B7F8B4, "48 8B D6 48 8D 4D 78 E8 20 3F F8 FE 83 F8 FF 75 04 33 DB EB 7F 48 8B D6 48 8D 4D 78 E8 0B 3F F8 FE 83 F8 FF 75 06 8B 85 84 00 "
                  "00 00 48 98 33 DB 48 8D 0C 40 48 8B 45 78 8B 54 C8 14 83 FA 06 74 32 4C 89 74 24 20 4C 8B 74 D5", "NPC GUID lookup (main map)", kCore},
    {0x142B7F8FE, "08 48 8B D6 49 8D 4E 18 E8 E5 3F F8 FE 83 F8 FF 74 10 48 63 C8 49 8B 46 18 48 C1 E1 05 48 8B 5C 01 18 4C 8B 74 24 20 EB 21 48 "
                  "8B D6 48 8D 4D 48 E8 BD 3F F8 FE 83 F8 FF 74 10 48 63 D0 48 8B 45 48 48 C1 E2 05 48 8B 5C 02 18", "NPC GUID lookup (per-kind maps)", kCore},
    // the two map finds: data +0, capacity +0xC; the main map's GUID at slot +4 / +0xC, the per-kind maps' at +8 / +0x10
    {0x141B03880, "44 8B 1C 1A 41 8B CB 41 23 CA 41 3B C9 7F 33 44 3B DF 75 0E 48 39 6C 1A 04 75 07 48 39 74 1A 0C 74 25", "main map slot (GUID +4)", kCore},
    {0x141B03904, "4C 8B 01 4D 85 C0 0F 84 CC 00 00 00 44 8B 51 0C 33 C0 48 8B 2A 41 FF CA", "per-kind map (data, capacity +0xC)", kCore},
    {0x141B039A0, "44 8B 1C 19 48 8D 14 19 41 8B CB 41 23 CA 41 3B C9 7F 29 44 3B DF 75 0C 48 39 6A 08 75 06 48 39 72 10 74 1D", "per-kind map slot (GUID +8)", kCore},
    // SetSequenceOnlyMule: record +0x20, the type-1 id test, actor +0x124 / +0xEA8 / +0x120
    {0x142B2FA58, "8B 48 20 3B 0D EF 16 FC 01 74 71 81 E1 00 E0 1F 00 81 F9 00 20 00 00 75 63 8B 50 20 48 8B 0D 45 BE 08 05 48 89 5C 24 20 E8 FB AE "
                  "7C FF 48 8B D8 48 85 C0 74 42 81 88 24 01 00 00 00 10 00 00 81 88 A8 0E 00 00 00 10 00 00 8B 88 20 01 00 00 C1 E9 0E F6 C1 01 75 20",
     "SetSequenceOnlyMule (type 1, +0x124)", kMule},
    // MsgDSSetKnowledge on a MULE actor not in the world: +0x24 == 2 skips, +0x110 = 3 / 5
    {0x142AE72E0, "83 79 24 02 74 5C 8B 52 3C 83 EA 01 74 2D 83 FA 01 75 4F 83 B9 10 01 00 00 03", "MULE knowledge (+0x110)", kMule},
    // Entity_ExportedIsDead: flags +0x88 bit 7
    {0x142362C80, "48 85 C9 74 0D 48 8B 81 88 00 00 00 C0 E8 07 24 01 C3", "Entity IsDead (+0x88 bit 7)", kDead},
    {kActorXf, "48 8D 41 28 C3", "GameActor transform getter (+0x28)", kXf},
    // RemoveAllMulesFromWorld body: members +0x38 / +0x30, member +0x20 = actor id
    {0x142B140DE, "48 8B 79 38", "MULE manager members +0x38", kMgr},
    {0x142B140FA, "48 63 41 30", "MULE manager member count +0x30", kMgr},
    {0x142B14140, "48 8B 07 4C 8D 44 24 20 48 8B 0D 71 77 0A 05 41 B1 01 8B 50 20 E8", "MULE member +0x20 (actor id)", kMgr},
    // the resurrect body: killed records +0x1A0 / +0x1A8 / +0x1AC, 0x28 each
    {0x142B16932, "44 39 B7 A8 01 00 00 74 49 48 63 87 AC 01 00 00 48 89 5C 24 50 48 8B 9F A0 01 00 00 48 89 74 24 58 48 8D 0C 80 48 8D 34 CB 48 3B "
                  "DE 73 1A 44 39 33 74 0C 48 8D 4B 10 E8 42 EC FD FF 44 89 33 48 83 C3 28 48 3B DE 72 E6", "MULE killed records (+0x1A0, 0x28 each)", kMgr},
    {0x142B64420, "48 8B 0D B1 C5 08 05", "MULE manager global (thunk)", kMgr},
};
// clang-format on

bool g_checked = false;
unsigned g_groups = 0;
char g_off[160] = "";

void Put(char* msg, std::size_t cap, const char* fmt, ...) {
    if (!msg || !cap) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, cap, fmt, ap);
    va_end(ap);
}

unsigned Check() {
    if (g_checked) return g_groups;
    g_checked = true;
    unsigned groups = kCore | kMule | kDead | kXf | kMgr;
    int ok = 0, total = 0;
    if (!mem::Base()) {
        std::snprintf(g_off, sizeof(g_off), "ds.exe base unknown");
        return g_groups = 0;
    }
    for (const Site& s : kSites) {
        ++total;
        if (mem::CodeMatches(A(s.va), s.sig)) {
            ++ok;
            continue;
        }
        Log("[enemy] byte check FAILED: %s at 0x%llX", s.name, static_cast<unsigned long long>(s.va));
        if ((s.group & kCore) && !g_off[0]) std::snprintf(g_off, sizeof(g_off), "%s differs", s.name);
        groups &= ~s.group;
    }
    struct Rip {
        std::uintptr_t insn, want;
        unsigned group;
        const char* what;
    };
    const Rip rips[] = {
        {0x1422D6268, kRegGlobal, kCore, "the actor registry global"},
        {0x142BF785C, kNpcGlobal, kCore, "the NPC manager global"},
        {0x142BF787B, kRegGlobal, kCore, "the actor registry global (ForceLowLodNpc)"},
        {0x142B64420, kMuleGlobal, kMgr, "the MULE manager global"},
    };
    for (const Rip& r : rips) {
        ++total;
        if (mem::RipTarget(A(r.insn), 3, 7) == A(r.want)) {
            ++ok;
            continue;
        }
        Log("[enemy] byte check FAILED: %s", r.what);
        if ((r.group & kCore) && !g_off[0]) std::snprintf(g_off, sizeof(g_off), "%s is not where expected", r.what);
        groups &= ~r.group;
    }
    if (!(groups & kCore)) groups = 0;
    g_groups = groups;
    Log("[enemy] census byte checks: %d/%d ok; %s%s%s%s%s", ok, total, (groups & kCore) ? "registry and NPC maps ok" : "OFF (the census refuses)",
        (groups & kMule) ? ", MULE fields" : "", (groups & kDead) ? ", dead flag" : "", (groups & kXf) ? ", actor transform" : "",
        (groups & kMgr) ? ", MULE manager" : "");
    return g_groups;
}

bool R32(std::uintptr_t a, std::uint32_t& v) { return mem::Read(a, &v, 4); }
bool RI32(std::uintptr_t a, std::int32_t& v) { return mem::Read(a, &v, 4); }

// Reads `cap` slots of `size` bytes in chunks; calls f(slot bytes) for each. False when a chunk is unreadable.
template <class F>
bool ForSlots(std::uintptr_t data, std::uint32_t cap, std::size_t size, F f) {
    if (!data || !cap || cap > kMaxMapCapacity) return false;
    std::vector<std::uint8_t> buf;
    constexpr std::uint32_t kChunk = 2048;
    for (std::uint32_t at = 0; at < cap; at += kChunk) {
        const std::uint32_t n = cap - at < kChunk ? cap - at : kChunk;
        buf.resize(static_cast<std::size_t>(n) * size);
        if (!mem::Read(data + static_cast<std::uintptr_t>(at) * size, buf.data(), buf.size())) return false;
        for (std::uint32_t i = 0; i < n; ++i) f(buf.data() + static_cast<std::size_t>(i) * size);
    }
    return true;
}

struct NpcInfo {
    Guid16 guid;
    std::uint32_t kind = 0xFFFFFFFF;  // the main map's kind
    std::int32_t rec_kind = -1;       // the record's own +0
    std::uintptr_t rec = 0;
};

struct Actor {
    std::uintptr_t obj = 0;
    std::uint32_t id = kActorNone;
    std::int32_t state = -1;
    std::uintptr_t entity = 0;
    const char* type = "?";
    bool has_xf = false;
    double pos[3] = {};
    float heading = 0;
    bool has_ent_pos = false;
    double ent_pos[3] = {};
    bool dead = false;
    bool is_mule = false;
    std::int32_t alert = -1;
    std::uint32_t f120 = 0, f124 = 0, seq = 0;
    std::uint8_t low_lod = 0;
    const NpcInfo* npc = nullptr;
    double dist = -1;
};

bool ReadPos(std::uintptr_t at, double (&p)[3]) {
    if (!mem::Read(at, p, sizeof(p))) return false;
    for (double v : p)
        if (!std::isfinite(v) || std::fabs(v) > 1e7) return false;
    return true;
}

const char* TypeOf(std::uintptr_t obj) {
    const char* n = obj ? partner::TypeName(reinterpret_cast<const void*>(obj)) : nullptr;
    return n ? n : "?";
}

void Describe(Actor& a, unsigned groups) {
    a.type = TypeOf(a.obj);
    a.is_mule = (groups & kMule) && mem::DerivesFrom(mem::RttiOf(a.obj), "DSMuleGameActor");
    // its own transform, when its vfunc +0x18 is the base getter (lea rax, [rcx + 0x28])
    const std::uintptr_t vt = Q(a.obj);
    if ((groups & kXf) && vt && Q(vt + 0x18) == A(kActorXf) && ReadPos(a.obj + kActXf, a.pos)) {
        a.has_xf = true;
        float rot[9] = {};
        if (mem::Read(a.obj + kActXf + 0x18, rot, sizeof(rot)) && std::isfinite(rot[3]) && std::isfinite(rot[4]))
            a.heading = static_cast<float>(std::atan2(rot[3], rot[4]) * 57.29577951308232);
    }
    if (a.entity) {
        a.has_ent_pos = ReadPos(a.entity + kEntPos, a.ent_pos);
        std::uint64_t fl = 0;
        if ((groups & kDead) && mem::Read(a.entity + kEntFlags, &fl, 8)) a.dead = (fl & 0x80) != 0;
    }
    mem::Rd(a.obj + kActLowLod, a.low_lod);
    if (a.is_mule) {
        RI32(a.obj + kMuleAlert, a.alert);
        R32(a.obj + kMuleFlags120, a.f120);
        R32(a.obj + kMuleFlags124, a.f124);
        R32(a.obj + kMuleSeq, a.seq);
    }
}

const double* PosOf(const Actor& a) { return a.has_xf ? a.pos : a.has_ent_pos ? a.ent_pos : nullptr; }

// ---------------------------------------------------------------- round 34 P0a: components and boss vitals (flags 4 / 8, BossScan)
// The damage classes (docs/enemy-sync.md "Round 34 probes"; design round 34 A): the vtable, its vt[0] GetRTTI getter
// (`48 8D 05 rel32 C3`) and the RTTI it returns (0: its name only). Checked once: the getter's bytes, vtable[0] == the getter,
// the RTTI's address where known, the RTTI's name. A class that fails is never matched (logged once).
constexpr std::uintptr_t kEComps = 0x90;  // an entity: +0x90 component count (i32), +0x98 the list (enemy_combat.cpp DamageComponent)
struct BossClass {
    const char* name;
    std::uintptr_t vt, getter, rtti;
    const char* tag;
    bool boss;  // a boss class (BossScan, the census's boss-first order)
};
enum : int { kBcCliffComp, kBcHiggsComp, kBcTitanComp, kBcQuadComp, kBcWarriorComp, kBcMuleComp, kBcCatcherComp, kBcCliffActor, kBcHiggsActor, kBcCount };
// clang-format off
constexpr BossClass kBossClasses[kBcCount] = {
    {"DSCliffDamageComponent",        0x143E2C8E0, 0x142FBF080, 0x144CADF30, "cliff",        true},
    {"DSHiggsDamageComponent",        0x143E291F0, 0x142FAE240, 0x144CACCD0, "higgs",        true},
    {"DSCatcherTitanDamageComponent", 0x143DAC080, 0x1429EB3B0, 0x144C03350, "titan",        true},
    {"DSCatcherQuadDamageComponent",  0x143DAE3B0, 0x1429EA190, 0x144C02120, "quad",         true},
    {"DSWarriorDamageComponent",      0x143DC4988, 0x142B80A00, 0x144C1D6E0, "warrior",      false},
    {"DSMuleDamageComponent",         0x143DB9D28, 0x142AFB290, 0,           "mule",         false},
    {"DSCatcherBaseComponent",        0x143DAF340, 0x142A0C2C0, 0,           "catcher base", true},
    {"DSCliffGameActor",              0x143E2C958, 0x142FBF0A0, 0,           "cliff actor",  true},
    {"DSHiggsGameActor",              0x143E2B738, 0x142FBF150, 0,           "higgs actor",  true},
};
// clang-format on
bool g_bc_checked = false;
unsigned g_bc_ok = 0;

unsigned BossClassesOk() {
    if (g_bc_checked) return g_bc_ok;
    g_bc_checked = true;
    if (!mem::Base()) return g_bc_ok = 0;
    int ok = 0;
    for (int i = 0; i < kBcCount; ++i) {
        const BossClass& b = kBossClasses[i];
        const std::uintptr_t rt = mem::CodeMatches(A(b.getter), "48 8D 05 ?? ?? ?? ?? C3") ? mem::RipTarget(A(b.getter), 3, 7) : 0;
        const char* n = rt ? mem::RttiName(rt) : nullptr;
        const bool good = rt && Q(A(b.vt)) == A(b.getter) && (!b.rtti || rt == A(b.rtti)) && n && std::strcmp(n, b.name) == 0;
        if (good) {
            g_bc_ok |= 1u << i;
            ++ok;
            continue;
        }
        Log("[enemy] census byte check FAILED: %s (vtable 0x%llX, getter 0x%llX%s)", b.name, static_cast<unsigned long long>(b.vt),
            static_cast<unsigned long long>(b.getter), !rt ? ": not a GetRTTI getter" : n ? ", another RTTI or vtable" : ", no RTTI name");
    }
    Log("[enemy] census boss classes: %d/%d byte checks ok", ok, static_cast<int>(kBcCount));
    return g_bc_ok;
}

// The checked class whose vtable this is, else -1.
int ClassOfVt(std::uintptr_t vt, unsigned ok) {
    if (!vt) return -1;
    for (int i = 0; i < kBcCount; ++i)
        if ((ok & (1u << i)) && vt == A(kBossClasses[i].vt)) return i;
    return -1;
}
// The class whose GetRTTI getter vt[0] is (by address only, checked or not), else -1.
int ClassOfGetter(std::uintptr_t getter) {
    if (!getter) return -1;
    for (int i = 0; i < kBcCount; ++i)
        if (getter == A(kBossClasses[i].getter)) return i;
    return -1;
}
// ds.exe addresses at the preferred base (as Ghidra shows them); others as they are.
unsigned long long Va(std::uintptr_t a) { return static_cast<unsigned long long>(a && mem::InImage(a) ? a - mem::Base() + kImage : a); }

struct Comp {
    std::uintptr_t obj = 0, vt = 0;
    int cls = -1;     // ClassOfVt
    int getter = -1;  // ClassOfGetter(vt[0])
};
// The entity's components (+0x90 count, +0x98 list). False when unreadable or implausible (count shown in *n).
bool ReadComps(std::uintptr_t entity, unsigned ok, std::vector<Comp>& out, std::int32_t* n_out) {
    out.clear();
    std::int32_t n = 0;
    if (n_out) *n_out = 0;
    if (!entity || !mem::Rd(entity + kEComps, n)) return false;
    if (n_out) *n_out = n;
    if (n <= 0 || n > 256) return n == 0;
    const std::uintptr_t list = Q(entity + kEComps + 8);
    std::vector<std::uintptr_t> ptrs(static_cast<std::size_t>(n));
    if (!list || !mem::Read(list, ptrs.data(), ptrs.size() * 8)) return false;
    for (const std::uintptr_t p : ptrs) {
        Comp c;
        c.obj = p;
        c.vt = p ? Q(p) : 0;
        c.cls = ClassOfVt(c.vt, ok);
        c.getter = c.vt ? ClassOfGetter(Q(c.vt)) : -1;
        out.push_back(c);
    }
    return true;
}

// One value as text: "bad" when unreadable or not finite.
void Ff(char (&b)[24], std::uintptr_t a) {
    float f = 0;
    if (mem::Rd(a, f) && std::isfinite(f)) std::snprintf(b, sizeof(b), "%.2f", static_cast<double>(f));
    else std::snprintf(b, sizeof(b), "bad");
}
void Fi(char (&b)[24], std::uintptr_t a) {
    std::int32_t v = 0;
    if (mem::Rd(a, v)) std::snprintf(b, sizeof(b), "%d", v);
    else std::snprintf(b, sizeof(b), "bad");
}
void Fx(char (&b)[24], std::uintptr_t a) {
    std::uint32_t v = 0;
    if (mem::Rd(a, v)) std::snprintf(b, sizeof(b), "0x%08X", v);
    else std::snprintf(b, sizeof(b), "bad");
}
void Fb(char (&b)[24], std::uintptr_t a) {
    std::uint8_t v = 0;
    if (mem::Rd(a, v)) std::snprintf(b, sizeof(b), "%u", static_cast<unsigned>(v));
    else std::snprintf(b, sizeof(b), "bad");
}

// Cliff's MaxLife (round 35): the DSCliffConfig at actor+0xB8 (ForceReset 0x142FF25D0 copies its +0x20 into +0x160), its +0x20,
// when that object's RTTI is DSCliffConfig (0x144CAE510, by its name too); else -1. Read only.
constexpr std::uintptr_t kCliffCfgRtti = 0x144CAE510;
std::uintptr_t g_cliff_cfg = 0;  // the last config proven a DSCliffConfig
float CliffMaxLife(std::uintptr_t actor) {
    const std::uintptr_t cfg = Q(actor + 0xB8);
    if (!cfg) return -1.0f;
    if (cfg != g_cliff_cfg) {
        const std::uintptr_t rt = mem::RttiOf(cfg);
        const char* n = rt ? mem::RttiName(rt) : nullptr;
        if (rt != A(kCliffCfgRtti) || !n || std::strcmp(n, "DSCliffConfig") != 0) return -1.0f;
        g_cliff_cfg = cfg;
    }
    float v = 0;
    return mem::Rd(cfg + 0x20, v) && std::isfinite(v) && v > 0.0f && v < 1e7f ? v : -1.0f;
}

// The vitals of one object of class `cls` (an actor or a component): false for a class without vitals.
//   DSCliffGameActor: life +0x160 / its max (DSCliffConfig +0x20, round 35), then the three meters +0x160 life / +0x164 stamina /
//   +0x168 endurance (kept as m160/m164/m168 for older patterns), +0x1F4 state, +0x1F8 (flags), +0x1FC battle phase
//   DSHiggsGameActor: +0x154 phase, +0x158 health, +0x174
//   DSCatcherBaseComponent: health +0x13C, max +0x138
//   DSCatcherTitanDamageComponent: [+0x880] +0x50 health / +0x54 max (the object is unproven), +0x8E0 scale, +0x8E4 cap, +0x50 queue
//   DSCliffDamageComponent: +0xA8 queue count, +0x60 its actor; DSHiggsDamageComponent: +0xB0 queue count; the Quad's: present
bool VitalsOf(int cls, std::uintptr_t o, char* out, std::size_t cap) {
    char a[24], b[24], c[24], d[24], e[24], f[24];
    switch (cls) {
        case kBcCliffActor: {
            Ff(a, o + 0x160), Ff(b, o + 0x164), Ff(c, o + 0x168), Fi(d, o + 0x1F4), Fx(e, o + 0x1F8), Fi(f, o + 0x1FC);
            char mx[24];
            const float max_life = CliffMaxLife(o);
            if (max_life > 0.0f) std::snprintf(mx, sizeof(mx), "%.0f", static_cast<double>(max_life));
            else std::snprintf(mx, sizeof(mx), "?");
            std::snprintf(out, cap, "life %s/%s m160 %s m164 %s m168 %s s1F4 %s f1F8 %s s1FC %s", a, mx, a, b, c, d, e, f);
            return true;
        }
        case kBcHiggsActor:
            Fi(a, o + 0x154), Ff(b, o + 0x158), Fb(c, o + 0x174);
            std::snprintf(out, cap, "phase154 %s health158 %s b174 %s", a, b, c);
            return true;
        case kBcCatcherComp:
            Ff(a, o + 0x13C), Ff(b, o + 0x138);
            std::snprintf(out, cap, "health13C %s max138 %s", a, b);
            return true;
        case kBcTitanComp: {
            const std::uintptr_t p = Q(o + 0x880);
            if (p) Ff(a, p + 0x50), Ff(b, p + 0x54);
            else std::snprintf(a, sizeof(a), "bad"), std::snprintf(b, sizeof(b), "bad");
            Ff(c, o + 0x8E0), Ff(d, o + 0x8E4), Fi(e, o + 0x50);
            std::snprintf(out, cap, "p880 %s %s health %s max %s scale8E0 %s cap8E4 %s queue50 %s", p ? "set" : "null",
                          p ? TypeOf(p) : "-", a, b, c, d, e);
            return true;
        }
        case kBcCliffComp: {
            Fi(a, o + 0xA8);
            const std::uintptr_t act = Q(o + 0x60);
            std::snprintf(out, cap, "queueA8 %s actor60 %s", a, act ? TypeOf(act) : "null");
            return true;
        }
        case kBcHiggsComp:
            Fi(a, o + 0xB0);
            std::snprintf(out, cap, "queueB0 %s", a);
            return true;
        case kBcQuadComp: std::snprintf(out, cap, "present (no vitals known)"); return true;
        default: return false;
    }
}

bool BossName(const char* type) {
    return type && (std::strstr(type, "Cliff") || std::strstr(type, "Higgs") || std::strstr(type, "Catcher") || std::strstr(type, "Titan"));
}

// Census flags 4 / 8: the components and vitals of up to 40 listed actors (boss classes first, then nearest).
void ComponentLines(int tag, double radius_m, int flags, const std::vector<Actor>& enemies, const std::vector<Actor>& others) {
    const unsigned ok = BossClassesOk();
    struct Cand {
        const Actor* a;
        bool boss;
    };
    std::vector<Cand> cands;
    auto add = [&](const Actor& a) {
        const int acls = ClassOfVt(Q(a.obj), ok);
        const bool boss = (acls >= 0 && kBossClasses[acls].boss) || BossName(a.type);
        if (!a.entity && acls < 0) return;
        if (radius_m > 0 && !(a.dist >= 0 && a.dist <= radius_m) && !boss) return;
        cands.push_back({&a, boss});
    };
    for (const Actor& a : enemies) add(a);
    for (const Actor& a : others) add(a);
    std::sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) {
        if (x.boss != y.boss) return x.boss;
        const double dx = x.a->dist < 0 ? 1e12 : x.a->dist, dy = y.a->dist < 0 ? 1e12 : y.a->dist;
        return dx != dy ? dx < dy : x.a->id < y.a->id;
    });
    int shown = 0, with_boss = 0;
    std::vector<Comp> comps;
    for (const Cand& cd : cands) {
        if (shown >= 40) break;
        const Actor& a = *cd.a;
        ++shown;
        std::int32_t n = 0;
        const bool read = ReadComps(a.entity, ok, comps, &n);
        bool boss_here = false;
        if (flags & 4) {
            std::string list;
            if (!a.entity) list = "no entity";
            else if (!read) list = "unreadable";
            std::vector<std::string> parts;
            for (const Comp& c : comps) {
                char b[160];
                std::snprintf(b, sizeof(b), "%s 0x%llX%s%s%s", c.obj ? TypeOf(c.obj) : "null", Va(c.vt), c.getter >= 0 ? " [getter " : "",
                              c.getter >= 0 ? kBossClasses[c.getter].tag : "", c.getter >= 0 ? "]" : "");
                parts.push_back(b);
            }
            // the log's line is 2 KB: the list goes on in "(more)" lines
            std::size_t i = 0;
            bool first = true;
            do {
                std::string chunk = first ? list : std::string();
                for (; i < parts.size(); ++i) {
                    if (!chunk.empty() && chunk.size() + parts[i].size() > 1500) break;
                    if (!chunk.empty()) chunk += ", ";
                    chunk += parts[i];
                }
                if (first)
                    Log("[enemy] census tag=%d: actor %05X %s entity %p comps %u: %s", tag, a.id, a.type, reinterpret_cast<void*>(a.entity),
                        static_cast<unsigned>(n < 0 ? 0 : n), chunk.c_str());
                else Log("[enemy] census tag=%d: actor %05X comps (more): %s", tag, a.id, chunk.c_str());
                first = false;
            } while (i < parts.size());
        }
        const int acls = ClassOfVt(Q(a.obj), ok);
        char text[224];
        if ((flags & 8) && acls >= 0 && kBossClasses[acls].boss && VitalsOf(acls, a.obj, text, sizeof(text))) {
            Log("[enemy] census tag=%d: vitals %s actor %05X: %s", tag, kBossClasses[acls].name, a.id, text);
            boss_here = true;
        }
        for (const Comp& c : comps) {
            if (c.cls < 0 || !kBossClasses[c.cls].boss) continue;
            boss_here = true;
            if ((flags & 8) && VitalsOf(c.cls, c.obj, text, sizeof(text)))
                Log("[enemy] census tag=%d: vitals %s actor %05X: %s", tag, kBossClasses[c.cls].name, a.id, text);
        }
        if (boss_here) ++with_boss;
    }
    Log("[enemy] census tag=%d: components of %d actors (%d candidates, %d with a boss class; flags %d)", tag, shown,
        static_cast<int>(cands.size()), with_boss, flags);
}

}  // namespace

static bool CensusImpl(int tag, double radius_m, int flags, char* msg, std::size_t cap) {
    const unsigned groups = Check();
    if (!(groups & kCore)) return Put(msg, cap, "enemy census off: %s", g_off[0] ? g_off : "byte checks failed"), false;
    const double t0 = static_cast<double>(GetTickCount64());
    const std::uintptr_t reg = Q(A(kRegGlobal));
    const std::uintptr_t npc = Q(A(kNpcGlobal));
    if (!reg || !npc) return Put(msg, cap, "no actor registry / NPC manager (no world?)"), false;

    // ---- our Sam
    double sam[3] = {};
    bool have_sam = false;
    {
        game::Entity* e = nullptr;
        game::WorldTransform wt{};
        if (game::TryGetLocalPlayer(&e) && e && game::TryGetTransform(e, &wt)) {
            sam[0] = wt.pos.x, sam[1] = wt.pos.y, sam[2] = wt.pos.z;
            have_sam = true;
        }
    }

    // ---- the NPC manager: GUID -> kind (main map), GUID -> record (per-kind maps), record -> actor id
    std::map<Guid16, NpcInfo> npcs;
    std::uint32_t main_cap = 0, main_count = 0;
    R32(npc + kNpcMainCap, main_cap);
    R32(npc + kNpcMainCount, main_count);
    int kind_count[kKinds + 1] = {};
    const bool main_ok = MapCapacityOk(main_cap) && ForSlots(Q(npc + kNpcMain), main_cap, kKindSlot, [&](const std::uint8_t* s) {
        Guid16 g;
        std::uint32_t k = 0;
        if (!DecodeKindSlot(s, &g, &k)) return;
        NpcInfo& n = npcs[g];
        n.guid = g;
        n.kind = k;
        ++kind_count[k < kKinds ? k : kKinds];
    });
    int recs = 0, recs_orphan = 0;
    for (std::uint32_t k = 0; k < kKinds; ++k) {
        if (!kind_count[k]) continue;
        std::uintptr_t map = 0;
        if (k == 6) map = npc + kNpcKind6;
        else {
            const std::uintptr_t sub = Q(npc + kNpcSub + 8u * k);
            if (!sub) continue;
            map = sub + kSubMap;
        }
        std::uint32_t c = 0;
        R32(map + 0xC, c);
        if (!MapCapacityOk(c)) continue;
        ForSlots(Q(map), c, kValueSlot, [&](const std::uint8_t* s) {
            Guid16 g;
            std::uint64_t v = 0;
            if (!DecodeValueSlot(s, &g, &v)) return;
            auto it = npcs.find(g);
            if (it == npcs.end()) {
                ++recs_orphan;
                return;
            }
            it->second.rec = static_cast<std::uintptr_t>(v);
            ++recs;
        });
    }
    std::map<std::uint32_t, const NpcInfo*> by_actor;
    int recs_with_actor = 0;
    for (auto& kv : npcs) {
        NpcInfo& n = kv.second;
        if (!n.rec) continue;
        RI32(n.rec + kRecKind, n.rec_kind);
        std::uint32_t id = kActorNone;
        if (R32(n.rec + kRecActor, id) && id != kActorNone) {
            by_actor[id] = &n;
            ++recs_with_actor;
        }
    }

    // ---- the actor registry
    std::int32_t ngroups = 0;
    std::uint32_t type_limit = 0;
    RI32(reg + kRegGroupCount, ngroups);
    R32(reg + kRegTypeLimit, type_limit);
    if (ngroups < 0 || ngroups > 512) return Put(msg, cap, "the actor registry reads %d groups: refused", ngroups), false;
    const std::uintptr_t garr = Q(reg + kRegGroups);
    std::vector<Actor> enemies;
    std::vector<Actor> others;
    std::map<std::string, int> per_type;  // RTTI name -> in-use count
    std::map<std::uint32_t, int> per_id_type;
    int in_use = 0, slot_mismatch = 0;
    for (std::int32_t gi = 0; gi < ngroups; ++gi) {
        const std::uintptr_t g = Q(garr + 8u * static_cast<std::uintptr_t>(gi));
        if (!g) continue;
        std::uint32_t first = 0;
        std::int32_t count = 0;
        R32(g + kGrpFirst, first);
        RI32(g + kGrpCount, count);
        if (count <= 0 || count > 8192) continue;
        const std::uintptr_t arr = Q(g + kGrpActors);
        if (!arr) continue;
        std::vector<std::uintptr_t> objs(static_cast<std::size_t>(count));
        if (!mem::Read(arr, objs.data(), objs.size() * 8)) continue;
        for (std::int32_t s = 0; s < count; ++s) {
            const std::uintptr_t o = objs[static_cast<std::size_t>(s)];
            if (!o) continue;
            std::uint8_t head[0x70] = {};
            if (!mem::Read(o, head, sizeof(head)) || !head[kActInUse]) continue;
            Actor a;
            a.obj = o;
            std::memcpy(&a.id, head + kActId, 4);
            std::memcpy(&a.state, head + kActState, 4);
            std::uintptr_t ref = 0;
            std::memcpy(&ref, head + kActEntRef, 8);
            a.entity = ref ? ref - 0x20 : 0;
            ++in_use;
            if (ActorSlot(a.id) != first + static_cast<std::uint32_t>(s)) ++slot_mismatch;
            ++per_id_type[ActorType(a.id)];
            ++per_type[TypeOf(o)];
            const auto it = by_actor.find(a.id);
            if (it != by_actor.end()) a.npc = it->second;
            if (IsHumanEnemyId(a.id)) {
                Describe(a, groups);
                enemies.push_back(a);
            } else if (flags & 1) {
                Describe(a, groups);
                others.push_back(a);
            }
        }
    }

    // ---- the MULE manager (cross-check: its members' actor ids, the killed records)
    std::int32_t members = -1, members_found = 0, killed = -1, killed_cap = 0;
    std::uintptr_t mule = 0, killed_data = 0;
    if (groups & kMgr) {
        mule = Q(A(kMuleGlobal));
        if (mule && RI32(mule + kMuleMemberCount, members) && members >= 0 && members <= 4096) {
            std::vector<std::uintptr_t> m(static_cast<std::size_t>(members));
            if (members && mem::Read(Q(mule + kMuleMembers), m.data(), m.size() * 8)) {
                for (std::uintptr_t p : m) {
                    std::uint32_t id = kActorNone;
                    if (!p || !R32(p + kMemberActor, id)) continue;
                    for (const Actor& a : enemies)
                        if (a.id == id) {
                            ++members_found;
                            break;
                        }
                }
            }
        } else members = -1;
        if (mule) {
            RI32(mule + kKilledCount, killed);
            RI32(mule + kKilledCap, killed_cap);
            killed_data = Q(mule + kKilledData);
        }
    }

    // ---- summary and fingerprints (the same numbers on both games for the same set)
    for (Actor& a : enemies)
        if (const double* p = PosOf(a); p && have_sam)
            a.dist = std::sqrt((p[0] - sam[0]) * (p[0] - sam[0]) + (p[1] - sam[1]) * (p[1] - sam[1]) + (p[2] - sam[2]) * (p[2] - sam[2]));
    for (Actor& a : others)  // round 34: flags 4 / 8 order them too
        if (const double* p = PosOf(a); p && have_sam)
            a.dist = std::sqrt((p[0] - sam[0]) * (p[0] - sam[0]) + (p[1] - sam[1]) * (p[1] - sam[1]) + (p[2] - sam[2]) * (p[2] - sam[2]));
    std::vector<Guid16> guids;
    std::uint32_t idprint = kFnvSeed;
    std::vector<std::uint32_t> ids;
    int realized = 0, with_guid = 0, mules = 0, dead = 0, with_pos = 0;
    for (const Actor& a : enemies) {
        ids.push_back(a.id);
        if (a.npc) guids.push_back(a.npc->guid), ++with_guid;
        if (a.state == 2 && a.entity) ++realized;
        if (a.is_mule) ++mules;
        if (a.dead) ++dead;
        if (PosOf(a)) ++with_pos;
    }
    std::sort(ids.begin(), ids.end());
    for (std::uint32_t id : ids) idprint = Fnv1a(idprint, &id, 4);
    const std::uint32_t guidprint = GuidSetPrint(guids);
    std::string types;
    for (const auto& kv : per_id_type) {
        char b[24];
        std::snprintf(b, sizeof(b), "%s%u:%d", types.empty() ? "" : " ", kv.first, kv.second);
        types += b;
    }
    std::string names;
    int shown = 0;
    for (const auto& kv : per_type) {
        if (++shown > 24) {
            names += " ...";
            break;
        }
        char b[96];
        std::snprintf(b, sizeof(b), "%s%s %d", names.empty() ? "" : ", ", kv.first.c_str(), kv.second);
        names += b;
    }
    std::string kinds;
    for (std::uint32_t k = 0; k <= kKinds; ++k) {
        if (!kind_count[k]) continue;
        char b[24];
        std::snprintf(b, sizeof(b), "%s%s%u:%d", kinds.empty() ? "" : " ", k == kKinds ? ">" : "", k == kKinds ? 6u : k, kind_count[k]);
        kinds += b;
    }
    Log("[enemy] census tag=%d: registry %d groups (type limit %u), %d actors in use (by id type %s)%s", tag, ngroups, type_limit, in_use,
        types.c_str(), slot_mismatch ? " SLOT MISMATCH" : "");
    Log("[enemy] census tag=%d: actor classes: %s", tag, names.c_str());
    Log("[enemy] census tag=%d: NPC map %u/%u GUIDs %s (by kind %s), %d records (%d with an actor, %d orphan slots)", tag,
        static_cast<unsigned>(npcs.size()), main_count, main_ok ? "read" : "UNREADABLE", kinds.c_str(), recs, recs_with_actor, recs_orphan);
    Log("[enemy] census tag=%d: enemies (type 1) %d: %d DSMuleGameActor, %d with an entity in the world, %d with a GUID, %d placed, %d dead; "
        "MULE manager %d members (%d of them listed), killed records %d; prints ids %08X guids %08X; Sam %s(%.2f, %.2f, %.2f)",
        tag, static_cast<int>(enemies.size()), mules, realized, with_guid, with_pos, dead, members, members_found, killed, idprint, guidprint,
        have_sam ? "" : "? ", sam[0], sam[1], sam[2]);

    // ---- one line per enemy (nearest first), within the radius
    std::vector<const Actor*> order;
    for (const Actor& a : enemies) order.push_back(&a);
    std::sort(order.begin(), order.end(), [](const Actor* x, const Actor* y) {
        const double dx = x->dist < 0 ? 1e12 : x->dist, dy = y->dist < 0 ? 1e12 : y->dist;
        return dx != dy ? dx < dy : x->id < y->id;
    });
    int listed = 0;
    for (const Actor* ap : order) {
        const Actor& a = *ap;
        if (radius_m > 0 && !(a.dist >= 0 && a.dist <= radius_m)) continue;
        char gt[33] = "-";
        if (a.npc) GuidText(a.npc->guid, gt);
        const double* p = PosOf(a);
        char where[96] = "no place";
        if (p) std::snprintf(where, sizeof(where), "(%.2f, %.2f, %.2f) %s hdg %.0f, %.1f m", p[0], p[1], p[2], a.has_xf ? "xf" : "ent", a.heading, a.dist);
        char ent[80] = "no entity";
        if (a.entity) {
            const double d = a.has_ent_pos && a.has_xf ? std::sqrt((a.ent_pos[0] - a.pos[0]) * (a.ent_pos[0] - a.pos[0]) +
                                                                   (a.ent_pos[1] - a.pos[1]) * (a.ent_pos[1] - a.pos[1]) +
                                                                   (a.ent_pos[2] - a.pos[2]) * (a.ent_pos[2] - a.pos[2]))
                                                         : -1;
            std::snprintf(ent, sizeof(ent), "entity %s%s, %.2f m off", a.has_ent_pos ? "" : "(no place) ", a.dead ? " DEAD" : "", d);
        }
        char mf[96] = "";
        if (a.is_mule)
            std::snprintf(mf, sizeof(mf), "; alert %d, flags120 %08X flags124 %08X seq %08X", a.alert, a.f120, a.f124, a.seq);
        Log("[enemy] tag=%d e%03d id 0x%06X %s state %d guid %s npc %d/%d %s; %s; lowlod %u%s", tag, listed, a.id, a.type, a.state, gt,
            a.npc ? static_cast<int>(a.npc->kind) : -1, a.npc ? a.npc->rec_kind : -1, where, ent, a.low_lod, mf);
        ++listed;
    }
    for (const Actor& a : others) {
        const double* p = PosOf(a);
        char gt[33] = "-";
        if (a.npc) GuidText(a.npc->guid, gt);
        Log("[enemy] tag=%d other id 0x%06X type %u %s state %d guid %s %s(%.2f, %.2f, %.2f)%s", tag, a.id, ActorType(a.id), a.type, a.state, gt,
            p ? "" : "no place ", p ? p[0] : 0.0, p ? p[1] : 0.0, p ? p[2] : 0.0, a.entity ? " entity" : "");
    }
    if ((flags & 2) && killed_data && killed > 0 && killed_cap > 0) {
        int n = 0;
        ForSlots(killed_data, static_cast<std::uint32_t>(killed_cap), kKilledSlot, [&](const std::uint8_t* s) {
            if (!Le32(s) || n >= 32) return;
            char hex[2 * kKilledSlot + 1] = {};
            for (std::size_t i = 0; i < kKilledSlot; ++i) std::snprintf(hex + 2 * i, 3, "%02X", s[i]);
            Log("[enemy] tag=%d killed k%02d %s", tag, n++, hex);
        });
    }
    // round 23 D (vehicle_mule_log): the trucks of the vehicle pools with their drivers' ids, seats and camps ("[vshare] trucks tag=...")
    if (vshare::MuleLog()) {
        char tm[256];
        vshare::TruckCensus(tag, radius_m, tm, sizeof(tm));
    }
    // round 34 P0a: flags 4 (components) and 8 (boss vitals), dev tools only
    if (flags & 12) {
        if (!dev::Enabled()) Log("[enemy] census tag=%d: flags 4 / 8 need dev_tools=1 (or a hidden run): left out", tag);
        else ComponentLines(tag, radius_m, flags, enemies, others);
    }
    const double ms = static_cast<double>(GetTickCount64()) - t0;
    Log("[enemy] census done tag=%d (%d listed, %d other, %.0f ms)", tag, listed, static_cast<int>(others.size()), ms);
    Put(msg, cap, "enemy census tag %d: %d enemies (%d in the world, %d with a GUID), %d listed; ids %08X guids %08X", tag,
        static_cast<int>(enemies.size()), realized, with_guid, listed, idprint, guidprint);
    return true;
}

static bool FingerprintImpl(std::uint32_t* ids_fp, std::uint32_t* guids_fp, std::uint16_t* count, std::vector<IdGuid>* pairs = nullptr) {
    const unsigned groups = Check();
    if (!(groups & kCore)) return false;
    const std::uintptr_t reg = Q(A(kRegGlobal));
    const std::uintptr_t npc = Q(A(kNpcGlobal));
    if (!reg || !npc) return false;
    // the NPC maps: GUID -> record -> actor id (as the census)
    std::map<Guid16, NpcInfo> npcs;
    std::uint32_t main_cap = 0;
    R32(npc + kNpcMainCap, main_cap);
    bool kinds[kKinds] = {};
    if (!MapCapacityOk(main_cap) || !ForSlots(Q(npc + kNpcMain), main_cap, kKindSlot, [&](const std::uint8_t* s) {
            Guid16 g;
            std::uint32_t k = 0;
            if (!DecodeKindSlot(s, &g, &k)) return;
            NpcInfo& n = npcs[g];
            n.guid = g;
            n.kind = k;
            if (k < kKinds) kinds[k] = true;
        }))
        return false;
    for (std::uint32_t k = 0; k < kKinds; ++k) {
        if (!kinds[k]) continue;
        std::uintptr_t map = 0;
        if (k == 6) map = npc + kNpcKind6;
        else {
            const std::uintptr_t sub = Q(npc + kNpcSub + 8u * k);
            if (!sub) continue;
            map = sub + kSubMap;
        }
        std::uint32_t c = 0;
        R32(map + 0xC, c);
        if (!MapCapacityOk(c)) continue;
        ForSlots(Q(map), c, kValueSlot, [&](const std::uint8_t* s) {
            Guid16 g;
            std::uint64_t v = 0;
            if (!DecodeValueSlot(s, &g, &v)) return;
            auto it = npcs.find(g);
            if (it != npcs.end()) it->second.rec = static_cast<std::uintptr_t>(v);
        });
    }
    std::map<std::uint32_t, Guid16> by_actor;
    for (auto& kv : npcs) {
        std::uint32_t id = kActorNone;
        if (kv.second.rec && R32(kv.second.rec + kRecActor, id) && id != kActorNone) by_actor[id] = kv.second.guid;
    }
    // the registry: every enemy actor in use
    std::int32_t ngroups = 0;
    RI32(reg + kRegGroupCount, ngroups);
    if (ngroups <= 0 || ngroups > 512) return false;
    const std::uintptr_t garr = Q(reg + kRegGroups);
    std::vector<std::uint32_t> ids;
    std::vector<Guid16> guids;
    for (std::int32_t gi = 0; gi < ngroups; ++gi) {
        const std::uintptr_t g = Q(garr + 8u * static_cast<std::uintptr_t>(gi));
        std::int32_t cnt = 0;
        if (!g || !RI32(g + kGrpCount, cnt) || cnt <= 0 || cnt > 8192) continue;
        const std::uintptr_t arr = Q(g + kGrpActors);
        if (!arr) continue;
        std::vector<std::uintptr_t> objs(static_cast<std::size_t>(cnt));
        if (!mem::Read(arr, objs.data(), objs.size() * 8)) continue;
        for (const std::uintptr_t o : objs) {
            if (!o) continue;
            std::uint8_t head[0x28] = {};
            if (!mem::Read(o, head, sizeof(head)) || !head[kActInUse]) continue;
            std::uint32_t id = kActorNone;
            std::memcpy(&id, head + kActId, 4);
            if (!IsHumanEnemyId(id)) continue;
            ids.push_back(id);
            const auto it = by_actor.find(id);
            if (it != by_actor.end()) {
                guids.push_back(it->second);
                if (pairs) {
                    IdGuid p;
                    p.id = id;
                    std::memcpy(p.guid, it->second.b, 16);
                    pairs->push_back(p);
                }
            }
        }
    }
    if (ids.empty() || ids.size() > 0xFFFF) return false;
    std::sort(ids.begin(), ids.end());
    std::uint32_t idprint = kFnvSeed;
    for (std::uint32_t id : ids) idprint = Fnv1a(idprint, &id, 4);
    *ids_fp = idprint;
    *guids_fp = GuidSetPrint(guids);
    *count = static_cast<std::uint16_t>(ids.size());
    return true;
}

bool Fingerprint(std::uint32_t* ids_fp, std::uint32_t* guids_fp, std::uint16_t* count) noexcept {
    try {
        return FingerprintImpl(ids_fp, guids_fp, count);
    } catch (...) {
        return false;
    }
}

bool IdGuids(std::vector<IdGuid>* pairs, std::uint32_t* ids_fp, std::uint32_t* guids_fp, std::uint16_t* count) noexcept {
    try {
        if (pairs) pairs->clear();
        const bool ok = FingerprintImpl(ids_fp, guids_fp, count, pairs);
        if (pairs) std::sort(pairs->begin(), pairs->end(), [](const IdGuid& a, const IdGuid& b) { return a.id < b.id; });
        return ok;
    } catch (...) {
        if (pairs) pairs->clear();
        return false;
    }
}

// Every actor object of the registry (its groups' arrays), in order: f(obj) -> true stops the walk. The objects walked.
template <class F>
static int ForEachActor(std::uintptr_t reg, F&& f) {
    std::int32_t ngroups = 0;
    RI32(reg + kRegGroupCount, ngroups);
    if (ngroups <= 0 || ngroups > 512) return 0;
    const std::uintptr_t garr = Q(reg + kRegGroups);
    int walked = 0;
    std::vector<std::uintptr_t> objs;
    for (std::int32_t gi = 0; gi < ngroups; ++gi) {
        const std::uintptr_t g = Q(garr + 8u * static_cast<std::uintptr_t>(gi));
        std::int32_t cnt = 0;
        if (!g || !RI32(g + kGrpCount, cnt) || cnt <= 0 || cnt > 8192) continue;
        const std::uintptr_t arr = Q(g + kGrpActors);
        if (!arr) continue;
        objs.resize(static_cast<std::size_t>(cnt));
        if (!mem::Read(arr, objs.data(), objs.size() * 8)) continue;
        for (const std::uintptr_t o : objs) {
            if (!o) continue;
            ++walked;
            if (f(o)) return walked;
        }
    }
    return walked;
}

// BossScan's cache (game thread; review fix: a full registry walk is about 2,900 actors at a few reads each, too much at 1 Hz):
// the whole registry every 5 s; the calls between read again only the actors that showed a boss class on the last full walk.
static std::vector<std::uintptr_t> g_boss_objs;
static ULONGLONG g_boss_full_ms = 0;
static bool g_boss_cost_logged = false;
constexpr ULONGLONG kBossFullEveryMs = 5000;

static int BossScanImpl(const double (&at)[3], double radius_m, BossVital* out, int max) {
    const unsigned groups = Check();
    if (!(groups & kCore)) return -1;
    const unsigned ok = BossClassesOk();
    const std::uintptr_t reg = Q(A(kRegGlobal));
    if (!reg || !out || max <= 0) return 0;
    const ULONGLONG now = GetTickCount64();
    const bool full = !g_boss_full_ms || now - g_boss_full_ms >= kBossFullEveryMs;
    LARGE_INTEGER q0{}, q1{}, qf{};
    if (full && !g_boss_cost_logged) QueryPerformanceCounter(&q0);
    int n = 0;
    std::vector<Comp> comps;
    auto put = [&](std::uint32_t id, double dist, int cls, std::uintptr_t obj) {
        if (n >= max) return;
        BossVital& v = out[n];
        v = BossVital{};
        if (!VitalsOf(cls, obj, v.text, sizeof(v.text))) return;
        v.actor = id;
        v.dist = dist;
        std::snprintf(v.cls, sizeof(v.cls), "%s", kBossClasses[cls].name);
        ++n;
    };
    // One actor; true when it showed a boss class (its own or a component's), whether or not its vitals were read.
    auto one = [&](std::uintptr_t o) -> bool {
        std::uint8_t head[0x70] = {};
        if (!mem::Read(o, head, sizeof(head)) || !head[kActInUse]) return false;
        std::uint32_t id = kActorNone;
        std::uintptr_t ref = 0;
        std::memcpy(&id, head + kActId, 4);
        std::memcpy(&ref, head + kActEntRef, 8);
        const std::uintptr_t entity = ref ? ref - 0x20 : 0;
        const std::uintptr_t vt = Q(o);
        const int acls = ClassOfVt(vt, ok);
        const bool boss_actor = acls >= 0 && kBossClasses[acls].boss;
        if (!entity && !boss_actor) return false;
        double p[3] = {};
        bool have = entity && ReadPos(entity + kEntPos, p);
        if (!have && (groups & kXf) && vt && Q(vt + 0x18) == A(kActorXf)) have = ReadPos(o + kActXf, p);
        const double dist = have ? std::sqrt((p[0] - at[0]) * (p[0] - at[0]) + (p[1] - at[1]) * (p[1] - at[1]) + (p[2] - at[2]) * (p[2] - at[2])) : -1;
        if (have ? dist > radius_m : !boss_actor) return false;  // a boss actor with no place still counts
        bool hit = boss_actor;
        if (boss_actor) put(id, dist, acls, o);
        if (!entity || !ReadComps(entity, ok, comps, nullptr)) return hit;
        for (const Comp& c : comps)
            if (c.cls >= 0 && kBossClasses[c.cls].boss) put(id, dist, c.cls, c.obj), hit = true;
        return hit;
    };
    if (!full) {
        for (const std::uintptr_t o : g_boss_objs)
            if (n < max) one(o);
        return n;
    }
    std::vector<std::uintptr_t> found;
    const int walked = ForEachActor(reg, [&](std::uintptr_t o) {
        if (n >= max) return true;
        if (one(o)) found.push_back(o);
        return false;
    });
    g_boss_objs.swap(found);
    g_boss_full_ms = now;
    if (!g_boss_cost_logged) {
        g_boss_cost_logged = true;
        QueryPerformanceCounter(&q1);
        QueryPerformanceFrequency(&qf);
        const double ms = qf.QuadPart > 0 ? static_cast<double>(q1.QuadPart - q0.QuadPart) * 1000.0 / static_cast<double>(qf.QuadPart) : -1;
        Log("[enemy] boss scan: a full registry walk took %.1f ms (%d actors, %d with a boss class); every %llu s, the boss-class "
            "actors alone between",
            ms, walked, static_cast<int>(g_boss_objs.size()), static_cast<unsigned long long>(kBossFullEveryMs / 1000));
    }
    return n;
}

int BossScan(const double (&at)[3], double radius_m, BossVital* out, int max) noexcept {
    try {
        return BossScanImpl(at, radius_m, out, max);
    } catch (...) {
        return 0;
    }
}

// BossActors' own cache (boss_sync.cpp, 1 Hz): the Cliff / Higgs actor objects the last full walk found.
static std::vector<std::uintptr_t> g_ba_objs;
static bool g_ba_cost_logged = false;

static int BossActorsImpl(bool full, BossActor* out, int max) {
    const unsigned groups = Check();
    if (!(groups & kCore)) return -1;
    const unsigned ok = BossClassesOk();
    if (!(ok & ((1u << kBcCliffActor) | (1u << kBcHiggsActor)))) return -1;
    const std::uintptr_t reg = Q(A(kRegGlobal));
    if (!reg || !out || max <= 0) {
        g_ba_objs.clear();
        return 0;
    }
    int n = 0;
    // One object: a Cliff or Higgs actor in use (its own vtable, the census's byte-checked classes); its vitals and place.
    auto one = [&](std::uintptr_t o) -> bool {
        const int acls = ClassOfVt(Q(o), ok);
        if (acls != kBcCliffActor && acls != kBcHiggsActor) return false;
        std::uint8_t head[0x70] = {};
        if (!mem::Read(o, head, sizeof(head)) || !head[kActInUse]) return false;
        if (n >= max) return true;
        BossActor& b = out[n];
        b = BossActor{};
        std::memcpy(&b.actor, head + kActId, 4);
        std::uintptr_t ref = 0;
        std::memcpy(&ref, head + kActEntRef, 8);
        b.obj = o;
        b.entity = ref ? ref - 0x20 : 0;
        b.cls = acls == kBcCliffActor ? 1 : 2;
        b.have_pos = b.entity && ReadPos(b.entity + kEntPos, b.pos);  // the entity's transform (enemy_combat ReadXf's +0xC8)
        if (!b.have_pos && (groups & kXf) && Q(Q(o) + 0x18) == A(kActorXf)) b.have_pos = ReadPos(o + kActXf, b.pos);
        auto f = [&](std::uintptr_t at, int k) {
            float v = 0;
            if (mem::Rd(at, v) && std::isfinite(v) && std::fabs(v) < 1e7f) b.m[k] = v, b.m_ok[k] = true;
        };
        if (b.cls == 1) {
            f(o + 0x160, 0), f(o + 0x164, 1), f(o + 0x168, 2);
            std::int32_t s = 0;
            if (mem::Rd(o + 0x1F4, s)) b.phase = s;
            b.life_max = CliffMaxLife(o);
            std::uint32_t fl = 0;
            std::int32_t s2 = 0;
            if (mem::Rd(o + 0x1F8, fl) && mem::Rd(o + 0x1FC, s2)) b.flags_ok = true, b.f1F8 = fl, b.s1FC = s2;
        } else {
            f(o + 0x158, 0);
            std::uint8_t ph = 0;
            if (mem::Rd(o + 0x154, ph)) b.phase = ph;
        }
        ++n;
        return true;
    };
    if (!full) {
        for (const std::uintptr_t o : g_ba_objs)
            if (n < max) one(o);
        return n;
    }
    LARGE_INTEGER q0{}, q1{}, qf{};
    if (!g_ba_cost_logged) QueryPerformanceCounter(&q0);
    std::vector<std::uintptr_t> found;
    int walked = 0;
    bool from_index = false;
    // Round 17 (R3, actor_index=1): the candidates from the shared actor index (their vtable at the pass maps to Cliff / Higgs);
    // `one` reads each one's vtable and header again now. The full walk of its own (12.5 ms every 30 s on the tester's PC, every
    // 5 s in a linear area) only while the index is not fresh.
    if (actidx::Take(actidx::Use::census, actidx::MaxAgeMs(), "[boss] census:")) {
        from_index = true;
        const std::vector<actidx::Entry>& all = actidx::Current();
        walked = static_cast<int>(all.size());
        for (const actidx::Entry& e : all) {
            if (n >= max) break;
            const int c = ClassOfVt(e.vt, ok);
            if (c != kBcCliffActor && c != kBcHiggsActor) continue;
            if (one(e.o)) found.push_back(e.o);
        }
    } else {
        walked = ForEachActor(reg, [&](std::uintptr_t o) {
            if (n >= max) return true;
            if (one(o)) found.push_back(o);
            return false;
        });
    }
    g_ba_objs.swap(found);
    if (!g_ba_cost_logged && !from_index) {
        g_ba_cost_logged = true;
        QueryPerformanceCounter(&q1);
        QueryPerformanceFrequency(&qf);
        const double ms = qf.QuadPart > 0 ? static_cast<double>(q1.QuadPart - q0.QuadPart) * 1000.0 / static_cast<double>(qf.QuadPart) : -1;
        Log("[boss] census: a full registry walk took %.1f ms (%d actors, %d Cliff / Higgs)", ms, walked, n);
    }
    return n;
}

int BossActors(bool full, BossActor* out, int max) noexcept {
    try {
        return BossActorsImpl(full, out, max);
    } catch (...) {
        return 0;
    }
}

bool NearestBoss(const double (&at)[3], int cls, BossActor* out, double* dist_m) noexcept {
    BossActor a[8];
    const int n = BossActors(true, a, 8);
    int best = -1;
    double bd = 1e18;
    for (int i = 0; i < n; ++i) {
        if ((cls && a[i].cls != cls) || !a[i].entity || !a[i].have_pos) continue;
        const double dx = a[i].pos[0] - at[0], dy = a[i].pos[1] - at[1], dz = a[i].pos[2] - at[2];
        const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d < bd) bd = d, best = i;
    }
    if (best < 0) return false;
    if (out) *out = a[best];
    if (dist_m) *dist_m = bd;
    return true;
}

std::uintptr_t CensusRegistry() noexcept {
    try {
        return (Check() & kCore) ? Q(A(kRegGlobal)) : 0;
    } catch (...) {
        return 0;
    }
}

bool Census(int tag, double radius_m, int flags, char* msg, std::size_t cap) noexcept {
    try {
        return CensusImpl(tag, radius_m, flags, msg, cap);
    } catch (...) {
        Put(msg, cap, "enemy census failed (out of memory?)");
        return false;
    }
}

}  // namespace st::enemy
