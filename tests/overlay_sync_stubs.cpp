// Stand-in for player_sync's debug-menu accessors and for game_actions
// (st_overlay_tests and st_overlay_harness link debug_actions.cpp without the
// game-facing sync or game code).
// Every call records the calling thread so tests can prove actions run on the
// thread that drains the queue (the mod's tick thread).
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "debug_actions.hpp"
#include "dev_tools.hpp"
#include "actor_census.hpp"
#include "boss_probe.hpp"
#include "enemy_census.hpp"
#include "enemy_combat.hpp"
#include "enemy_sync.hpp"
#include "shot_sync.hpp"
#include "player_sync.hpp"
#include "story_jump.hpp"
#include "story_state.hpp"

namespace st::sync::stub {
std::atomic<int> respawns{0}, removes{0}, visible_calls{0}, log_positions{0}, log_partner{0}, tuning_calls{0};
std::atomic<unsigned long> last_thread{0};
float delay = 2.0f, offset = 0.0f;
bool verbose = false;
bool have_partner = true;
double partner[3] = {1012.5, 48.25, -2210.75};
double local[3] = {1000.0, 47.5, -2200.0};
}  // namespace st::sync::stub

namespace st::sync {
namespace {
void Seen() { stub::last_thread.store(GetCurrentThreadId()); }
template <std::size_t N>
void Put(char (&dst)[N], const char* src) {
    std::strncpy(dst, src, N - 1);
    dst[N - 1] = 0;
}
}  // namespace

void FillDebugSnapshot(debug::Snapshot& s) noexcept {
    Seen();
    s.net = true;
    Put(s.link_state, "connected");
    Put(s.transport, "udp");
    Put(s.route, "direct");
    Put(s.peer, "127.0.0.1:27556");
    s.rtt_ms = 23;
    s.rx = 1234;
    s.tx = 1240;
    s.local_present = s.local_valid = s.local_awake = true;
    s.local_entity = 0x7FF6A0001000ull;
    s.local_flags = 0x1013;
    std::memcpy(s.local_pos, stub::local, sizeof(s.local_pos));
    s.speed = 4.2f;
    s.partner_entity = stub::have_partner ? 0x7FF6A0002000ull : 0;
    Put(s.partner_state, stub::have_partner ? "visible" : "none");
    Put(s.partner_source, "echo");
    s.partner_flags = 0x1003;
    s.partner_pos_valid = stub::have_partner;
    std::memcpy(s.partner_pos, stub::partner, sizeof(s.partner_pos));
    s.remote_fresh = true;
    s.remote_age_ms = 31;
    s.echo_delay_s = stub::delay;
    s.echo_offset_m = stub::offset;
    s.interp_delay_ms = 100;
    s.send_hz = 30;
    s.verbose = stub::verbose;
    s.tick_hz = 60.0f;
    s.ticks = 4321;
}

bool BodyChainCommand(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "body chain (stub)"), true; }
void DebugRespawnPartner() noexcept {
    Seen();
    ++stub::respawns;
}
bool DebugRemovePartner() noexcept {
    Seen();
    ++stub::removes;
    return stub::have_partner;
}
bool DebugSetPartnerVisible(bool) noexcept {
    Seen();
    ++stub::visible_calls;
    return stub::have_partner;
}
void DebugSetEchoTuning(float delay_s, float offset_m) noexcept {
    Seen();
    ++stub::tuning_calls;
    stub::delay = delay_s;
    stub::offset = offset_m;
}
void DebugSetVerbose(bool on) noexcept {
    Seen();
    stub::verbose = on;
}
void DebugLogPositions() noexcept {
    Seen();
    ++stub::log_positions;
}
bool DebugLogPartner() noexcept {
    Seen();
    ++stub::log_partner;
    return stub::have_partner;
}
bool DebugPartnerPosition(double (&out)[3]) noexcept {
    Seen();
    if (!stub::have_partner) return false;
    std::memcpy(out, stub::partner, sizeof(out));
    return true;
}

}  // namespace st::sync

// ---------------------------------------------------------------- game_actions stand-in
// Defaults keep the harness's expectation: teleport is refused with "not implemented".
namespace st::game::stub {
std::atomic<int> teleports{0}, unstucks{0}, heals{0}, times{0}, cycles{0}, pings{0}, ticks{0};
bool teleport_ok = false;
double last_target[3] = {};
int last_mode = 0;
float last_heal = -1, last_hours = -1;
bool last_cycle = true;
std::uintptr_t last_ping_entity = 0;
int last_ping_index = 99;
std::atomic<int> catalogs{0}, surveys{0}, censuses{0}, real_cmds{0};
int last_real_op = 0;
int last_catalog_start = -1, last_catalog_count = -1;
double last_catalog_distance = -1;
}  // namespace st::game::stub

