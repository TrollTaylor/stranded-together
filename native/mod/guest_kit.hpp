// Round 42 (M8 G62, docs/coop-session.md "Her own kit across loads"): the guest keeps her own loadout across loads of the host's
// save.
//
// The guest (host_save=1) plays a copy of the host's world on her redirected sandbox: every load of his save (a story follow,
// her late join, a rejoin, her Game Over's reload, a repatriation) gives her Sam a copy of what his Sam carried at save time.
// Her own gear (what she fabricated, picked up, threw or built with) reverted to his at each load. Now her kit is snapshotted
// while she plays (every 2 s once her world's restore settled, and right before coop_session's in-world load call), and after
// each load, 5 s after her world is ready and once G50's order-cargo strip (cargo_strip.cpp) settled, the difference is put
// back: each missing piece through the game's own CreateAndAddBaggageToPlayer (dev_give's script export 0x142CD1440 ->
// 0x142CD6A60, byte-checked here, slot 1 = on Sam), each surplus CONSUMABLE (a grenade she threw, a PCC she built with, a blood
// bag she used) through the game's own DeleteBaggage (G50's verified path, cargostrip::KitDelete). A surplus weapon, equipment
// piece or pair of boots stays (logged). 3 s later a census proves her kit back ("[kit] guest: after the restore ... (ok)").
// Her kit is dev give's allow list (give_rules.hpp) minus the host's pieces (order cargo, body bags, bombs: cargorules::
// HostOwned): never his order cargo (G50 strips it), never story cargo, never materials or her other cargo (counted, logged).
//
// Only on the host_save=1 guest whose saves are redirected (kitrules::Gate): never on the host, never on a real save. Every
// game call is byte-checked first and made on the game thread under __try; a failed check turns the adds off (logged), the
// removes need cargo_strip's delete checks. session.ini guest_kit: 1 restore (default, launcher-written), 2 logged only (the
// control), 0 off. No UI: '[kit] ...' log lines only (the user's native-UI rule).
// Pure part: kit_rules.hpp (tests/kit_rules_tests.cpp).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "kit_rules.hpp"

namespace st::guestkit {

// Bootstrap thread (dllmain, after cargostrip::Install): the role and the switch; one log line. The byte checks run on the
// first pass.
void Install(const Config& cfg) noexcept;
// Game thread, every tick (player_sync.cpp, after cargostrip::Tick).
void Tick(double now_ms) noexcept;
// Game thread: coop_session right before the guest's in-world load call of a host save (the world is still hers): her kit
// snapshotted now (kept as it was when this world's own restore had not settled). `why`: the load's reason for the log.
void BeforeLoad(const char* why) noexcept;
// r25: a load of a host save was asked for, her old world went and the new one was not seen within the time (coop_session's
// load_failed): the Sam she may have now is a copy of the host's. Nothing of this world is taken as her kit; the snapshot from
// before that load stays until the next load. Game thread.
void LoadLost() noexcept;
// Debug action "Guest kit" (debug_actions.cpp; game thread): 0 the status and a census of her kit on Sam; dev tools or a hidden
// run, the host_save=1 guest: 1 snapshot now, 2 the after-load pass now (against the snapshot).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Round 43 (M9 G69, handover.cpp): one piece of NameCode `code` requested on this Sam through the game's own
// CreateAndAddBaggageToPlayer (this file's byte checks, the catalogue check, __try; slot 1 = on Sam). The manager makes it on its
// next update. Game thread; the caller's gate (the host_save=1 guest on redirected saves). false (with why) when not requested.
bool GiveToSam(std::uint32_t code, const char** why) noexcept;
// r16 (B1, world_cargo.cpp cargo_hold_keep): the piece at baggage index `idx` requested onto this Sam through the game's own
// AddBaggageToPlayerByGameActorId (dev_cargo's pick-up export; byte-checked here on the first call with the same signatures as
// dev_tools.cpp, __try; slot 1 = on Sam). The manager takes it on its next update (the caller confirms +0x80 == 1). Game
// thread; the caller's gate (the host_save=1 guest on redirected saves). false (with why) when not requested.
bool TakeToSam(std::uint32_t idx, const char** why) noexcept;
// guest_kit is on here (its after-load pass runs: AfterLoadDone can come true).
bool Enabled() noexcept;
// Review fix (round 12, GitHub issue #36 cargo_give; world_cargo.cpp OnTake): her piece of NameCode `code` went to the host (his
// pick-up of the real piece for her drop; her game deleted hers). When her kit or pack snapshot still counts more of it than her
// Sam holds (the drop guard kept an old snapshot), one comes out, so the next load never gives it back. Game thread.
void GivenAway(std::uint32_t code) noexcept;
// Round 50 (r14, guest_state.cpp; game thread): her kit and pack snapshot now (false: guest_kit off or none taken yet);
// *steady: this world's after-load pass is over (AfterLoadDone).
bool Current(kitrules::Kit* kit, kitrules::Kit* pack, bool* steady) noexcept;
// This world's (`serial`) after-load pass ran and its check is over (nothing pending).
bool AfterLoadDone(std::uint32_t serial) noexcept;
// follow_keep_pack is on here (her pack is snapshotted and put back).
bool KeepsPack() noexcept;
// Her saved state's kit becomes her snapshot; `pack` her saved pack too, or nullptr to leave the pack as this world gives it
// (an earlier save: unlock filtering keeps her stored pack in the file). This world's after-load pass puts it back (run again
// when it already ran: her first world took the host's kit before the state arrived). `why` for the log.
void Seed(const kitrules::Kit& kit, const kitrules::Kit* pack, const char* why) noexcept;

}  // namespace st::guestkit
