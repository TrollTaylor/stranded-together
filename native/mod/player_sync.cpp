#include "player_sync.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "audio_probe.hpp"
#include "boss_probe.hpp"
#include "boss_puppet.hpp"
#include "boss_share.hpp"
#include "boss_sync.hpp"
#include "boss_watch.hpp"
#include "body_choice.hpp"
#include "coop_session.hpp"
#include "scene_rules.hpp"
#include "order_relay.hpp"
#include "cargo_strip.hpp"
#include "guest_cosmetics.hpp"
#include "guest_state.hpp"
#include "guest_kit.hpp"
#include "res_ledger.hpp"
#include "bb_state.hpp"
#include "partner_map.hpp"
#include "ping_relay.hpp"
#include "far_apart.hpp"
#include "sub_relay.hpp"
#include "order_timers.hpp"
#include "move_fade.hpp"
#include "movie_follow.hpp"
#include "story_lock.hpp"
#include "mission_watch.hpp"
#include "native_ui.hpp"
#include "scene_sync.hpp"
#include "self_voice.hpp"
#include "partner_sound.hpp"
#include "partner_voice.hpp"
#include "hey_relay.hpp"
#include "like_relay.hpp"
#include "partner_look.hpp"
#include "settings_match.hpp"
#include "world_cargo.hpp"
#include "handover.hpp"
#include "mule_theft.hpp"
#include "bot_share.hpp"
#include "carrier_share.hpp"
#include "visit.hpp"
#include "vehicle_battery.hpp"
#include "garage_share.hpp"
#include "delivery.hpp"
#include "vehicle_cargo.hpp"

#include "debug_actions.hpp"
#include "face_sync.hpp"
#include "game_api.hpp"
#include "game_actions.hpp"
#include "link.hpp"
#include "player_roster.hpp"
#include "players_rules.hpp"
#include "log.hpp"
#include "bt_markers.hpp"
#include "nametags.hpp"
#include "newgame_together.hpp"
#include "online_gate.hpp"
#include "overlay/overlay_input.hpp"
#include "partner_collision.hpp"
#include "partner_gear.hpp"
#include "partner_holo.hpp"
#include "partner_source.hpp"
#include "pose_wire.hpp"
#include "presence_rules.hpp"
#include "npc_double.hpp"
#include "real_body.hpp"
#include "room_outfit_rules.hpp"
#include "room_rules.hpp"
#include "status.hpp"
#include "steam_owner.hpp"
#include "steam_invite.hpp"
#include "partner_tackle.hpp"
#include "enemy_combat.hpp"
#include "enemy_l1_probe.hpp"
#include "enemy_target.hpp"
#include "enemy_phit.hpp"
#include "extra_bodies.hpp"
#include "extra_gear.hpp"
#include "friendly_fire.hpp"
#include "fun.hpp"
#include "truck_v3.hpp"
#include "odradek_sync.hpp"
#include "enemy_sync.hpp"
#include "shot_sync.hpp"
#include "throw_sync.hpp"
#include "war_gimmicks.hpp"
#include "section_content.hpp"
#include "ride_together.hpp"
#include "save_guard.hpp"
#include "vehicle_drive.hpp"
#include "vehicle_share.hpp"
#include "world_share.hpp"
#include "vehicle_sync.hpp"
#include "suit_colour.hpp"
#include "fragile_textures.hpp"
#include "texture_share.hpp"
#include "automation.hpp"
#include "body_chain_rules.hpp"
#include "extra_bodies.hpp"
#include "actor_index.hpp"
#include "perf_cost.hpp"