namespace st::game {
namespace {
void Seen() { sync::stub::last_thread.store(GetCurrentThreadId()); }
void Say(char* msg, std::size_t cap, const char* text) {
    if (msg && cap) std::snprintf(msg, cap, "%s", text);
}
}  // namespace

bool TeleportLocalPlayer(double x, double y, double z, TeleportMode mode, char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::teleports;
    stub::last_target[0] = x, stub::last_target[1] = y, stub::last_target[2] = z;
    stub::last_mode = static_cast<int>(mode);
    if (!stub::teleport_ok) {
        Say(msg, cap, "not implemented in the test stub");
        return false;
    }
    if (msg && cap) std::snprintf(msg, cap, "placed at (%.2f, %.2f, %.2f)", x, y, z);
    return true;
}
bool Unstuck(char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::unstucks;
    Say(msg, cap, "the game has no safe position recorded (stub)");
    return false;
}
bool HealLocalPlayer(float amount, char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::heals;
    stub::last_heal = amount;
    Say(msg, cap, "health 50.0 -> 100.0 / 100.0");
    return true;
}
bool SetTimeOfDay(float hours, char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::times;
    stub::last_hours = hours;
    const bool ok = hours >= 0.0f && hours < 24.0f;
    Say(msg, cap, ok ? "time of day set" : "time is outside 0..24");
    return ok;
}
bool SetDayNightCycle(bool enabled, char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::cycles;
    stub::last_cycle = enabled;
    Say(msg, cap, enabled ? "day/night cycle on" : "day/night cycle off (time frozen)");
    return true;
}
bool PartnerVoicePing(std::uintptr_t partner_entity, int index, char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::pings;
    stub::last_ping_entity = partner_entity;
    stub::last_ping_index = index;
    Say(msg, cap, partner_entity ? "voice line queued" : "no live partner");
    return partner_entity != 0;
}
void ActionsTick(double) noexcept { ++stub::ticks; }
bool StartHoloCatalog(int start, int count, double distance_m, char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::catalogs;
    stub::last_catalog_start = start;
    stub::last_catalog_count = count;
    stub::last_catalog_distance = distance_m;
    Say(msg, cap, "catalog batch started (stub)");
    return true;
}
bool StartClipSurvey(char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::surveys;
    Say(msg, cap, "clip survey started (stub)");
    return true;
}
bool StartAnimCensus(double, int, int, char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::censuses;
    Say(msg, cap, "census (stub)");
    return true;
}
bool PoseDump(int, int, double, char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::censuses;
    Say(msg, cap, "pose dump (stub)");
    return true;
}
bool StartPoseScan(int, char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::censuses;
    Say(msg, cap, "pose scan (stub)");
    return true;
}
bool LookAtBody(int, double, char* msg, std::size_t cap) noexcept {
    Seen();
    ++stub::censuses;
    Say(msg, cap, "look at (stub)");
    return true;
}
bool RealBodyCommand(int op, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    stub::last_real_op = op;
    ++stub::real_cmds;
    Say(msg, cap, "real body (stub)");
    return true;
}
bool NameTagCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "name tags (stub)");
    return true;
}
bool CollisionCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "collision (stub)");
    return true;
}
bool GearCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "gear (stub)");
    return true;
}
bool AudioProbeCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "audio probe (stub)");
    return true;
}
bool SelfVoiceCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "self voice (stub)");
    return true;
}
bool VoiceSyncCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "voice sync (stub)");
    return true;
}
bool SoundSyncCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "sound sync (stub)");
    return true;
}
bool VehicleSyncCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "vehicle sync (stub)");
    return true;
}
bool CoopSessionCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "coop session (stub)");
    return true;
}
bool VehicleShareCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "vehicle share (stub)");
    return true;
}
bool WorldShareCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "world share (stub)");
    return true;
}
bool VehicleDriveCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept {
    Seen();
    Say(msg, cap, "vehicle drive (stub)");
    return true;
}

