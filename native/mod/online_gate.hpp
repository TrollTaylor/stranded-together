// Never uploading what the mod creates (world sync, docs/world-sync.md "The online gate"). Detours on the game's online
// structure service (DSOnlineObject service [0x147C18670], vtable 0x143EDECC8):
//   RegisterNew  0x143485040 (vt+0x28: queue a new own structure for createObject)
//   drain        0x143482F30 (vt+0x38: queue a removed structure's server object for deleteObject)
//   telemetry    0x143484AC0 (vt+0xB8: TelemetryDSOnlineObject*: RemoveManually, AppendMaterials, ...)
//   upload       0x142CB5BC0 (setConstructionMaterials for a structure with a server id)
//   likes        0x142E14820 (the likes manager's sendLike sender: dropped in hidden runs and on a world-sync guest)
//   roads        0x1434A13E0 (the road manager's create-road request, urn:otgc_create_road / road_upload: as the likes)
// and a logger on the OTGC request constructor 0x141B91D30 (every request the game builds).
// M1 (round 36): every OTGC write (wrules::OtgcWriteName) is decided at the request task send 0x1432B3CC0: dropped ones
// are failed locally by the game's own local-responder path ("[gate] dropped OTGC write: <name>"), sent ones log
// "[gate] OTGC WRITE request: <name>" (the hidden-test supervisor's game_server_writes; in a hidden run, where every write
// drops, the line says "would be sent in real use" for a write the real-use rules let through). The generic send
// 0x141B91050 is a backstop for writes from a path the gate does not know ("other send path").
//
// Installed when world_sync is on (both games), on EVERY host_save=1 guest (round 36, G02) and ALWAYS in a hidden run (automation=1): a hidden run's host plays signed
// in to the real game server with the player's account, so everything is dropped there, on both games. In real use the
// host's own normal builds stay vanilla (the game uploads them, not the mod); the mod's structures carry the game's offline
// bit (cp+0xAB bit 7) and are dropped here too. The guest (world_sync on) drops everything: its world is a copy of the
// host's save and its copies of the host's uploaded structures carry the host's server ids. Round 36: a host_save guest
// (world sync on or off) never writes to the game server at all: no OTGC write leaves her game (her account would carry the
// host's mission progress, rankings, wasted cargo, highway devotes, ...).
//
// Byte-checked at Install; fails closed: if the gate cannot go in, world sync stays off (Ok() false).
#pragma once
#include <cstdint>

namespace st {
struct Config;
}

namespace st::gate {

// Bootstrap thread, after MH_Initialize, before world_share::Install. `sync_wanted`: world_sync asked for in this game.
void Install(const Config& config, bool sync_wanted) noexcept;
// The gate is in (its byte checks passed and every detour went in).
bool Ok() noexcept;
const char* OffReason() noexcept;
// world_share tells the gate the sync is on (after its own checks), so the host's mod structures and the guest's calls drop.
void SetSyncOn(bool on) noexcept;

// RAII: the mod's own game calls (MirrorCreate, the removals the mod applies): every online call made inside drops.
// GitHub #32: the flag is thread-local and a structured exception caught by an __except up the stack may skip the
// destructor; it is made leak-proof by ResetMirroring (every world_share tick and every __except around a scope).
struct ScopeMirroring {
    ScopeMirroring() noexcept;
    ~ScopeMirroring();
    ScopeMirroring(const ScopeMirroring&) = delete;
    ScopeMirroring& operator=(const ScopeMirroring&) = delete;
};
bool Mirroring() noexcept;  // this thread is inside a ScopeMirroring
// GitHub #32: this thread is outside every ScopeMirroring now (the start of a tick, an __except that may have skipped a
// scope's destructor). A non-zero flag found here is a leak: logged ("[gate] mirroring flag leaked ...") and cleared.
void ResetMirroring(const char* where) noexcept;
std::uint32_t MirroringLeaks() noexcept;

// GitHub #32: once per game frame from world_share's Tick (the game thread, every role, world sync on or off): the leak
// check (ResetMirroring) and the net probe (net_probe=1): the game's own "connecting" HUD icon and its inputs (the login
// state and its attempt flag, the online-inventory counter, the facility slot), logged on change ("[gate] net: ...").
void Tick(double now_ms) noexcept;
// "[gate] net probe: ..." (world_sync 13 and the counts line): the icon now, its ON count, total and longest time on.
void LogNetProbe(const char* when) noexcept;

// A construction point (pool address) the mod made or removed on the host: its online calls drop.
void NoteModCp(std::uintptr_t cp) noexcept;

struct Counts {
    std::uint32_t reg = 0, drain = 0, telemetry = 0, upload = 0;           // dropped
    std::uint32_t reg_pass = 0, drain_pass = 0, telemetry_pass = 0, upload_pass = 0;
    std::uint32_t otgc = 0, otgc_write = 0;                                // requests the game built
    std::uint32_t likes = 0, likes_pass = 0;                               // the likes manager's sendLike sender (W2)
    std::uint32_t roads = 0, roads_pass = 0;                               // the road manager's create-road request (W3)
    // M1 (round 36): OTGC writes at the task send / generic send
    std::uint32_t otgc_write_dropped = 0;     // failed locally (both send points)
    std::uint32_t otgc_write_sent = 0;        // went out
    std::uint32_t otgc_write_other_path = 0;  // of the dropped: reached the generic send outside the task send
    std::uint32_t would_send = 0;             // hidden run: dropped, but the real-use rules would have sent it
};
Counts GetCounts() noexcept;
std::uint32_t DroppedTotal() noexcept;
// link-status.json "server_writes_blocked": the OTGC writes this game did not send
inline std::uint32_t ServerWritesBlocked() noexcept { return GetCounts().otgc_write_dropped; }
// "[gate] dropped register n, drain n, telemetry n, upload n; passed ...; OTGC requests n (write n)"
void LogCounts(const char* when) noexcept;

}  // namespace st::gate