namespace st::sync {
namespace {

using game::Entity;
using game::WorldTransform;

constexpr std::uintptr_t kEntityParent = 0x70;  // Entity: parent entity (vehicle, mount), as game_actions reads it

// ---------------------------------------------------------------- snapshot ring
// Remote poses keyed by the sender's millisecond clock. Playback runs at
// (now - offset - delay) on the sender's clock, where offset is a smoothed
// sliding-window minimum of (receive_ms - sender_ms): the minimum is the
// fastest-delivered packet, so jitter only ever adds delay, never time travel.
struct Snap {
    std::int64_t sender_ms;  // unwrapped sender clock
    double recv_ms;          // our clock
    double x, y, z;
    wire::Quat q;
};

class Ring {
public:
    void Reset() {
        count_ = head_ = 0;
        have_offset_ = false;
        last_sender_ = wraps_ = 0;
    }
    // False when the sample is older than the newest one (reordered / old session).
    bool Push(std::uint32_t sender32, double recv_ms, double x, double y, double z, const wire::Quat& q) {
        std::uint32_t wraps = wraps_;
        if (count_ && sender32 < last_sender_ && last_sender_ - sender32 > 0x80000000u) ++wraps;
        const std::int64_t s = (static_cast<std::int64_t>(wraps) << 32) | sender32;
        if (count_ && s <= At(count_ - 1).sender_ms) return false;
        wraps_ = wraps;
        last_sender_ = sender32;
        Snap& slot = data_[(head_ + count_) % kCap];
        slot = Snap{s, recv_ms, x, y, z, q};
        if (count_ < kCap) ++count_;
        else head_ = (head_ + 1) % kCap;
        // Target offset: minimum over the last 3 s of samples.
        double target = recv_ms - static_cast<double>(s);
        for (unsigned i = count_; i-- > 0;) {
            const Snap& o = At(i);
            if (recv_ms - o.recv_ms > 3000.0) break;
            const double off = o.recv_ms - static_cast<double>(o.sender_ms);
            if (off < target) target = off;
        }
        target_offset_ = target;
        if (!have_offset_) {
            offset_ = target;
            have_offset_ = true;
        }
        return true;
    }
    // Called once per frame: glide the playback offset toward the target
    // (snap if it is far off, e.g. after a route change).
    void Settle() {
        if (!have_offset_) return;
        const double d = target_offset_ - offset_;
        offset_ = std::fabs(d) > 250.0 ? target_offset_ : offset_ + d * 0.05;
    }
    bool Empty() const { return count_ == 0; }
    // The sender-clock time Sample() plays at (joint frames use the same timeline).
    double PlayTime(double now_ms, double delay_ms) const { return now_ms - offset_ - delay_ms; }
    // A sender timestamp on the ring's unwrapped axis (for frames that ride with the pose).
    double Unwrapped(std::uint32_t sender32) const {
        std::uint32_t w = wraps_;
        if (count_ && sender32 < last_sender_ && last_sender_ - sender32 > 0x80000000u) ++w;
        else if (count_ && sender32 > last_sender_ && sender32 - last_sender_ > 0x80000000u && w) --w;
        return static_cast<double>((static_cast<std::int64_t>(w) << 32) | sender32);
    }
    bool Sample(double now_ms, double delay_ms, double (&pos)[3], wire::Quat& q) const {
        if (!count_) return false;
        const double t = now_ms - offset_ - delay_ms;
        const Snap& newest = At(count_ - 1);
        if (t >= static_cast<double>(newest.sender_ms) || count_ == 1) {
            pos[0] = newest.x, pos[1] = newest.y, pos[2] = newest.z;
            q = newest.q;
            return true;
        }
        const Snap& oldest = At(0);
        if (t <= static_cast<double>(oldest.sender_ms)) {
            pos[0] = oldest.x, pos[1] = oldest.y, pos[2] = oldest.z;
            q = oldest.q;
            return true;
        }
        for (unsigned i = count_ - 1; i > 0; --i) {
            const Snap& b = At(i);
            const Snap& a = At(i - 1);
            if (static_cast<double>(a.sender_ms) <= t && t <= static_cast<double>(b.sender_ms)) {
                const double span = static_cast<double>(b.sender_ms - a.sender_ms);
                const double f = span > 0 ? (t - static_cast<double>(a.sender_ms)) / span : 1.0;
                const double dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
                if (dx * dx + dy * dy + dz * dz > 25.0 * 25.0) {  // teleport: no sliding across the map
                    pos[0] = b.x, pos[1] = b.y, pos[2] = b.z;
                    q = b.q;
                    return true;
                }
                pos[0] = a.x + dx * f, pos[1] = a.y + dy * f, pos[2] = a.z + dz * f;
                q = wire::Slerp(a.q, b.q, static_cast<float>(f));
                return true;
            }
        }
        return false;
    }

private:
    static constexpr unsigned kCap = 512;  // > 15 s at 30 Hz (echo needs a few seconds)
    const Snap& At(unsigned i) const { return data_[(head_ + i) % kCap]; }
    Snap data_[kCap];
    unsigned head_ = 0, count_ = 0;
    double offset_ = 0, target_offset_ = 0;
    bool have_offset_ = false;
    std::uint32_t last_sender_ = 0, wraps_ = 0;
};

// ---------------------------------------------------------------- the players past the first partner
// More than two players (docs/coop-session.md "More than two players"): every screen shows every other player. The first partner is
// everything below (unchanged); each further one (a host's guests 2..7, a guest's other guests: link::PopExtraPose /
// PopExtraJoints) gets a Partner of its own, by player number: its pose ring, hidden state, character debounce and real body
// (realbody's slot of that number), moved and posed on its own timeline, its Sam's outfit, its capsule (partner_collision.hpp), its
// name tag, and on the nearest two the backpack and cargo (extra_gear.hpp). Not drawn: its sounds, voice, weapons, look, and a
// Fragile suit's colours.
struct Partner {
    std::uint32_t gen = 0;          // link::ExtraInfo epoch
    Ring ring;
    double last_any_ms = 0;         // our clock at the newest pose (live or hidden); 0: none from this source
    double last_live_ms = 0;        // ... the newest live one
    double delay_ms = 0, tick_ms = 0;  // its playback delay (players::ExtraDelayMs) and when it was last moved
    char who[24] = {};              // what the logs call it: "second partner" (the first one there was) or "player N"
    bool hidden = false;
    std::uint32_t hidden_seq = 0;
    bool in_vehicle = false;        // the newest live pose says it rides (its capsule then stays out of the world)
    double pos[3] = {};             // the newest live pose's position
    bodies::StableId body_id;
    double next_spawn_ms = 0;
    unsigned fails = 0;
    players::Show shown = players::Show::off;
    bool logged_show = false;
    double next_status_ms = 0;
    realbody::ExtraStats prev;      // the counters at the last status line
    std::uint64_t prev_poses = 0, prev_joints = 0;
    unsigned spawns = 0;
};

// ---------------------------------------------------------------- state
Config g_cfg;
bool g_net = false;  // host/guest (vs echo)
Ring g_ring;
std::uint32_t g_generation = 0;

// Real character bodies (docs/real-partner-body.md "Character choice"): what we send as
// STJ1 body_id, and the peer's body_id after the stable-for-30-frames debounce.
const bodies::Body* g_own_body = nullptr;
bodies::StableId g_peer_body;  // Known() also means: the peer sent playable STJ1 in this link session
// The partner's shown body id (0 = none yet), for log wording in other modules' ticks (PartnerCharacterWord).
std::atomic<std::uint8_t> g_peer_word_id{0};

// Joint-frame starvation (docs/real-partner-body.md "Fallback when the peer sends no STJ1").
// A peer behind a pause or a notice sends positions but no joints (its animate never runs), so
// starvation is not proof of a hologram peer: after a starvation fallback the real body comes
// back once joint frames flow again, and a body that has had joints holds its last pose while
// the peer stands still.
bool g_starved_fallback = false;     // the chain left 'real' because no joint frames came
double g_last_joints_ms = 0;         // our clock at the newest received (or echoed) playable STJ1 frame
unsigned g_joints_since_fallback = 0;
double g_rx_pos[3] = {};             // the newest received transform's position
wire::Quat g_rx_rot;                 // round 33 S2: ... its rotation (net modes: PartnerNewestPose)
double g_rx_ms = 0;                  // ... when it arrived (net modes; 0 none this link session)
bool g_rx_in_vehicle = false;        // the newest received pose has kPoseInVehicle (player collision)
std::uint32_t g_rx_flags = 0;        // the newest received pose's STP1 flags (riding together: kPosePassenger)
double g_joints_pos[3] = {};         // ... when the newest playable STJ1 frame arrived
// When the real body began waiting for the session's first joint frame (TrySpawn). Its own timer,
// cleared whenever that wait is interrupted (link down, partner silent, Sam asleep, new link
// session): a stale start would otherwise fall back to the hologram at once when positions resume.
double g_first_joints_wait_ms = 0;

Entity* g_local = nullptr;
game::Guid g_local_guid;
WorldTransform g_local_wt{};
bool g_local_valid = false;
bool g_local_active = false;
double g_prev_pos[3] = {};
double g_prev_pos_ms = 0;
float g_speed = 0;
double g_move_dir[2] = {0, 0};  // the local player's newest horizontal walking direction (unit; collision tests)

// action collision 3: the partner pinned in place (collision tests).
bool g_pin = false;
WorldTransform g_pin_wt{};

double g_local_since_ms = 0;        // when the current local player entity appeared
double g_local_asleep_since_ms = 0;  // 0 while Sam is awake

// Round 32 (docs/real-partner-body.md section 43, session.ini partner_cutscene_hide): the partner body is taken away while
// either player is in a cutscene. Ours: realbody::LocalCutscene (the self view's rule, computed with the self view off too).
// The partner's: its poses carry kPoseHidden (no kPoseValid) while it is in one or its Sam has slept for 1 s.
bool g_local_cut = false;
double g_local_cut_since_ms = 0;
// Character choice D5 (room_outfit_rules.hpp PartnerCutStep): the partner body (and its voice entity) hidden at once, at a
// cutscene's rising edge here or at the partner's first hidden pose, before the removal after the spike guard. The entities
// we hid, to show them again when the cutscene ends before the removal (never one somebody else hid).
game::Entity* g_cut_hid[2] = {};
std::uint32_t g_cut_hides = 0, g_cut_reshows = 0;
bool g_cut_hide_on = true;          // partner_cutscene_hide, or forced on by a body that is not Sam (CutHideOn)
bool g_cut_hide_forced_logged = false;
bool g_rx_hidden = false;          // the newest pose from the partner is a hidden one
bool g_rx_hidden_asleep = false;   // ... with kPoseAsleep (its Sam sleeps, not a cutscene: the log's words only)
double g_rx_hidden_since_ms = 0;   // our clock at the first hidden pose of this run of them
std::uint32_t g_rx_hidden_seq = 0; // its seq (an older valid pose arriving late does not end the run)
bool g_rx_hidden_removed = false;  // the body was removed for this run (logged once)
std::uint32_t g_hidden_tx = 0, g_hidden_rx_runs = 0;
wire::Pose g_last_good;            // the newest live pose we sent (a hidden pose carries its transform)
// Round 45 (M11 G94, docs/enemy-sync.md "Round 45: the co-op pause policy"): the stop state (pose_wire.hpp kPoseStopped: the
// pause menu, the cuff map, the system pause). Ours rides on the live poses, or alone on a 2 Hz keepalive while Sam sleeps in the
// menu; the partner's: when a pose with it came last (fresh within wire::kStopFreshMs) and when its run began.
bool g_local_stop = false;
double g_local_stop_since_ms = 0, g_stop_tx_next = 0;
std::uint32_t g_stop_tx = 0, g_stop_runs_tx = 0;
double g_rx_stop_ms = 0, g_rx_stop_since_ms = 0;
std::uint32_t g_rx_stop_runs = 0;
// Round 42 (M8 G65, room_rules.hpp, session.ini partner_room_hide): ours: our player is in the private room (hidden poses with
// kPoseRoom); the partner's: its room visit (from its first kPoseRoom pose to its first live pose after), one info-log line each.
bool g_local_room = false;
double g_local_room_since_ms = 0;
bool g_rx_hidden_room = false;     // the newest hidden pose from the partner carries kPoseRoom
roomrules::Visit g_room_visit;
double g_room_left_ms = 0;         // our clock at the visit's end (the first live pose): the body's way back is measured from it
bool g_room_back_pending = false;  // ... until the body is back (logged once)
std::uint32_t g_room_tx = 0;
// Round 48 (M14 G121, presence_rules.hpp LiftHold): after our private room ends, the room's hidden poses go on while Sam rises on
// the terminal's lift (the partner's game would see him come up through its floor).
presence::LiftHold g_lift;
// Round 48 (M14 G122, pose_wire.hpp Activity): ours (on the live poses and the keepalive) and the partner's (log only; one
// info-log line, opt-in partner_activity_notice).
wire::Activity g_local_act = wire::Activity::none;
double g_local_act_since_ms = 0;
std::uint32_t g_act_keep_tx = 0;
presence::ActivityWatch g_rx_act;
// Round 17 (R1, body_ui_hold=1; presence_rules.hpp UiBlocksLoad / UiHoldsBody): since when our Sam is awake without a break (0
// while asleep); the once-per-spell lines of the load gate; our clock at the partner's newest pose or keepalive with a terminal
// or cargo-menu code (0: none this link session) and the once-per-spell lines of the receiver's holds.
double g_local_awake_since_ms = 0;
bool g_ui_hold_logged = false, g_ui_stuck_logged = false;
double g_rx_ui_last_ms = 0;
bool g_rx_ui_silence_logged = false, g_rx_ui_starve_logged = false;
// Round 17 (R2's shared helpers, LocalActivity / PartnerActivity): when our activity and the partner's last left a menu
// (wire::MenuActivity: a terminal, the cargo menu, the pause menu, the map; 0: not this session).
double g_local_menu_end_ms = 0;
bool g_rx_menu_on = false;
double g_rx_menu_end_ms = 0;
// Round 17 (R1 F1b, body_recover=1): the climb back forgot the session refusals once in this world (bodychain::ForgetAllOnceInWorld).
bool g_climb_forgot_all = false;
// GitHub issue #1 (presence_rules.hpp NoBodyWhileLoading): the real body was taken away because the partner's game is in a system
// pause (a load) with her character known; no body (no hologram) until the pause ends.
bool g_loading_nobody = false;

// Section 43: whether a sleeping Sam is in a state where the world goes away (the hidden poses' asleep rule): a load or the
// post-load Setup (game::LoadOrSetup), or the DSGameState flags KnotSpace (0x200), FastTravel (0x1000) or AreaChanging
// (0x20000000), current or requested. Never with PauseMenu (0x4) or SystemPause (0x10000000) alone: a menu. False when
// the state cannot be read (a byte check failed): the frozen body, as v0.45.
bool AsleepWorldGoing() {
    std::uint64_t gs = 0;
    if (game::LoadOrSetup(&gs, nullptr)) return true;
    constexpr std::uint64_t kKnotSpace = 0x200ull, kFastTravel = 0x1000ull, kAreaChanging = 0x20000000ull;
    return (gs & (kKnotSpace | kFastTravel | kAreaChanging)) != 0;
}

// ---- the partner's body (docs/partner-hologram.md)
// holo:   the welcome/collectors hologram (partner_holo.cpp), spawned asynchronously;
// marker: a trace-point prop, created synchronously into g_slot;
// echo:   the echo resource (invisible, voice-capable), created into g_slot.
// The body in use walks down g_chain when one cannot be found or spawned.
PartnerBody g_chain[4] = {PartnerBody::holo, PartnerBody::marker, PartnerBody::echo, PartnerBody::echo};
unsigned g_chain_len = 3;
unsigned g_chain_pos = 0;

// A synchronously created, non-player entity (marker or echo body, or the voice echo).
struct Slot {
    const char* role = "partner";
    partner::Source src;
    Entity* e = nullptr;
    std::uintptr_t vt = 0;
    game::Guid guid;
};
Slot g_slot;   // marker / echo body
Slot g_voice;  // partner_voice=1: the echo next to a holo/marker body
double g_next_voice_ms = 0;

const char* g_remote_state = "none";
unsigned g_spawn_failures = 0;
unsigned g_holo_failures = 0;
bool g_spawn_disabled = false;
bool g_chain_exhausted = false;  // every body failed; F7 / respawn starts over
// Round 13 (the Discord report "the guest appears as the hologram object"; body_chain_rules.hpp): body_recover's climb back to the
// real body, the cause of the last fallback (the status line and the climb's log line), the once-per-stop log lines of
// body_wait_stopped / body_pause_defer, and the test op body_chain's stops (2: our poses say stopped, 5: this game counts as
// stopped for the partner body only).
bodychain::Climb g_climb;
char g_fallback_why[200] = "";
bool g_wait_stopped_logged = false;
bool g_defer_logged = false;
bool g_body_stop_prev = false;
double g_test_stop_until_ms = 0;
double g_test_local_stop_until_ms = 0;
double g_next_spawn_ms = 0;
double g_body_wait_since_ms = 0;  // when the current body started waiting for its data
double g_next_wait_log_ms = 0;
double g_proxy_check_ms = 0;  // one-shot diagnostics 1 s after spawn
double g_last_remote_ms = 0;  // our clock when the newest accepted remote pose arrived
double g_link_down_since_ms = 0;
double g_next_link_check_ms = 0;

double g_next_send_ms = 0;
std::uint32_t g_seq = 0;
double g_next_status_ms = 0;
double g_next_trace_ms = 0;
double g_next_traffic_ms = 0;
std::uint64_t g_frames = 0;
double g_first_tick_ms = 0;
bool g_logged_rate = false;
bool g_prev_f7 = false, g_prev_f6 = false;

// Debug menu (debug_actions.cpp): spawning held by "Remove partner", the newest
// interpolated partner target, and a 1 s tick-rate window.
bool g_spawn_held = false;
bool g_last_target_valid = false;
double g_last_target[3] = {};
double g_rate_window_ms = 0;
std::uint64_t g_rate_window_frames = 0;
float g_tick_hz = 0;

PartnerBody CurrentBody() { return g_chain[g_chain_pos]; }

std::uint64_t Flags(Entity* e) {
    std::uint64_t f = 0;
    return e && partner::ReadFlags(e, &f) ? f : 0;
}

// The partner must never change the real Sam's sleep state (flag 0x100).
bool SamPutToSleep(std::uint64_t before, std::uint64_t after) {
    return !(before & game::kEntityFlagSleeping) && (after & game::kEntityFlagSleeping);
}

// ---------------------------------------------------------------- slots
// Same object we created: vtable AND the per-creation GUID still match.
bool SlotAlive(const Slot& s) {
    if (!s.e) return false;
    std::uintptr_t vt = 0;
    game::Guid g;
    return partner::ReadVtable(s.e, &vt) && vt == s.vt && partner::ReadGuid(s.e, &g) && g == s.guid;
}

void SlotForget(Slot& s, const char* why) {
    if (s.e) Log("[sync] forgetting %s entity %p (%s)", s.role, s.e, why);
    s.e = nullptr;
    s.vt = 0;
    s.guid = {};
}

void SlotRemove(Slot& s, const char* why) {
    if (!s.e) return;
    if (!SlotAlive(s)) {
        SlotForget(s, "already gone");
        return;
    }
    const std::uint64_t sam_before = Flags(g_local);
    const bool ok = partner::Remove(s.e);
    const std::uint64_t sam_after = Flags(g_local);
    Log("[sync] removed %s entity %p (%s)%s; Sam flags 0x%llX -> 0x%llX%s", s.role, s.e, why, ok ? "" : " - FAULTED",
        static_cast<unsigned long long>(sam_before), static_cast<unsigned long long>(sam_after),
        SamPutToSleep(sam_before, sam_after) ? "  <-- Sam was put to sleep!" : "");
    if (!ok) g_spawn_disabled = true;  // half-torn-down state: never try again this run
    SlotForget(s, why);
}

enum class SlotSpawnResult { spawned, wait, retry_later, fatal };

SlotSpawnResult SlotSpawn(Slot& s, partner::Kind kind, const WorldTransform& at, const char* name) {
    if (s.src.res && s.src.kind != kind) partner::Release(s.src);
    if (!s.src.res) {
        const bool ok = kind == partner::Kind::marker ? partner::AcquireMarker(&s.src, g_cfg.partner_marker)
                                                      : partner::Acquire(&s.src);
        if (!ok) return SlotSpawnResult::wait;
    }
    const std::uint64_t sam_before = Flags(g_local);
    Entity* e = nullptr;
    switch (partner::Create(s.src, at, name, &e)) {
        case partner::CreateResult::ok:
            break;
        case partner::CreateResult::busy:
            return SlotSpawnResult::wait;  // the game is using the echo manager this instant: next frame
        case partner::CreateResult::unloaded:
            partner::Release(s.src);
            return SlotSpawnResult::wait;
        case partner::CreateResult::faulted:
            Log("[sync] %s spawn FAULTED inside CreateEntity (%s resource=%p)", s.role, s.src.label, s.src.res);
            return SlotSpawnResult::fatal;
        case partner::CreateResult::null_entity:
            Log("[sync] %s spawn from the %s resource returned no entity", s.role, s.src.label);
            return SlotSpawnResult::retry_later;
    }
    s.e = e;
    partner::ReadVtable(e, &s.vt);
    partner::ReadGuid(e, &s.guid);
    partner::DescribeEntity(e, s.role);
    std::uint64_t f = Flags(e);
    bool shown = true, awake = true;
    if (!(f & 0x2)) shown = partner::SetVisible(e, true);
    if (g_cfg.partner_activate) awake = partner::WakeIfAsleep(e);
    const std::uint64_t sam_after = Flags(g_local);
    f = Flags(e);
    Log("[sync] %s spawned from the %s resource: entity=%p at (%.2f, %.2f, %.2f) flags now 0x%llX "
        "(set visible %s, wake %s)",
        s.role, s.src.label, e, at.pos.x, at.pos.y, at.pos.z, static_cast<unsigned long long>(f),
        shown ? "ok" : "unavailable", g_cfg.partner_activate ? (awake ? "ok" : "not possible") : "skipped by config");
    Log("[sync]   Sam flags 0x%llX -> 0x%llX%s", static_cast<unsigned long long>(sam_before),
        static_cast<unsigned long long>(sam_after), SamPutToSleep(sam_before, sam_after) ? "  <-- Sam was put to sleep!" : "");
    return SlotSpawnResult::spawned;
}

// ---------------------------------------------------------------- body
bool RealOurs() { return realbody::GetOwner() == realbody::Owner::partner && realbody::GetPhase() != realbody::Phase::idle; }
bool BodyPresent() { return g_slot.e != nullptr || holo::GetPhase() != holo::Phase::idle || RealOurs(); }

// The entity that is the partner's body right now (validated alive), or nullptr.
Entity* BodyEntity() {
    if (Entity* h = holo::LiveEntity()) return h;
    if (realbody::GetOwner() == realbody::Owner::partner)
        if (Entity* r = realbody::LiveEntity()) return r;
    return SlotAlive(g_slot) ? g_slot.e : nullptr;
}

bool OurEntity(Entity* e) {
    return e && (e == g_slot.e || e == g_voice.e || e == holo::LiveEntity() || e == realbody::LiveEntity() ||
                 e == realbody::SelfEntity());
}

void RemoveBody(const char* why) {
    l1probe::ReleaseBeforeFree(why);  // round 27 M1 (C1): before anything of her body can be freed
    etarget::ReleaseBeforeFree(why);  // round 27 M2: the partner stimulus too
    const bool had = BodyPresent() || g_voice.e;
    holo::Remove(why);
    if (RealOurs()) realbody::Remove(why);
    SlotRemove(g_slot, why);
    SlotRemove(g_voice, why);
    if (had) g_remote_state = "none";
    g_proxy_check_ms = 0;
}

void ReleaseSources() {
    partner::Release(g_slot.src);
    partner::Release(g_voice.src);
}

void BuildChain() {
    g_chain_len = 0;
    switch (g_cfg.partner_body) {
        case PartnerBody::real:
            g_chain[g_chain_len++] = PartnerBody::real;
            [[fallthrough]];
        case PartnerBody::holo:
            g_chain[g_chain_len++] = PartnerBody::holo;
            [[fallthrough]];
        case PartnerBody::marker:
            g_chain[g_chain_len++] = PartnerBody::marker;
            [[fallthrough]];
        case PartnerBody::echo:
            g_chain[g_chain_len++] = PartnerBody::echo;
            break;
    }
    g_chain_pos = 0;
}

void ResetBodyChain() {
    g_chain_pos = 0;
    g_starved_fallback = false;
    g_holo_failures = 0;
    g_spawn_failures = 0;
    g_body_wait_since_ms = 0;
    g_first_joints_wait_ms = 0;
    holo::ResetRejected();
    realbody::ResetRefused();
}

void FallBack(const char* why, double now) {
    const PartnerBody from = CurrentBody();
    std::snprintf(g_fallback_why, sizeof(g_fallback_why), "%s", why ? why : "?");
    if (g_cfg.body_recover) bodychain::OnFallBack(g_climb, now);  // round 13: the climb back after the backoff
    RemoveBody("falling back to another body");
    partner::Release(g_slot.src);
    g_body_wait_since_ms = 0;
    g_spawn_failures = 0;
    g_holo_failures = 0;
    if (g_chain_pos + 1 < g_chain_len) {
        ++g_chain_pos;
        Log("[sync] partner body '%s' unavailable (%s): falling back to '%s'", PartnerBodyName(from), why,
            PartnerBodyName(CurrentBody()));
        g_next_spawn_ms = now;
    } else {
        Log("[sync] partner body '%s' unavailable (%s) and no other body is left; spawning stopped (F7 retries)",
            PartnerBodyName(from), why);
        g_remote_state = "failed";
        g_chain_exhausted = true;
    }
}

// Waiting for a body's game data (collectors DB, trace-point config): log
// now and then, fall back after `limit_ms`.
void WaitOrFallBack(const char* why, double now, double limit_ms) {
    if (g_body_wait_since_ms == 0) g_body_wait_since_ms = now;
    if (now - g_body_wait_since_ms > limit_ms) {
        char buf[200];
        std::snprintf(buf, sizeof(buf), "%s for %.0f s", why, limit_ms / 1000.0);
        FallBack(buf, now);
        return;
    }
    if (now >= g_next_wait_log_ms) {
        g_next_wait_log_ms = now + 5000;
        Log("[sync] partner body '%s': %s; waiting", PartnerBodyName(CurrentBody()), why);
    }
    g_next_spawn_ms = now + 1000;
}

void BodySpawned(double now) {
    g_spawn_failures = 0;
    g_body_wait_since_ms = 0;
    g_proxy_check_ms = now + 1000;
    g_next_voice_ms = now + 1000;
}

void ComposeTransform(const double (&pos)[3], const wire::Quat& q, WorldTransform& out) {
    out.pos.x = pos[0];
    out.pos.y = pos[1];
    out.pos.z = pos[2];
    wire::MatrixFromQuat(q, out.rot.m);
}

// The real body the partner should have now: partner_character (debug override), else the
// peer's debounced body_id when it is offered, else Sam; a refused body falls back to Sam.
// nullptr when every candidate was refused (the chain then falls back to the hologram).
const bodies::Body* RealBodyToShow() {
    const bodies::PartnerChoice c = bodies::ChoosePartner(g_cfg.partner_character.c_str(), g_peer_body.Known(), g_peer_body.Shown());
    // Round 48 (M14 G129, npc_double.cpp): a story NPC of the same character near the partner body: the porter body meanwhile
    if (npcdouble::Active() && npcdouble::Guards(c.body)) {
        const bodies::Body* porter = bodies::FindById(2);
        if (porter && !realbody::Refused(porter->id)) return porter;
        if (!realbody::Refused(bodies::Default().id)) return &bodies::Default();
    }
    if (!realbody::Refused(c.body->id)) return c.body;
    return !realbody::Refused(bodies::Default().id) ? &bodies::Default() : nullptr;
}

// Character choice D5: the bodies the cutscene invariant watches. Ours: the character the partner's screen shows for us and
// our own self view. The partner's: the real body this screen shows for it (the hologram, the marker and the echo are no
// character, so none counts).
bool OwnNotSam() { return g_own_body && !roomoutfit::ShowsSam(g_own_body->id); }
bool PartnerNotSam() {
    if (g_cfg.partner_body != PartnerBody::real) return false;
    const bodies::Body* b = RealBodyToShow();
    return b && !roomoutfit::ShowsSam(b->id);
}

// Every received (or echoed) STJ1 frame the body can play (realbody::PushFrame accepted it):
// the body_id debounce, the joint-starvation state, and a log line when the raw id changes (the
// first few times only, so a flapping peer cannot flood the log) and when the shown character
// changes. A frame the ring dropped (another skeleton layout or joint count, or reordered) must
// not count: a real body spawned or brought back on such frames would have nothing to play.
void PeerBodyId(std::uint8_t id) {
    static std::uint8_t logged_raw = 0;
    static unsigned raw_logs = 0;
    if ((!g_peer_body.Known() || id != logged_raw) && raw_logs < 20) {
        ++raw_logs;
        logged_raw = id;
        const bodies::Body* b = bodies::FindById(id);
        Log("[sync] the partner sends joint frames (STJ1), body_id %u (%s)", id, b ? b->key : "unknown");
    }
    g_last_joints_ms = link::NowMsPrecise();
    ++g_joints_since_fallback;
    std::memcpy(g_joints_pos, g_rx_pos, sizeof(g_joints_pos));
    const bool first = !g_peer_body.Known();
    if (!g_peer_body.Push(id)) return;
    // round 13 (body_recover=1): her character is known or changed while the body is not real: try the real body again soon
    if (g_cfg.body_recover && CurrentBody() != PartnerBody::real) bodychain::Arm(g_climb, link::NowMsPrecise());
    const bodies::PartnerChoice c = bodies::ChoosePartner(g_cfg.partner_character.c_str(), true, id);
    g_peer_word_id.store(c.body->id);
    char when[48];
    if (first) std::snprintf(when, sizeof(when), "first frame");
    else std::snprintf(when, sizeof(when), "stable for %u frames", bodies::kStableFrames);
    Log("[sync] partner character: '%s' (peer body_id %u, %s%s)", c.body->key, id, when,
        c.from_override      ? "; the partner_character override wins"
        : c.peer_not_offered ? "; not an offered body, shown as sam"
                             : "");
}

// A received or echoed STJ1 frame: into the body's ring and, only if it was kept, into the
// "peer sends joints" state. The first few drops are logged (another layout, or reordered).
void TakeJointFrame(const wire::JointFrame& f, double key_ms) {
    if (realbody::PushFrame(f, key_ms)) {
        PeerBodyId(f.body_id);
        if (f.flags & wire::kJointsOutfit) realbody::SetPartnerOutfit(&f.outfit);
        if (f.flags & wire::kJointsFace) facesync::SetPartnerFace(&f.face);
        return;
    }
    static unsigned dropped_logs = 0;
    if (dropped_logs < 5) {
        ++dropped_logs;
        Log("[sync] joint frame seq %u dropped: %u joints, layout %08X (playable: 77 joints, layout %08X, newer than the last)",
            f.seq, static_cast<unsigned>(f.joint_count), f.layout_hash, wire::kSamLayoutHash);
    }
}

// Host/guest: every 10 s while the link carries poses, what went each way and the payload rate
// (docs/real-partner-body.md: about 560 B per datagram at 30 Hz with joint frames).
void LogTraffic(double now) {
    if (!g_net || now < g_next_traffic_ms) return;
    static link::Info prev{};
    static double prev_ms = 0;
    const link::Info li = link::GetInfo();
    g_next_traffic_ms = now + 10000;
    const double s = prev_ms > 0 ? (now - prev_ms) / 1000.0 : 0;
    const std::uint64_t tx = li.tx_frames - prev.tx_frames, txj = li.tx_joint_frames - prev.tx_joint_frames,
                        rx = li.rx_frames - prev.rx_frames, rxj = li.rx_joint_frames - prev.rx_joint_frames,
                        bytes = li.tx_payload_bytes - prev.tx_payload_bytes, txg = li.tx_gear_frames - prev.tx_gear_frames,
                        rxg = li.rx_gear_frames - prev.rx_gear_frames;
    prev = li;
    prev_ms = now;
    if (s <= 0 || (!tx && !rx)) return;
    Log("[sync] link traffic over %.0f s: sent %llu poses (%llu with joint frames), %.0f B/s payload (%.0f B each); "
        "received %llu poses, %llu joint frames; gear frames (STC1) sent %llu, received %llu",
        s, static_cast<unsigned long long>(tx), static_cast<unsigned long long>(txj), static_cast<double>(bytes) / s,
        tx ? static_cast<double>(bytes) / static_cast<double>(tx) : 0.0, static_cast<unsigned long long>(rx),
        static_cast<unsigned long long>(rxj), static_cast<unsigned long long>(txg), static_cast<unsigned long long>(rxg));
}

// The real body has no joint frames to play: fall back to the next body (the hologram), and
// remember why, so ReturnToReal can bring the real body back when joint frames arrive.
void StarvedFallBack(const char* why, double now) {
    FallBack(why, now);
    g_first_joints_wait_ms = 0;
    if (CurrentBody() == PartnerBody::real) return;  // nothing to fall back to
    g_starved_fallback = true;
    g_joints_since_fallback = 0;
}

// After a starvation fallback: the peer sends joint frames again (it left a pause or a notice,
// or its capture started late). 30 fresh frames (about 1 s) before switching, so one stray
// frame does not swap the body.
void ReturnToReal(double now) {
    if (!g_starved_fallback || CurrentBody() == PartnerBody::real) return;
    if (g_joints_since_fallback < bodies::kStableFrames || now - g_last_joints_ms > 500) return;
    if (!realbody::Available() || !RealBodyToShow()) {
        g_starved_fallback = false;  // the real body cannot come back this run
        return;
    }
    Log("[sync] the partner sends joint frames (STJ1) again: back to the real body (from '%s')",
        PartnerBodyName(CurrentBody()));
    RemoveBody("the partner sends joint frames again");
    partner::Release(g_slot.src);
    g_chain_pos = 0;
    g_chain_exhausted = false;
    g_starved_fallback = false;
    g_holo_failures = 0;
    g_spawn_failures = 0;
    g_body_wait_since_ms = 0;
    g_next_spawn_ms = now;
}

// A live real body whose joint frames stopped: while the peer stands still (paused, in a menu)
// it holds the last pose; once the peer moves without joints (> 1 m) it would glide in that
// pose, so it falls back. A peer that never sent joints this session falls back at once.
bool PeerMovedSinceJoints() {
    if (!g_peer_body.Known()) return true;
    const double dx = g_rx_pos[0] - g_joints_pos[0], dy = g_rx_pos[1] - g_joints_pos[1], dz = g_rx_pos[2] - g_joints_pos[2];
    return dx * dx + dy * dy + dz * dz > 1.0;
}

// The peer's body_id changed (after the debounce): respawn a real body that no longer matches.
// Only bodies we own; a debug body in the slot or a hologram after a fallback stay as they are.
void FollowPeerCharacter(double now) {
    if (!RealOurs() || CurrentBody() != PartnerBody::real || !realbody::CurrentBody()) return;
    const bodies::Body* want = RealBodyToShow();
    if (!want || want == realbody::CurrentBody()) return;
    Log("[sync] partner character now '%s' (was '%s'): respawning the real body", want->key, realbody::CurrentBody()->key);
    RemoveBody("the partner's character changed");
    g_next_spawn_ms = now;
}

// Round 13 (body_pause_defer=1): this game stopped or loading for the partner body (its pause menu, a system pause, the cuff map,
// a load; or the test op body_chain 5's simulated stop): no partner body load starts then (the second partner's gate), a load in
// flight keeps its clock still.
bool BodyStopNow(double now) { return g_local_stop || now < g_test_local_stop_until_ms; }
const char* BodyStopWhy(double now) {
    if (now < g_test_local_stop_until_ms) return "a simulated stop (test op body_chain 5)";
    return "its pause menu, map, system pause or a load";
}

// Round 17 (R1, body_ui_hold=1; presence_rules.hpp UiBlocksLoad): no partner body load (the first partner, the second partner,
// the climb back) while our Sam is in a terminal or the cargo menu, or up for under 1 s without a break (the UI's wake-ups between
// screens are 15-860 ms; a load realized after he fell asleep again had no skeleton to map onto). True: hold the load. Logs once
// per spell (re-armed when the gate passes), and once when the stuck-bit guard ignores a lingering terminal / cargo code.
// Round 17 (R2's shared helpers): the end of the partner's menu run (its shown activity left wire::MenuActivity), at clock t.
void RxMenuEdge(double t) {
    const bool m = wire::MenuActivity(g_rx_act.shown);
    if (g_rx_menu_on && !m) g_rx_menu_end_ms = t;
    g_rx_menu_on = m;
}

bool UiLoadHeld(double now) {
    if (!g_cfg.body_ui_hold) return false;
    const double awake_ms = g_local_awake_since_ms > 0 ? now - g_local_awake_since_ms : 0;
    const bool ui = wire::UiActivity(g_local_act);
    if (presence::UiBlocksLoad(awake_ms, ui)) {
        if (!g_ui_hold_logged) {
            g_ui_hold_logged = true;
            Log("[sync] partner body: not loading while our Sam is in a terminal or the cargo menu, or up for under 1 s (body_ui_hold=1; "
                "activity %s, awake %.2f s)",
                wire::ActivityName(g_local_act), awake_ms / 1000.0);
        }
        return true;
    }
    g_ui_hold_logged = false;
    if (presence::UiStuck(awake_ms, ui)) {
        if (!g_ui_stuck_logged) {
            g_ui_stuck_logged = true;
            Log("[sync] partner body: our activity still says %s after %.0f s awake: loading anyway (body_ui_hold=1)",
                wire::ActivityName(g_local_act), presence::kUiStuckMs / 1000.0);
        }
    } else {
        g_ui_stuck_logged = false;
    }
    return false;
}

// Round 13 (body_recover=1): after a fallback below 'real' that ReturnToReal does not own (a load timeout, a refusal, a hologram
// rejection), the real body is tried again while the partner's joint frames flow (body_chain_rules.hpp: 60 s / 120 s / 300 s, at
// most 5 per world; at once after a new world, a new link session, the end of our stop or her new character). The user's
// session: a marker for 38 minutes with 300 joint frames every 10 s, until the host's F9 Respawn partner.
void ClimbToReal(double now) {
    if (!g_cfg.body_recover || g_chain_len == 0 || g_chain[0] != PartnerBody::real || CurrentBody() == PartnerBody::real) return;
    if (g_spawn_held || g_spawn_disabled || !bodychain::Due(g_climb, now)) return;
    bodychain::ClimbIn in;
    in.recover = true;
    in.body_real = false;
    in.starved = g_starved_fallback;
    in.known = g_peer_body.Known();
    in.joints_age_ms = g_last_joints_ms > 0 ? now - g_last_joints_ms : 1e9;
    in.local_stop = BodyStopNow(now);
    in.local_active = g_local_active;
    in.local_ui = g_local_active && UiLoadHeld(now);  // round 17 (body_ui_hold=1)
    in.available = realbody::Available();
    in.loading = holo::GetPhase() == holo::Phase::loading || (RealOurs() && realbody::GetPhase() == realbody::Phase::loading);
    if (bodychain::ClimbBlock(in)) return;  // stays due: the next tick that may climb does
    const bool forgot_real = realbody::ForgetLoadRefusals(), forgot_holo = holo::ForgetTimeouts();
    const bodies::Body* want = RealBodyToShow();
    // Round 17 (R1 F1b): every real body refused for good (Validate's refusals): forgotten once in this world, so a refusal that
    // was wrong (a local state of an older build's kind) cannot keep the hologram for the whole session; at most one extra load
    if (!want && bodychain::ForgetAllOnceInWorld(g_climb_forgot_all)) {
        realbody::ResetRefused();
        Log("[sync] partner body: every real body was refused for good: the refusals forgotten once in this world (body_recover)");
        want = RealBodyToShow();
    }
    bodychain::Tried(g_climb, now);
    if (!want) {
        Log("[sync] partner body: the real body cannot be tried again (every real body refused for good; last fallback: %s)", g_fallback_why);
        return;
    }
    Log("[sync] partner body: trying the real body again (from '%s', try %u of %u): joint frames flow and '%s' is not refused "
        "(last fallback: %s; load refusals forgotten: real %s, hologram %s)",
        PartnerBodyName(CurrentBody()), g_climb.tries, bodychain::kClimbMaxTries, want->key, g_fallback_why, forgot_real ? "yes" : "none",
        forgot_holo ? "yes" : "none");
    RemoveBody("trying the real body again");
    partner::Release(g_slot.src);
    g_chain_pos = 0;
    g_chain_exhausted = false;
    g_starved_fallback = false;
    g_holo_failures = 0;
    g_spawn_failures = 0;
    g_body_wait_since_ms = 0;
    g_next_spawn_ms = now;
}

// Round 13 (body_wait_stopped=1): a hologram that stands in because no joint frame came (a starvation fallback) while the partner's
// character is not known yet goes away while her game is stopped (her load, the loading screen, her pause menu): a stopped game
// sends no joint frame, so the hologram would stay for the whole stop (the user's 611 s). Back to waiting for her first frame.
void StoppedNoHolo(double now) {
    if (!g_cfg.body_wait_stopped || g_chain_len == 0 || g_chain[0] != PartnerBody::real || CurrentBody() != PartnerBody::holo) return;
    if (!g_starved_fallback || g_peer_body.Known() || !presence::WaitFirstJoints(g_rx_act, g_rx_stop_ms, now)) return;
    Log("[sync] partner body: the partner's game is stopped (%s) and her character is not known yet: no hologram, waiting for her "
        "first joint frame again",
        wire::ActivityName(g_rx_act.shown));
    RemoveBody("the partner's game is stopped");
    partner::Release(g_slot.src);
    g_chain_pos = 0;
    g_chain_exhausted = false;
    g_starved_fallback = false;
    g_holo_failures = 0;
    g_first_joints_wait_ms = 0;
    g_next_spawn_ms = now + 250;
}

// Round 13: the forgets of body_recover (a new world, a new link session): the partner slots' load refusals and the hologram's
// timeouts; true if any were forgotten.
// Round 17 (R1 F1b): `session` (a new link session): every refusal of both partner slots (Validate's too), not only the load
// failures' transient ones.
bool ForgetBodyRefusals(bool session) {
    const bool a = session ? realbody::ForgetSessionRefusals() : realbody::ForgetLoadRefusals();
    const bool b = session ? false : realbody::ForgetExtraLoadRefusals();
    const bool c = holo::ForgetTimeouts();
    return a || b || c;
}

// Cloning Sam's own DSPlayerEntityResource crashes the game (it needs a
// DSPlayerController; first in-game run 2026-11-16), so the partner is always
// a non-player entity: see the body chain above.
void TrySpawn(const WorldTransform& at, double now) {
    if (g_spawn_disabled || g_spawn_held || g_chain_exhausted || now < g_next_spawn_ms || !g_local) return;
    if (!g_local_active) return;                // never spawn while Sam is asleep (loading, cutscene, knot space)
    if (g_local_cut || g_rx_hidden) return;     // section 43: nor while either player is in a cutscene
    // Round 13 (body_pause_defer=1): nor while this game is stopped or loading (the second partner's gate, now real for the first:
    // the user's host started four loads in his pause menu and every one timed out)
    if (g_cfg.body_pause_defer && (BodyStopNow(now) || game::LoadOrSetup(nullptr, nullptr))) {
        if (!g_defer_logged) {
            g_defer_logged = true;
            Log("[sync] partner body: not loading while this game is stopped (%s; body_pause_defer=1)",
                BodyStopNow(now) ? BodyStopWhy(now) : "a load or its setup");
        }
        g_next_spawn_ms = now + 250;
        return;
    }
    if (partner::GameRemovingEchoes()) {
        static double logged_ms = -1e9;
        if (now - logged_ms > 30000) {
            logged_ms = now;
            Log("[sync] not spawning: the game's echo teardown condition is set");
        }
        return;
    }
    if (now - g_local_since_ms < 2000) return;  // the player entity is swapped a few times while a save loads
    if (g_net && g_link_down_since_ms > 0) return;  // session ended / reconnecting: no body until the link is back
    // Round 17 (R1, body_ui_hold=1): no real body load while our Sam is in a terminal / the cargo menu or up for under 1 s (the
    // hologram, the marker and the echo need no skeleton of ours)
    if (CurrentBody() == PartnerBody::real && UiLoadHeld(now)) return;

    char why[200] = {};
    switch (CurrentBody()) {
        case PartnerBody::real: {
            if (realbody::GetPhase() != realbody::Phase::idle) return;  // DriveReal polls it (or a debug body holds the slot)
            // No joint frame yet in this session: a body now would stand in its bind pose, and
            // it might be the wrong character (the body_id comes with STJ1). Wait 3 s, then the
            // hologram stands in (ReturnToReal brings the real body when joints arrive).
            if (!g_peer_body.Known()) {
                // Round 13 (body_wait_stopped=1, presence::WaitFirstJoints): her game is stopped (a load, the loading screen, her
                // pause menu): no joint frame can come, so no hologram either; the 3 s count starts after her stop
                if (g_cfg.body_wait_stopped && presence::WaitFirstJoints(g_rx_act, g_rx_stop_ms, now)) {
                    g_first_joints_wait_ms = 0;
                    g_next_spawn_ms = now + 250;
                    if (!g_wait_stopped_logged) {
                        g_wait_stopped_logged = true;
                        Log("[sync] partner body 'real': the partner's game is stopped (%s): no body until its first joint frame "
                            "(not the hologram)",
                            wire::ActivityName(g_rx_act.shown));
                    }
                    return;
                }
                g_wait_stopped_logged = false;
                if (g_first_joints_wait_ms == 0) {
                    g_first_joints_wait_ms = now;
                    Log("[sync] partner body 'real': waiting for the partner's first joint frame (STJ1)");
                }
                if (now - g_first_joints_wait_ms > 3000) {
                    char w[200];
                    std::snprintf(w, sizeof(w), "the partner sends positions but no joint frames (STJ1) for 3 s; its activity %s, %s",
                                  wire::ActivityName(g_rx_act.shown),
                                  g_rx_stop_ms > 0 ? (wire::StopFresh(g_rx_stop_ms, now) ? "stopped now" : "not stopped now")
                                                   : "no stop pose this session");
                    StarvedFallBack(w, now);
                } else {
                    g_next_spawn_ms = now + 250;
                }
                return;
            }
            // Issue #1: taken away for the partner's load (DriveReal): no body while it lasts, then the real body as usual
            if (g_loading_nobody) {
                if (presence::NoBodyWhileLoading(g_rx_act, now, true)) {
                    g_next_spawn_ms = now + 250;
                    return;
                }
                g_loading_nobody = false;
                Log("[sync] the partner's system pause is over: the real body comes back");
            }
            const bodies::Body* body = RealBodyToShow();
            if (!body) {
                FallBack("every real body was refused", now);
                return;
            }
            switch (realbody::Begin(*body, at, realbody::Owner::partner, now, why, sizeof(why))) {
                case realbody::BeginResult::started:
                    g_remote_state = "loading";
                    return;
                case realbody::BeginResult::busy:
                    g_next_spawn_ms = now + 1000;
                    return;
                case realbody::BeginResult::unavailable:
                    FallBack(why, now);
                    return;
                case realbody::BeginResult::failed:
                    Log("[sync] real body spawn failed: %s", why);
                    if (++g_holo_failures >= 3) FallBack(why, now);
                    else g_next_spawn_ms = now + 2000;
                    return;
            }
            return;
        }
        case PartnerBody::holo: {
            if (holo::GetPhase() != holo::Phase::idle) return;  // Poll drives it
            switch (holo::Begin(at, g_cfg.partner_holo, now, why, sizeof(why))) {
                case holo::BeginResult::started:
                    g_remote_state = "loading";
                    return;
                case holo::BeginResult::waiting_db:
                    WaitOrFallBack(why, now, 30000);
                    return;
                case holo::BeginResult::no_item:
                case holo::BeginResult::unavailable:
                    FallBack(why, now);
                    return;
                case holo::BeginResult::failed:
                    Log("[sync] hologram spawn failed: %s", why);
                    if (++g_holo_failures >= 3) FallBack(why, now);
                    else g_next_spawn_ms = now + 2000;
                    return;
            }
            return;
        }
        case PartnerBody::marker:
        case PartnerBody::echo: {
            const bool marker = CurrentBody() == PartnerBody::marker;
            switch (SlotSpawn(g_slot, marker ? partner::Kind::marker : partner::Kind::echo, at, "StrandedTogetherPartner")) {
                case SlotSpawnResult::spawned:
                    g_remote_state = marker ? "visible" : "spawned";
                    BodySpawned(now);
                    return;
                case SlotSpawnResult::wait:
                    if (marker) WaitOrFallBack("trace-point props not available", now, 20000);
                    else g_next_spawn_ms = now + 2000;
                    return;
                case SlotSpawnResult::retry_later:
                    ++g_spawn_failures;
                    g_remote_state = "failed";
                    if (marker && g_spawn_failures >= 3) FallBack("the marker prop spawned no entity 3 times", now);
                    else g_next_spawn_ms = now + (g_spawn_failures < 3 ? 5000 : 60000);
                    return;
                case SlotSpawnResult::fatal:
                    if (marker) {
                        FallBack("CreateEntity faulted on the marker prop", now);
                    } else {
                        g_spawn_disabled = true;
                        g_remote_state = "failed";
                        Log("[sync] partner spawning disabled for this run");
                    }
                    return;
            }
            return;
        }
    }
}

// Per frame: drive the asynchronous hologram (load -> realize -> visible).
void DriveHolo(double now) {
    if (holo::GetPhase() == holo::Phase::idle) return;
    char why[200] = {};
    switch (holo::Poll(now, why, sizeof(why))) {
        case holo::PollResult::idle:
            return;
        case holo::PollResult::loading:
            g_remote_state = "loading";
            return;
        case holo::PollResult::became_live:
            g_remote_state = "visible";
            g_holo_failures = 0;
            BodySpawned(now);
            Log("[sync] partner body: hologram %08X", holo::CurrentHash());
            return;
        case holo::PollResult::live:
            holo::Maintain(now);
            return;
        case holo::PollResult::failed:
            g_remote_state = "failed";
            if (!holo::Available()) FallBack(why, now);
            else if (++g_holo_failures >= 3) FallBack(why, now);
            else g_next_spawn_ms = now + 1000;  // Begin picks the next item (refused ones are skipped)
            return;
    }
}

// Per frame: drive the asynchronous real body (load -> realize -> validate -> live).
void DriveReal(double now) {
    if (!RealOurs()) return;
    char why[200] = {};
    switch (realbody::Poll(now, why, sizeof(why))) {
        case realbody::PollResult::idle:
        case realbody::PollResult::live:
            return;
        case realbody::PollResult::loading:
            g_remote_state = "loading";
            return;
        case realbody::PollResult::became_live:
            g_remote_state = "visible";
            g_holo_failures = 0;
            BodySpawned(now);
            Log("[sync] partner body: real '%s'", realbody::CurrentBody() ? realbody::CurrentBody()->key : "?");
            bodychain::Reached(g_climb);  // round 13
            return;
        case realbody::PollResult::failed:
            g_remote_state = "failed";
            if (!realbody::Available()) FallBack(why, now);
            else g_next_spawn_ms = now + 1000;  // the next Begin skips refused bodies (then falls back)
            return;
    }
}

// partner_voice=1, voice_sync=1 or the Hey relay (round 42, hey_relay=1 in a co-op role): the invisible echo rides along with
// the partner body (voice_sync / the Hey relay: at its head, pvoice::EmitterTransform), the partner voice's talking entity.
void DriveVoice(const WorldTransform& at, double now) {
    if (!(g_cfg.partner_voice || g_cfg.voice_sync || hey::Takes()) || CurrentBody() == PartnerBody::echo || g_voice.e || now < g_next_voice_ms) return;
    if (!BodyEntity() || !g_local_active || g_spawn_disabled) return;
    if (SlotSpawn(g_voice, partner::Kind::echo, at, "StrandedTogetherPartnerVoice") != SlotSpawnResult::spawned)
        g_next_voice_ms = now + 30000;
}

// The co-op features this game has off, with the reason ("" = all on, or not a host / guest): the overlay notice
// (coop::NoticeTick), link-status.json "features_off" and through it the launcher's Play / In game pages. Never silent
// (the v0.18.0 Local test ran without host_save and nothing on screen said the vehicles were the old copies).
void FeaturesOff(char* out, std::size_t cap) {
    out[0] = 0;
    if (g_cfg.role != Role::host && g_cfg.role != Role::guest) return;
    const auto real = [](const char* r) { return r && r[0] && std::strcmp(r, "not installed") != 0; };
    if (!g_cfg.host_save) {
        std::snprintf(out, cap, "host_save=0 (the launcher's Debug > Host holds the save is off): no waiting screen, no shared vehicles, "
                                "no riding together, no vehicle hits (the partner's vehicles are the old copies)");
        return;
    }
    if (!coop::Active()) {
        std::snprintf(out, cap, "the co-op save session is off (%s): no waiting screen, no shared vehicles, no riding together, no vehicle hits",
                      coop::OffReason());
        return;
    }
    if (real(vshare::OffReason())) {
        std::snprintf(out, cap, "shared vehicles (%s), so no riding together or vehicle hits", vshare::OffReason());
        return;
    }
    std::size_t n = 0;
    if (real(ride::OffReason())) n += std::snprintf(out + n, cap - n, "riding together (%s)", ride::OffReason());
    if (n < cap && real(vhit::OffReason())) n += std::snprintf(out + n, cap - n, "%svehicle hits (%s)", n ? "; " : "", vhit::OffReason());
    if (n < cap && real(shots::OffReason())) std::snprintf(out + n, cap - n, "%sshots (%s)", n ? "; " : "", shots::OffReason());
}

void PublishStatus(double now) {
    if (now < g_next_status_ms) return;
    g_next_status_ms = now + 1000;
    status::Snapshot s;
    s.role = RoleName(g_cfg.role);
    s.remote = g_remote_state;
    s.local_valid = g_local_valid;
    if (g_local_valid) {
        s.local_pos[0] = g_local_wt.pos.x, s.local_pos[1] = g_local_wt.pos.y, s.local_pos[2] = g_local_wt.pos.z;
    }
    if (g_net) {
        const link::Info li = link::GetInfo();
        s.state = li.state;
        s.transport = li.transport;
        s.route = li.route;
        std::strncpy(s.peer, li.peer, sizeof(s.peer) - 1);
        s.rtt_ms = li.rtt_ms;
        std::strncpy(s.reason, li.reason, sizeof(s.reason) - 1);
        if (!li.reason[0] && g_cfg.transport == Transport::steam && steam::GetPhase() == steam::Phase::failed)
            std::strncpy(s.reason, steam::FailReason(), sizeof(s.reason) - 1);
        if (g_cfg.role == Role::host) link::BuildJoinCode(s.code, sizeof(s.code));
        s.rx = li.rx_frames;
        s.tx = li.tx_frames;
        s.net_valid = true;  // round 49 (M15 G131; M2 G07 / G10 / G11 / G15)
        s.loss_permille = li.loss_permille;
        s.jitter_ms = li.jitter_ms;
        s.retransmits_x10 = li.retransmits_x10;
        s.tx_bps = li.tx_bps;
        s.rx_bps = li.rx_bps;
        for (unsigned ch = 0; ch < 7; ++ch) s.ch_bps[ch] = li.ch_bps[ch];
        s.connecting_s = li.connecting_s;
        s.restarts = li.restarts;
        s.paced = li.paced;
        std::strncpy(s.reject, li.reject, sizeof(s.reject) - 1);
        s.steam = g_cfg.transport == Transport::steam;
        s.steam_pending = li.steam_pending;
        s.steam_send_rate = li.steam_send_rate;
        s.steam_ping_ms = li.steam_ping_ms;
        s.steam_quality = li.steam_quality;
        s.steam_send_fail = li.steam_send_fail;
        s.steam_send_limit = li.steam_send_limit;
        s.steam_send_config = li.steam_send_config;
    } else {
        s.state = "echo";
        s.transport = "";
    }
    FeaturesOff(s.features_off, sizeof(s.features_off));
    s.gate_on = gate::Ok();
    s.server_writes_blocked = gate::ServerWritesBlocked();
    status::Publish(s);
}

void RespawnPartnerNow(double now, const char* why) {
    Log("[sync] %s: respawning the partner (body chain restarts at '%s')", why, PartnerBodyName(g_chain[0]));
    RemoveBody(why);
    ReleaseSources();
    ResetBodyChain();
    g_chain_exhausted = false;
    g_spawn_held = false;
    g_next_spawn_ms = now;
}

void LogPositionsNow() {
    const link::Info li = link::GetInfo();
    Entity* body = BodyEntity();
    Log("[sync] local=%p (%.2f, %.2f, %.2f) flags=0x%llX partner=%p (%s, %s) flags=0x%llX state=%s link=%s rtt=%u rx=%llu "
        "tx=%llu",
        g_local, g_local_wt.pos.x, g_local_wt.pos.y, g_local_wt.pos.z, static_cast<unsigned long long>(Flags(g_local)), body,
        PartnerBodyName(CurrentBody()), holo::PhaseName(), static_cast<unsigned long long>(body ? Flags(body) : 0),
        g_remote_state, g_net ? li.state : "echo", li.rtt_ms, static_cast<unsigned long long>(li.rx_frames),
        static_cast<unsigned long long>(li.tx_frames));
    Log("[sync]     rot rows: [%.3f %.3f %.3f] [%.3f %.3f %.3f] [%.3f %.3f %.3f]", g_local_wt.rot.m[0][0],
        g_local_wt.rot.m[0][1], g_local_wt.rot.m[0][2], g_local_wt.rot.m[1][0], g_local_wt.rot.m[1][1],
        g_local_wt.rot.m[1][2], g_local_wt.rot.m[2][0], g_local_wt.rot.m[2][1], g_local_wt.rot.m[2][2]);
    if (body) {
        WorldTransform pw{};
        if (game::TryGetTransform(body, &pw)) Log("[sync]     partner at (%.2f, %.2f, %.2f)", pw.pos.x, pw.pos.y, pw.pos.z);
    }
}

void Hotkeys(double now) {
    // Only react while the game window is focused, and not while the debug
    // menu has the keyboard (typing there must not trigger F6/F7). The REAL foreground: the Local test guest's
    // GetForegroundWindow is hooked to answer its own window (F6/F7 pressed in the host window fired in the guest too),
    // and a hidden run's keyboard is the user's (never).
    if (!overlay::input::RealForegroundIsOurs() || debug::MenuOpen()) {
        g_prev_f6 = g_prev_f7 = false;
        return;
    }
    const bool f7 = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
    const bool f6 = (GetAsyncKeyState(VK_F6) & 0x8000) != 0;
    if (f7 && !g_prev_f7) RespawnPartnerNow(now, "F7");
    if (f6 && !g_prev_f6) {
        Log("[sync] F6: positions");
        LogPositionsNow();
    }
    g_prev_f7 = f7;
    g_prev_f6 = f6;
}

// Round 42 (M8 G65, room_rules.hpp): the partner's private room visit: its one info-log line, and how long its body takes to
// come back after its first live pose out of the room (the proof's "within 1 s", logged once per visit).
void RoomTick(double now) {
    if (!g_cfg.partner_room_hide) return;
    const roomrules::Event ev = roomrules::Tick(g_room_visit, now);
    if (ev == roomrules::Event::post || ev == roomrules::Event::post_skipped) {
        char name[64] = "";
        if (!link::PeerName(name, sizeof(name), nullptr, nullptr) || !name[0])
            std::snprintf(name, sizeof(name), "%s", g_cfg.role == Role::host ? "Your partner" : "The host");
        char line[128];
        roomrules::Line(name, line, sizeof(line));
        if (ev == roomrules::Event::post_skipped) {
            Log("[room] notice not posted (one was posted %.0f s ago, within %.0f s): \"%s\"", (now - g_room_visit.last_post) / 1000.0,
                roomrules::kRepostGapMs / 1000.0, line);
        } else {
            const bool queued = nativeui::Post(line);
            Log("[room] notice: \"%s\"%s (visit #%u, line #%u)", line,
                queued ? " (queued for the info log)" : nativeui::Enabled() ? " (not queued: the queue is full)" : " (log only: the native notices are off)",
                g_room_visit.visits, g_room_visit.lines);
        }
    }
    if (g_room_back_pending) {
        const bool live = (RealOurs() && realbody::GetPhase() == realbody::Phase::live) || holo::GetPhase() == holo::Phase::live ||
                          (g_slot.e != nullptr);
        if (live) {
            g_room_back_pending = false;
            const double dx = g_last_target[0] - g_rx_pos[0], dy = g_last_target[1] - g_rx_pos[1], dz = g_last_target[2] - g_rx_pos[2];
            Log("[room] partner body back %.2f s after its first live pose out of the private room, at (%.1f, %.1f, %.1f), %.2f m from "
                "its newest pose", (now - g_room_left_ms) / 1000.0, g_last_target[0], g_last_target[1], g_last_target[2],
                std::sqrt(dx * dx + dy * dy + dz * dz));
        } else if (now - g_room_left_ms > 15000) {
            g_room_back_pending = false;
            Log("[room] partner body NOT back 15 s after its first live pose out of the private room (state %s)", g_remote_state);
        }
    }
}

// Character choice D5 a, b (room_outfit_rules.hpp PartnerCutStep): while a cutscene runs here, or while the partner's hidden
// poses come, the partner body and its voice entity are hidden at once; TeardownTriggers removes them after the spike guard
// (0.3 s here, 0.2 s of hidden poses). Before this the body stood in the cutscene's first 0.3-0.6 s: in a 1:1 cutscene both
// Sams stand at the same place, so a Fragile partner body acted the cutscene out over Sam. When the cutscene ends before the
// removal, the entities hidden here are shown again: no respawn, no flicker (runs saw no cutscene shorter than 5 s). After the
// body spawns again it is shown by its own spawn, as before. Runs after DriveReal, so a body that went live this tick is
// hidden before its first frame.
void CutHideTick(double now) {
    const bool want = (g_local_cut || g_rx_hidden) && g_local;
    game::Entity* ents[2] = {BodyEntity(), SlotAlive(g_voice) ? g_voice.e : nullptr};
    for (int k = 0; k < 2; ++k) {
        game::Entity* e = ents[k];
        if (g_cut_hid[k] && g_cut_hid[k] != e) g_cut_hid[k] = nullptr;  // removed or replaced: nothing of ours to undo
        std::uint64_t f = 0;
        const bool hidden_by_us = e && g_cut_hid[k] == e && partner::ReadFlags(e, &f) && !(f & 0x2);
        switch (roomoutfit::PartnerCutStep(want, e != nullptr, hidden_by_us)) {
            case roomoutfit::PartnerCut::hide: {
                // review fix: a body somebody else hid (the debug menu's Hide) is not ours: never recorded, so never shown by us
                std::uint64_t f0 = 0;
                if (!partner::ReadFlags(e, &f0) || !(f0 & 0x2)) break;
                if (!partner::SetVisible(e, false)) {
                    // review fix (D5 f, as the self body): a body that is not Sam and cannot be hidden is removed now, not
                    // after the 0.3 s spike guard (a Sam body keeps the guard: it may stand in a cutscene's first shots)
                    if (!(OwnNotSam() || PartnerNotSam())) break;
                    if (k == 0) {
                        Log("[sync] a cutscene: the partner body could not be hidden (a body that is not Sam): removed now");
                        RemoveBody("a cutscene: the body could not be hidden");
                        if (g_next_spawn_ms < now + 1000) g_next_spawn_ms = now + 1000;
                        return;  // RemoveBody took the voice entity too: ents[1] is gone
                    } else {
                        SlotRemove(g_voice, "a cutscene: the voice entity could not be hidden");
                    }
                    break;
                }
                g_cut_hid[k] = e;
                if (k == 0 && ++g_cut_hides <= 200) {
                    if (g_local_cut)
                        Log("[sync] a cutscene here: the partner body hidden at once (%.2f s in; removed %.1f s in unless the cutscene ends first) (#%u)",
                            (now - g_local_cut_since_ms) / 1000.0, roomoutfit::kPartnerCutRemoveMs / 1000.0, g_cut_hides);
                    else
                        Log("[sync] %s: its body hidden at once (hidden poses for %.2f s; removed after 0.2 s of them unless they stop first) (#%u)",
                            g_rx_hidden_room ? "partner in the private room" : g_rx_hidden_asleep ? "partner asleep" : "partner in a cutscene",
                            (now - g_rx_hidden_since_ms) / 1000.0, g_cut_hides);
                }
                break;
            }
            case roomoutfit::PartnerCut::show:
                g_cut_hid[k] = nullptr;
                if (!partner::SetVisible(e, true)) break;
                if (k == 0 && ++g_cut_reshows <= 200)
                    Log("[sync] the cutscene ended before the partner body's removal: shown again (#%u)", g_cut_reshows);
                break;
            case roomoutfit::PartnerCut::none: break;
        }
    }
}

// Section 43: a cutscene here (realbody's rule: on at once, off 0.3 s after it, 1 s with a body that is not Sam). The partner
// body comes back 1 s after. D5 e: partner_cutscene_hide=0 never applies to a body that is not Sam.
void LocalCutUpdate(double now, bool own_not_sam, bool partner_not_sam) {
    g_cut_hide_on = roomoutfit::CutHideOn(g_cfg.partner_cutscene_hide, own_not_sam || partner_not_sam);
    if (g_cut_hide_on && !g_cfg.partner_cutscene_hide && !g_cut_hide_forced_logged) {
        g_cut_hide_forced_logged = true;
        Log("[sync] partner_cutscene_hide=0 ignored: %s not Sam, and cutscenes always show Sam (the partner body still goes in them)",
            own_not_sam ? "our body is" : "the partner's body is");
    }
    const bool cut = g_cut_hide_on && g_local && realbody::LocalCutscene();
    if (cut && !g_local_cut) g_local_cut_since_ms = now;
    if (!cut && g_local_cut) {
        if (g_next_spawn_ms < now + 1000) g_next_spawn_ms = now + 1000;
        Log("[sync] the cutscene here is over after %.1f s: the partner body may come back in 1 s", (now - g_local_cut_since_ms) / 1000.0);
    }
    g_local_cut = cut;
}

Partner g_x[players::kMaxPlayers];  // by player number, 1..7 ([0] unused: the host is every guest's first partner)
static_assert(players::kMaxPlayers == link::kMaxPlayers, "players_rules.hpp's player count is the link's");
players::SpawnGate g_x_gate;  // one body loads at a time
unsigned g_x_second = 0;      // the player the logs call "second partner": the first one whose frames came (three players: the only one)

// Modules that hang something on a further player's body (extra_bodies.hpp OnBodyGoing).
constexpr unsigned kGoingMax = 8;
void (*g_x_going[kGoingMax])(unsigned p, game::Entity* e) = {};
void ExtraGoing(unsigned p, game::Entity* e) {
    for (auto* fn : g_x_going)
        if (fn) fn(p, e);
}

void ExtraRemove(unsigned p, const char* why) {
    if (realbody::ExtraPhase(p) == realbody::Phase::idle) return;
    realbody::RemoveExtra(p, why);
    Log("[players] %s body removed (%s)", g_x[p].who, why);
}

// Player p's poses and joint frames since the last tick.
void ExtraTakeFrames(unsigned p) {
    Partner& x = g_x[p];
    wire::Pose pose;
    std::uint64_t recv = 0;
    std::uint32_t gen = 0;
    auto source = [&](std::uint32_t g) {
        if (g == x.gen) return;
        if (!x.who[0]) {
            if (!g_x_second) g_x_second = p;
            if (p == g_x_second) std::snprintf(x.who, sizeof(x.who), "second partner");
            else std::snprintf(x.who, sizeof(x.who), "player %u", p);
        }
        x.gen = g;
        x.ring.Reset();
        x.hidden = false;
        x.last_any_ms = x.last_live_ms = 0;  // the place of whoever was behind this number before is not hers
        x.body_id = bodies::StableId();
        x.delay_ms = 0;
        realbody::ResetExtraFrames(p);
        ExtraRemove(p, "a new link session of hers");
        Log("[players] %s: a new source (#%u, player %u): its pose ring starts over", x.who, g, p);
    };
    while (link::PopExtraPose(p, pose, recv, gen)) {
        source(gen);
        const double r = static_cast<double>(recv);
        x.last_any_ms = r;
        if ((pose.flags & wire::kPoseHidden) && !(pose.flags & wire::kPoseValid)) {
            if (!x.hidden) Log("[players] %s hidden (%s)", x.who, (pose.flags & wire::kPoseRoom) ? "its private room" : "a cutscene, a load or its Sam asleep");
            x.hidden = true;
            x.hidden_seq = pose.seq;
            continue;
        }
        if (!(pose.flags & wire::kPoseValid)) continue;
        if (x.hidden && pose.seq > x.hidden_seq) {
            x.hidden = false;
            if (x.next_spawn_ms < r + 1000) x.next_spawn_ms = r + 1000;
            Log("[players] %s live again: its body may come back in 1 s", x.who);
        }
        x.pos[0] = pose.x, x.pos[1] = pose.y, x.pos[2] = pose.z;
        x.in_vehicle = (pose.flags & wire::kPoseInVehicle) != 0;
        if (x.ring.Push(pose.sender_ms, r, pose.x, pose.y, pose.z, pose.rot)) x.last_live_ms = r;
    }
    static wire::JointFrame jf;
    while (link::PopExtraJoints(p, jf, recv, gen)) {
        source(gen);
        if (!realbody::PushExtraFrame(p, jf, x.ring.Unwrapped(jf.sender_ms))) continue;
        const bool first = !x.body_id.Known();
        if (x.body_id.Push(jf.body_id)) {
            const bodies::PartnerChoice c = bodies::ChoosePartner("", true, x.body_id.Shown());
            Log("[players] %s character: '%s' (body_id %u, %s)", x.who, c.body->key, jf.body_id, first ? "first frame" : "changed");
        }
    }
    x.ring.Settle();
}

// The character player p's body should be: hers, or Sam when hers could not be used; nullptr: neither can.
const bodies::Body* ExtraWanted(unsigned p) {
    const bodies::PartnerChoice c = bodies::ChoosePartner("", true, g_x[p].body_id.Shown());
    return !realbody::ExtraRefused(p, c.body->id) ? c.body : !realbody::ExtraRefused(p, bodies::Default().id) ? &bodies::Default() : nullptr;
}

void ExtraStatus(unsigned p, const link::ExtraInfo& xi, game::Entity* body, double now) {
    Partner& x = g_x[p];
    if (now < x.next_status_ms) return;
    x.next_status_ms = now + 10000;
    realbody::ExtraStats st;
    realbody::ExtraCounters(p, &st);
    WorldTransform bwt{}, lwt{};
    const bool have_b = body && game::TryGetTransform(body, &bwt);
    const bool have_l = g_local && game::TryGetTransform(g_local, &lwt);
    const double ex = have_b ? bwt.pos.x - x.pos[0] : 0, ey = have_b ? bwt.pos.y - x.pos[1] : 0, ez = have_b ? bwt.pos.z - x.pos[2] : 0;
    const double lx = have_b && have_l ? bwt.pos.x - lwt.pos.x : 0, ly = have_b && have_l ? bwt.pos.y - lwt.pos.y : 0,
                 lz = have_b && have_l ? bwt.pos.z - lwt.pos.z : 0;
    Log("[players] %s 10s: '%s' body '%s' %s at (%.1f, %.1f, %.1f), %.2f m from its newest pose, %.1f m from our Sam | poses +%llu "
        "joints +%llu | applies +%u updates +%u forced +%u | torn +%u rejects +%u aba +%u wpm +%u faults %u",
        x.who, xi.have_name ? xi.name : "", realbody::ExtraBody(p) ? realbody::ExtraBody(p)->key : "-", body ? "live" : "none", have_b ? bwt.pos.x : 0.0,
        have_b ? bwt.pos.y : 0.0, have_b ? bwt.pos.z : 0.0, std::sqrt(ex * ex + ey * ey + ez * ez), std::sqrt(lx * lx + ly * ly + lz * lz),
        static_cast<unsigned long long>(xi.poses - x.prev_poses), static_cast<unsigned long long>(xi.joints - x.prev_joints),
        st.applies - x.prev.applies, st.updates - x.prev.updates, st.forced - x.prev.forced, st.torn - x.prev.torn,
        st.rejects - x.prev.rejects, st.aba - x.prev.aba, st.wpm_fail - x.prev.wpm_fail, st.faults);
    x.prev = st;
    x.prev_poses = xi.poses;
    x.prev_joints = xi.joints;
}

// One further player this tick: whether her body shows, her live body moved and posed. True when a body of hers wants to load, at `at`.
bool ExtraTickOne(unsigned p, const link::ExtraInfo& xi, double now, WorldTransform* at) {
    Partner& x = g_x[p];
    players::ShowIn in;
    in.feature = g_cfg.partner_body == PartnerBody::real && realbody::Available();
    in.local_active = g_local && g_local_active && g_local_valid;
    in.local_cut = g_local_cut;
    in.have_pose = x.last_any_ms > 0;
    in.pose_age_ms = now - x.last_any_ms;
    in.pose_hidden = x.hidden;
    in.joints_known = x.body_id.Known();
    in.since_local_ms = now - g_local_since_ms;
    const players::Show show = in.have_pose ? players::ShowDecide(in) : players::Show::no_pose;
    if (in.have_pose && (show != x.shown || !x.logged_show)) {
        Log("[players] %s '%s': %s", x.who, xi.have_name ? xi.name : "", players::ShowText(show));
        x.logged_show = true;
    }
    x.shown = show;
    if (show != players::Show::yes) {
        if (show != players::Show::settling) ExtraRemove(p, players::ShowText(show));
        return false;
    }
    // interp_delay_ms, unless the host sends us fewer of its joint frames (five or more players, far away): then later
    x.delay_ms = players::SlewDelay(x.delay_ms, players::ExtraDelayMs(static_cast<double>(g_cfg.interp_delay_ms), xi.joint_period_ms),
                                    x.tick_ms > 0 ? now - x.tick_ms : 0);
    x.tick_ms = now;
    double pos[3] = {};
    wire::Quat q;
    if (!x.ring.Sample(now, x.delay_ms, pos, q)) return false;
    ComposeTransform(pos, q, *at);
    vdrive::SeatTargetOf(p, at);  // at the wheel of a vehicle we follow: her seat in it
    const bodies::Body* want = ExtraWanted(p);
    char why[200] = {};
    bool load = false;
    switch (realbody::ExtraPhase(p)) {
        case realbody::Phase::idle: load = want && now >= x.next_spawn_ms; break;
        case realbody::Phase::loading: {
            const realbody::PollResult r = realbody::PollExtra(p, now, why, sizeof(why));
            if (r == realbody::PollResult::became_live) {
                x.fails = 0;
                Log("[players] %s body: real '%s' is live for '%s'", x.who, realbody::ExtraBody(p) ? realbody::ExtraBody(p)->key : "?", xi.have_name ? xi.name : "");
            } else if (r == realbody::PollResult::failed && realbody::ExtraLastFailLocal(p)) {
                // round 17 (R1): realized while our Sam slept: not a failure of the body (no count), again once he is up
                Log("[players] %s body realized while our Sam was asleep: loaded again when he is up (%s)", x.who, why);
                x.next_spawn_ms = now + 1000;
            } else if (r == realbody::PollResult::failed) {
                Log("[players] %s body failed: %s", x.who, why);
                x.next_spawn_ms = now + (++x.fails < 3 ? 2000 : 30000);
            }
            break;
        }
        case realbody::Phase::live: {
            if (realbody::PollExtra(p, now, why, sizeof(why)) == realbody::PollResult::failed) {
                Log("[players] %s body lost: %s", x.who, why);
                x.next_spawn_ms = now + 2000;
                break;
            }
            if (want && realbody::ExtraBody(p) && want != realbody::ExtraBody(p)) {
                ExtraRemove(p, "its character changed");
                x.next_spawn_ms = now;
                break;
            }
            if (!realbody::MoveExtra(p, *at)) {
                ExtraRemove(p, "set transform fault");
                x.next_spawn_ms = now + 5000;
                break;
            }
            realbody::SampleExtra(p, x.ring.PlayTime(now, x.delay_ms));
            break;
        }
    }
    game::Entity* body = realbody::ExtraEntity(p);
    nametags::SetExtra(p, body, body && now - x.last_live_ms < 10000, xi.have_name ? xi.name : nullptr, x.who);
    ExtraStatus(p, xi, body, now);
    return load;
}

// Every tick (host and guest), after the first partner: the further players' poses and joint frames, their bodies and tags.
void ExtraTick(double now) {
    if (!g_net || !link::FirstExtra()) return;  // no further player's frame ever came: every two-player game stops here
    // The first partner's teardown triggers (TeardownTriggers) for the further players' bodies too: the game removing its echoes,
    // or the collectors DB freed or replaced, take them down (never left for the game's own removal; no spawn meanwhile).
    bool any = false;
    for (unsigned p = 1; p < players::kMaxPlayers; ++p) any = any || realbody::ExtraPhase(p) != realbody::Phase::idle;
    const char* going = !any ? nullptr : partner::GameRemovingEchoes() ? "the game is removing its echoes" : holo::DbChanged() ? "collectors DB freed or replaced" : nullptr;
    players::SpawnWant want[players::kMaxPlayers];
    WorldTransform at[players::kMaxPlayers] = {};
    bool loading = false;
    for (unsigned p = 1; p < players::kMaxPlayers; ++p) {
        ExtraTakeFrames(p);
        if (!g_x[p].gen) continue;  // nobody of that number yet
        if (going && realbody::ExtraPhase(p) != realbody::Phase::idle) {
            ExtraRemove(p, going);
            g_x[p].next_spawn_ms = now + 2000;
        }
        nametags::SetExtra(p, nullptr, false, nullptr, g_x[p].who);  // (ExtraTickOne sets it while her body stands)
        want[p].want = ExtraTickOne(p, link::GetExtraInfo(p), now, &at[p]);
        const double dx = at[p].pos.x - g_local_wt.pos.x, dy = at[p].pos.y - g_local_wt.pos.y, dz = at[p].pos.z - g_local_wt.pos.z;
        want[p].dist_m = std::sqrt(dx * dx + dy * dy + dz * dz);
        loading = loading || realbody::ExtraPhase(p) == realbody::Phase::loading;
    }
    // What hangs on the bodies, now that they stand where they belong this frame: the capsule of each, the gear of the nearest two.
    for (unsigned p = 1; p < players::kMaxPlayers; ++p)
        if (g_x[p].gen)
            collision::TickExtra(p, g_local, g_local_active && g_local_valid, realbody::ExtraEntity(p), g_x[p].in_vehicle,
                                 g_x[p].last_live_ms > 0 ? now - g_x[p].last_live_ms : 1e9, now);
    {
        extragear::TickIn gin;
        gin.local = g_local;
        gin.local_active = g_local_active && g_local_valid;
        gin.sam[0] = g_local_wt.pos.x, gin.sam[1] = g_local_wt.pos.y, gin.sam[2] = g_local_wt.pos.z;
        // (a body comes first, and nothing loads while the gates of TrySpawn are shut)
        gin.hold = loading || realbody::GetPhase() == realbody::Phase::loading || g_local_stop || partner::GameRemovingEchoes() || holo::DbChanged() ||
                   UiLoadHeld(now);
        gin.now_ms = now;
        ST_PERF("extragear::Tick", extragear::Tick(gin));
    }
    const unsigned p = g_x_gate.Next(want, loading, now);
    if (!p) return;
    // As the first partner's TrySpawn: no load while this game is loading or paused (a body streamed then times out;
    // 20261210-011806-three-games-presence: guest 2's 'sam_child' load ran into her 60 s world load) or while the
    // game removes its echoes.
    if (g_local_stop || partner::GameRemovingEchoes() || holo::DbChanged()) return;
    if (UiLoadHeld(now)) return;  // round 17 (R1, body_ui_hold=1): as the first partner's TrySpawn
    Partner& x = g_x[p];
    const bodies::Body* body = ExtraWanted(p);
    if (!body) return;
    char why[200] = {};
    if (realbody::BeginExtra(p, *body, at[p], now, why, sizeof(why)) == realbody::BeginResult::started) {
        ++x.spawns;
        Log("[players] %s body: loading '%s' (spawn #%u)", x.who, body->key, x.spawns);
    } else {
        Log("[players] %s body not started: %s", x.who, why);
        x.next_spawn_ms = now + (++x.fails < 3 ? 2000 : 30000);
    }
}

// Tear the body down whenever the world it lives in may be going away.
void TeardownTriggers(double now) {
    // Loads, cutscenes and knot space put Sam to sleep first: take the partner
    // down then, so nothing of ours is outstanding when the game changes worlds.
    if (!g_local_active) g_body_wait_since_ms = g_first_joints_wait_ms = 0;  // waiting only counts while Sam is up
    if (BodyPresent() && g_local_asleep_since_ms > 0 && now - g_local_asleep_since_ms >= 1000) {
        RemoveBody("Sam asleep (load, cutscene or knot space)");
        g_next_spawn_ms = now + 2000;
    }
    // Section 43: a cutscene here (Sam awake in it: the asleep rule above never sees it). The partner's body would stand in
    // our cutscene's shots; it comes back 1 s after the cutscene ends (TrySpawn waits; the end sets g_next_spawn_ms).
    if (BodyPresent() && g_local_cut && now - g_local_cut_since_ms >= roomoutfit::kPartnerCutRemoveMs) {
        Log("[sync] a cutscene here: the partner body removed (%.1f s in)", (now - g_local_cut_since_ms) / 1000.0);
        RemoveBody("a cutscene (local)");
        g_next_spawn_ms = now + 1000;
    }
    // The partner is in a cutscene (or its Sam sleeps): its hidden poses for 200 ms.
    if (g_rx_hidden && now - g_rx_hidden_since_ms >= 200 && (BodyPresent() || !g_rx_hidden_removed)) {
        const bool had = BodyPresent();
        // round 41 (G57): its FAST start says why it sleeps (a fast travel, gs bit 12): the body comes back after it as after a load
        const bool travel = g_rx_hidden_asleep && scene::PartnerTravelling();
        const bool room = g_rx_hidden_room;  // round 42 (G65): its private room
        if (!g_rx_hidden_removed)
            Log("[sync] %s: body %s (hidden poses for %.1f s)",
                room ? "partner in the private room" : travel ? "partner fast travelling (gs bit 12)" : g_rx_hidden_asleep ? "partner asleep (a load, knot space)" : "partner in a cutscene",
                had ? "removed" : "not shown", (now - g_rx_hidden_since_ms) / 1000.0);
        g_rx_hidden_removed = true;
        if (had) RemoveBody(room ? "the partner is in the private room" : travel ? "the partner is fast travelling" : g_rx_hidden_asleep ? "the partner's Sam is asleep" : "the partner is in a cutscene");
        g_next_spawn_ms = now + 1000;
    }
    if ((BodyPresent() || g_voice.e) && partner::GameRemovingEchoes()) {
        RemoveBody("the game is removing its echoes");
        g_next_spawn_ms = now + 2000;
    }
    if (holo::DbChanged()) {
        RemoveBody("collectors DB freed or replaced");
        g_next_spawn_ms = now + 2000;
    }
    for (Slot* s : {&g_slot, &g_voice}) {
        if (s->src.res && !partner::StillLoaded(s->src)) {
            char why[64];
            std::snprintf(why, sizeof(why), "%s config unloaded", s->src.label);
            if (s == &g_slot) RemoveBody(why);
            else SlotRemove(*s, why);
            partner::Release(s->src);
            g_next_spawn_ms = now + 2000;
        }
        if (s->e && !SlotAlive(*s)) {
            if (s == &g_slot) l1probe::ReleaseBeforeFree("partner entity no longer valid");  // round 27 M1 (C1)
            if (s == &g_slot) etarget::ReleaseBeforeFree("partner entity no longer valid");  // round 27 M2
            SlotForget(*s, "entity no longer valid (destroyed by the game?)");
            if (s == &g_slot) g_remote_state = "none";
            g_next_spawn_ms = now + 2000;
        }
    }
    // Session end (host/guest): the link dropped for 2 s.
    if (g_net && now >= g_next_link_check_ms) {
        g_next_link_check_ms = now + 250;
        const link::Info li = link::GetInfo();
        if (li.connected) {
            g_link_down_since_ms = 0;
        } else {
            if (g_link_down_since_ms == 0) g_link_down_since_ms = now;
            if (BodyPresent() && now - g_link_down_since_ms >= 2000) RemoveBody("link session ended");
        }
    }
}

}  // namespace

// The textures folder from session.ini (UTF-8). Hidden runs: only a folder inside the run's own output folder.
void ConfigureTextures(const Config& config, const std::wstring& mod_dir) noexcept {
    auto wide = [](const std::string& s) {
        std::wstring w;
        const int n = s.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (n > 0) {
            w.assign(static_cast<std::size_t>(n), L' ');
            MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
        }
        while (!w.empty() && (w.back() == L'\\' || w.back() == L'/')) w.pop_back();
        return w;
    };
    std::wstring dir = wide(config.textures_dir);
    if (automation::Enabled() && !dir.empty()) {
        // a hidden run never reads the player's own folder: only one inside the run's folder the supervisor names
        const std::wstring run = wide(config.automation_run_dir);
        const bool inside = !run.empty() && dir.size() > run.size() && dir[run.size()] == L'\\' &&
                            CompareStringOrdinal(dir.c_str(), static_cast<int>(run.size()), run.c_str(), static_cast<int>(run.size()), TRUE) == CSTR_EQUAL &&
                            dir.find(L"..") == std::wstring::npos;
        if (!inside) {
            Log("[tex] hidden run: textures_dir is not inside the run's folder (%s): ignored", run.empty() ? "no automation_run_dir" : "outside it");
            dir.clear();
        }
    }
    const bool on = config.fragile_textures && realbody::HookInstalled() && (config.role == Role::guest || config.role == Role::host || config.role == Role::solo);
    ftex::Settings s;
    s.on = on;
    s.hot_reload = config.textures_hot_reload;
    s.free_unused = config.textures_free;
    s.send = config.textures_send;
    s.receive = config.textures_receive;
    // the folder is read by the player who wears Fragile (host or guest; solo for its debug partner). Needs ChooseOwn
    // (Init calls this after it).
    const bool own_fragile = g_own_body && std::strcmp(g_own_body->key, "fragile_suit") == 0;
    s.own_fragile = own_fragile || config.role == Role::solo;
    s.dir = dir;
    s.defaults = config.textures_defaults;
    // the built textures' cache: never inside the textures folder (it may be synced to the cloud, and its watch would see
    // our own writes); a hidden run's next to the run's textures folder (the supervisor deletes both at the run's end)
    if (automation::Enabled()) s.cache = dir.empty() ? std::wstring() : dir + L"-cache";
    else s.cache = mod_dir + L"\\cache\\built-textures";
    ftex::Configure(s);
    texshare::Settings t;
    t.on = on && (config.role == Role::guest || config.role == Role::host);
    // Character choice: the Fragile player sends her look, whatever the role; every game shows a look the partner sends
    // (a Sam partner sends none). Both Fragile: both directions at once (texture_share.hpp).
    t.sender = own_fragile;
    t.receiver = true;
    t.host = config.role == Role::host;
    t.send = config.textures_send;
    t.receive = config.textures_receive;
    t.tint = config.fragile_suit_colour;
    t.logo = config.fragile_logo;
    t.cache = (automation::Enabled() ? automation::OutDir() : mod_dir) + L"\\cache\\partner-textures";
    texshare::Configure(t);
}

const char* OwnCharacterWord() noexcept { return bodies::CharacterWord(g_own_body ? g_own_body->key : nullptr); }

const char* PartnerCharacterWord(bool partner_is_host) noexcept {
    const std::uint8_t id = g_peer_word_id.load();
    if (const bodies::Body* b = id ? bodies::FindById(id) : nullptr) return bodies::CharacterWord(b->key);
    return partner_is_host ? "Sam" : "Fragile";  // nothing received yet: the launcher's default for that role
}

void Init(const Config& config, const std::wstring& mod_dir) noexcept {
    g_cfg = config;
    g_net = config.role == Role::host || config.role == Role::guest;
    status::Init(mod_dir);
    g_ring.Reset();
    BuildChain();
    g_slot.role = "partner";
    g_voice.role = "partner voice";
    char chain[64] = {};
    for (unsigned i = 1; i < g_chain_len; ++i) {
        std::strncat(chain, i == 1 ? " (then " : ", ", sizeof(chain) - std::strlen(chain) - 1);
        std::strncat(chain, PartnerBodyName(g_chain[i]), sizeof(chain) - std::strlen(chain) - 1);
    }
    if (g_chain_len > 1) std::strncat(chain, ")", sizeof(chain) - std::strlen(chain) - 1);
    Log("[sync] init role=%s send_hz=%u interp=%ums activate=%d body=%s%s voice=%d%s", RoleName(config.role),
        config.send_hz, config.interp_delay_ms, config.partner_activate ? 1 : 0, PartnerBodyName(g_chain[0]), chain,
        config.partner_voice ? 1 : 0,
        config.role == Role::echo ? " (echo: your own movement is replayed by the partner body)" : "");

    // What the other player sees us as (STJ1 body_id). Sending needs the pose hook, which only a
    // partner_body=real (or pose_hook=1) game installs at start-up: a hologram game sends no
    // joint frames, so a real-body peer shows it as the hologram (player_sync's starvation fallback).
    g_peer_body.Reset();
    g_peer_word_id.store(0);
    const bodies::OwnChoice own = bodies::ChooseOwn(config.my_character.c_str());
    g_own_body = own.body;
    if (own.unknown_key)
        Log("[sync] my_character=%s is not a known character: sending sam", config.my_character.c_str());
    Log("[sync] my character: '%s' (body_id %u%s); joint frames (STJ1) %s", g_own_body->key, g_own_body->id,
        bodies::IsOffered(g_own_body->id) ? "" : ", not offered: the partner shows sam",
        config.role == Role::solo                                          ? "not sent (solo)"
        : realbody::HookInstalled()                                        ? "sent with every pose"
        : config.partner_body == PartnerBody::real || config.pose_hook    ? "not sent (the pose hook is unavailable)"
                                                                           : "not sent (no pose hook: partner_body is not real)");
    // Self view (docs/real-partner-body.md section 8): this player sees themself as their own
    // character too, host or guest. Only for a character other than Sam.
    realbody::ConfigureRoomOutfit(config.room_outfit_black);  // section 34: also with the self view off (STJ1 body_id)
    realbody::ConfigureCutscene(config.self_cutscene);         // section 43: also with the self view off (the partner rule)
    Log("[sync] partner_cutscene_hide=%d: %s", config.partner_cutscene_hide ? 1 : 0,
        config.partner_cutscene_hide ? "the partner body goes while either player is in a cutscene, back 1 s after"
                                     : "off (v0.45: the partner body stays through cutscenes)");
    Log("[sync] partner_room_hide=%d: %s", config.partner_room_hide ? 1 : 0,
        config.partner_room_hide ? "while a player is in the private room the partner's game takes the body away and posts one info-log "
                                   "line; the body comes back 0.3 s after the room"
                                 : "off (live poses from the private room)");
    Log("[sync] partner_activity_notice=%d: the partner's activity (pause menu, map, terminal, cargo menu, photo mode, weapon "
        "selector, radio call) is logged%s", config.partner_activity_notice ? 1 : 0,
        config.partner_activity_notice ? "; one info-log line once one has lasted 30 s" : " only");
    npcdouble::Init(config);  // round 48 (M14 G129)
    realbody::ConfigureBodyChain(config.body_pause_defer, config.body_recover, config.body_load_tries);  // round 13
    holo::ConfigureBodyChain(config.body_pause_defer);
    if (realbody::HookInstalled()) realbody::ConfigureSelfThrow(config.body_collision_off, config.self_throw_guard);  // round 13
    if (config.self_character) {
        const bool sam = !g_own_body || g_own_body->id == bodies::Default().id;
        if (sam)
            Log("[sync] self view: not needed (your character is sam)");
        else if (!realbody::HookInstalled())
            Log("[sync] self view unavailable: the pose hook is not installed (partner_body=real or pose_hook=1 at start)");
        else {
            realbody::ConfigureSelfFit(config.self_fit);
            realbody::ConfigureSelfLoad(config.self_keep_load, config.body_load_tries, config.body_stall_ms, config.body_load_fast);  // GitHub issues #1, #33
            realbody::ConfigureSelfHeadgear(config.self_headgear);
            realbody::ConfigureSelfFeet(config.self_feet_hide);
            realbody::ConfigureSelf(g_own_body);
        }
    }
    if (realbody::HookInstalled()) suitcol::Configure(config.fragile_suit_colour);
    // round 5: the guest's own suit colour pick outlives the host's loads (her sandboxed copy of the host's save is never saved).
    // Only for a Fragile guest: the pick rewrites her Sam's suit colour byte to follow Fragile's colour, which a Sam guest
    // must keep as the game has it. A Fragile host needs nothing: his own save keeps his pick (FragileColour follows his
    // Sam's byte), and the issue #6 starting-suit row goes by the body, not the role.
    // GitHub issue #29: every other guest character (Sam, Fragile id 3, any body) keeps her Sam's own suit colour byte across
    // the host's loads through guest_cosmetics.cpp (the role decides there, not the body; it leaves the byte to this pick).
    const bool fragile_self = g_own_body && std::strcmp(g_own_body->key, "fragile_suit") == 0;
    suitcol::ConfigureGuestPick(realbody::HookInstalled() && (config.fragile_suit_colour || config.fragile_textures) && config.role == Role::guest &&
                                    config.host_save && fragile_self,
                                mod_dir);
    if (config.role == Role::guest && config.host_save && !fragile_self)
        Log("[suit] guest: her character is '%s', not Fragile: no remembered suit colour pick (her Sam's own suit colour is kept across "
            "the host's loads by guest_cosmetics=%d, GitHub issue #29)",
            g_own_body ? g_own_body->key : "sam", config.guest_cosmetics);
    // GitHub issue #6: Sam's story suit on both screens (the sam_mule body for the starting suit; Fragile's start row)
    realbody::ConfigureSamVariant(config.partner_sam_variant);
    suitcol::ConfigureStory(realbody::HookInstalled() && g_own_body && std::strcmp(g_own_body->key, "fragile_suit") == 0, config.fragile_start_colour);
    // round 6 T2: Fragile's edited textures (fragile_textures.hpp, texture_looks.hpp, texture_share.hpp; docs/textures.md)
    ConfigureTextures(config, mod_dir);
    if (realbody::HookInstalled())
        realbody::ConfigureSmooth(config.smooth_pose ? realbody::kSmoothAll : 0u, config.role == Role::echo,
                                  static_cast<double>(config.echo_delay_s) * 1000.0);
    nametags::Init(config);
    collision::Init(config);
    gear::Init(config);
    perfcost::Init(config);  // round 17 (R3): the cost line, the alone gates
    actidx::Init(config);    // round 17 (R3): the shared actor index
    vsync::Init(config);
    if (!config.partner_character.empty()) {
        if (bodies::FindByKey(config.partner_character.c_str()))
            Log("[sync] partner_character=%s: debug override, the partner is shown as this body whatever it sends",
                config.partner_character.c_str());
        else
            Log("[sync] partner_character=%s is not a known character: ignored (the partner's own choice is shown)",
                config.partner_character.c_str());
    }
}

static void TickBody() noexcept {
    const double now = link::NowMsPrecise();
    ++g_frames;
    if (g_first_tick_ms == 0) {
        g_first_tick_ms = now;
        Log("[sync] first tick on thread %lu", GetCurrentThreadId());
    } else if (!g_logged_rate && now - g_first_tick_ms >= 10000) {
        g_logged_rate = true;
        Log("[sync] tick rate: %.1f Hz over 10 s (thread %lu)", g_frames * 1000.0 / (now - g_first_tick_ms),
            GetCurrentThreadId());
    }

    if (now - g_rate_window_ms >= 1000.0) {
        if (g_rate_window_ms > 0)
            g_tick_hz = static_cast<float>(static_cast<double>(g_frames - g_rate_window_frames) * 1000.0 / (now - g_rate_window_ms));
        g_rate_window_ms = now;
        g_rate_window_frames = g_frames;
    }

    if ((g_net && g_cfg.transport == Transport::steam) || steam::PumpWanted()) ST_PERF("steam::Pump", steam::Pump());  // round 49: also for the Steam self-test
    if (g_net) ST_PERF("invite::Tick", invite::Tick());  // round 48 (M14 G25): rich presence, join requests; the link's worker lines (both transports)

    // ---- local player (identity = pointer + per-creation GUID)
    Entity* local = nullptr;
    ST_PERF("game::TryGetLocalPlayer", game::TryGetLocalPlayer(&local));
    if (OurEntity(local)) local = g_local;  // never mistake our partner for the player
    game::Guid guid;
    if (local && !partner::ReadGuid(local, &guid)) local = nullptr;
    if (local != g_local || (local && guid != g_local_guid)) {
        Log("[sync] local player entity %p -> %p", g_local, local);
        // The World object lives for the whole process, so a partner we created
        // stays in it across reloads unless we remove it (the game removes its own
        // echoes explicitly too). Liveness (vtable + per-creation GUID) tells a
        // live partner from freed memory without risking a fault.
        RemoveBody("local player changed");
        // round 13 (body_recover=1): a new world (no local player before): the partner slots' load refusals and the hologram's
        // timeouts are forgotten, the climb back armed
        if (g_cfg.body_recover && !g_local && local) {
            if (ForgetBodyRefusals(false)) Log("[sync] a new world: the partner body's load refusals are forgotten (body_recover=1)");
            bodychain::Arm(g_climb, now);
            g_climb_forgot_all = false;  // round 17 (R1 F1b): the climb may forget the session refusals once in this world
        }
        if (g_lift.on) Log("[room] lift hold #%u dropped: the local player changed", g_lift.holds);
        g_lift.on = false;  // round 48 (M14 G121)
        npcdouble::Forget();  // round 48 (M14 G129): a new world
        g_local = local;
        g_local_guid = local ? guid : game::Guid{};
        g_local_since_ms = now;
        ReleaseSources();  // re-validate the resources for the new world
        g_local_valid = false;
        if (!g_net) {
            g_ring.Reset();
            realbody::ResetFrames();
        }
    }
    g_local_valid = g_local && game::TryGetTransform(g_local, &g_local_wt);
    g_local_active = g_local && (Flags(g_local) & game::kEntityFlagSleeping) == 0;
    if (!g_local_active) g_local_awake_since_ms = 0;  // round 17 (R1, body_ui_hold): awake without a break since
    else if (g_local_awake_since_ms == 0) g_local_awake_since_ms = now;
    // D5: the cutscene rule is stricter with a body that is not Sam on this screen (ours or the partner's), before its tick
    const bool own_not_sam = OwnNotSam(), partner_not_sam = PartnerNotSam();
    realbody::SetCutsceneBodies(own_not_sam, partner_not_sam);
    ST_PERF("realbody::Tick", realbody::Tick(g_local, g_local_active && g_local_valid, now));  // pose capture publication, debug bodies
    if (g_local_active || !g_local) g_local_asleep_since_ms = 0;
    else if (g_local_asleep_since_ms == 0) g_local_asleep_since_ms = now;
    ST_PERF("LocalCutUpdate", LocalCutUpdate(now, own_not_sam, partner_not_sam));
    {
        // Round 42 (M8 G65): the private room here (PrivateRoom / DirectIntoPrivateRoom / StayPrivateRoom, current or
        // requested; not a fast travel): hidden poses with kPoseRoom while it lasts.
        std::uint64_t gs_cur = 0, gs_req = 0;
        const bool gs_ok = g_cfg.partner_room_hide && g_local && game::ReadGameState(&gs_cur, &gs_req);
        const bool room = gs_ok && roomrules::InRoom(true, gs_cur, gs_req);
        if (room != g_local_room) {
            char d[200];
            game::DescribeGameStateFlags(gs_cur | gs_req, d, sizeof(d));
            if (room) Log("[room] this player is in the private room (game state %s): hidden poses to the partner", d);
            else Log("[room] this player left the private room after %.1f s (game state %s): live poses again once Sam is up",
                     (now - g_local_room_since_ms) / 1000.0, d);
            g_local_room_since_ms = now;
            g_room_tx = 0;
            // Round 48 (M14 G121): the lift brings Sam up after the room's state is gone: the hidden poses go on while he rises
            if (!room && g_local_room) {
                presence::LiftStart(g_lift, now);
                Log("[room] lift hold #%u: the room's hidden poses go on while Sam rises on the lift (at most %.0f s)", g_lift.holds,
                    presence::kLiftMaxMs / 1000.0);
            }
            if (room && g_lift.on) g_lift.on = false;  // back down before the hold ended
        }
        g_local_room = room;
        if (g_lift.on) {
            const presence::LiftEnd end = presence::LiftStep(g_lift, now, g_local_valid && g_local_active, g_local_wt.pos.x,
                                                             g_local_wt.pos.y, g_local_wt.pos.z);
            if (end != presence::LiftEnd::none)
                Log("[room] lift hold #%u ended (%s) after %.1f s, Sam rose %.1f m: live poses again", g_lift.holds,
                    presence::LiftEndName(end), (now - g_lift.since) / 1000.0, g_lift.risen_m);
        }
    }
    {
        // Round 48 (M14 G122): our dominant activity (pose_wire.hpp ActivityOf: the system pause, the pause menu, the map, a
        // terminal, the cargo menu, photo mode, the weapon selector, a radio call), sent on every pose that goes
        std::uint64_t gs_cur = 0, gs_req = 0;
        const bool ok = g_cfg.role != Role::solo && g_local && game::ReadGameState(&gs_cur, &gs_req);
        const wire::Activity a = ok ? wire::ActivityOf(gs_cur, gs_req, nametags::PhotoMode()) : wire::Activity::none;
        if (a != g_local_act) {
            if (a != wire::Activity::none)
                Log("[sync] our activity: %s (sent to the partner on the poses, code %u)", wire::ActivityName(a), static_cast<unsigned>(a));
            else
                Log("[sync] our activity: playing again after %.1f s of %s", (now - g_local_act_since_ms) / 1000.0, wire::ActivityName(g_local_act));
            if (wire::MenuActivity(g_local_act) && !wire::MenuActivity(a)) g_local_menu_end_ms = now;  // round 17 (R2's helpers)
            g_local_act = a, g_local_act_since_ms = now, g_act_keep_tx = 0;
        }
    }
    {
        // Round 45 (M11 G94): our stop state (pose_wire.hpp kStopStateMask), sent to the partner on the poses
        std::uint64_t gs_cur = 0, gs_req = 0;
        const bool stop = g_cfg.role != Role::solo && g_local && game::ReadGameState(&gs_cur, &gs_req) && wire::StopState(gs_cur, gs_req);
        if (stop != g_local_stop) {
            char d[200];
            game::DescribeGameStateFlags(gs_cur | gs_req, d, sizeof(d));
            if (stop) {
                g_local_stop_since_ms = now, g_stop_tx = 0, ++g_stop_runs_tx;
                Log("[sync] this game stopped (game state %s; Sam %s): the stop state (kPoseStopped 0x%X) to the partner (#%u)", d,
                    g_local_active ? "awake" : "asleep", static_cast<unsigned>(wire::kPoseStopped), g_stop_runs_tx);
            } else {
                Log("[sync] this game runs again after %.1f s (game state %s; stop poses %u)", (now - g_local_stop_since_ms) / 1000.0, d, g_stop_tx);
            }
        }
        g_local_stop = stop;
        // Round 13: the partner body's view of our stop (body_pause_defer: no load starts, a load's clock held; the test op's simulated
        // stop counts too) and its end: the waits restart (they must not count the pause), the climb back soon (body_recover)
        const bool bstop = BodyStopNow(now);
        realbody::SetLocalStopped(bstop);
        holo::SetLocalStopped(bstop);
        if (g_body_stop_prev && !bstop) {
            if (g_cfg.body_pause_defer) g_body_wait_since_ms = 0, g_first_joints_wait_ms = 0;
            if (g_cfg.body_recover && CurrentBody() != PartnerBody::real) bodychain::ArmSoon(g_climb, now);
        }
        // the once-per-stop line of TrySpawn's gate: re-armed only when its whole condition is false (the fixer's review: a post-load
        // Setup with Sam awake is not a stop, and the line came every 250 ms retry; run 20261212-004656, 32.8-33.9 s)
        if (!bstop && !game::LoadOrSetup(nullptr, nullptr)) g_defer_logged = false;
        g_body_stop_prev = bstop;
        // the partner's run of them ended (no stop pose for kStopFreshMs)
        if (g_rx_stop_since_ms > 0 && !wire::StopFresh(g_rx_stop_ms, now)) {
            Log("[sync] partner runs again after %.1f s stopped", (g_rx_stop_ms - g_rx_stop_since_ms) / 1000.0);
            g_rx_stop_since_ms = 0;
        }
        // Round 48 (M14 G122): the partner's activity aged out (no pose with it for kStopFreshMs), and the opt-in notice (one line in
        // the game's own info log once one activity has lasted 30 s; partner_activity_notice=1; no UI of the mod's)
        const wire::Activity was = g_rx_act.shown;
        const presence::ActEv ev = presence::ActivityTick(g_rx_act, now, g_cfg.partner_activity_notice);
        RxMenuEdge(now);  // round 17 (R2's helpers)
        if (ev == presence::ActEv::changed)
            Log("[sync] partner activity: playing again after %s (no pose with it for %.1f s) (#%u)", wire::ActivityName(was),
                wire::kStopFreshMs / 1000.0, g_rx_act.changes);
        else if (ev == presence::ActEv::notice) {
            char name[64] = {};
            link::PeerName(name, sizeof(name), nullptr, nullptr);
            char line[160];
            presence::ActivityNoticeText(name, g_rx_act.shown, line, sizeof(line));
            const bool posted = nativeui::Post(line);
            Log("[sync] partner activity notice #%u (%s for %.0f s): '%s' %s", g_rx_act.notices, wire::ActivityName(g_rx_act.shown),
                (now - g_rx_act.since) / 1000.0, line, posted ? "posted to the game's info log" : "not posted (the native log is off)");
        }
    }

    if (g_local_valid && g_prev_pos_ms > 0 && now - g_prev_pos_ms > 1.0) {
        const double dx = g_local_wt.pos.x - g_prev_pos[0], dy = g_local_wt.pos.y - g_prev_pos[1],
                     dz = g_local_wt.pos.z - g_prev_pos[2];
        const float inst = static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz) * 1000.0 / (now - g_prev_pos_ms));
        g_speed = g_speed * 0.9f + inst * 0.1f;
    }
    if (g_local_valid && g_prev_pos_ms > 0 && now - g_prev_pos_ms > 1.0) {
        const double mx = g_local_wt.pos.x - g_prev_pos[0], my = g_local_wt.pos.y - g_prev_pos[1];
        const double m = std::sqrt(mx * mx + my * my);
        if (m * 1000.0 / (now - g_prev_pos_ms) > 1.0) g_move_dir[0] = mx / m, g_move_dir[1] = my / m;
    }
    if (g_local_valid) {
        g_prev_pos[0] = g_local_wt.pos.x, g_prev_pos[1] = g_local_wt.pos.y, g_prev_pos[2] = g_local_wt.pos.z;
        g_prev_pos_ms = now;
    }

    // ---- send / record (fixed cadence; skip ahead after a hitch instead of bursting)
    const double interval = 1000.0 / g_cfg.send_hz;
    if (now >= g_next_send_ms) {
        g_next_send_ms = (now - g_next_send_ms > interval) ? now + interval : g_next_send_ms + interval;
        // (vsync::SendMuted: hidden tests only, action vehicle_sync 10: the partner sees us silent while the link stays up)
        // Section 43 (partner_cutscene_hide): in a cutscene, or with Sam asleep for 1 s (not a menu's first frames), a hidden
        // pose instead of the live one (pose_wire.hpp kPoseHidden: no kPoseValid, the last good transform, no joints, no
        // sounds): the partner takes our body away at once instead of holding a frozen pose for 10 s (asleep) or showing
        // her acting out our cutscene (awake). Asleep, nothing else is sent (as before); in an awake cutscene the other
        // frames below (STM1, STC1, STR1, STV1, STK1, STD1) still go.
        const bool send_ok = g_cfg.role != Role::solo && !vsync::SendMuted(now);
        // Asleep counts only where the world goes away (a load, the post-load Setup, knot space, a fast travel, an area change):
        // Sam also sleeps in the pause menu (section 24: "Sam asleep (a menu)"), where the partner keeps our body standing
        // frozen as before, never a teardown and a respawn for every menu opened. And a cutscene counts after 300 ms of it (the
        // local teardown's threshold): a one-tick state spike here (realbody's 0.3 s fall hold) is never a teardown on the
        // partner's game, which needs 200 ms of hidden poses.
        const bool asleep_hide = g_cut_hide_on && g_local && !g_local_active && g_local_asleep_since_ms > 0 &&
                                 now - g_local_asleep_since_ms >= 1000 && AsleepWorldGoing();
        // D5 b: with our body not Sam, from the cutscene's rising edge (the partner hides our body at the first one)
        const bool cut_hide = roomoutfit::SendCutHidden(g_local_cut, now - g_local_cut_since_ms, OwnNotSam());
        // round 42 (G65): at once (the receiver waits 200 ms); round 48 (G121): and while the lift hold is on
        const bool room_hide = g_cfg.partner_room_hide && g_local && (g_local_room || g_lift.on);
        const bool hide = (g_cut_hide_on && g_local && (cut_hide || asleep_hide)) || room_hide;
        auto hidden_pose = [&]() {
            wire::Pose h = g_last_good;
            h.seq = ++g_seq;
            h.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(now));
            h.flags = wire::kPoseHidden | (g_local_active || g_local_cut ? 0u : static_cast<std::uint32_t>(wire::kPoseAsleep));
            if (room_hide) h.flags |= wire::kPoseRoom;
            h.speed = 0;
            if (++g_hidden_tx == 1 || g_hidden_tx % 1000 == 0)
                Log("[sync] sending hidden poses (%s): the partner takes our body away (#%u)",
                    room_hide ? "the private room here" : g_local_cut ? "a cutscene here" : "Sam asleep", g_hidden_tx);
            if (room_hide && ++g_room_tx == 1)
                Log("[room] sending hidden poses with the private room's flag (kPoseRoom 0x%X): the partner takes our body away",
                    static_cast<unsigned>(wire::kPoseRoom));
            return h;
        };
        if (send_ok && hide && !g_local_active) {
            const wire::Pose h = hidden_pose();
            if (g_net) link::SendPose(h, nullptr);
        } else if (send_ok && g_net && (g_local_stop || g_local_act != wire::Activity::none) && !g_local_active &&
                   (g_last_good.flags & wire::kPoseValid) && now >= g_stop_tx_next) {
            // Round 45 (M11 G94): Sam sleeps in the menu (no live pose): the stop state alone, 2 Hz, the last good transform, no
            // kPoseValid (an older receiver drops it as before: the silence it always saw). Round 48 (M14 G122): with the
            // activity code (flags bits 8..11), also for an activity that does not stop the game (a terminal, the cargo menu).
            g_stop_tx_next = now + 500;
            wire::Pose k = g_last_good;
            k.seq = ++g_seq;
            k.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(now));
            k.flags = wire::WithActivity(g_local_stop ? static_cast<std::uint32_t>(wire::kPoseStopped) : 0u, g_local_act);
            k.speed = 0;
            link::SendPose(k, nullptr);
            if (g_local_stop && ++g_stop_tx == 1) Log("[sync] sending the stop keepalive (Sam asleep in the menu): kPoseStopped alone, 2 Hz");
            if (g_local_act != wire::Activity::none && ++g_act_keep_tx == 1)
                Log("[sync] sending the activity keepalive (Sam asleep, %s): flags 0x%X, 2 Hz", wire::ActivityName(g_local_act),
                    static_cast<unsigned>(k.flags));
        } else if (g_local_valid && g_local_active && send_ok) {
            wire::Pose p;
            p.seq = ++g_seq;
            p.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(now));
            p.flags = wire::kPoseValid;
            // Riding something (Sam has a parent entity: vehicle, mount): the partner's player
            // collision takes our body's capsule out of its world (partner_collision.hpp).
            if (partner::mem::Q(reinterpret_cast<std::uintptr_t>(g_local) + kEntityParent) != 0) p.flags |= wire::kPoseInVehicle;
            // Carried as the partner's passenger (ride_together.hpp): kPosePassenger | kPoseInVehicle (its capsule out there too).
            p.flags |= ride::PoseFlags();
            const bool test_stop = now < g_test_stop_until_ms;  // round 13 test op body_chain 2: a long stopped partner, simulated
            if (g_local_stop || test_stop) p.flags |= wire::kPoseStopped, ++g_stop_tx;  // round 45 (M11 G94)
            p.flags = wire::WithActivity(p.flags, test_stop ? wire::Activity::system_pause : g_local_act);  // round 48 (M14 G122)
            p.x = g_local_wt.pos.x, p.y = g_local_wt.pos.y, p.z = g_local_wt.pos.z;
            p.rot = wire::QuatFromMatrix(g_local_wt.rot.m);
            p.speed = g_speed;
            if (hide) {
                --g_seq;  // the hidden pose takes this seq
                p = hidden_pose();
            } else {
                g_last_good = p;
                g_hidden_tx = 0;
            }
            // Joint pose (STJ1, docs/real-partner-body.md): Sam's captured skeleton pose rides with
            // the transform (same seq and timestamp). In echo it goes through the full encode ->
            // decode path, so the played-back animation is exactly what a peer would receive.
            static wire::JointFrame jf, back;
            double capture_ms = 0;
            const bool have_joints = !hide && !test_stop && realbody::HookInstalled() && realbody::CaptureFrame(&jf, &capture_ms);
            if (have_joints) {
                jf.seq = p.seq;
                jf.sender_ms = p.sender_ms;
                // Smooth bit kSmoothCaptureStamp (docs/real-partner-body.md section 3.5): the time Sam's pose
                // was computed (the same QPC clock as `now`, up to a frame earlier), so the receiver's
                // interpolation spaces the poses as they really were, whatever the sender's frame rate.
                if ((realbody::SmoothMask() & realbody::kSmoothCaptureStamp) && capture_ms > 0 && capture_ms <= now && now - capture_ms < 250)
                    jf.sender_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(capture_ms));
                jf.body_id = realbody::LookBodyId(g_own_body, g_local);  // her black suit in the private room (section 34)
                // Our own Sam's outfit rides along (8 bytes; docs/real-partner-body.md section 9): a
                // receiver showing us as Sam dresses its body like our Sam.
                jf.flags = static_cast<std::uint8_t>(jf.flags & ~wire::kJointsOutfit);
                if (realbody::ReadOutfit(g_local, &jf.outfit)) jf.flags |= wire::kJointsOutfit;
                // Our own Sam's facial clip (2 bytes; section 36): the partner body plays it on its face.
                jf.flags = static_cast<std::uint8_t>(jf.flags & ~wire::kJointsFace);
                if (facesync::OwnFace(reinterpret_cast<std::uintptr_t>(g_local), &jf.face)) jf.flags |= wire::kJointsFace;
            }
            // Partner sounds (STA1, partner_sound.hpp, sound_sync=1): our sound events since the last send ride in the
            // same datagram (same sender_ms axis as the pose); in echo they go through encode / decode back to us.
            static wire::SoundFrame sf, sback;
            const bool have_sound = psound::TakeSend(g_local, now, &sf) && !hide;  // taken while hidden too (no late burst after)
            if (g_net) {
                if (have_joints) link::SendPoseAndJoints(p, jf, have_sound ? &sf : nullptr);
                else link::SendPose(p, have_sound ? &sf : nullptr);
            } else if (!hide && g_ring.Push(p.sender_ms, now, p.x + g_cfg.echo_offset_m, p.y, p.z, p.rot)) {
                g_last_remote_ms = now;
                g_rx_pos[0] = p.x + g_cfg.echo_offset_m, g_rx_pos[1] = p.y, g_rx_pos[2] = p.z;
                g_rx_in_vehicle = (p.flags & wire::kPoseInVehicle) != 0;
                g_rx_flags = p.flags;
            }
            if (!g_net && have_sound) {
                std::uint8_t buf[wire::kMaxSoundFrameSize];
                const std::size_t n = wire::EncodeSound(sf, buf, sizeof(buf));
                if (n && wire::DecodeSound(buf, n, sback)) psound::OnFrame(sback, g_ring.Unwrapped(sback.sender_ms), now);
            }
            // Our vehicle (STM1, docs/real-partner-body.md section 22, vehicle_sync): in a datagram of its own, on the
            // pose's sender_ms axis; in echo through encode / decode back to us, moved like the echoed pose.
            {
                static wire::VehicleFrame vf, vback;
                if (vsync::TakeSend(g_local, g_local_wt, p.sender_ms, p.seq, now, &vf)) {
                    if (g_net) {
                        link::SendVehicle(vf);
                    } else {
                        std::uint8_t buf[wire::kMaxVehicleFrameSize];
                        const std::size_t n = wire::EncodeVehicle(vf, buf, sizeof(buf));
                        if (n && wire::DecodeVehicle(buf, n, vback)) {
                            vback.x += g_cfg.echo_offset_m;
                            vsync::OnFrame(vback, g_ring.Unwrapped(vback.sender_ms), now);
                        }
                    }
                }
                // its look (STV1 item 255, section 22.7): after a new link session again at once
                static wire::GearLook vl, vlback;
                if (g_net) {
                    static std::uint32_t vlook_gen = 0;
                    const std::uint32_t lg = link::Generation();
                    if (lg != vlook_gen) {
                        vlook_gen = lg;
                        vsync::MarkLookUnsent();
                    }
                }
                if (vsync::TakeSendLook(now, &vl)) {
                    if (g_net) {
                        if (!link::SendGearLook(vl)) vsync::MarkLookUnsent();  // not connected yet: again later
                    } else {
                        std::uint8_t buf[wire::kMaxGearLookFrameSize];
                        const std::size_t n = wire::EncodeGearLook(vl, buf, sizeof(buf));
                        if (n && wire::DecodeGearLook(buf, n, vlback)) vsync::OnLook(vlback);  // echo: our own vehicle's look
                    }
                }
                // The real shared vehicles (vehicle_sync=5; docs/real-partner-body.md section 23.11): STD1 frames for the vehicle
                // our Sam drives (the inputs the game feeds it) and the vehicles we own that nobody drives, on the same axis.
                if (g_net) {
                    static std::uint8_t dbuf[8][vwire::kMaxDriveFrameSize];
                    std::size_t dsz[8] = {};
                    const unsigned nd = vdrive::TakeSend(g_local, p.sender_ms, now, dbuf, dsz, 8);
                    for (unsigned i = 0; i < nd; ++i) link::SendDrive(dbuf[i], dsz[i]);
                    // more than two players: every further guest her own (none with two)
                    for (unsigned k = 1; k < link::Slots(); ++k) {
                        const unsigned nk = vdrive::TakeSendTo(k, p.sender_ms, now, dbuf, dsz, 8);
                        for (unsigned i = 0; i < nk; ++i) link::SendDriveTo(k, dbuf[i], dsz[i]);
                    }
                }
            }
            if (!g_net && have_joints) {
                std::uint8_t buf[wire::kMaxJointFrameSize];
                const std::size_t n = wire::EncodeJoints(jf, buf, sizeof(buf));
                if (n && wire::DecodeJoints(buf, n, back)) {
                    TakeJointFrame(back, g_ring.Unwrapped(back.sender_ms));  // echo: our own body_id is the "peer's"
                }
                static bool logged = false;
                if (!logged && n) {
                    logged = true;
                    Log("[sync] joint frames (STJ1): %zu bytes each, %u joints, body_id %u; echoed through encode/decode", n,
                        static_cast<unsigned>(jf.joint_count), static_cast<unsigned>(jf.body_id));
                }
            }
            // Gear (STC1, docs/real-partner-body.md section 12): our backpack and cargo, when the layout
            // changes and about once a second. Only a game with the pose hook (a real-body game) sends it.
            static wire::GearFrame gf, gback;
            if (realbody::HookInstalled() && gear::TakeSend(now, &gf)) {
                static std::uint32_t gear_seq = 0;
                gf.seq = ++gear_seq;
                if (g_net) {
                    if (!link::SendGear(gf)) {
                        static unsigned unsent = 0;
                        std::uint8_t probe[wire::kMaxGearFrameSize];
                        if (!wire::EncodeGear(gf, probe, sizeof(probe)) && ++unsent <= 10)
                            Log("[gear] our gear frame (%u items) does not encode: not sent", static_cast<unsigned>(gf.count));
                    }
                } else {
                    std::uint8_t buf[wire::kMaxGearWireSize];  // round 40 (M6 G55): the cargo condition trailer too
                    const std::size_t n = wire::EncodeGear(gf, buf, sizeof(buf));
                    if (n && wire::DecodeGear(buf, n, gback)) gear::SetPartnerGear(&gback);  // echo: our own gear
                }
            }
            // Our gear resource table (STR1): the entity items' resources by id.
            static wire::GearRes gr, grback;
            if (g_net) {
                // a new link session: the partner's table is empty again (it clears it), every entry again
                static std::uint32_t res_gen = 0;
                const std::uint32_t lg = link::Generation();
                if (lg != res_gen) {
                    res_gen = lg;
                    gear::MarkResUnsent(-1);
                }
            }
            if (realbody::HookInstalled() && gear::TakeSendRes(now, &gr)) {
                if (g_net) {
                    if (!link::SendGearRes(gr)) gear::MarkResUnsent(gr.id);  // not connected yet: again later
                } else {
                    std::uint8_t buf[wire::kMaxGearResFrameSize];
                    const std::size_t n = wire::EncodeGearRes(gr, buf, sizeof(buf));
                    if (n && wire::DecodeGearRes(buf, n, grback)) gear::SetPartnerRes(grback);  // echo: our own table
                }
            }
            // Our gear's looks (STV1) and the backpack's pose (STK1), docs/real-partner-body.md section 13.
            if (g_net) {
                static std::uint32_t look_gen = 0;
                const std::uint32_t lg = link::Generation();
                if (lg != look_gen) {
                    look_gen = lg;
                    gear::MarkLooksUnsent();
                }
            }
            static wire::GearLook gl, glback;
            for (int k = 0; k < 4 && realbody::HookInstalled() && gear::TakeSendLook(now, &gl); ++k) {
                if (g_net) {
                    if (!link::SendGearLook(gl)) {
                        gear::MarkLooksUnsent();  // not connected yet: again later
                        break;
                    }
                } else {
                    std::uint8_t buf[wire::kMaxGearLookFrameSize];
                    const std::size_t n = wire::EncodeGearLook(gl, buf, sizeof(buf));
                    if (n && wire::DecodeGearLook(buf, n, glback)) gear::SetPartnerLook(glback);  // echo: our own looks
                }
            }
            static wire::GearPose gp, gpback;
            // up to 4 a tick: the backpack, the held item and (round 29 O2) the Odradek arm and body, taken in turn; the Odradek's
            // wait while the link's session is newer than the one the receive section has taken (the old partner's flag)
            const bool same_session = !g_net || link::Generation() == g_generation;
            for (int k = 0; k < 4 && realbody::HookInstalled() && gear::TakeSendPose(now, &gp, g_net, same_session); ++k) {
                if (g_net) {
                    link::SendGearPose(gp);
                } else {
                    std::uint8_t buf[wire::kMaxGearPoseFrameSize];
                    const std::size_t n = wire::EncodeGearPose(gp, buf, sizeof(buf));
                    if (n && wire::DecodeGearPose(buf, n, gpback)) gear::SetPartnerPose(gpback);  // echo: our own pose
                }
            }
        }
    }

    // ---- receive
    if (g_net) {
        wire::Pose p;
        std::uint64_t recv = 0;
        std::uint32_t gen = 0;
        // A new link session (any queue may show it first: an STR1 entry or a gear frame can arrive
        // before the session's first pose and must not be dropped as "from before the change").
        auto new_session = [&](std::uint32_t gen) {
            if (gen != g_generation) {
                g_generation = gen;
                g_ring.Reset();
                realbody::ResetFrames();
                g_peer_body.Reset();  // a new session may be another player with another character
                g_peer_word_id.store(0);
                realbody::SetPartnerOutfit(nullptr);
                facesync::SetPartnerFace(nullptr);
                gear::SetPartnerGear(nullptr);
                g_first_joints_wait_ms = 0;
                g_rx_hidden = g_rx_hidden_removed = false;  // section 43: the new partner starts shown
                g_rx_hidden_room = false;
                roomrules::Reset(g_room_visit);              // round 42 (G65): a new partner, no visit, no repost window
                g_room_back_pending = false;
                g_rx_ms = 0;                                // round 33 S2: no pose of the new partner's yet
                g_rx_stop_ms = g_rx_stop_since_ms = 0;      // round 45 (M11 G94): not stopped
                presence::Reset(g_rx_act);                   // round 48 (M14 G122): playing
                g_rx_ui_last_ms = 0;                         // round 17 (R1): no terminal / cargo menu of the new partner's yet
                g_rx_ui_silence_logged = g_rx_ui_starve_logged = false;
                g_rx_menu_on = false, g_rx_menu_end_ms = 0;  // round 17 (R2's helpers)
                g_loading_nobody = false;                    // issue #1
                pvoice::NewSession();
                psound::NewSession();
                vsync::NewSession();
                vdrive::NewSession();
                texshare::NewSession(gen);  // the receiver forgets the previous partner's textures look
                Log("[sync] new link session (#%u): interpolation reset", gen);
                if (BodyPresent()) RemoveBody("new link session");  // session end of the previous partner
                g_wait_stopped_logged = false;
                // Round 13 (body_recover=1): a new partner session starts the chain at 'real' with the load refusals forgotten (the user's
                // marker survived three new link sessions)
                if (g_cfg.body_recover && g_chain_len > 0) {
                    const bool forgot = ForgetBodyRefusals(true);  // round 17 (R1 F1b): every refusal, Validate's too
                    if (g_chain_pos != 0 || g_chain_exhausted || forgot)
                        Log("[sync] new link session: the body chain starts at '%s' again (was '%s'; refusals forgotten: %s; body_recover=1)",
                            PartnerBodyName(g_chain[0]), PartnerBodyName(CurrentBody()), forgot ? "yes" : "none");
                    g_chain_pos = 0;
                    g_chain_exhausted = false;
                    g_starved_fallback = false;
                    g_holo_failures = 0;
                    g_spawn_failures = 0;
                    g_body_wait_since_ms = 0;
                    bodychain::Arm(g_climb, link::NowMsPrecise());
                }
            }
        };
        while (link::PopPose(p, recv, gen)) {
            new_session(gen);
            // Round 48 (M14 G122): the partner's activity (live poses and the keepalive; a hidden pose's bits say nothing)
            if (!(p.flags & wire::kPoseHidden)) {
                const wire::Activity a = wire::PoseActivity(p.flags);
                if (presence::OnActivity(g_rx_act, a, static_cast<double>(recv)) == presence::ActEv::changed)
                    Log("[sync] partner activity: %s (%s) (#%u)", wire::ActivityName(a),
                        (p.flags & wire::kPoseValid) ? "on its live poses" : "its keepalive", g_rx_act.changes);
                if (wire::UiActivity(a)) g_rx_ui_last_ms = static_cast<double>(recv);  // round 17 (R1, body_ui_hold)
                RxMenuEdge(static_cast<double>(recv));                                 // round 17 (R2's helpers)
            }
            // Round 45 (M11 G94): the partner's stop state (on a live pose, or alone on its keepalive: dropped below as before)
            if (p.flags & wire::kPoseStopped) {
                const double r = static_cast<double>(recv);
                if (g_rx_stop_since_ms <= 0 || !wire::StopFresh(g_rx_stop_ms, r)) {
                    g_rx_stop_since_ms = r, ++g_rx_stop_runs;
                    Log("[sync] partner stopped (its pause menu, map or system pause; %s) (#%u)", (p.flags & wire::kPoseValid) ? "on its live poses" : "its keepalive",
                        g_rx_stop_runs);
                }
                g_rx_stop_ms = r;
            }
            // Section 43: a hidden pose (kPoseHidden without kPoseValid): the partner is in a cutscene or its Sam sleeps.
            // TeardownTriggers takes the body away after 200 ms of them; the ring and the "fresh" clock are not fed (the
            // transform is the last good one). With partner_cutscene_hide=0 it is dropped, as every older build does.
            if ((p.flags & wire::kPoseHidden) && !(p.flags & wire::kPoseValid)) {
                const bool room = (p.flags & wire::kPoseRoom) != 0;
                if (!g_cut_hide_on && !(room && g_cfg.partner_room_hide)) continue;
                // round 42 (G65): its private room (a visit: one info-log line; the body back 0.3 s after its first live pose)
                if (g_cfg.partner_room_hide &&
                    roomrules::OnPose(g_room_visit, static_cast<double>(recv), true, room, false) == roomrules::Event::entered)
                    Log("[room] partner in the private room (visit #%u): its body is taken away", g_room_visit.visits);
                g_rx_hidden_room = room;
                if (!g_rx_hidden) {
                    g_rx_hidden = true;
                    g_rx_hidden_removed = false;
                    g_rx_hidden_since_ms = static_cast<double>(recv);
                    ++g_hidden_rx_runs;
                }
                g_rx_hidden_seq = p.seq;
                g_rx_hidden_asleep = (p.flags & wire::kPoseAsleep) != 0;
                continue;
            }
            if (!(p.flags & wire::kPoseValid)) continue;
            if (g_rx_hidden && p.seq > g_rx_hidden_seq) {
                // the first live pose after them: the body may come back in 1 s (0.3 s after the private room: round 42 G65)
                g_rx_hidden = false;
                const double r = static_cast<double>(recv);
                const bool room_left = g_room_visit.in &&
                                       roomrules::OnPose(g_room_visit, r, false, false, true) == roomrules::Event::left;
                const double back_ms = room_left ? roomrules::kBackSpawnMs : 1000.0;
                if (g_next_spawn_ms < r + back_ms) g_next_spawn_ms = r + back_ms;
                if (room_left) {
                    g_room_left_ms = r;
                    g_room_back_pending = true;
                    Log("[room] partner out of the private room after %.1f s: its body may come back in %.1f s (no line posted)",
                        (r - g_room_visit.since) / 1000.0, back_ms / 1000.0);
                } else {
                    Log("[sync] partner %s after %.1f s: its body may come back in 1 s", g_rx_hidden_asleep ? "awake again" : "out of its cutscene",
                        (r - g_rx_hidden_since_ms) / 1000.0);
                }
                g_rx_hidden_removed = false;
                g_rx_hidden_room = false;
            } else if (g_room_visit.in) {
                // a live pose that did not follow a hidden run here (partner_cutscene_hide=0 dropped them): the visit ends too
                if (roomrules::OnPose(g_room_visit, static_cast<double>(recv), false, false, true) == roomrules::Event::left)
                    Log("[room] partner out of the private room after %.1f s", (static_cast<double>(recv) - g_room_visit.since) / 1000.0);
            }
            g_rx_pos[0] = p.x, g_rx_pos[1] = p.y, g_rx_pos[2] = p.z;
            g_rx_in_vehicle = (p.flags & wire::kPoseInVehicle) != 0;
            g_rx_flags = p.flags;
            g_rx_rot = p.rot;
            g_rx_ms = static_cast<double>(recv);
            if (g_ring.Push(p.sender_ms, static_cast<double>(recv), p.x, p.y, p.z, p.rot))
                g_last_remote_ms = static_cast<double>(recv);
        }
        static wire::JointFrame jf;
        while (link::PopJoints(jf, recv, gen)) {
            if (gen > g_generation) new_session(gen);
            if (gen != g_generation) continue;  // a frame from before the session change
            TakeJointFrame(jf, g_ring.Unwrapped(jf.sender_ms));
        }
        static wire::GearFrame gf;
        while (link::PopGear(gf, recv, gen)) {
            if (gen > g_generation) new_session(gen);
            if (gen != g_generation) continue;  // a frame from before the session change
            gear::SetPartnerGear(&gf);
        }
        static wire::GearRes gr;
        while (link::PopGearRes(gr, gen)) {
            if (gen > g_generation) new_session(gen);
            if (gen != g_generation) continue;
            gear::SetPartnerRes(gr);
        }
        static wire::GearLook gl;
        while (link::PopGearLook(gl, gen)) {
            if (gen > g_generation) new_session(gen);
            if (gen != g_generation) continue;
            if (gl.item == wire::kLookVehicleItem) vsync::OnLook(gl);  // the partner vehicle's look (section 22.7)
            else gear::SetPartnerLook(gl);
        }
        static wire::GearPose gp;
        while (link::PopGearPose(gp, gen)) {
            if (gen > g_generation) new_session(gen);
            if (gen != g_generation) continue;
            gear::SetPartnerPose(gp);
        }
        wire::Speech sp;
        while (link::PopSpeech(sp, gen)) {
            if (gen > g_generation) new_session(gen);
            if (gen != g_generation) continue;
            pvoice::OnSpeech(sp, now);  // played in pvoice::Tick below, with this tick's talking entity
        }
        static wire::SoundFrame snd;
        while (link::PopSound(snd, gen)) {
            if (gen > g_generation) new_session(gen);
            if (gen != g_generation) continue;
            psound::OnFrame(snd, g_ring.Unwrapped(snd.sender_ms), now);  // scheduled at the pose play time (psound::Tick)
        }
        static wire::VehicleFrame vf;
        while (link::PopVehicle(vf, gen)) {
            if (gen > g_generation) new_session(gen);
            if (gen != g_generation) continue;
            vsync::OnFrame(vf, g_ring.Unwrapped(vf.sender_ms), now);  // played at the pose play time (vsync::Tick)
        }
        {
            // the real shared vehicles' driven / parked frames (STD1): the strict decoder here, played at the pose play time
            std::uint8_t dbuf[vwire::kMaxDriveFrameSize];
            std::size_t dn = 0;
            static std::uint32_t bad_drive = 0;
            while (link::PopDrive(dbuf, sizeof(dbuf), dn, gen)) {
                if (gen > g_generation) new_session(gen);
                if (gen != g_generation) continue;
                vwire::DriveFrame df;
                if (vwire::DecodeDrive(dbuf, dn, df)) vdrive::OnFrame(df, g_ring.Unwrapped(df.sender_ms), now);
                else if (++bad_drive <= 10) Log("[sync] dropped an STD1 frame (%zu bytes): not valid", dn);
            }
        }
    }
    g_ring.Settle();

    // ---- partner body
    TeardownTriggers(now);
    ST_PERF("RoomTick", RoomTick(now));
    DriveHolo(now);
    DriveReal(now);
    FollowPeerCharacter(now);
    ReturnToReal(now);
    ClimbToReal(now);    // round 13 (body_recover)
    StoppedNoHolo(now);  // round 13 (body_wait_stopped)
    ST_PERF("CutHideTick", CutHideTick(now));  // D5: after the spawns of this tick (a body gone live in a cutscene is hidden before its first frame)
    const double delay = g_net ? static_cast<double>(g_cfg.interp_delay_ms) : g_cfg.echo_delay_s * 1000.0;
    const bool remote_fresh = g_last_remote_ms > 0 && now - g_last_remote_ms < 10000;
    // round 45 (M11 G94): a partner whose stop keepalive comes is not silent: its body stays (frozen where it stood)
    // round 17 (R1, body_ui_hold=1): nor one whose terminal / cargo-menu keepalive comes (presence::UiHoldsBody)
    const bool rx_ui_hold = g_cfg.body_ui_hold && presence::UiHoldsBody(g_rx_ui_last_ms, now);
    if (!rx_ui_hold) g_rx_ui_silence_logged = g_rx_ui_starve_logged = false;
    if ((BodyPresent() || g_voice.e) && !remote_fresh && !wire::StopFresh(g_rx_stop_ms, now)) {
        if (!rx_ui_hold) {
            RemoveBody("partner silent for 10 s");
        } else if (!g_rx_ui_silence_logged) {
            g_rx_ui_silence_logged = true;
            Log("[sync] the partner is at a terminal or the cargo menu: its body stays where it stood (no silence removal; body_ui_hold=1; "
                "activity %s)",
                wire::ActivityName(g_rx_act.shown));
        }
    }
    // The first-joint wait counts only while positions arrive over a live link (TrySpawn runs).
    if (!remote_fresh || (g_net && g_link_down_since_ms > 0)) g_first_joints_wait_ms = 0;

    double pos[3] = {};
    wire::Quat q;
    const bool echo_ready = g_net || now - g_first_tick_ms > delay;
    psound::Frame sndf;  // partner sounds: where the partner is this tick and the pose play time
    vsync::TickIn vin;   // the partner's vehicle: the same play time as the body
    if (g_local_valid && remote_fresh && echo_ready && g_ring.Sample(now, delay, pos, q)) {
        WorldTransform target{};
        ComposeTransform(pos, q, target);
        if (g_pin) target = g_pin_wt;  // collision tests: the body stands still (its last pose held)
        // The real shared vehicles (section 23.15): while the partner drives one of our real vehicles here, its body sits at
        // that vehicle's transform times the partner's seat (the vehicle moves by its own physics; the body never drifts off it).
        // Riding together (section 24): the partner rides OUR vehicle as its passenger: its body sits at our vehicle times the seat.
        // Carrier ride (carrier_share.hpp): the partner rides one of our floating carriers: its body sits on that carrier times its SEAT.
        else if (!carshare::RiderTarget(&target) && !ride::PassengerTarget(&target)) vdrive::SeatTarget(g_ring.PlayTime(now, delay), &target);
        vin.have_play = true, vin.play_ms = g_ring.PlayTime(now, delay);
        vin.have_body = true, vin.body = target;
        sndf.have_root = true, sndf.root = target;
        sndf.have_play = true, sndf.play_ms = g_ring.PlayTime(now, delay);
        g_last_target[0] = pos[0], g_last_target[1] = pos[1], g_last_target[2] = pos[2];
        g_last_target_valid = true;
        // GitHub issue #3 (newgame_together.hpp): during a New Game together the two games are not in one world until she loads the
        // host's first save (each plays its own opening): no partner body, so no tag and no collision either, on both games.
        static bool s_ngt_apart = false;
        const bool ngt_apart = !ngt::PartnerInSharedWorld();
        if (ngt_apart != s_ngt_apart) {
            s_ngt_apart = ngt_apart;
            Log("[sync] New Game together: %s", ngt_apart ? "the partner plays her own opening (not one world yet): no partner body"
                                                          : "one world again: the partner body may show");
        }
        if (ngt_apart) {
            if (BodyPresent()) RemoveBody("New Game together: not one world yet");
        } else if (!BodyPresent()) {
            TrySpawn(target, now);
        } else if (RealOurs()) {
            if (realbody::GetPhase() == realbody::Phase::live) {
                if (!realbody::Move(target)) {
                    Log("[sync] SetWorldTransform failed on the real body; removing it");
                    RemoveBody("set transform fault");
                    g_next_spawn_ms = now + 5000;
                } else if (now - g_last_remote_ms < 1000 && realbody::StarvedOfFrames(3000) && PeerMovedSinceJoints()) {
                    // Transforms arrive and move but no joint frames: the body would glide in a frozen
                    // pose, so the next body in the chain (the hologram) takes over until joints return.
                    // Issue #1: not while her game is in a system pause (a load) and her character is known: no body then
                    // (the hologram read as "not her character" on the host); TrySpawn brings the real body back after it.
                    // Round 17 (R1, body_ui_hold=1): nor just after her terminal / cargo menu (her first live poses after a sleep
                    // carry no joint frame): the real body waits, it does not become the hologram.
                    if (rx_ui_hold) {
                        if (!g_rx_ui_starve_logged) {
                            g_rx_ui_starve_logged = true;
                            Log("[sync] no joint frames from the partner just after its terminal / cargo menu: the real body waits (not the "
                                "hologram; body_ui_hold=1)");
                        }
                    } else if (presence::NoBodyWhileLoading(g_rx_act, now, g_peer_body.Known())) {
                        Log("[sync] the partner's game is in a system pause (a load) and moves without joint frames: no partner body "
                            "until it ends (not the hologram)");
                        RemoveBody("the partner's game is loading");
                        g_loading_nobody = true;
                        g_next_spawn_ms = now + 250;
                    } else {
                        StarvedFallBack("the partner sends positions but no joint frames (STJ1)", now);
                    }
                } else if (!g_pin) {
                    ST_PERF("realbody::SamplePublish", realbody::SamplePublish(g_ring.PlayTime(now, delay)));  // joints on the transform's timeline
                }
            }
        } else if (holo::GetPhase() == holo::Phase::live) {
            if (!holo::Move(target)) {
                Log("[sync] SetWorldTransform failed on the hologram; removing it");
                RemoveBody("set transform fault");
                g_next_spawn_ms = now + 5000;
            }
        } else if (g_slot.e && !game::TrySetTransform(g_slot.e, target)) {
            Log("[sync] SetWorldTransform faulted on the partner; forgetting it");
            SlotForget(g_slot, "set transform fault");
            g_remote_state = "none";
            g_next_spawn_ms = now + 5000;
        }
        WorldTransform voice_at = target;
        if (g_cfg.voice_sync || hey::Takes()) pvoice::EmitterTransform(BodyEntity(), target, &voice_at);  // the partner's head
        if (g_voice.e && !game::TrySetTransform(g_voice.e, voice_at)) SlotForget(g_voice, "set transform fault");
        DriveVoice(voice_at, now);
    }

    // The partner's vehicle (vehicle_sync.hpp): its copy placed at the same play time as the body, under it.
    // asleep for under 1 s (a menu's first frames) keeps the copy, as the partner body and the gear props do
    vin.local_ok = g_local_valid && (g_local_active || (g_local_asleep_since_ms > 0 && now - g_local_asleep_since_ms < 1000));
    vin.partner_present = BodyPresent();
    vin.pose_age_ms = g_last_remote_ms > 0 ? now - g_last_remote_ms : 1e9;
    vin.local = g_local;
    ST_PERF("vsync::Tick", vsync::Tick(vin, now));
    ST_PERF("vsync::SenderTick", vsync::SenderTick(g_local, now));
    // The real shared vehicles (vehicle_sync=5 with host_save=1; vehicle_share.hpp): after vsync, whose partner vehicle place
    // tells the host's eviction refusal which vehicle the partner rides.
    {
        vshare::TickIn sin;
        sin.local = g_local;
        sin.local_ok = vin.local_ok;
        sin.have_partner = vin.have_body;
        sin.partner = vin.body;
        ST_PERF("vshare::Tick", vshare::Tick(sin, now));
        // shared structures (world_share.hpp): the census, the join check, the mirrors
        {
            wshare::TickIn win;
            win.local = g_local;
            win.local_ok = vin.local_ok;
            win.have_partner = vin.have_body;
            win.partner = vin.body;
            ST_PERF("wshare::Tick", wshare::Tick(win, now));
        }
        // remote driving, ownership and state on them (vehicle_drive.hpp): the partner's inputs at the body's play time
        vdrive::TickIn din;
        din.local = g_local;
        din.local_ok = vin.local_ok;
        din.have_play = vin.have_play;
        din.play_ms = vin.play_ms;
        din.have_partner = vin.have_body;
        din.partner = vin.body;
        ST_PERF("vdrive::Tick", vdrive::Tick(din, now));
        // the save guard (save_guard.hpp): watches the game's saves (before the ride, which reads its hold)
        ST_PERF("saveguard::Tick", saveguard::Tick(g_local, g_local_active, now));
        // riding together (ride_together.hpp): boarding, the carried passenger, the driver's side
        ride::TickIn rin;
        rin.local = g_local;
        rin.local_ok = g_local_valid;
        rin.local_active = g_local_active;
        rin.have_partner = vin.have_body;
        rin.partner = vin.body;
        rin.partner_rx_ms = g_last_remote_ms > 0 ? g_last_remote_ms : -1e18;
        rin.partner_flags = g_rx_flags;
        rin.have_play = vin.have_play;
        rin.play_ms = vin.play_ms;
        ST_PERF("ride::Tick", ride::Tick(rin, now));
        // vehicle hits (partner_tackle.hpp): the partner's vehicle hits our Sam (the game's own attack), the crash hit (D3-3)
        vhit::TickIn hin;
        hin.local = g_local;
        hin.local_ok = g_local_valid;
        hin.local_active = g_local_active;
        ST_PERF("vhit::Tick", vhit::Tick(hin, now));
        // the players' shots (shot_sync.hpp; docs/enemy-sync.md P3a): ours captured and sent, the partner's replayed at the
        // body's play time from its gun
        shots::TickIn shin;
        shin.local = g_local;
        shin.local_ok = g_local_valid && g_local_active;
        shin.body = BodyEntity();
        shin.have_play = vin.have_play;
        shin.play_ms = vin.play_ms;
        shin.net = g_net;
        shin.role = static_cast<std::uint8_t>(g_cfg.role == Role::host ? 1 : g_cfg.role == Role::guest ? 2 : 0);
        ST_PERF("shots::Tick", shots::Tick(shin, now));
        // round 46 (M12 G101, throw_sync.hpp): this game's throwables streamed, the partner's drawn as props along their arc
        throws::TickIn thin;
        thin.local = shin.local;
        thin.local_ok = shin.local_ok;
        thin.net = shin.net;
        thin.role = shin.role;
        ST_PERF("throws::Tick", throws::Tick(thin, now));
        // round 47 (M13 G111, war_gimmicks.hpp): the war sections' gimmicks: her launchers frozen while the host is in the section, the census
        war::TickIn win;
        win.local = shin.local;
        win.local_ok = shin.local_ok;
        win.role = shin.role;
        ST_PERF("war::Tick", war::Tick(win, now));
        // round 17 (R3, actor_index.hpp): the shared registry index, a slice a frame, before its first consumer (enemy sync below)
        ST_PERF("actidx::Tick", actidx::Tick(now, g_local_valid && !game::LoadOrSetup(nullptr, nullptr), scene::PeerHelloKnown() || scene::LaterListens()));
        // enemy sync (enemy_sync.hpp; docs/enemy-sync.md 8): the host's sender, the guest's mirrors; and the P1-0 probe
        esync::TickIn ein;
        ein.local = g_local;
        ein.local_ok = g_local_valid && g_local_active;
        ein.body = shin.body;
        ein.net = g_net;
        ein.role = shin.role;
        ST_PERF("esync::Tick", esync::Tick(ein, now));
        // enemy sync P2 (enemy_combat.hpp; docs/enemy-sync.md 9): her hits on the host's enemies, their outcomes
        ecombat::TickIn cin;
        cin.local = ein.local;
        cin.local_ok = ein.local_ok;
        cin.body = ein.body;
        cin.net = ein.net;
        cin.role = ein.role;
        ST_PERF("ecombat::Tick", ecombat::Tick(cin, now));
        ST_PERF("l1probe::Tick", l1probe::Tick(cin, now));  // round 27 M1 (enemy_l1_probe.hpp): the L1 probe, hidden runs; its release's second step
        ST_PERF("etarget::Tick", etarget::Tick(cin, now));  // round 27 M2 / M3 (enemy_target.hpp): the partner stimulus, SPV1, the target pick (keys default off)
        ST_PERF("ephit::Tick", ephit::Tick(cin, now));    // round 28 P1 (enemy_phit.hpp): the attack probe's body record, ring drain and watch (key default off)
        ST_PERF("ff::Tick", ff::Tick(cin, now));       // friendly fire (friendly_fire.hpp): the capture target, FHIT sends, the applies on our Sam
        ST_PERF("truckv3::Tick", truckv3::Tick(now));  // round 28 P2 (truck_v3.hpp): the get-off ring drained, the watch (vehicle_truck_probe=1 only)
    }

    // Player collision (partner_collision.hpp): only the partner slot's real body, never the
    // hologram or the self view's body.
    {
        Entity* real = RealOurs() && CurrentBody() == PartnerBody::real && realbody::GetPhase() == realbody::Phase::live
                           ? realbody::LiveEntity()
                           : nullptr;
        collision::Tick(g_local, g_local_active && g_local_valid, real, g_rx_in_vehicle, g_last_remote_ms > 0 ? now - g_last_remote_ms : 1e9,
                        now);
        // The Fun modes (fun.hpp): the host's rule, the players' states, the rope and the rest. Nothing without a fun_ key on the host
        fun::TickIn fin;
        fin.sam = g_local;
        fin.sam_ok = g_local_active && g_local_valid;
        fin.pos[0] = g_local_wt.pos.x, fin.pos[1] = g_local_wt.pos.y, fin.pos[2] = g_local_wt.pos.z;
        fin.partner = real;
        fin.net = g_net;
        fin.host = g_cfg.role == Role::host;
        fin.now_ms = now;
        roster::Tick(now);  // more than two players: who is there and in which order (player_roster.hpp)
        ST_PERF("fun::Tick", fun::Tick(fin));
    }

    // Gear (partner_gear.hpp): our gear read, the partner's and the self view's props kept on their bodies.
    ST_PERF("gear::Tick", gear::Tick(g_local, g_local_active && g_local_valid, now));

    // Round 48 (M14 G129, npc_double.hpp): a story NPC of the partner's character near the partner body (the porter body meanwhile;
    // FollowPeerCharacter respawns the body on the guard's change next tick)
    npcdouble::NoteOurs(holo::LastRealized());  // a hologram stand-in (refused ones too) is ours, never a double
    if (CurrentBody() == PartnerBody::real) {
        const bodies::PartnerChoice c = bodies::ChoosePartner(g_cfg.partner_character.c_str(), g_peer_body.Known(), g_peer_body.Shown());
        ST_PERF("npcdouble::Tick", npcdouble::Tick(RealOurs() ? realbody::LiveEntity() : nullptr, c.body, now));
    }

    // Name tags (nametags.hpp): the partner's name above their head, our own name to the link.
    ST_PERF("ExtraTick", ExtraTick(now));  // more than two players: the others (their tags go with the first partner's)
    ST_PERF("nametags::Tick", nametags::Tick(g_local, g_local_active && g_local_valid, BodyEntity(), remote_fresh, now));
    // Round 30 BT S1 (bt_markers.hpp): the partner's BT trouble as small marks, under the same gates.
    ST_PERF("btmarks::Tick", btmarks::Tick(g_local, g_local_active && g_local_valid, BodyEntity(), remote_fresh, now));

    // Partner voice (partner_voice.hpp, voice_sync=1): our talks out (STS1), the partner's played on the talking entity.
    {
        pvoice::Frame vf;
        vf.local = g_local;
        vf.local_ok = g_local_active && g_local_valid;
        vf.body = BodyEntity();
        vf.emitter = g_voice.e ? g_voice.e : (CurrentBody() == PartnerBody::echo ? vf.body : nullptr);
        vf.net = g_net;
        ST_PERF("pvoice::Tick", pvoice::Tick(vf, now));
        ST_PERF("hey::Tick", hey::Tick(vf, now));  // round 42: the 'Hey' call, this player's out and the partner's played on the same talking entity
    }
    ST_PERF("likes::Tick", likes::Tick(g_local, g_local_active && g_local_valid, now));  // round 48 (M14 G123): the guest's likes out, shown on the host
    ST_PERF("plook::Tick", plook::Tick(g_local, g_local_active && g_local_valid, now));  // round 48 (M14 G120 / G128): our look out, the partner's on its body
    ST_PERF("setmatch::Tick", setmatch::Tick(g_local, g_local_active && g_local_valid, now));  // round 48 (M14 G126): our difficulty out, compared with the partner's

    // Partner sounds (partner_sound.hpp, sound_sync=1): the partner's sound events posted at the pose play time on our
    // emitters at the body's joints; our own drained (they went out with the pose above).
    sndf.local = g_local;
    sndf.local_ok = g_local_active && g_local_valid;
    sndf.body = BodyEntity();
    sndf.net = g_net;
    ST_PERF("psound::Tick", psound::Tick(sndf, now));


    // One-shot diagnostics: did the partner stay where we put it, and is Sam fine?
    if (g_proxy_check_ms > 0 && now >= g_proxy_check_ms) {
        g_proxy_check_ms = 0;
        if (Entity* body = BodyEntity()) {
            WorldTransform pw{};
            game::TryGetTransform(body, &pw);
            Log("[sync] partner +1s (%s): flags=0x%llX at (%.2f, %.2f, %.2f) target (%.2f, %.2f, %.2f); Sam flags=0x%llX",
                PartnerBodyName(CurrentBody()), static_cast<unsigned long long>(Flags(body)), pw.pos.x, pw.pos.y, pw.pos.z,
                g_last_target[0], g_last_target[1], g_last_target[2], static_cast<unsigned long long>(Flags(g_local)));
            if (!holo::Describe("partner +1s")) partner::DescribeEntity(body, "partner +1s");
        }
    }

    if (g_cfg.verbose && now >= g_next_trace_ms) {
        g_next_trace_ms = now + 2000;
        Entity* body = BodyEntity();
        Log("[sync] trace local=(%.2f, %.2f, %.2f) awake=%d flags=0x%llX speed=%.2f partner=%p (%s/%s) partner_flags=0x%llX "
            "state=%s",
            g_local_wt.pos.x, g_local_wt.pos.y, g_local_wt.pos.z, g_local_active ? 1 : 0,
            static_cast<unsigned long long>(g_local ? Flags(g_local) : 0), g_speed, body, PartnerBodyName(CurrentBody()),
            holo::PhaseName(), static_cast<unsigned long long>(body ? Flags(body) : 0), g_remote_state);
    }

    LogTraffic(now);
    Hotkeys(now);
    PublishStatus(now);
    ST_PERF("audioprobe::Tick", audioprobe::Tick(g_local, now));  // audio_probe=1 only: drains the probe rings (docs/audio-research.md section 9)
    ST_PERF("odra::Tick", odra::Tick(g_local, now));        // odradek_probe=1 only: the local inventory, the request timeouts, the "[odra]" lines
    ST_PERF("bosssync::Tick", bosssync::Tick(now));
    ST_PERF("bossshare::Tick", bossshare::Tick(now));            // round 35 S1: the shared Cliff (the host's SBS1 and her hits' applies; the guest's frozen copy)             // round 34 F / G: the boss census, BST1, the modes, the guest's banner, the buff's scales
    ST_PERF("bpuppet::Tick", bpuppet::Tick(now, g_local, g_local_active));  // round 35 puppet Build 1: nothing until boss_puppet 1 (the solo loopback puppet)
    ST_PERF("bossprobe::Tick", bossprobe::Tick(now, g_local));   // round 34 P0a, boss_probe=1 only: the site summaries, the boss vitals, the gs bits ("[boss]" lines)
    ST_PERF("bosswatch::Tick", bosswatch::Tick(now));            // round 34 H (boss_watch=1): the 1 Hz watchdog in a section or with a boss known, its fallbacks
    ST_PERF("selfvoice::Tick", selfvoice::Tick(g_local, now));   // self_voice muting only: publishes the local player and the menu figure, logs counts
    ST_PERF("coop::Tick", coop::Tick(now));     // host_save=1 only: the host-held save session (docs/coop-session.md)
    ST_PERF("visit::Tick", visit::Tick(now));    // friendly visits (visits=1 / visit=1 only): the host's and the visitor's controllers (visit.hpp)
    ST_PERF("scene::Tick", scene::Tick(now, g_local));  // round 32 B, every mode: the cutscene presence, the guest's hold, the "scene" probe (scene_sync.hpp)
    ST_PERF("orders::Tick", orders::Tick(now, g_local));  // round 39 G40: the host's orders over ORD1, the guest's log, follow and holds (order_relay.hpp)
    ST_PERF("content::Tick", content::Tick(now));          // round 47 (M13 G112 + G113): the story content / rematch watch, the host's post-game return (section_content.hpp)
    ST_PERF("pmap::Tick", pmap::Tick(now, g_local));    // round 41 G59: the host on the guest's map (one native user marker; partner_map.hpp)
    ST_PERF("ping::Tick", ping::Tick(now, g_local));    // round 41 G60: pings, a new map marker to the partner (her native marker / his info log; ping_relay.hpp)
    ST_PERF("farapart::Tick", farapart::Tick(now, g_local));  // round 41 G61: the host far away / back in range (her info log; vshare::Regroup on the return; far_apart.hpp)
    ST_PERF("subrelay::Tick", subrelay::Tick(now));         // round 39 G48: the host's subtitle lines over SUB1, shown in the guest's own subtitles (sub_relay.hpp)
    ST_PERF("ordertimers::Tick", ordertimers::Tick(now));      // round 39 G46: the order timers' lines, the guest's hold snapshot and her timer sync (order_timers.hpp)
    ST_PERF("cargostrip::Tick", cargostrip::Tick(now));       // round 40 G50: her copy of the host's order cargo after each load (cargo_strip.hpp)
    ST_PERF("guestkit::Tick", guestkit::Tick(now));         // round 42 G62: her own kit across loads of the host's save, after G50's strip (guest_kit.hpp)
    ST_PERF("guestcos::Tick", guestcos::Tick(now));         // GitHub issue #29: her own cosmetics across loads of the host's save (guest_cosmetics.hpp)
    ST_PERF("gstate::Tick", gstate::Tick(now));           // round 50 (r14): the guest's saved state on the host's machine (guest_state.hpp)
    ST_PERF("ledger::Tick", ledger::Tick(now));           // round 42 G63: the host pays for what the guest spends (res_ledger.hpp)
    ST_PERF("bbstate::Tick", bbstate::Tick(now, g_local));  // round 42 G64: this game's BB to the partner, the partner's on its pod prop (bb_state.hpp)
    ST_PERF("wcargo::Tick", wcargo::Tick(now));            // round 43 G68: cargo on the ground to the partner, the partner's as props, the host's table
    ST_PERF("handover::Tick", handover::Tick(now));          // round 43 G69: the host's pieces granted to the guest, her proxies of them
    ST_PERF("delivery::Tick", delivery::Tick(now));          // round 43 G67: her deliveries of his pieces, his deliveries of them in his world
    ST_PERF("vcargo::Tick", vcargo::Tick(now));            // round 43 G71: the host's cargo in shared vehicles (his census, her cleared copy and props)
    ST_PERF("mtheft::Tick", mtheft::Tick(now));            // round 43 G73: a MULE's grab at her (the host's theft step), the MULE guard's log line (the guest)
    ST_PERF("botshare::Tick", botshare::Tick(now));          // round 44 G75: the host's BOT1; the guest's hold, dispatch refusal and mirrors
    ST_PERF("carshare::Tick", carshare::Tick(now));          // round 44 G76: the floating carriers (census, claims, the owner's CAR1, mirrors)
    ST_PERF("vbattery::Tick", vbattery::Tick(now));          // round 44 G83: the VOWN owner's battery (VBT1)
    ST_PERF("garage::Tick", garage::Tick(now));            // round 44 G82: the parking census (PARK), her store guard's sharing flag
    ST_PERF("storylock::Tick", storylock::Tick(now));        // round 39 G41: the guest lock's relay lines and checks, her terminal note (story_lock.hpp)
    ST_PERF("moviefollow::Tick", moviefollow::Tick(now));      // GitHub issue #2 extra D3: the host's private-room flashbacks in her own room (movie_follow.hpp); dev_flashback's watch
    ST_PERF("movefade::Tick", movefade::Tick(now));         // GitHub issue #27: the fade in after an automatic move's cover (move_fade.hpp)
    ST_PERF("missionwatch::Tick", missionwatch::Tick(now));     // round 39 G45: the mission steps' lines, the host's NODE, the guest's hold state (mission_watch.hpp)
    ST_PERF("texshare::Tick", texshare::Tick(now, coop::WorldReady(nullptr) || (!coop::Active() && g_local_valid)));  // Fragile's edited textures over the link (texture_share.hpp)
    if (coop::PlainNoticeWanted()) {   // host_save=0 for a host / guest: the features it costs (round 40: the log and the F9 menu header; no banner)
        char off[200];
        FeaturesOff(off, sizeof(off));
        ST_PERF("coop::NoticeTick", coop::NoticeTick(off, g_local_valid, now));
    }
    ST_PERF("debug::OnTick", debug::OnTick(now));  // debug-menu actions + snapshot (game thread)
    ST_PERF("nativeui::Tick", nativeui::Tick(now));  // round 40: the queued notices to the game's info log, one a tick at most (native_ui.hpp)
}
// Round 17 (R3, perf_cost.hpp): the whole tick timed (and each module call in it, ST_PERF), the '[perf]' lines every minute.
void Tick() noexcept {
    const double t0 = perfcost::NowUs();
    TickBody();
    perfcost::TickDone(t0, link::NowMsPrecise(), g_local_valid && g_local_active && !game::LoadOrSetup(nullptr, nullptr));
}