void ReadDiagnostics(Diagnostics* d) noexcept {
    *d = Diagnostics{};
    d->resolved = true;
    d->features = kFeatAll & ~kFeatEcho;
    std::snprintf(d->disabled, sizeof(d->disabled), "voice ping: DSEchoComponent::Play (stub)");
    d->state_valid = true;
    d->state_flags = 0x2000000000ull;  // an unnamed internal bit
    d->state_requested = 0;
    d->module_valid = true;
    d->area_valid = true;
    d->area = 200;
    d->tod_valid = true;
    d->time_of_day = 14.5f;
    d->day = 3;
    d->day_night_cycle = stub::last_cycle;
    d->player_system_valid = true;
    d->health_valid = true;
    d->health = 85.0f;
    d->health_max = 100.0f;
    d->teleport_ready = true;
    std::snprintf(d->last_teleport, sizeof(d->last_teleport), "teleport (1.0, 2.0, 3.0) mode 1: verified, 0.3 m off");
}

}  // namespace st::game

// Riding together (ride_together.cpp): the debug rows' handlers.
namespace st::ride {
bool StateCommand(char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "ride state (stub)"), true; }
bool BoardCommand(char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "ride board (stub)"), true; }
bool ExitCommand(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "ride exit (stub)"), true; }
bool SeatMeasureCommand(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "seat measure (stub)"), true; }
bool Command(int, const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "ride test (stub)"), true; }
}  // namespace st::ride

// Vehicle hits (partner_tackle.cpp): the debug row's handler.
namespace st::vhit {
bool Command(int, const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "vehicle hit (stub)"), true; }
}  // namespace st::vhit

// The save guard (save_guard.cpp): the debug row's handler.
namespace st::saveguard {
bool Command(int, const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "save guard (stub)"), true; }
}  // namespace st::saveguard

// Dev tools (dev_tools.cpp): the debug rows' handler, the tick, the Dev tools page's view.
namespace st::dev {
void Tick(double) noexcept {}
const char* stub_real_save_refusal = nullptr;  // tests set kRealSaveReason to play a real-save game
const char* RealSaveRefusal() noexcept { return stub_real_save_refusal; }
bool Command(Op op, const double (&)[3], char* msg, std::size_t cap) noexcept {
    return std::snprintf(msg, cap, "dev op %d (stub)", static_cast<int>(op)), true;
}
View GetView() noexcept {
    View v;
    v.serial = 1;
    v.enabled = true;
    std::snprintf(v.session, sizeof(v.session), "sandboxed save (stub)");
    for (int i = 0; i < 4; ++i) v.ok[i] = true;
    std::snprintf(v.note[1], sizeof(v.note[1]), "your world only (not shared)");
    v.god = 0;
    v.ammo = 0;
    v.area = 200;
    v.place_count = 2;
    std::snprintf(v.places[0].label, sizeof(v.places[0].label), "delivery base #1");
    v.places[0].dist_m = 12;
    std::snprintf(v.places[1].label, sizeof(v.places[1].label), "prepper shelter #4");
    v.places[1].dist_m = 820;
    return v;
}
MarkerView GetMarkerView() noexcept {
    MarkerView v;
    v.serial = 1;
    v.checked = v.ok = true;
    v.area = 200;
    v.count = 2;
    std::snprintf(v.items[0].name, sizeof(v.items[0].name), "A0");
    v.items[0].id = 0, v.items[0].dist_m = 1240, v.items[0].snapped = true, v.items[0].area = 200;  // ids start at 0
    std::snprintf(v.items[1].name, sizeof(v.items[1].name), "C0");
    v.items[1].id = 9, v.items[1].dist_m = 230, v.items[1].snapped = true, v.items[1].area = 200;
    v.newest = 1;
    return v;
}
GotoState GetGotoState() noexcept {
    GotoState g;
    g.phase = GotoState::settled;
    g.serial = 3;
    std::snprintf(g.text, sizeof(g.text), "goto #3: settled at (1.00, 2.00, 3.00) after 1.5 s");
    return g;
}
std::uint32_t GotoSerial() noexcept { return 3; }
}  // namespace st::dev

