// Round 42 (M8 G63, docs/coop-session.md "The host pays for what she spends"): the resource ledger, the game side.
//
// The guest (host_save=1) plays a copy of the host's world, so each load of his save gave her back what she had paid at a
// structure's terminal (his chiral crystals and the material pieces his Sam carried): resources duplicated. The user's
// decision: THE HOST PAYS. Her game reads each of her payments in her sandbox (the terminal's contribution commit 0x142CF98E0
// and the repair commit 0x142D32AA0, at their AddOwn / AddRepair call: the amounts and the request's list of the material
// pieces it consumes; a PCC she builds with when guest_kit=0) and sends it to the host as a spend record (LDG1 on channel 6,
// ledger_rules.hpp: an id = her nonce + a sequence number), resent until he answers. His game applies each id ONCE on the game
// thread through the game's own paths: chiral crystals with AddChiralCrystalCount(-n) (the script export; it clamps at 0),
// material / PCC pieces with cargo_strip's DeleteBaggage of the matching pieces HIS Sam carries; never below zero (what he
// does not have is the shortfall, logged), "[kit] host paid for <guest>: ..." with the session total, and answers. A resend
// gets the same answer, never a second debit. His next save carries the debit, so her stock equals his at her next load.
//
// This is the one sanctioned write to the host's real save in M8: only through the game's own consume paths, only once per
// spend id, never below zero, logged on both games. A dev / test spend is applied only while the host's saves are sandboxed.
// An old host (its SCN1 HELLO without kCapLedger) pays nothing: one log line says so. Nothing is drawn (log lines only).
//
// Every game read is SEH-safe (partner::mem); every call into ds.exe is byte-checked first (Check, kSites) and made under
// __try on the game thread. A failed check turns that part off, logged.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "ledger_rules.hpp"

namespace st::ledger {

// Bootstrap thread (dllmain, after guestkit::Install): the role, host_save and resource_ledger.
void Install(const Config& cfg) noexcept;
// Game thread, every tick (player_sync.cpp, after guestkit::Tick): the link (LDG1), her sends / resends, his debits.
void Tick(double now_ms) noexcept;
// Any thread (world_share's AddOwn / AddRepair detours, right after the game's own call): a contribution (`repair` false) or a
// repair with the amounts `m` (int32[6]), called from `ret_va` (ds.exe VA of the return address); `dev`: the dev tool's.
// Only the guest's terminal commits count.
// Round 45 (M10 G80 phase B): `road` (optional) names the auto-paver her contribution went to (world_share's detour on a type-36
// point): the spend goes as Kind::road, a request the host applies to his paver and pays (or refuses: nothing debited).
void OnCommit(bool repair, const std::int32_t* m, std::uintptr_t ret_va, bool dev, const ledgerrules::RoadRef* road = nullptr) noexcept;
// Round 45 (M10 G80 phase B, game thread): the guest's dev devote (world_share's `world_sync 20` on the guest, sandboxed saves):
// the amounts and the pieces already taken off her Sam, sent as a dev road spend (the host applies it only while his saves are
// sandboxed). false (with why) when the ledger is off here.
bool PushRoadDev(const ledgerrules::RoadRef& road, const std::int32_t (&m)[6], const ledgerrules::Piece* p, int n, const char** why) noexcept;
// Round 45 (game thread): the material pieces of resource `res` (1..5; 0 any) Sam carries (never his order cargo or a hazard),
// up to `cap`, the largest first. -1 when Sam's pieces or their materials were not read.
int SamMaterials(int res, ledgerrules::Piece* out, int cap) noexcept;
// Round 45 (scene_sync's CAPS kCap2Roads): this game takes road devotes (the ledger on here and road_contrib=1).
bool TakesRoads() noexcept;
// Any thread (world_share's EnqueueInfo detour, the guest's own new build of a structure `type`).
void OnLocalBuild(std::uint8_t type, bool dev) noexcept;
// This game takes LDG1 (the SCN1 HELLO's kCapLedger): resource_ledger=1 and host_save=1, a host or a guest.
bool Takes() noexcept;
// Debug action "Resource ledger" (debug_actions.cpp; game thread): 0 status (the counts, his / her crystals); 1 resend the
// newest answered spend (guest; dev_tools=1 or a hidden run: the host must answer "seen before"); 2 <n> a test spend of n
// chiral crystals (guest, sandboxed: AddChiralCrystalCount(-n), sent with the dev flag); 3 the material pieces Sam carries
// (read only, any role; round 45).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Friendly visits (hidden runs, the visitor: visit.cpp Command op 2): a forged LDG1 spend straight to the link, as a modified
// visitor would send it; the host must refuse it (visit_rules.hpp Rule::ledger).
bool VisitProbe(char* msg, std::size_t cap) noexcept;

}  // namespace st::ledger