// ------------------------------------------------------------------ debug menu
namespace {
template <std::size_t N>
void CopyText(char (&dst)[N], const char* src) {
    std::strncpy(dst, src ? src : "", N - 1);
    dst[N - 1] = 0;
}
}  // namespace

void FillDebugSnapshot(debug::Snapshot& s) noexcept {
    const double now = link::NowMsPrecise();
    s.net = g_net;
    if (g_net) {
        const link::Info li = link::GetInfo();
        CopyText(s.link_state, li.state);
        CopyText(s.transport, li.transport);
        CopyText(s.route, li.route);
        CopyText(s.peer, li.peer);
        CopyText(s.reason, li.reason);
        s.rtt_ms = li.rtt_ms;
        s.rx = li.rx_frames;
        s.tx = li.tx_frames;
    } else {
        CopyText(s.link_state, g_cfg.role == Role::solo ? "solo (no network)" : "echo (local)");
    }
    s.local_present = g_local != nullptr;
    s.local_valid = g_local_valid;
    s.local_awake = g_local_active;
    s.local_entity = reinterpret_cast<std::uintptr_t>(g_local);
    s.local_flags = g_local ? Flags(g_local) : 0;
    if (g_local_valid) {
        s.local_pos[0] = g_local_wt.pos.x, s.local_pos[1] = g_local_wt.pos.y, s.local_pos[2] = g_local_wt.pos.z;
        std::memcpy(s.local_rot, g_local_wt.rot.m, sizeof(s.local_rot));
    }
    s.speed = g_speed;

    Entity* body = BodyEntity();
    s.partner_entity = reinterpret_cast<std::uintptr_t>(body);
    s.partner_voice_entity =
        reinterpret_cast<std::uintptr_t>(g_voice.e ? g_voice.e : (CurrentBody() == PartnerBody::echo ? body : nullptr));
    CopyText(s.partner_state, g_remote_state);
    char src[sizeof(s.partner_source)] = {};
    if (CurrentBody() == PartnerBody::real && realbody::CurrentBody())
        std::snprintf(src, sizeof(src), "real %s", realbody::CurrentBody()->key);
    else if (CurrentBody() == PartnerBody::holo && holo::CurrentHash())
        std::snprintf(src, sizeof(src), "holo %08X", holo::CurrentHash());
    else if (CurrentBody() == PartnerBody::marker && g_slot.src.res)
        std::snprintf(src, sizeof(src), "marker #%d", g_slot.src.index);
    else
        std::snprintf(src, sizeof(src), "%s", PartnerBodyName(CurrentBody()));
    CopyText(s.partner_source, src);
    s.partner_flags = body ? Flags(body) : 0;
    if (body) {
        WorldTransform pw{};
        if (game::TryGetTransform(body, &pw)) {
            s.partner_pos_valid = true;
            s.partner_pos[0] = pw.pos.x, s.partner_pos[1] = pw.pos.y, s.partner_pos[2] = pw.pos.z;
        }
    }
    s.spawn_disabled = g_spawn_disabled;
    s.spawn_held = g_spawn_held;
    s.remote_fresh = g_last_remote_ms > 0 && now - g_last_remote_ms < 10000;
    s.remote_age_ms = g_last_remote_ms > 0 ? now - g_last_remote_ms : -1;

    s.echo_delay_s = g_cfg.echo_delay_s;
    s.echo_offset_m = g_cfg.echo_offset_m;
    s.interp_delay_ms = g_cfg.interp_delay_ms;
    s.send_hz = g_cfg.send_hz;
    s.verbose = g_cfg.verbose;
    s.tick_hz = g_tick_hz;
    s.ticks = g_frames;
}