// Story tools (story_state.cpp): the debug rows' handler and the Dev tools page's Story section.
namespace st::story {
bool Command(Op op, const double (&)[3], char* msg, std::size_t cap) noexcept {
    return std::snprintf(msg, cap, "story op %d (stub)", static_cast<int>(op)), true;
}
View GetView() noexcept {
    View v;
    v.serial = 1;
    v.probe_ok = v.load_ok = v.load_allowed = true;
    v.summary.valid = true;
    v.summary.episode = 2;
    v.summary.main_total = 48, v.summary.main_done = 4, v.summary.sub_total = 34, v.summary.highest_done_order = 4;
    storyrules::AddProgress(v.summary, 60, 5, true);
    storyrules::FormatSummary(v.summary, v.line, sizeof(v.line));
    v.slot_count = 2;
    v.slots[0].index = 10;
    std::snprintf(v.slots[0].title, sizeof(v.slots[0].title), "Order In Progress: No. 1 \"Smart Drug Delivery\" - 00:21:07");
    v.slots[1].index = 13;
    std::snprintf(v.slots[1].title, sizeof(v.slots[1].title), "Order In Progress: No. 5 \"Rare Metal Delivery\" - 02:34:08");
    std::snprintf(v.slots[1].detail, sizeof(v.slots[1].detail), "Head west! / Waystation West of Capital Knot City");
    return v;
}
}  // namespace st::story

// Story jump tools (story_jump.cpp): the debug rows' handlers and the Story section's World / Orders / Cutscenes / Movies.
namespace st::storyjump {
bool Command(Op op, const double (&)[3], char* msg, std::size_t cap) noexcept {
    return std::snprintf(msg, cap, "story jump op %d (stub)", static_cast<int>(op)), true;
}
View GetView() noexcept {
    View v;
    v.serial = 1;
    v.checked = true;
    v.save_ok = v.area_ok = v.order_ok = v.order_lab_ok = v.episode_ok = v.census_ok = v.cut_ok = v.movie_ok = true;
    v.sandbox = true;
    std::snprintf(v.lab_why, sizeof(v.lab_why), "%s", storyrules::kJumpLabReason);
    v.area = 200;
    std::snprintf(v.area_line, sizeof(v.area_line), "area jump: in area 500 after 21.4 s at 10.0 20.0 30.0 (gs 0x0; player entity changed no)");
    v.origin_held = true;
    v.origin_area = 200;
    v.census_scenes = 14;
    v.demo_loaded = 0x5;
    std::snprintf(v.cut_line, sizeof(v.cut_line), "cut census: 14 scenes, 2 demo scenes known");
    return v;
}
}  // namespace st::storyjump

// ------------------------------------------------------------------ enemy census (enemy_census.cpp)
namespace st::esync {
bool Probe(int, const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy probe (stub)"), true; }
bool Command(int, const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy sync (stub)"), true; }
bool Look(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy look (stub)"), true; }
bool ShotTest(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy shot test (stub)"), true; }
bool Own(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy own (stub)"), true; }
bool Camp(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy camp (stub)"), true; }
bool StallTest(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy stall test (stub)"), true; }
}  // namespace st::esync
namespace st::ecombat {
bool Dump(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy dump (stub)"), true; }
bool AttackInfo(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy attack (stub)"), true; }
bool CtxTest(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy ctx (stub)"), true; }
bool HitMode(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy hit mode (stub)"), true; }
bool HitTest(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy hit (stub)"), true; }
bool HitSend(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy hit send (stub)"), true; }
bool HitWatch(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy hit watch (stub)"), true; }
bool VitalsTest(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy vitals test (stub)"), true; }
bool Restrain(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy restrain (stub)"), true; }
bool M2Probe(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy m2 (stub)"), true; }
bool TargetProbe(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy target (stub)"), true; }
}  // namespace st::ecombat
namespace st::bossshare {
bool HitTest(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "boss hit (stub)"), true; }
bool HitSend(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "boss hit send (stub)"), true; }
bool Status(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "boss share (stub)"), true; }
}  // namespace st::bossshare
namespace st::movefade {  // GitHub issue #27: move_fade
bool DevCommand(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "move fade (stub)"), true; }
}  // namespace st::movefade
namespace st::moviefollow {  // GitHub issue #2 extra D3: dev_flashback
bool DevCommand(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "flashback follow (stub)"), true; }
}  // namespace st::moviefollow
namespace st::ff {  // friendly fire: the friendly_fire action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "friendly fire (stub)"), true; }
}  // namespace st::ff
namespace st::fun {  // the Fun modes: the fun action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "fun (stub)"), true; }
}  // namespace st::fun
namespace st::tether {  // the rope: the tether action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "tether (stub)"), true; }
}  // namespace st::tether
namespace st::ropeview {  // the drawn rope: the rope action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "rope (stub)"), true; }
}  // namespace st::ropeview
namespace st::splitpads {  // split screen: the split action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "split (stub)"), true; }
}  // namespace st::splitpads
namespace st::bpuppet {
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "boss puppet (stub)"), true; }
}  // namespace st::bpuppet
namespace st::l1probe {
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy l1 (stub)"), true; }
}  // namespace st::l1probe
namespace st::etarget {
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "enemy tgt (stub)"), true; }
}  // namespace st::etarget
namespace st::bt {  // round 28 P3 (bt_sync.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "bt probe (stub)"), true; }
bool Command(const double (&)[3], const double (&)[2], char* msg, std::size_t cap) noexcept {  // round 31: bt_probe's 4th / 5th numbers
    return std::snprintf(msg, cap, "bt probe (stub)"), true;
}
void Tick(double) noexcept {}
bool SyncCommand(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "bt sync (stub)"), true; }  // round 28 B1
void EmergencyStop() noexcept {}
}  // namespace st::bt
namespace st::odra {  // round 28 P4 (odradek_sync.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "odra (stub)"), true; }
bool Replay(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "odra replay (stub)"), true; }
}  // namespace st::odra
namespace st::scene {  // round 32 B (scene_sync.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "scene (stub)"), true; }
}  // namespace st::scene
namespace st::missionwatch {  // round 39 G45 (mission_watch.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "mission (stub)"), true; }
}  // namespace st::missionwatch
namespace st::cargostrip {  // round 40 G50 (cargo_strip.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "order cargo (stub)"), true; }
}  // namespace st::cargostrip
namespace st::guestkit {  // round 42 G62 (guest_kit.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "guest kit (stub)"), true; }
}  // namespace st::guestkit
namespace st::guestcos {  // GitHub issue #29 (guest_cosmetics.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "guest cosmetics (stub)"), true; }
}  // namespace st::guestcos
namespace st::gstate {  // round 50 (r14, guest_state.cpp)
bool Command(const double (&)[3], double, char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "guest state (stub)"), true; }  // r15 (B4): the 4th number
}  // namespace st::gstate
namespace st::ledger {  // round 42 G63 (res_ledger.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "resource ledger (stub)"), true; }
}  // namespace st::ledger
namespace st::bbstate {  // round 42 G64 (bb_state.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "bb state (stub)"), true; }
}  // namespace st::bbstate
namespace st::hey {  // round 42 (hey_relay.cpp: the Hey relay's debug action)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "hey (stub)"), true; }
}  // namespace st::hey
namespace st::likes {  // round 48 M14 G123 (like_relay.cpp: the like relay's debug action)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "like relay (stub)"), true; }
}  // namespace st::likes
namespace st::plook {  // round 48 M14 G120 / G128 (partner_look.cpp: the look sync's debug action)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "look sync (stub)"), true; }
}  // namespace st::plook
namespace st::setmatch {  // round 48 M14 G126 (settings_match.cpp: the difficulty compare's debug action)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "settings match (stub)"), true; }
}  // namespace st::setmatch
namespace st::npcdouble {  // round 48 M14 G129 (npc_double.cpp: the NPC double guard's debug action)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "npc double (stub)"), true; }
}  // namespace st::npcdouble
namespace st::nativeui {  // round 40 (native_ui.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "dev infolog (stub)"), true; }
}  // namespace st::nativeui
namespace st::orders {  // round 40 (order_relay.cpp: the order list's show / hide)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "order track (stub)"), true; }
}  // namespace st::orders
namespace st::subrelay {  // round 39 G48 (sub_relay.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "sub relay (stub)"), true; }
}  // namespace st::subrelay
namespace st::ordertimers {  // round 39 G46 (order_timers.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "timers (stub)"), true; }
}  // namespace st::ordertimers
namespace st::coop {  // round 32 D (coop_session.cpp: story follow)
bool StoryFollowCommand(int, const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "story follow (stub)"), true; }
}  // namespace st::coop
namespace st::truckv3 {  // round 28 P2 (truck_v3.cpp)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "truck v3 (stub)"), true; }
}  // namespace st::truckv3
namespace st::shots {
bool Command(int, const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "shots (stub)"), true; }
bool Test(double, int, int, char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "shots test (stub)"), true; }
bool Echo(bool, double, char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "shots echo (stub)"), true; }
bool AimAtPoint(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "aim at point (stub)"), true; }
}  // namespace st::shots
namespace st::enemy {
bool Census(int tag, double, int, char* msg, std::size_t cap) noexcept {
    return std::snprintf(msg, cap, "enemy census tag %d (stub)", tag), true;
}
}  // namespace st::enemy
namespace st::actorcensus {  // round 37 G28 (actor_census.cpp)
bool Census(int tag, double, double, char* msg, std::size_t cap) noexcept {
    return std::snprintf(msg, cap, "actor census tag %d (stub)", tag), true;
}
}  // namespace st::actorcensus
namespace st::pmap {  // round 41 (M7 G59): the partner map marker's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "partner map (stub)"), true; }
}  // namespace st::pmap
namespace st::ping {  // round 41 (M7 G60): the ping relay's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "ping (stub)"), true; }
}  // namespace st::ping
namespace st::farapart {  // round 41 (M7 G61): the far-apart status action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "far apart (stub)"), true; }
}  // namespace st::farapart
namespace st::wcargo {  // round 43 (M9 G68): the world cargo's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "world cargo (stub)"), true; }
}  // namespace st::wcargo
namespace st::handover {  // round 43 (M9 G69): the hand-over's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "handover (stub)"), true; }
}  // namespace st::handover
namespace st::delivery {  // round 43 (M9 G67 + G74): the delivery's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "delivery (stub)"), true; }
}  // namespace st::delivery
namespace st::storeguard {  // round 43 (M9 G70 + G72): the store guard's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "store_guard (stub)"), true; }
}  // namespace st::storeguard
namespace st::vcargo {  // round 43 (M9 G71): the vehicle cargo's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "vehicle_cargo (stub)"), true; }
}  // namespace st::vcargo
namespace st::mtheft {  // round 43 (M9 G73): the MULE theft's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "mule_theft (stub)"), true; }
}  // namespace st::mtheft
namespace st::botshare {  // round 44 (M10 G75): the bots' debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "bots (stub)"), true; }
}  // namespace st::botshare
namespace st::carshare {  // round 44 (M10 G76): the floating carriers' debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "carriers (stub)"), true; }
}  // namespace st::carshare
namespace st::vbattery {  // round 44 (M10 G83): the vehicle battery's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "vehicle_battery (stub)"), true; }
}  // namespace st::vbattery
namespace st::garage {  // round 44 (M10 G82 + G85): the garage's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "garage (stub)"), true; }
}  // namespace st::garage
namespace st::throws {  // round 46 (M12 G101): the throws' debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "throw_sync (stub)"), true; }
}  // namespace st::throws
namespace st::war {  // round 47 (M13 G111): the war gimmicks' debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "war_gimmicks (stub)"), true; }
}  // namespace st::war
namespace st::content {  // round 47 (M13 G112 + G113): the story content's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "section_content (stub)"), true; }
}  // namespace st::content
namespace st::bt::sense {  // round 46 (M12 G103 + G104): the BT sensing's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "bt_sense (stub)"), true; }
}  // namespace st::bt::sense
namespace st::bt::catlink {  // round 46 (M12 G105): the catcher link's debug action
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "catcher_link (stub)"), true; }
}  // namespace st::bt::catlink

// Round 49 (M15 G132): the Crash test op (dllmain.cpp in the mod)
namespace st::crash {
bool Command(int, char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "crash test (stub)"), true; }
}  // namespace st::crash
namespace st::steamtest {  // round 49 (M15 G131, steam_selftest.cpp)
bool Command(int, char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "steam selftest (stub)"), true; }
}  // namespace st::steamtest

namespace st::visit {  // friendly visits: the debug action's handler (visit.cpp is not in the harness)
bool Command(int, char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "visit (stub)"), true; }
}  // namespace st::visit
namespace st::perfcost {  // round 17 (R3): the perf action's handler (perf_cost.cpp is not in the harness)
bool Command(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "perf (stub)"), true; }
}  // namespace st::perfcost
namespace st::bossprobe {  // round 24 (r24): the boss_state action's handler (boss_probe.cpp is not in the harness)
bool StateCommand(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "boss state (stub)"), true; }
}  // namespace st::bossprobe
namespace st::cutfollow {  // round 18 (B1): the cut_req action's handler (cut_follow.cpp is not in the harness)
bool CutReqCommand(const double (&)[3], char* msg, std::size_t cap) noexcept { return std::snprintf(msg, cap, "cut req (stub)"), true; }
}  // namespace st::cutfollow