void DebugRespawnPartner() noexcept { RespawnPartnerNow(link::NowMsPrecise(), "debug menu"); }

bool DebugRemovePartner() noexcept {
    const bool had = BodyPresent();
    RemoveBody("debug menu");
    g_spawn_held = true;
    return had;
}

void ForceCutscene(double ms, const char* why) noexcept {
    // D5 i: the self view's rule at once (realbody), then this screen's partner body hidden in the same frame (cut_follow runs
    // after this frame's Tick, right after it moved Sam or started the network)
    realbody::ForceCutscene(ms, why);
    const double now = link::NowMsPrecise();
    LocalCutUpdate(now, OwnNotSam(), PartnerNotSam());
    CutHideTick(now);
}

bool DebugSetPartnerVisible(bool visible) noexcept {
    if (holo::LiveEntity()) return holo::SetShown(visible);
    if (!SlotAlive(g_slot)) return false;
    return partner::SetVisible(g_slot.e, visible);
}

void DebugSetEchoTuning(float delay_s, float offset_m) noexcept {
    if (delay_s < 0.1f) delay_s = 0.1f;
    if (delay_s > 15.0f) delay_s = 15.0f;  // the pose ring holds > 15 s at 30 Hz
    if (offset_m < -50.0f) offset_m = -50.0f;
    if (offset_m > 50.0f) offset_m = 50.0f;
    g_cfg.echo_delay_s = delay_s;
    g_cfg.echo_offset_m = offset_m;
}

void DebugSetVerbose(bool on) noexcept { g_cfg.verbose = on; }

void DebugLogPositions() noexcept { LogPositionsNow(); }

bool DebugLogPartner() noexcept {
    if (holo::Describe("debug menu")) return true;
    if (Entity* r = RealOurs() ? realbody::LiveEntity() : nullptr) {
        partner::DescribeEntity(r, "debug menu (real body)");
        return true;
    }
    if (!SlotAlive(g_slot)) return false;
    partner::DescribeEntity(g_slot.e, "debug menu");
    return true;
}

bool DebugPinPartner(double dist_m, double dz_m, char* msg, std::size_t cap, bool away) noexcept {
    if (!(dist_m > 0)) {
        g_pin = false;
        Log("[sync] partner unpinned: it follows the stream again");
        if (msg && cap) std::snprintf(msg, cap, "partner unpinned");
        return true;
    }
    // Along the camera's forward (where the pad's forward walks Sam), else his last walking direction.
    double dir[2] = {g_move_dir[0], g_move_dir[1]};
    const bool camera = nametags::CameraForward(g_local, dir);
    const double dl = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1]);
    if (!g_local_valid || dl < 0.5 || dist_m > 50 || !(dz_m >= -10 && dz_m <= 10)) {
        if (msg && cap) std::snprintf(msg, cap, "pin: no local player, no direction, more than 50 m, or a height offset outside -10..10 m");
        return false;
    }
    WorldTransform w = g_local_wt;
    w.pos.x += dir[0] * dist_m;
    w.pos.y += dir[1] * dist_m;
    w.pos.z += dz_m;
    // Turned 180 degrees about the up axis (Sam is upright): it faces back towards him. `away`: Sam's
    // own heading (its back to him and the camera: back shots).
    if (!away)
        for (int r = 0; r < 2; ++r)
            for (int c = 0; c < 3; ++c) w.rot.m[r][c] = -w.rot.m[r][c];
    g_pin_wt = w;
    g_pin = true;
    Log("[sync] partner pinned %.2f m ahead of Sam (%+.2f m height) along the %s (%.3f, %.3f), %s: at (%.3f, %.3f, %.3f)", dist_m, dz_m,
        camera ? "camera's forward" : "last walking direction", dir[0], dir[1], away ? "its back to him" : "facing him", w.pos.x, w.pos.y, w.pos.z);
    if (msg && cap) std::snprintf(msg, cap, "partner pinned %.2f m ahead", dist_m);
    return true;
}

bool DebugPartnerPosition(double (&out)[3]) noexcept {
    if (Entity* body = BodyEntity()) {
        WorldTransform pw{};
        if (game::TryGetTransform(body, &pw)) {
            out[0] = pw.pos.x, out[1] = pw.pos.y, out[2] = pw.pos.z;
            return true;
        }
    }
    if (g_last_target_valid) {
        out[0] = g_last_target[0], out[1] = g_last_target[1], out[2] = g_last_target[2];
        return true;
    }
    return false;
}

bool PartnerStopped(double* last_rx_ms, double* since_ms) noexcept {
    const double now = link::NowMsPrecise();
    if (last_rx_ms) *last_rx_ms = g_rx_stop_ms;
    if (since_ms) *since_ms = g_rx_stop_since_ms;
    return g_net && wire::StopFresh(g_rx_stop_ms, now);
}
bool LocalStopped() noexcept { return g_local_stop; }

// Round 17 (shared helpers for R1 / R2, game thread).
wire::Activity LocalActivity(double* since_ms, double* menu_end_ms) noexcept {
    if (since_ms) *since_ms = g_local_act_since_ms;
    if (menu_end_ms) *menu_end_ms = g_local_menu_end_ms;
    return g_local_act;
}
bool LocalAwake() noexcept { return g_local_active; }
double LocalAsleepSinceMs() noexcept { return g_local_asleep_since_ms; }
wire::Activity PartnerActivity(double* since_ms, double* last_rx_ms, double* menu_end_ms) noexcept {
    if (since_ms) *since_ms = g_rx_act.since;
    if (last_rx_ms) *last_rx_ms = g_rx_act.last_rx;
    if (menu_end_ms) *menu_end_ms = g_rx_menu_end_ms;
    return g_rx_act.shown;
}
bool PartnerPosePlace(double (&p)[3], double max_age_ms) noexcept {
    const double now = link::NowMsPrecise();
    if (!g_last_target_valid || g_last_remote_ms <= 0 || now - g_last_remote_ms >= max_age_ms) return false;
    p[0] = g_last_target[0], p[1] = g_last_target[1], p[2] = g_last_target[2];
    return true;
}

// Round 13 (docs/debug-actions.md "Body chain"): 0 the status line; hidden runs or dev tools: 1 <real n> [holo n, default 3] the
// next loads end as a load timeout; 2 <ms> our poses say stopped (system pause) and carry no joint frames; 3 the partner's
// character forgotten as a new link session does (the body removed); 5 <ms> this game counts as stopped for the partner body;
// round 17 (R1): 7 the partner body removed and loaded again at once, its realize held until our Sam is asleep (at most 10 s).
bool BodyChainCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept {
    const double now = link::NowMsPrecise();
    const int op = static_cast<int>(v[0]);
    if (op != 0 && !(automation::Enabled() || g_cfg.dev_tools)) return std::snprintf(msg, cap, "body_chain %d: hidden runs or dev tools only", op), false;
    switch (op) {
        case 0: {
            char real[160], hol[160];
            realbody::RefusalText(real, sizeof(real));
            holo::RefusalText(hol, sizeof(hol));
            bodychain::ClimbIn in;
            in.recover = g_cfg.body_recover;
            in.body_real = CurrentBody() == PartnerBody::real;
            in.starved = g_starved_fallback;
            in.known = g_peer_body.Known();
            in.joints_age_ms = g_last_joints_ms > 0 ? now - g_last_joints_ms : 1e9;
            in.local_stop = BodyStopNow(now);
            in.local_active = g_local_active;
            in.available = realbody::Available();
            in.loading = holo::GetPhase() == holo::Phase::loading || (RealOurs() && realbody::GetPhase() == realbody::Phase::loading);
            const char* block = bodychain::ClimbBlock(in);
            Log("[sync] body chain: body '%s' (pos %u of %u%s), present %d, state %s; last fallback: %s; starved %d; climb: tries %u, "
                "next in %.1f s, total %u, %s; %s; %s; this game stopped %d; partner stopped %d (activity %s), character %s; keys "
                "body_wait_stopped=%d body_pause_defer=%d body_recover=%d body_ui_hold=%d",
                PartnerBodyName(CurrentBody()), g_chain_pos, g_chain_len, g_chain_exhausted ? ", exhausted" : "", BodyPresent() ? 1 : 0,
                g_remote_state, g_fallback_why[0] ? g_fallback_why : "none", g_starved_fallback ? 1 : 0, g_climb.tries,
                g_climb.next_ms > 0 ? (g_climb.next_ms - now) / 1000.0 : -1.0, g_climb.total, block ? block : "may climb", real, hol,
                BodyStopNow(now) ? 1 : 0, wire::StopFresh(g_rx_stop_ms, now) ? 1 : 0, wire::ActivityName(g_rx_act.shown),
                g_peer_body.Known() ? "known" : "not known", g_cfg.body_wait_stopped ? 1 : 0, g_cfg.body_pause_defer ? 1 : 0,
                g_cfg.body_recover ? 1 : 0, g_cfg.body_ui_hold ? 1 : 0);
            std::snprintf(msg, cap, "body chain: '%s', climb %s", PartnerBodyName(CurrentBody()), block ? block : "may climb");
            return true;
        }
        case 1: {
            const unsigned rn = v[1] > 0 ? static_cast<unsigned>(v[1]) : 0, hn = v[2] > 0 ? static_cast<unsigned>(v[2]) : (v[1] > 0 ? 3u : 0u);
            realbody::TestFailLoads(rn);
            holo::TestFailLoads(hn);
            Log("[sync] body chain test: the next %u real and %u hologram partner loads end as a load timeout (body_chain 1)", rn, hn);
            std::snprintf(msg, cap, "body_chain 1: real %u, holo %u", rn, hn);
            return true;
        }
        case 2: {
            const double ms = v[1] > 0 ? v[1] : 0;
            g_test_stop_until_ms = ms > 0 ? now + ms : 0;
            Log("[sync] body chain test: our poses say stopped (system pause) with no joint frames for %.1f s (body_chain 2)", ms / 1000.0);
            std::snprintf(msg, cap, "body_chain 2: %.0f ms", ms);
            return true;
        }
        case 3: {
            Log("[sync] body chain test: the partner's character forgotten as at a new link session (body_chain 3; was %s)",
                g_peer_body.Known() ? "known" : "not known");
            g_peer_body.Reset();
            g_peer_word_id.store(0);
            realbody::ResetFrames();
            g_first_joints_wait_ms = 0;
            g_loading_nobody = false;
            g_wait_stopped_logged = false;
            if (BodyPresent()) RemoveBody("test: the partner's character forgotten");
            g_next_spawn_ms = now;
            std::snprintf(msg, cap, "body_chain 3: done");
            return true;
        }
        case 5: {
            const double ms = v[1] > 0 ? v[1] : 0;
            g_test_local_stop_until_ms = ms > 0 ? now + ms : 0;
            Log("[sync] body chain test: this game counts as stopped for the partner body for %.1f s (body_chain 5; the game itself runs)",
                ms / 1000.0);
            std::snprintf(msg, cap, "body_chain 5: %.0f ms", ms);
            return true;
        }
        case 7: {
            // Round 17 (R1): a deterministic stand-in for the race of a partner load started on a wake-up inside a terminal UI and
            // realized after our Sam fell asleep again: the load starts now (Sam up and playing: the body_ui_hold gates pass) and
            // realbody holds the processing of its realize until our Sam is asleep (the caller opens a terminal UI) or 10 s
            if (CurrentBody() != PartnerBody::real || !realbody::Available())
                return std::snprintf(msg, cap, "body_chain 7: the partner body is not at 'real' (or the real body is unavailable)"), false;
            Log("[sync] body chain test: the next partner load is realized only once our Sam is asleep (body_chain 7, at most 10 s)");
            if (BodyPresent()) RemoveBody("test: body_chain 7");
            realbody::TestHoldRealize(now + 10000);
            g_next_spawn_ms = now;
            std::snprintf(msg, cap, "body_chain 7: armed");
            return true;
        }
        default:
            std::snprintf(msg, cap, "body_chain: 0 status, 1 <real n> [holo n], 2 <ms>, 3, 5 <ms>, 7");
            return false;
    }
}
bool PartnerRoomVisit(bool* in, unsigned* visits, double* since_ms) noexcept {
    if (!g_net || g_room_visit.visits == 0) return false;
    if (in) *in = g_room_visit.in;
    if (visits) *visits = g_room_visit.visits;
    if (since_ms) *since_ms = g_room_visit.since;
    return true;
}
double PartnerRoomLeftMs() noexcept { return g_room_left_ms; }

bool PartnerNewestPose(double (&pos)[3], float* yaw, bool* riding, double* rx_ms) noexcept {
    if (!g_net || g_rx_ms <= 0) return false;
    pos[0] = g_rx_pos[0], pos[1] = g_rx_pos[1], pos[2] = g_rx_pos[2];
    if (yaw) {
        float m[3][3];
        wire::MatrixFromQuat(g_rx_rot, m);
        *yaw = scenerules::YawOfRows(m);
    }
    if (riding) *riding = g_rx_in_vehicle;
    if (rx_ms) *rx_ms = g_rx_ms;
    return true;
}

}  // namespace st::sync

// The players past the first partner (extra_bodies.hpp).
namespace st::extras {

game::Entity* Body(unsigned p) noexcept {
    if (!p || p >= players::kMaxPlayers || sync::g_x[p].shown != players::Show::yes) return nullptr;
    return realbody::ExtraEntity(p);
}
bool Place(unsigned p, double (&pos)[3], double* age_ms) noexcept {
    if (!p || p >= players::kMaxPlayers || sync::g_x[p].last_live_ms <= 0) return false;
    for (int k = 0; k < 3; ++k) pos[k] = sync::g_x[p].pos[k];
    if (age_ms) *age_ms = link::NowMsPrecise() - sync::g_x[p].last_live_ms;
    return true;
}
bool PlaceOfSlot(unsigned slot, double (&pos)[3]) noexcept {
    if (slot == 0) return sync::PartnerPosePlace(pos, players::kStaleMs);
    double at[3] = {}, age = 0;
    if (!Place(slot + 1, at, &age) || age > players::kStaleMs) return false;
    for (int k = 0; k < 3; ++k) pos[k] = at[k];
    return true;
}
void OnBodyGoing(void (*fn)(unsigned p, game::Entity* e)) noexcept {
    if (!fn) return;
    for (auto*& slot : sync::g_x_going) {
        if (slot == fn) return;
        if (slot) continue;
        slot = fn;
        realbody::SetExtraGoing(&sync::ExtraGoing);
        return;
    }
    Log("[players] OnBodyGoing: no room for another module (at most %u)", sync::kGoingMax);
}

}  // namespace st::extras
