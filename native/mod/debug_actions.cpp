// Debug-menu action queue, action registry/handlers and the status snapshot.
// See debug_actions.hpp for the threading contract.
#include "debug_actions.hpp"

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <utility>
#include <cstring>

#include "dev_tools.hpp"
#include "boss_probe.hpp"
#include "boss_puppet.hpp"
#include "boss_share.hpp"
#include "bt_sync.hpp"
#include "crash_dump.hpp"
#include "steam_selftest.hpp"
#include "visit.hpp"
#include "actor_census.hpp"
#include "enemy_census.hpp"
#include "enemy_combat.hpp"
#include "enemy_l1_probe.hpp"
#include "truck_v3.hpp"
#include "enemy_target.hpp"
#include "odradek_sync.hpp"
#include "enemy_sync.hpp"
#include "shot_sync.hpp"
#include "log.hpp"
#include "player_sync.hpp"
#include "partner_tackle.hpp"
#include "ride_together.hpp"
#include "movie_follow.hpp"
#include "friendly_fire.hpp"
#include "fun.hpp"
#include "tether.hpp"
#include "rope_view.hpp"
#include "split_pads.hpp"
#include "cut_follow.hpp"
#include "move_fade.hpp"
#include "save_guard.hpp"
#include "story_jump.hpp"
#include "story_state.hpp"
#include "scene_sync.hpp"
#include "mission_watch.hpp"
#include "native_ui.hpp"
#include "order_relay.hpp"
#include "cargo_strip.hpp"
#include "guest_cosmetics.hpp"
#include "guest_state.hpp"
#include "guest_kit.hpp"
#include "res_ledger.hpp"
#include "bb_state.hpp"
#include "hey_relay.hpp"
#include "like_relay.hpp"
#include "partner_look.hpp"
#include "settings_match.hpp"
#include "npc_double.hpp"
#include "throw_sync.hpp"
#include "war_gimmicks.hpp"
#include "section_content.hpp"
#include "bt_catlink.hpp"
#include "bt_sense.hpp"
#include "world_cargo.hpp"
#include "handover.hpp"
#include "delivery.hpp"
#include "store_guard.hpp"
#include "vehicle_cargo.hpp"
#include "mule_theft.hpp"
#include "bot_share.hpp"
#include "carrier_share.hpp"
#include "vehicle_battery.hpp"
#include "garage_share.hpp"
#include "partner_map.hpp"
#include "ping_relay.hpp"
#include "far_apart.hpp"
#include "sub_relay.hpp"
#include "order_timers.hpp"
#include "coop_session.hpp"
#include "player_tab_rules.hpp"
#include "perf_cost.hpp"

namespace st::debug {
namespace {

// ------------------------------------------------------------------ locks
struct SrwGuard {
    explicit SrwGuard(SRWLOCK& l) : lock(l) { AcquireSRWLockExclusive(&lock); }
    ~SrwGuard() { ReleaseSRWLockExclusive(&lock); }
    SrwGuard(const SrwGuard&) = delete;
    SrwGuard& operator=(const SrwGuard&) = delete;
    SRWLOCK& lock;
};

template <std::size_t N>
void Copy(char (&dst)[N], const char* src) noexcept {
    if (!src) src = "";
    std::strncpy(dst, src, N - 1);
    dst[N - 1] = 0;
}

// ------------------------------------------------------------------ handlers
// Game thread only. Each writes a short human message; false = failed/refused.
bool DoRespawn(const Request&, char* msg, std::size_t cap) {
    sync::DebugRespawnPartner();
    std::snprintf(msg, cap, "partner respawn requested");
    return true;
}
bool DoRemove(const Request&, char* msg, std::size_t cap) {
    const bool had = sync::DebugRemovePartner();
    std::snprintf(msg, cap, had ? "partner removed; spawning held until Respawn" : "no partner; spawning held until Respawn");
    return true;
}
bool DoShow(const Request&, char* msg, std::size_t cap) {
    const bool ok = sync::DebugSetPartnerVisible(true);
    std::snprintf(msg, cap, ok ? "partner shown" : "no live partner (or SetVisible unavailable)");
    return ok;
}
bool DoHide(const Request&, char* msg, std::size_t cap) {
    const bool ok = sync::DebugSetPartnerVisible(false);
    std::snprintf(msg, cap, ok ? "partner hidden" : "no live partner (or SetVisible unavailable)");
    return ok;
}
bool DoEchoTuning(const Request& r, char* msg, std::size_t cap) {
    sync::DebugSetEchoTuning(r.f[0], r.f[1]);
    std::snprintf(msg, cap, "echo delay %.2f s, offset %.2f m", r.f[0], r.f[1]);
    return true;
}
bool DoVerbose(const Request& r, char* msg, std::size_t cap) {
    sync::DebugSetVerbose(r.flag);
    std::snprintf(msg, cap, "verbose logging %s", r.flag ? "on" : "off");
    return true;
}
bool DoLogPositions(const Request&, char* msg, std::size_t cap) {
    sync::DebugLogPositions();
    std::snprintf(msg, cap, "positions written to the log");
    return true;
}
bool DoLogPartner(const Request&, char* msg, std::size_t cap) {
    const bool ok = sync::DebugLogPartner();
    std::snprintf(msg, cap, ok ? "partner details written to the log" : "no live partner");
    return ok;
}
bool DoLogStatus(const Request&, char* msg, std::size_t cap) {
    Snapshot s = GetSnapshot();
    s.heal_off = PlayerRowOff(Action::heal);  // round 42 G66: now, not the published copy (up to 0.5 s old)
    s.time_off = PlayerRowOff(Action::set_time_of_day);
    Log("[debug] status: role=%s state=%s link=%s/%s/%s peer=%s rtt=%u rx=%llu tx=%llu", s.role, s.mod_state, s.link_state,
        s.transport, s.route, s.peer, s.rtt_ms, static_cast<unsigned long long>(s.rx), static_cast<unsigned long long>(s.tx));
    Log("[debug] status: local=%p valid=%d awake=%d flags=0x%llX pos=(%.2f, %.2f, %.2f) speed=%.2f tick=%.1f Hz",
        reinterpret_cast<void*>(s.local_entity), s.local_valid ? 1 : 0, s.local_awake ? 1 : 0,
        static_cast<unsigned long long>(s.local_flags), s.local_pos[0], s.local_pos[1], s.local_pos[2], s.speed, s.tick_hz);
    Log("[debug] status: partner=%p state=%s source=%s flags=0x%llX pos=(%.2f, %.2f, %.2f) remote_fresh=%d age=%.0f ms",
        reinterpret_cast<void*>(s.partner_entity), s.partner_state, s.partner_source,
        static_cast<unsigned long long>(s.partner_flags), s.partner_pos[0], s.partner_pos[1], s.partner_pos[2],
        s.remote_fresh ? 1 : 0, s.remote_age_ms);
    char d[4096];
    FormatDiagnostics(s, d, sizeof(d));
    for (char* line = d; *line;) {
        char* end = std::strchr(line, '\n');
        if (end) *end = 0;
        if (std::strncmp(line, "game", 4) == 0 || std::strncmp(line, "load", 4) == 0 || std::strncmp(line, "area", 4) == 0 ||
            std::strncmp(line, "time", 4) == 0 || std::strncmp(line, "health", 6) == 0 || std::strncmp(line, "teleport", 8) == 0 ||
            std::strncmp(line, "last", 4) == 0 || std::strncmp(line, "pushed", 6) == 0)
            Log("[debug] status: %s", line);
        if (!end) break;
        line = end + 1;
    }
    std::snprintf(msg, cap, "status written to the log");
    return true;
}
bool DoTeleport(const Request& r, char* msg, std::size_t cap) {
    const game::TeleportMode mode = r.i == 2 ? game::TeleportMode::snap_to_ground : game::TeleportMode::place;
    char why[160] = {};
    const bool ok = game::TeleportLocalPlayer(r.v[0], r.v[1], r.v[2], mode, why, sizeof(why));
    if (ok) std::snprintf(msg, cap, "%s", why);
    else std::snprintf(msg, cap, "teleport to (%.2f, %.2f, %.2f) failed: %s", r.v[0], r.v[1], r.v[2], why);
    return ok;
}
bool DoTeleportToPartner(const Request&, char* msg, std::size_t cap) {
    double p[3] = {};
    if (!sync::DebugPartnerPosition(p)) {
        std::snprintf(msg, cap, "no partner position yet");
        return false;
    }
    char why[160] = {};
    const bool ok = game::TeleportLocalPlayer(p[0], p[1], p[2], game::TeleportMode::place, why, sizeof(why));
    std::snprintf(msg, cap, ok ? "to the partner (%.2f, %.2f, %.2f): %s" : "teleport to the partner (%.2f, %.2f, %.2f) failed: %s",
                  p[0], p[1], p[2], why);
    return ok;
}
bool DoUnstuck(const Request&, char* msg, std::size_t cap) { return game::Unstuck(msg, cap); }
// Round 42 (M8 G66, player_tab_rules.hpp; docs/debug-actions.md "The Player tab in a co-op session"): Heal and the time rows
// from every tab. Heal: off on the host's real save in a host_save session. The world time is world state a save may keep: never
// on a real save (dev_rules.hpp's rule), and off on the guest while weather sync applies the host's sky. The game is not called.
bool RowRefused(Action a, const char* what, char* msg, std::size_t cap) {
    const char* why = PlayerRowOff(a);
    if (!why) return false;
    std::snprintf(msg, cap, "%s %s", what, why);  // the action's result line logs it
    return true;
}
bool DoHeal(const Request& r, char* msg, std::size_t cap) {
    if (RowRefused(Action::heal, "heal", msg, cap)) return false;
    return game::HealLocalPlayer(r.f[0], msg, cap);
}
bool DoSetTimeOfDay(const Request& r, char* msg, std::size_t cap) {
    if (RowRefused(Action::set_time_of_day, "time of day", msg, cap)) return false;
    return game::SetTimeOfDay(r.f[0], msg, cap);
}
bool DoDayNightCycle(const Request& r, char* msg, std::size_t cap) {
    if (RowRefused(Action::set_day_night_cycle, "day/night cycle", msg, cap)) return false;
    return game::SetDayNightCycle(r.flag, msg, cap);
}
bool DoHoloCatalog(const Request& r, char* msg, std::size_t cap) {
    const int start = static_cast<int>(r.v[0]);
    const int count = r.v[1] >= 1 ? static_cast<int>(r.v[1]) : 1;
    return game::StartHoloCatalog(start, count, r.v[2], msg, cap);
}
bool DoClipSurvey(const Request&, char* msg, std::size_t cap) { return game::StartClipSurvey(msg, cap); }
bool DoAnimCensus(const Request& r, char* msg, std::size_t cap) {
    return game::StartAnimCensus(r.v[0], static_cast<int>(r.v[1]), static_cast<int>(r.v[2]), msg, cap);
}
bool DoPoseDump(const Request& r, char* msg, std::size_t cap) {
    return game::PoseDump(static_cast<int>(r.v[0]), r.v[1] >= 1 ? static_cast<int>(r.v[1]) : 1, r.v[2], msg, cap);
}
bool DoPoseScan(const Request& r, char* msg, std::size_t cap) { return game::StartPoseScan(static_cast<int>(r.v[0]), msg, cap); }
bool DoLookAtBody(const Request& r, char* msg, std::size_t cap) { return game::LookAtBody(static_cast<int>(r.v[0]), r.v[1], msg, cap); }
bool DoSnapTeleport(const Request& r, char* msg, std::size_t cap) {
    char why[160] = {};
    const double z = r.v[2] != 0 ? r.v[2] : game::kSnapRayCentreZ;
    const bool ok = game::TeleportLocalPlayer(r.v[0], r.v[1], z, game::TeleportMode::snap_to_ground, why, sizeof(why));
    std::snprintf(msg, cap, ok ? "snap teleport to (%.2f, %.2f, %.2f): %s" : "snap teleport to (%.2f, %.2f, %.2f) failed: %s", r.v[0], r.v[1],
                  z, why);
    return ok;
}
bool DoRealProbe(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(1, r.v, msg, cap); }
bool DoRealSpawn(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(2, r.v, msg, cap); }
bool DoRealRemove(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(3, r.v, msg, cap); }
bool DoRealNames(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(4, r.v, msg, cap); }
bool DoRealStats(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(5, r.v, msg, cap); }
bool DoRealMirror(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(6, r.v, msg, cap); }
bool DoRealControl(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(7, r.v, msg, cap); }
bool DoSelfView(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(8, r.v, msg, cap); }
bool DoRealOutfit(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(9, r.v, msg, cap); }
bool DoNameTags(const Request& r, char* msg, std::size_t cap) { return game::NameTagCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoCollision(const Request& r, char* msg, std::size_t cap) { return game::CollisionCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoGear(const Request& r, char* msg, std::size_t cap) { return game::GearCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoSmooth(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(10, r.v, msg, cap); }
bool DoTex(const Request& r, char* msg, std::size_t cap) { return game::RealBodyCommand(11, r.v, msg, cap); }
bool DoEnemyCensus(const Request& r, char* msg, std::size_t cap) {
    return enemy::Census(static_cast<int>(r.v[0]), r.v[1], static_cast<int>(r.v[2]), msg, cap);
}
bool DoActorCensus(const Request& r, char* msg, std::size_t cap) {
    return actorcensus::Census(static_cast<int>(r.v[0]), r.v[1], r.v[2], msg, cap);
}
bool DoBtProbe(const Request& r, char* msg, std::size_t cap) { return bt::Command(r.v, r.x, msg, cap); }
bool DoScene(const Request& r, char* msg, std::size_t cap) { return scene::Command(r.v, msg, cap); }
bool DoStoryFollow(const Request& r, char* msg, std::size_t cap) { return coop::StoryFollowCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoMission(const Request& r, char* msg, std::size_t cap) { return missionwatch::Command(r.v, msg, cap); }
bool DoDevInfolog(const Request& r, char* msg, std::size_t cap) { return nativeui::Command(r.v, msg, cap); }
bool DoOrderTrack(const Request& r, char* msg, std::size_t cap) { return orders::Command(r.v, msg, cap); }
bool DoSubRelay(const Request& r, char* msg, std::size_t cap) { return subrelay::Command(r.v, msg, cap); }  // round 39 G48
bool DoOrderCargo(const Request& r, char* msg, std::size_t cap) { return cargostrip::Command(r.v, msg, cap); }  // round 40 G50
bool DoPartnerMap(const Request& r, char* msg, std::size_t cap) { return pmap::Command(r.v, msg, cap); }  // round 41 G59
bool DoPing(const Request& r, char* msg, std::size_t cap) { return ping::Command(r.v, msg, cap); }  // round 41 G60
bool DoFarApart(const Request& r, char* msg, std::size_t cap) { return farapart::Command(r.v, msg, cap); }  // round 41 G61
bool DoGuestKit(const Request& r, char* msg, std::size_t cap) { return guestkit::Command(r.v, msg, cap); }  // round 42 G62
bool DoGuestCosmetics(const Request& r, char* msg, std::size_t cap) { return guestcos::Command(r.v, msg, cap); }  // GitHub issue #29
bool DoGuestState(const Request& r, char* msg, std::size_t cap) { return gstate::Command(r.v, r.x[0], msg, cap); }  // round 50 (r14); r15 (B4): op 3 takes a 4th number
bool DoResourceLedger(const Request& r, char* msg, std::size_t cap) { return ledger::Command(r.v, msg, cap); }  // round 42 G63
bool DoBbState(const Request& r, char* msg, std::size_t cap) { return bbstate::Command(r.v, msg, cap); }  // round 42 G64
bool DoHey(const Request& r, char* msg, std::size_t cap) { return hey::Command(r.v, msg, cap); }  // round 42: the Hey relay
bool DoCrashTest(const Request& r, char* msg, std::size_t cap) { return crash::Command(static_cast<int>(r.v[0]), msg, cap); }  // round 49 (M15 G132)
bool DoSteamSelftest(const Request& r, char* msg, std::size_t cap) { return steamtest::Command(static_cast<int>(r.v[0]), msg, cap); }  // round 49 (M15 G131)
bool DoLikeRelay(const Request& r, char* msg, std::size_t cap) { return likes::Command(r.v, msg, cap); }  // round 48 (M14 G123)
bool DoLookSync(const Request& r, char* msg, std::size_t cap) { return plook::Command(r.v, msg, cap); }  // round 48 (M14 G120 / G128)
bool DoSettingsMatch(const Request& r, char* msg, std::size_t cap) { return setmatch::Command(r.v, msg, cap); }  // round 48 (M14 G126)
bool DoNpcDouble(const Request& r, char* msg, std::size_t cap) { return npcdouble::Command(r.v, msg, cap); }  // round 48 (M14 G129)
bool DoThrowSync(const Request& r, char* msg, std::size_t cap) { return throws::Command(r.v, msg, cap); }  // round 46: throws
bool DoWarGimmicks(const Request& r, char* msg, std::size_t cap) { return war::Command(r.v, msg, cap); }  // round 47 (M13 G111): war gimmicks
bool DoSectionContent(const Request& r, char* msg, std::size_t cap) { return content::Command(r.v, msg, cap); }  // round 47 (M13 G112 + G113)
bool DoBtSense(const Request& r, char* msg, std::size_t cap) { return bt::sense::Command(r.v, msg, cap); }  // round 46: BTs sense the partner
bool DoCatcherLink(const Request& r, char* msg, std::size_t cap) { return bt::catlink::Command(r.v, msg, cap); }  // round 46: catcher link
bool DoWorldCargo(const Request& r, char* msg, std::size_t cap) { return wcargo::Command(r.v, msg, cap); }  // round 43 G68: world cargo
bool DoHandover(const Request& r, char* msg, std::size_t cap) { return handover::Command(r.v, msg, cap); }  // round 43 G69: the hand-over
bool DoDelivery(const Request& r, char* msg, std::size_t cap) { return delivery::Command(r.v, msg, cap); }  // round 43 G67: her delivery of his piece
bool DoStoreGuard(const Request& r, char* msg, std::size_t cap) { return storeguard::Command(r.v, msg, cap); }  // round 43 G70 + G72: her boxes refused
bool DoVehicleCargo(const Request& r, char* msg, std::size_t cap) { return vcargo::Command(r.v, msg, cap); }  // round 43 G71: cargo in shared vehicles
bool DoMuleTheft(const Request& r, char* msg, std::size_t cap) { return mtheft::Command(r.v, msg, cap); }  // round 43 G73: a MULE steals her proxy
bool DoBots(const Request& r, char* msg, std::size_t cap) { return botshare::Command(r.v, msg, cap); }  // round 44 G75: buddy / delivery bots
bool DoCarriers(const Request& r, char* msg, std::size_t cap) { return carshare::Command(r.v, msg, cap); }  // round 44 G76: floating carriers
bool DoVehicleBattery(const Request& r, char* msg, std::size_t cap) { return vbattery::Command(r.v, msg, cap); }  // round 44 G83: the owner's battery
bool DoGarage(const Request& r, char* msg, std::size_t cap) { return garage::Command(r.v, msg, cap); }  // round 44 G82: the parking census, the store guard
bool DoTimers(const Request& r, char* msg, std::size_t cap) { return ordertimers::Command(r.v, msg, cap); }  // round 39 G46
bool DoBtSync(const Request& r, char* msg, std::size_t cap) { return bt::SyncCommand(r.v, msg, cap); }
bool DoEnemyProbe(const Request& r, char* msg, std::size_t cap) { return esync::Probe(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoShots(const Request& r, char* msg, std::size_t cap) {
    if (static_cast<int>(r.v[0]) == 11) {  // round 35: shots 11 <x> <y> <z> (z is the 4th number)
        const double p[3] = {r.v[1], r.v[2], r.x[0]};
        return shots::AimAtPoint(p, msg, cap);
    }
    return shots::Command(static_cast<int>(r.v[0]), r.v, msg, cap);
}
bool DoShotsTest(const Request& r, char* msg, std::size_t cap) {
    return shots::Test(r.v[0], static_cast<int>(r.v[1]), static_cast<int>(r.v[2]), msg, cap);
}
bool DoShotsEcho(const Request& r, char* msg, std::size_t cap) { return shots::Echo(r.v[0] != 0, r.v[1], msg, cap); }
bool DoEnemySync(const Request& r, char* msg, std::size_t cap) { return esync::Command(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoEnemyLook(const Request& r, char* msg, std::size_t cap) { return esync::Look(r.v, msg, cap); }
bool DoEnemyShotTest(const Request& r, char* msg, std::size_t cap) { return esync::ShotTest(r.v, msg, cap); }
bool DoEnemyDump(const Request& r, char* msg, std::size_t cap) { return ecombat::Dump(r.v, msg, cap); }
bool DoEnemyAttack(const Request& r, char* msg, std::size_t cap) { return ecombat::AttackInfo(r.v, msg, cap); }
bool DoEnemyCtx(const Request& r, char* msg, std::size_t cap) { return ecombat::CtxTest(r.v, msg, cap); }
bool DoEnemyHitMode(const Request& r, char* msg, std::size_t cap) { return ecombat::HitMode(r.v, msg, cap); }
bool DoEnemyHit(const Request& r, char* msg, std::size_t cap) { return ecombat::HitTest(r.v, msg, cap); }
bool DoEnemyHitSend(const Request& r, char* msg, std::size_t cap) { return ecombat::HitSend(r.v, msg, cap); }
bool DoEnemyHitWatch(const Request& r, char* msg, std::size_t cap) { return ecombat::HitWatch(r.v, msg, cap); }
bool DoEnemyVitalsTest(const Request& r, char* msg, std::size_t cap) { return ecombat::VitalsTest(r.v, msg, cap); }
bool DoBodyChain(const Request& r, char* msg, std::size_t cap) { return sync::BodyChainCommand(r.v, msg, cap); }  // round 13
bool DoPerf(const Request& r, char* msg, std::size_t cap) { return perfcost::Command(r.v, msg, cap); }  // round 17 (R3)
bool DoEnemyTarget(const Request& r, char* msg, std::size_t cap) { return ecombat::TargetProbe(r.v, msg, cap); }
bool DoFriendlyFire(const Request& r, char* msg, std::size_t cap) { return ff::Command(r.v, msg, cap); }
bool DoFun(const Request& r, char* msg, std::size_t cap) { return fun::Command(r.v, msg, cap); }
bool DoSplit(const Request& r, char* msg, std::size_t cap) { return splitpads::Command(r.v, msg, cap); }
bool DoTether(const Request& r, char* msg, std::size_t cap) { return tether::Command(r.v, msg, cap); }
bool DoRope(const Request& r, char* msg, std::size_t cap) { return ropeview::Command(r.v, msg, cap); }
bool DoMoveFade(const Request& r, char* msg, std::size_t cap) { return movefade::DevCommand(r.v, msg, cap); }
bool DoBossState(const Request& r, char* msg, std::size_t cap) { return bossprobe::StateCommand(r.v, msg, cap); }  // round 24 (r24)
bool DoCutReq(const Request& r, char* msg, std::size_t cap) { return cutfollow::CutReqCommand(r.v, msg, cap); }  // round 18 (B1)
bool DoVisitSelftest(const Request& r, char* msg, std::size_t cap) { return visit::Command(static_cast<int>(r.v[0]), msg, cap); }  // friendly visits
bool DoEnemyOwn(const Request& r, char* msg, std::size_t cap) { return esync::Own(r.v, msg, cap); }
bool DoEnemyCamp(const Request& r, char* msg, std::size_t cap) { return esync::Camp(r.v, msg, cap); }
bool DoEnemyRestrain(const Request& r, char* msg, std::size_t cap) { return ecombat::Restrain(r.v, msg, cap); }
bool DoEnemyM2(const Request& r, char* msg, std::size_t cap) { return ecombat::M2Probe(r.v, msg, cap); }
bool DoEnemyL1(const Request& r, char* msg, std::size_t cap) { return l1probe::Command(r.v, msg, cap); }
bool DoTruckV3(const Request& r, char* msg, std::size_t cap) { return truckv3::Command(r.v, msg, cap); }
bool DoEnemyTgt(const Request& r, char* msg, std::size_t cap) { return etarget::Command(r.v, msg, cap); }
bool DoEnemyStallTest(const Request& r, char* msg, std::size_t cap) { return esync::StallTest(r.v, msg, cap); }
bool DoBossHit(const Request& r, char* msg, std::size_t cap) { return bossshare::HitTest(r.v, msg, cap); }
bool DoBossHitSend(const Request& r, char* msg, std::size_t cap) { return bossshare::HitSend(r.v, msg, cap); }
bool DoBossShare(const Request& r, char* msg, std::size_t cap) { return bossshare::Status(r.v, msg, cap); }
bool DoBossPuppet(const Request& r, char* msg, std::size_t cap) { return bpuppet::Command(r.v, msg, cap); }
bool DoOdra(const Request& r, char* msg, std::size_t cap) { return odra::Command(r.v, msg, cap); }
bool DoOdraReplay(const Request& r, char* msg, std::size_t cap) { return odra::Replay(r.v, msg, cap); }
bool DoAudioProbe(const Request& r, char* msg, std::size_t cap) { return game::AudioProbeCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoSelfVoice(const Request& r, char* msg, std::size_t cap) { return game::SelfVoiceCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoVoiceSync(const Request& r, char* msg, std::size_t cap) { return game::VoiceSyncCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoSoundSync(const Request& r, char* msg, std::size_t cap) { return game::SoundSyncCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoVehicleSync(const Request& r, char* msg, std::size_t cap) { return game::VehicleSyncCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoCoopSession(const Request& r, char* msg, std::size_t cap) { return game::CoopSessionCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoVehicleShare(const Request& r, char* msg, std::size_t cap) { return game::VehicleShareCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoVehicleDump(const Request& r, char* msg, std::size_t cap) { return game::VehicleShareCommand(1, {1, r.v[0], 0}, msg, cap); }
bool DoVehicleSummon(const Request& r, char* msg, std::size_t cap) { return game::VehicleShareCommand(2, {2, r.v[0], r.v[1]}, msg, cap); }
bool DoVehicleDrive(const Request& r, char* msg, std::size_t cap) { return game::VehicleDriveCommand(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoRideState(const Request&, char* msg, std::size_t cap) { return ride::StateCommand(msg, cap); }
bool DoRideBoard(const Request&, char* msg, std::size_t cap) { return ride::BoardCommand(msg, cap); }
bool DoRideExit(const Request& r, char* msg, std::size_t cap) { return ride::ExitCommand(r.v, msg, cap); }
bool DoSeatMeasure(const Request& r, char* msg, std::size_t cap) { return ride::SeatMeasureCommand(r.v, msg, cap); }
bool DoRideTest(const Request& r, char* msg, std::size_t cap) { return ride::Command(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoSaveGuard(const Request& r, char* msg, std::size_t cap) { return saveguard::Command(static_cast<int>(r.v[0]), r.v, msg, cap); }
bool DoVehicleHit(const Request& r, char* msg, std::size_t cap) { return vhit::Command(static_cast<int>(r.v[0]), r.v, msg, cap); }
template <dev::Op kOp>
bool DoDev(const Request& r, char* msg, std::size_t cap) {
    return dev::Command(kOp, r.v, msg, cap);
}
bool DoDevFlashback(const Request& r, char* msg, std::size_t cap) { return moviefollow::DevCommand(r.v, msg, cap); }
bool DoStory(const Request& r, char* msg, std::size_t cap) { return story::Command(story::Op::show, r.v, msg, cap); }
bool DoStoryLoad(const Request& r, char* msg, std::size_t cap) { return story::Command(story::Op::load, r.v, msg, cap); }
bool DoStorySave(const Request& r, char* msg, std::size_t cap) { return storyjump::Command(storyjump::Op::save, r.v, msg, cap); }
bool DoStoryArea(const Request& r, char* msg, std::size_t cap) { return storyjump::Command(storyjump::Op::area, r.v, msg, cap); }
bool DoStoryOrder(const Request& r, char* msg, std::size_t cap) { return storyjump::Command(storyjump::Op::order, r.v, msg, cap); }
bool DoStoryOrderId(const Request& r, char* msg, std::size_t cap) { return storyjump::Command(storyjump::Op::order_id, r.v, msg, cap); }
bool DoStoryScene(const Request& r, char* msg, std::size_t cap) { return storyjump::Command(storyjump::Op::scene, r.v, msg, cap); }
bool DoStoryEpisode(const Request& r, char* msg, std::size_t cap) { return storyjump::Command(storyjump::Op::episode, r.v, msg, cap); }
bool DoStoryCut(const Request& r, char* msg, std::size_t cap) { return storyjump::Command(storyjump::Op::cut, r.v, msg, cap); }
bool DoStoryMovie(const Request& r, char* msg, std::size_t cap) { return storyjump::Command(storyjump::Op::movie, r.v, msg, cap); }
bool DoStoryFact(const Request& r, char* msg, std::size_t cap) { return storyjump::Command(storyjump::Op::fact, r.v, msg, cap); }
template <int kTool>
bool DoWorld(const Request& r, char* msg, std::size_t cap) {
    return game::WorldShareCommand(kTool, r.v, msg, cap);
}
bool DoVoicePing(const Request& r, char* msg, std::size_t cap) {
    // The live partner entity, exactly as the Partner tab sees it (0 when there is none).
    Snapshot s;
    sync::FillDebugSnapshot(s);
    return game::PartnerVoicePing(s.partner_voice_entity ? s.partner_voice_entity : s.partner_entity, r.i - 1, msg, cap);
}

void FillSnapshot(Snapshot& s, double now_ms);

bool SetClipboardUtf8(const char* text) {
    const int wn = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    if (wn <= 0) return false;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(wn) * sizeof(wchar_t));
    if (!mem) return false;
    if (auto* w = static_cast<wchar_t*>(GlobalLock(mem))) {
        MultiByteToWideChar(CP_UTF8, 0, text, -1, w, wn);
        GlobalUnlock(mem);
    }
    if (!OpenClipboard(nullptr)) {
        GlobalFree(mem);
        return false;
    }
    EmptyClipboard();
    const bool ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
    CloseClipboard();
    if (!ok) GlobalFree(mem);
    return ok;
}

bool DoCopyDiagnostics(const Request&, char* msg, std::size_t cap);

struct Row {
    ActionInfo info;
    Handler handler;
};

// THE registry: display order inside each tab, and the handler that runs on
// the game thread.
constexpr Row kRows[] = {
    {{Action::respawn_partner, Tab::partner, "Respawn partner", "Remove the partner and spawn it again (same as F7).", true}, &DoRespawn},
    {{Action::remove_partner, Tab::partner, "Remove partner", "Remove the partner and keep it away until Respawn.", true}, &DoRemove},
    {{Action::show_partner, Tab::partner, "Show", "Entity SetVisible(true) on the partner.", true}, &DoShow},
    {{Action::hide_partner, Tab::partner, "Hide", "Entity SetVisible(false) on the partner.", true}, &DoHide},
    {{Action::log_partner, Tab::partner, "Log partner details", "Type, flags, model and components of the partner entity.", true}, &DoLogPartner},
    {{Action::set_echo_tuning, Tab::partner, "Echo tuning", "Echo role: replay delay and sideways offset.", false}, &DoEchoTuning},
    {{Action::voice_ping, Tab::partner, "Voice ping", "Play one echo voice line from the partner (DSEchoComponent::Play).", true}, &DoVoicePing},
    {{Action::teleport, Tab::player, "Teleport", "Teleport Sam to coordinates (PlayerGame::PlaceOn).", false}, &DoTeleport},
    {{Action::teleport_to_partner, Tab::player, "Teleport to partner", "Teleport Sam to the partner's position.", false}, &DoTeleportToPartner},
    {{Action::teleport_to_marker, Tab::player, "Teleport to map marker",
      "Sam on the ground at your newest map marker on this map (or the one picked: v0 = its id + 1), then waits for the ground to stream in; "
      "if he falls through it, he is put back where he started. Any session.", false},
     &DoDev<dev::Op::marker_go>},
    {{Action::unstuck, Tab::player, "Unstuck", "Teleport Sam to the last safe ground position the game recorded.", true}, &DoUnstuck},
    {{Action::heal, Tab::player, "Heal", "Heal Sam to max health (Entity_ExportedHeal).", true}, &DoHeal},
    {{Action::log_positions, Tab::player, "Log positions", "Sam and partner positions and rotation to the log (same as F6).", true}, &DoLogPositions},
    {{Action::set_time_of_day, Tab::player, "Set time of day", "GameWorldTimeState::SetTimeOfDay (instant).", false}, &DoSetTimeOfDay},
    {{Action::set_day_night_cycle, Tab::player, "Freeze time", "Turn the day/night cycle off or on (EnableDayNightCycle).", false}, &DoDayNightCycle},
    {{Action::copy_diagnostics, Tab::status, "Copy diagnostics", "Status and game diagnostics to the clipboard and the log.", true}, &DoCopyDiagnostics},
    {{Action::log_status, Tab::tools, "Log status", "Everything on the Status tab to the log.", true}, &DoLogStatus},
    {{Action::set_verbose, Tab::tools, "Verbose logging", "Per-2s trace lines from the sync.", false}, &DoVerbose},
    {{Action::holo_catalog, Tab::tools, "Holo catalog", "Spawn, log and screenshot collectors holograms one by one (start count [distance]).", false}, &DoHoloCatalog},
    {{Action::clip_survey, Tab::tools, "Clip survey", "Log every loaded animation clip with root motion, and which fit Sam's skeleton.", false}, &DoClipSurvey},
    {{Action::anim_census, Tab::tools, "Anim census", "Log every animated body in the world (radius tag scan); -13 tag: the nearest boss's body (round 35).", false}, &DoAnimCensus},
    {{Action::pose_dump, Tab::tools, "Pose dump", "Dump Sam's animation manager and model memory (tag frames delay_ms).", false}, &DoPoseDump},
    {{Action::pose_scan, Tab::tools, "Pose scan", "Scan memory for world-space joint data near Sam (tag).", false}, &DoPoseScan},
    {{Action::look_at_body, Tab::tools, "Look at body", "Teleport Sam behind the n-th body of the last census (index distance).", false}, &DoLookAtBody},
    {{Action::snap_teleport, Tab::tools, "Snap teleport", "Teleport Sam to x y and snap to the topmost surface (PlaceOn mode 2).", false}, &DoSnapTeleport},
    {{Action::real_probe, Tab::tools, "Real probe", "Real body: the player's resource path/GUID, the streaming manager, Sam's model.", false}, &DoRealProbe},
    {{Action::real_spawn, Tab::tools, "Real spawn", "Spawn a real character body ahead of Sam (body id, distance, mirror 0/1).", false}, &DoRealSpawn},
    {{Action::real_remove, Tab::tools, "Real remove", "Remove the debug real body.", false}, &DoRealRemove},
    {{Action::real_names, Tab::tools, "Real names", "Log Sam's and the real body's joint names.", false}, &DoRealNames},
    {{Action::real_stats, Tab::tools, "Real stats", "Pose hook counters and the partner-vs-published check.", false}, &DoRealStats},
    {{Action::real_mirror, Tab::tools, "Real mirror", "The debug real body copies Sam's live pose (1) or keeps its own (0).", false}, &DoRealMirror},
    {{Action::real_control, Tab::tools, "Real control", "Load the n-th streamed-out collectors hologram through the real body's path+GUID route.", false}, &DoRealControl},
    {{Action::self_view, Tab::tools, "Self view", "Show yourself as a character in place of Sam on this screen (1/0, body id, follow mode).", false}, &DoSelfView},
    {{Action::real_outfit, Tab::tools, "Real outfit", "Partner Sam's outfit: 0 log, 1 like your Sam, 2 exos + suit colour, 3 override off. Fragile's porter suit: 5 c colour (-1 follow), 6 log. Colour menu: 9 mask (1 byte follows her pick, default on; 2 Fragile in it, default off), 10 log, 11 open it (hidden runs), 12 note a suit colour preview (hidden runs).", false}, &DoRealOutfit},
    {{Action::name_tags, Tab::tools, "Name tags", "Name tags: 0 normal, 1 self test above your own Sam, 2 log the camera, 3 0/1 off/on.", false}, &DoNameTags},
    {{Action::collision, Tab::tools, "Collision", "Player collision: 0 log, 1 0/1 off/on, 2 ms trace, 3 m pin the partner ahead, 4 layer type.", false}, &DoCollision},
    {{Action::gear, Tab::tools, "Gear", "Gear on the bodies: 0 log, 1 0/1 partner props, 2 0/1 self-view props, 4 0/1 own gear on the debug body, 7 0..2 mirror level, 9 0/1/2 census.", false}, &DoGear},
    {{Action::smooth, Tab::tools, "Smooth", "Body animation above 60 fps: 0 log, 1 mask (0..7), 2 frame cap fps (0 off), 3 record n frames.", false}, &DoSmooth},
    {{Action::audio_probe, Tab::tools, "Audio probe", "Audio probe (audio_probe=1): 0 summary, 1 dump, 2 n test situation, 3 player components, 4 reset.", false}, &DoAudioProbe},
    {{Action::self_voice, Tab::tools, "Self voice", "Sam's voice muted for a non-Sam player (self_voice): 0 log, 1 0/1 mute off/on, 2 n cargo menu figure says list n.", false}, &DoSelfVoice},
    {{Action::voice_sync, Tab::tools, "Voice sync", "Partner voice (voice_sync=1): 0 log, 1 n play sentence n on the partner, 2 0/1 test: send as Sam, 3 rebuild the map.", false}, &DoVoiceSync},
    {{Action::sound_sync, Tab::tools, "Sound sync", "Partner sounds (sound_sync=1): 0 log, 1 0/1 log every mirrored post, 2 stop the partner's sounds.", false}, &DoSoundSync},
    {{Action::vehicle_sync, Tab::tools, "Vehicle sync", "Vehicles (vehicle_sync): 0 log, 1 mode 0 off/1, 2 solid/3 holograms/4 roadster, 2 copy override 0..5, 3 trace ms, 4 offset right/forward cm, 5 describe, 6 offset up cm, 7 list, 11 overlap hiding 0/1, 13 meters.", false}, &DoVehicleSync},
    {{Action::coop_session, Tab::tools, "Coop session", "Host-held save session (host_save=1): 0 log, 1 ms test link blackout, 2 offer the newest save (host), 3 accept the teleport offer (guest), 4 log the slots (host), 5 t i test load (host), 6 test quit, 7 [1|2] test retry [query|forced] (host; the guest: her Retry, redirected to the host's save), 8 0/1/2 test: hide the waiting panel [and lift the input block] (guest), 9 t i test: a slot stands in for a New Game's first save (host), 10 0 New Game together status, 10 1 test: the HDR / SDR settings page finishes (GitHub issue #3); 1, 5-9 and 10 1 in hidden runs only.", false}, &DoCoopSession},
    {{Action::vehicle_share, Tab::tools, "Vehicle share", "Real shared vehicles (vehicle_sync=5, host_save=1): 0 status, 1 dump, 2 kind [m] summon, 3 snapshot now, 4 binding report, 5 0..3 mirror path (tests), 6 kind [m] test removal, 7 counters, 8 [kind] [m] persisted entries (host), 9 [tag] [m] truck census (MULE trucks); round 45: 10 [tol] per-id compare (guest: against the host's table; host: 10 tol 1 marks the places, 10 tol 2 compares against the mark).", false}, &DoVehicleShare},
    {{Action::vehicle_dump, Tab::tools, "Vehicle dump", "Every vehicle unit in use (roadster, truck, trike pools) with its id, flags, GUID, place and binding, to the log. v0 = tag.", false}, &DoVehicleDump},
    {{Action::vehicle_summon, Tab::tools, "Vehicle summon", "Summon a vehicle through the game's own request path: v0 kind (1 roadster, 2 truck, 3 trike), v1 metres ahead (default 8). On the guest the request goes to the host.", false}, &DoVehicleSummon},
    {{Action::vehicle_drive, Tab::tools, "Vehicle drive", "Real shared vehicles, remote driving (vehicle_sync=5): 0 status, 1 vehicles (owner, follower, errors), 2 0/1 native correction, 3 parked m / driven m ignore bands, 4 0/1 corrections (tests), 5 0/1 native lamps / sounds, 6 kind [m] test push (tests), 7 life test (tests), 8 battery probe, 9 [m] our Sam beside the partner's vehicle (tests); v0.21: 10 dv one odd drive frame (tests), 11 fwd right step response (tests), 12 m/s laps owner autopilot on play test 3's road (tests), 13 0/1 v0.20's follower, 14 place (tests), 15 ms input lead, 16 kp ki, 17 kyaw tau, 18 max dv / correction, 19 s controller trace, 20 sign max pursuit; round 45: 22 x y the long trip (tests: the driven vehicle to x, y in ground hops; 22 0 0 stops), 23 r step the ground around Sam to the log (tests), 24 m the next trip's arrival radius, 25 n the next trip through surveyed route n (1 MKC -> the incinerator west of LKC).", false}, &DoVehicleDrive},
    {{Action::ride_state, Tab::tools, "Ride state", "Riding together (vehicle_sync=5): the state, the counters and the seats.", true}, &DoRideState},
    {{Action::ride_board, Tab::tools, "Ride board", "Ride the partner's vehicle now (as a 0.6 s hold of X beside its door).", true}, &DoRideBoard},
    {{Action::ride_exit, Tab::tools, "Ride exit", "Get off the partner's vehicle now (1: also above 2 m/s, tests).", false}, &DoRideExit},
    {{Action::seat_measure, Tab::tools, "Seat measure", "The vehicle our Sam drives (or last drove): his root and pelvis, the game's seat helpers, in its frame.", false}, &DoSeatMeasure},
    {{Action::ride_test, Tab::tools, "Ride test", "Hidden tests: 1 solo seat carry, 2 end, 4 crash, 5 flip / 6 stop our vehicle, 7 taken, 30-33 seat tuning; v0.21: 15 shield and health state, 16 0/1 landing shield and health guard off / on, 17 0/1 v0.20's crash rule / the confirmed one, 18 0/1 health write watchpoint; passenger pose / camera: 20 0/1 ride camera, 21 0/1 camera meter 1 s, 22 0/1 pose v0.20 / seated idle, 23 <what> <v> pose tuning, 24 pose state, 25 0/1 camera ignores the vehicle, 26 0/1 hold the seat teleport while stopped, 27 0/1/2 yaw quaternion, 28 0/1 heading follow; v0.22: 34 0/1 boots meter 1 s, 34 2 boots mark, 35 0/1 boots guard off / on; round 30: 8 refuses while our Sam asks to ride or is carried (round 31: the truck's side seats and their probes 40-44 removed).", false}, &DoRideTest},
    {{Action::vehicle_hit, Tab::tools, "Vehicle hit", "Vehicle hits (vehicle_sync=5): 0 state and counters, 1 kind path (0 auto, 1 direct, 2 bracket), 2 one hit on our Sam now (tests), 8 [m ahead] [m right] our Sam in front of the partner's vehicle (tests), 9 the capsule's vehicle boxes; G99: 3 one ram from the nearest host MULE truck followed here, 13 [m] our Sam in front of it (tests).", false}, &DoVehicleHit},
    {{Action::save_guard, Tab::tools, "Save guard", "No save captures Sam while he rides as a passenger: 0 state, 1 [type] a save now (tests: 4 auto, 1 manual), 2 Sam's place vs the last held save, 3 load the run's newest save (host or solo, tests), 4 0/1 the hold off/on (tests), 5 why a save is refused now (tests), 6 / 7 [s] the next forced save stays pending until a boarding / without one (tests).", false}, &DoSaveGuard},
    // Dev tools (the Dev tools page draws them with its own widgets; the labels are the hidden scenarios' action names)
    {{Action::dev_status, Tab::dev, "Dev status", "Dev tools: 0 log which tools this session allows (and the Player tab's Heal / time rows); 1 0/1 test: act as on a real save (hidden runs); 2 [tab] the open menu shows the Dev tools page (or tab 1..5: 2 the Player tab; hidden runs).", false},
     &DoDev<dev::Op::status>},
    {{Action::dev_vehicle, Tab::dev, "Dev vehicle", "Spawn a vehicle ahead of Sam: kind (1 roadster, 2 truck, 3 trike), variant, metres (sandboxed saves only).", false},
     &DoDev<dev::Op::vehicle>},
    {{Action::dev_vehicle_remove, Tab::dev, "Dev vehicle remove", "Remove the nearest vehicle nobody is on (within m, default 15; sandboxed saves only).", false},
     &DoDev<dev::Op::vehicle_remove>},
    {{Action::dev_vehicle_fix, Tab::dev, "Dev vehicle fix", "Repair and recharge the nearest vehicle (within m, default 10; sandboxed saves only).", false},
     &DoDev<dev::Op::vehicle_fix>},
    {{Action::dev_refill, Tab::dev, "Dev refill", "Health, stamina, battery and blood to full (the game's RecoverFull).", false}, &DoDev<dev::Op::refill>},
    {{Action::dev_god, Tab::dev, "Dev god", "God mode: 0 off, 1 on, 2 invulnerable (the game's DebugSettings).", false}, &DoDev<dev::Op::god>},
    {{Action::dev_ammo, Tab::dev, "Dev ammo", "Infinite ammo 0/1 (the game's DebugSettings).", false}, &DoDev<dev::Op::ammo>},
    {{Action::dev_weather, Tab::dev, "Dev weather", "Weather in this area: 0 clear, 1 timefall, 2 heavy timefall, 3 the game's mix (sandboxed saves only).", false},
     &DoDev<dev::Op::weather>},
    {{Action::dev_enemies, Tab::dev, "Dev enemies", "1 resurrect every MULE / terrorist, 2 remove them, 3 reset the BTs (sandboxed saves only).", false},
     &DoDev<dev::Op::enemies>},
    {{Action::dev_places, Tab::dev, "Dev places", "The current area's places (delivery points) to the log.", false}, &DoDev<dev::Op::places>},
    {{Action::dev_place, Tab::dev, "Dev place", "Sam beside place n (nearest first) of kind k (0 any, -1 delivery base, 5 post box, 20 MULE post), outside its structure, facing it; 3rd number (hidden runs): 1 its own point, 2 test the retry (its own point first).", false}, &DoDev<dev::Op::place>},
    {{Action::dev_items, Tab::dev, "Dev items", "1 new boots, 2 n chiral crystals (sandboxed saves only).", false}, &DoDev<dev::Op::items>},
    {{Action::story, Tab::dev, "Story", "Story state: 0 the episode and orders to the log, 1 every main / sub mission's state, 2 the manual slots (story points), 3 the load's gate here, 4 the world progress (each place's connection level and points, the Q-pid units), 5 <n> raise place n's connection level by one (0: the first connected one below 5; the game's own setter, sandboxed saves only).", false},
     &DoStory},
    {{Action::story_load, Tab::dev, "Story load", "Load story point manualsave<n> (the story library's are 10..19; sandboxed saves only, never on the guest).", false},
     &DoStoryLoad},
    {{Action::story_save, Tab::dev, "Story save", "Save here: a manual save (1, default) or autosave (4) of this world as a new story point, once Sam stands 3 s (sandboxed saves only).", false},
     &DoStorySave},
    {{Action::story_area, Tab::dev, "Story area", "Jump to area <n> at its start (0 100 200 400 500 510 520 600 700 1100 1200 1400); -1 back to the area and pose before the jump; -2 log the area manager; <n> <preset>: land at a named arrival instead (1 = b01, area 600: ch_area_locator_b01_from_04_m00610 near the Higgs arena; scenarios may write b01) (sandboxed saves only).", false},
     &DoStoryArea},
    {{Action::story_order, Tab::dev, "Story order", "Order <op> <N>: 0 log it, 5 go to its order point, 1 start it; lab tier (hidden runs, story_lab=1): 2 [N] complete the running one, 4 N fail it.", false},
     &DoStoryOrder},
    {{Action::story_order_id, Tab::dev, "Story order id", "Round 35 S2: a mission by its id <op> <id>: 0 log it, 5 go to its order point, 1 start it (e.g. 1 20615, the Higgs rematch); never complete or fail, never on the guest, the same gates as story_order 1, the episode never set (sandboxed saves only).", false},
     &DoStoryOrderId},
    {{Action::story_scene, Tab::dev, "Story scene", "Round 35 rematch: a mission's large scene <op> <id>: 0 log it (the scene fact in DSMissionSceneContext, IsRunningMissionLargeScene), 1 turn it on (ActivateMissionLargeScene; then a 1 Hz watch for 60 s), 2 off (e.g. 1 20615, the Higgs rematch); never on the guest, sandboxed saves only, never while a load runs. 1 / 2 only for 615 / 20615 / 20610: on only while that mission's order runs in its area with BossBattle; off never in a cutscene, an order or a boss fight.", false},
     &DoStoryScene},
    {{Action::boss_puppet, Tab::tools, "Boss puppet", "Round 35 puppet Higgs. 0 (the host or solo, never on the guest, read only): this world's Higgs (the boss census) and his model at entity +0xB8 against Sam's 77-joint BE39C83F skeleton ('[bpup] his model: actor <id> entity <p> sm <p>: <n> joints, layout <hash>, names match|differ, order <n> (<k> differ)'), then '[bpup] ground under him: <gap> m'. Build 1, solo only, hidden runs or dev_tools: 1 <dx> the loopback puppet (his SBS1 encoded and decoded here, moved <dx> m sideways, fed to body 12: '[bpup] puppet live: body 12 entity <p> (spawn <t> s)', '[bpup] puppet shown', '[bpup] puppet hidden: <why>'); Phase 3, the guest only, puppet live and shown, hidden runs or dev_tools: 2 <attack> [n] n test hits (default 1, at most 20, one per 400 ms) on the host's Higgs at the puppet's chest, sent as BHT1 like her real punches ('[bpup] hits test <i>/<n>: attack 0x<a> at the puppet's chest: sent'; the host: '[boss] her hit #<n> on higgs <id> attack 0x<a>: applied|no change'). 3 the loopback off and the puppet removed ('[bpup] puppet removed: <why>'); 4 the status line ('[bpup] status: state <s> visible <0|1> applies <n> place err <m> m (sets <n>, jumps <n>) pose slot <k> pushes <n> forced <n> game-drove <n> faults <n> absorbed <n>'). A fault in a puppet path: '[bpup] puppet off: <why>', nothing more this session.", false},
     &DoBossPuppet},
    {{Action::story_episode, Tab::dev, "Story episode", "Set the episode <0..15> (SetEpisode: the story facts only; sandboxed saves only).", false},
     &DoStoryEpisode},
    {{Action::story_cut, Tab::dev, "Story cut", "Cutscene <op> <row>: 0 census of the loaded demo scenes, 1 play demo-scene row, 2 stop it, 3 restore Sam's pose, 4 log a row, 5 take Sam to a row's scene (play and go: sandboxed saves only); 6 probe a row (read only: its Scenes, their ancestor chain, the facts their conditions read with this game's values, 'mirror would' / 'force would'); 7 <row> [1] force its Scene active by the condition-cache override, then 1's watch, the bytes put back at its end ([1] even if its AlreadyPlaying is set; sandboxed saves only, the guest only in hidden runs).", false},
     &DoStoryCut},
    {{Action::story_fact, Tab::dev, "Story fact", "The fact mirror's allow-list (tools/testenv/mirror-facts.txt) <op>: 0 every listed fact with this game's value ('-': no loaded Scene reads it); 1 <index> <value> set one (sandboxed saves only; the guest only in hidden runs), then its rows' scene fields at 0.1, 0.5 and 2 s; 2 <index> one fact and how many loaded Scenes read it.", false},
     &DoStoryFact},
    {{Action::story_movie, Tab::dev, "Story movie", "Play movie <row> of tools/testenv/movies.txt (0-based; sandboxed saves only).", false},
     &DoStoryMovie},
    {{Action::dev_goto, Tab::dev, "Dev goto", "Teleport Sam anywhere in this area: x y [z] (z 0 = the topmost ground), then wait for the ground to stream in (sandboxed saves only).", false},
     &DoDev<dev::Op::go_to>},
    {{Action::dev_drop, Tab::dev, "Dev drop", "Lift Sam straight up <5..300 m> from where he stands, with no ground snap: he falls (the fall rescue's test; sandboxed saves only, not in a vehicle or while carried).", false},
     &DoDev<dev::Op::drop>},
    {{Action::dev_boots, Tab::dev, "Dev boots", "Boots: 0 log, 1 <percent> set the life (sandboxed saves only), 2 <0/1> a 1 s meter in the log, 3 <type 0..10> equip that boot type (sandboxed saves only).", false},
     &DoDev<dev::Op::boots>},
    {{Action::world_dump, Tab::dev, "World dump", "Structures (world sync): the census to the log: counts per category and net type, the nearest n (category c or -1 all, n default 16). Read only.", false},
     &DoWorld<0>},
    {{Action::world_sync, Tab::dev, "World sync", "Shared structures: 0 status, 1 snapshot now, 2 binding report, 3 counters (and the online gate's), 4 <id> one structure (and its materials), 5 <0/1> hold sending (tests), 10 <type|-1> <m> count near Sam, 11 <id|0> record round trip, 12 <id | 0> [m] Sam next to a structure (hidden runs), 13 the online gate, 14 <id | 0 nearest ladder / rope | -1 off> watch its flags, 15 <id | 0> [deg] aim the camera at a structure (hidden runs), 16 <id | 0 all within m> [m] zipline links, 17 <0/1> net census, 18 <id | -1 all> roads (auto-pavers), 19 <0/1> sign census, 20 <id | 0 nearest unfinished> dev road completion (host / solo, sandbox); on the guest [material 1..5, default 2 metals]: her dev devote of the pieces of that material she carries, sent to the host as a road spend (round 45; sandboxed saves only), 21 <n> the host refuses the guest's next n road devotes (hidden runs: her native line's test).", false},
     &DoWorld<1>},
    {{Action::dev_build, Tab::dev, "Dev build", "A structure in front of Sam: <type> <anim 0/1> [m ahead, default 8] (the game's own queue, offline; sandboxed saves only; the guest asks the host).", false},
     &DoWorld<2>},
    {{Action::dev_build_remove, Tab::dev, "Dev build remove", "Remove a structure: <id | 0 the nearest synced one> [1 dismantle (RemoveManually) | 0 the removal bits] [type: with 0, the nearest of that type] (sandboxed saves only).", false},
     &DoWorld<3>},
    {{Action::dev_build_decay, Tab::dev, "Dev build decay", "A structure's timefall durability: <id | 0 nearest> <seconds> (host, sandboxed saves only).", false},
     &DoWorld<4>},
    {{Action::dev_build_mats, Tab::dev, "Dev build mats", "Contribute to a structure as its terminal does, without the UI or the inventory: <id | 0 nearest> <0 materials | 1 repair> <share 0..1 of what the next level still needs | repair units> (sandboxed saves only; the guest's go to the host).", false},
     &DoWorld<5>},
    {{Action::dev_ladder, Tab::dev, "Dev ladder", "A ladder in front of Sam as the player's commit places one: <length m, 0 = 9.65> <mode 0/1> [m ahead, default 3] (offline; sandboxed saves only; the guest asks the host).", false},
     &DoWorld<6>},
    {{Action::dev_rope, Tab::dev, "Dev rope", "A climbing anchor with its rope in front of Sam: <length 1..30 m> <level 0..2> [m ahead, default 3] (offline; sandboxed saves only; the guest asks the host).", false},
     &DoWorld<7>},
    {{Action::tex, Tab::tools, "Tex", "Fragile's edited textures: 0 status, 1 rescan the folder, 7 resend the look; hidden runs: 2 probe dump, 3 c colour (-1 follow), 4 0/1 off/on, 5 filter 0/1/2, 9 n test pattern.", false},
     &DoTex},
    {{Action::enemy_census, Tab::tools, "Enemy census", "Enemy sync P0, read only: every MULE / Demens / warrior actor with its GUID, state, place and entity to the log: <tag> [radius m, 0 all] [flags: 1 every other actor type, 2 the MULE killed records; dev tools: 4 components (RTTI name, vtable, damage-class getter; 40 actors, boss classes first), 8 boss vitals (Cliff / Higgs actor, catcher, Titan)].", false},
     &DoEnemyCensus},
    {{Action::actor_census, Tab::tools, "Actor census", "Round 37 (G28), read only: the delivery bots, floating carriers and cargo pieces of this world with keys that do not depend on actor ids (a locator GUID, or a NameCode and a place) to the log, a CRC over the sorted keys per kind; tools/testenv/actor-census-compare.py matches two games' logs: <tag> [kinds: 1 bots, 2 carts, 4 cargo; 0 all] [radius m for the item lines, 0 all].", false},
     &DoActorCensus},
    {{Action::bt_probe, Tab::tools, "Bt probe", "BT sync B0, read only: the BT field census to the log ([bt]): gazers, their fields and killed lists, the hunter area, the catchers, the concentration meter. <op> 0 stop, 1 once a second [seconds], 2 one full dump. Hidden runs or session.ini bt_probe. Round 30, hidden runs only: 9 gazer update threads, 10 hi16 lo16 kill that locator, 11 [m] guarded crater, 12 weather dump, 14 [m] hunter area ahead. Round 31 (hidden runs; up to 5 numbers; (s) a sandboxed save): 15 [s] weather dump, 16 [s] hook threads (again: the counts), 17 forecast hash check, 18 r state s forecast write (s), 19 m radius kind mode rain spot (s), 20 [s] gazer dump, 21 [s] gazer trace, 22 hi lo kind variant gazer mirror (s), 23 hi lo deg gazer yaw (s), 24 [s] hunt dump, 25 variant own hunt (s), 26 m radius list tar record (s), 28 crater dump, 29 m fx blast (s), 30 m radius flags crater record (s), 31 catcher dump, 32 [s] catcher log, 33 [cmd] catcher bring (s), 34 s sky bit (s), 35 a real voidout at Sam (s; LAST step of a run only: it ends in the game's GameOver), 36 hi lo reason kill look (s). 27 is not built.", false},
     &DoBtProbe},
    {{Action::enemy_probe, Tab::tools, "Enemy probe", "Enemy sync P1-0, hidden runs only: 0 [m] check and pick the nearest realized MULE, 3 s path the next tests' length and path, 1 lever mode freeze / drive / release / watch, 2 s our Sam's pose onto it, 9 release, 20 lever [s]: the boss lever on the nearest Cliff (1 Occupied, 2 + held at his place, 3 + +0x1F8 bit 12; default 30 s; round 35).", false},
     &DoEnemyProbe},
    {{Action::shots, Tab::tools, "Shots", "The players' shots on the other screen (shots_sync): 0 status, 1 on, 2 off, 3 m deg our Sam beside the partner body facing it, 4 [deg] [1 steered, 2 steered then 2 s of fire] aim the camera at it, 5 target n aimed test, 6 cargo target, 8 muzzle magazine, 9 yaw pitch aim offset, 10 m the enemy replays' start along the shot, 11 x y z the steered aim at a world point (hidden runs).", false}, &DoShots},
    {{Action::shots_test, Tab::tools, "Shots test", "One replayed bullet at our own Sam (the last captured shot's ids): m ahead, flags (1 the filter keeps it, 2 no weapon, 4 no magazine, 16 leak test), count.", false},
     &DoShotsTest},
    {{Action::shots_echo, Tab::tools, "Shots echo", "Solo: our own shots replayed beside us: 0/1, m to the right (default 2.5).", false}, &DoShotsEcho},
    {{Action::enemy_sync, Tab::tools, "Enemy sync", "Enemy mirrors (enemy_sync): 0 status, 1 on, 2 off (every mirror released), 3 the mirror table, 4 the hits' outcome table; ownership (P1b: only with enemy_owner=1 on both games, off by default and not offered to players yet): 5 its table, 8 0/1 off (everything back to the host) / on; hidden runs: 6 0/1 far placement variant, 7 0/3 the teleport cadence, 9 <1 host|2 guest> <0 clear|1 down|2 limbo> a player down faked (round 23 C); issue #30: 14 <s>|0|-1 the melee diagnostic (either game), 15 <0|1|-1> the guest's mirror separation for this run.", false},
     &DoEnemySync},
    {{Action::enemy_look, Tab::tools, "Enemy look", "Hidden runs: our Sam m from an enemy, facing it: <id | 0 nearest (the guest: a frozen mirror, never one seated in a V3 truck) | -1 the one the partner faces (the guest: likewise) | -2 the newest replayed (the host: sent) shooter | -3 behind it | -4 beside its line | -5 the newest HIT's enemy | -6 the probe's pick | -7 the nearest the guest owns | -8 in front of the newest one, along its facing | -10 the same, 40 deg off its facing | -11 m off its line to the partner body: <-11> <m, default 15> [deg, default 25] (run 3) | -9 the newest outcome set (enemy_camp 3) or carried here (P1c) | -12 the fire loop (round 34, the guest): <-12> <s, 0 = 90; -1 stops it> [attack: 0 her rifle, else test HITs of it] at the nearest live mirror (never a seated V3 one) until the host's OUTCOME dead | -13 the nearest boss (round 35: Cliff / Higgs, Sam placed by dev_goto on his line)> <m> [aim height m, default 1.2]; a steered aim (shots 4 <deg> 1) then follows it.", false},
     &DoEnemyLook},
    {{Action::enemy_shot_test, Tab::tools, "Enemy shot test", "Hidden runs, the guest: 3 enemy replays level at our Sam's chest from 2 m, from a mirror's side (its hand's line and 50 deg either side): <id | 0 the last looked-at, else nearest> [1 nohurt].", false},
     &DoEnemyShotTest},
    {{Action::enemy_dump, Tab::tools, "Enemy dump", "Hidden runs (enemy hits): a MULE's actor (0..0x1000), its damage component (0..0x700) and entity +0x80..+0xA0 as hex lines: <id | 0 the probe's pick / the newest HIT's / the nearest> <tag>.", false},
     &DoEnemyDump},
    {{Action::enemy_attack, Tab::tools, "Enemy attack", "Hidden runs (enemy hits): an attack's registry entry (damage, stun, ranges, flags): <attack id>.", false},
     &DoEnemyAttack},
    {{Action::enemy_ctx, Tab::tools, "Enemy ctx", "Hidden runs (enemy hits): an attack context made and inspected, nothing delivered: <attack> <owner 1 body | 2 none | 3 sam>.", false},
     &DoEnemyCtx},
    {{Action::enemy_hit_mode, Tab::tools, "Enemy hit mode", "Hidden runs (enemy hits): the next enemy_hit's part (-1 none, -2 head, -3 chest, >= 0 an index), owner (0 credit, 1 body, 2 none, 3 sam, -1 the session's), path (0 direct, 1 query, -1).", false},
     &DoEnemyHitMode},
    {{Action::enemy_hit, Tab::tools, "Enemy hit", "Hidden runs (enemy hits): hits applied on this game with the host's apply code, 150 ms apart, then the effect line: <attack> [count] [id | 0]; the guest: only on an enemy she owns (0: the newest enemy_look); stops at a dead target.", false},
     &DoEnemyHit},
    {{Action::enemy_hit_send, Tab::tools, "Enemy hit send", "Hidden runs, the guest (enemy hits): test HITs (kind 4) at a mirror's chest to the host: <attack> [count] [id | 0 the newest look's]. P1c: the host too while it relays (at its follower of one she owns, to her).", false},
     &DoEnemyHitSend},
    {{Action::enemy_hit_watch, Tab::tools, "Enemy hit watch", "Hidden runs (enemy hits): every DamageInfo on one enemy logged at OnHit and the MULE handler (its hits pass): <id | 0> <0 off | 1 on>.", false},
     &DoEnemyHitWatch},
    {{Action::enemy_vitals_test, Tab::tools, "Enemy vitals test", "Hidden runs (round 49, shared MULE vitals; the owner game): <id | 0> <health> <stamina> (negative: unchanged) written into its own MULE's damage component, so the next VITALS carries them to the partner's copy.", false},
     &DoEnemyVitalsTest},
    {{Action::body_chain, Tab::partner, "Body chain", "Round 13 (the partner shown as the hologram or the marker): 0 the status line ('[sync] body chain: body ... last fallback ... climb ... refusals ... keys'). Hidden runs or dev tools: 1 <real n> [holo n, default 3] the next partner loads end as a load timeout (the user's cascade without a pause); 2 <ms> this game's poses say stopped (system pause) and carry no joint frames (a long paused partner, simulated); 3 the partner's character forgotten as a new link session does (its body removed); 5 <ms> this game counts as stopped for the partner body only (the game itself runs: no real pause); round 17: 7 the partner body removed and loaded again at once, its realize processed only once our Sam is asleep (open a terminal UI at once; at most 10 s): the realize-while-asleep race, made deterministic.", false},
     &DoBodyChain},
    {{Action::enemy_target, Tab::tools, "Enemy target", "Hidden runs, the host (round 20 M1 probe): <op> [id | 0] [arg]: 0 read her body / our Sam / the MULE (AI agent, faction, hostility), 1 / 2 L1 alert (perfect / plain) -> 0 her body | 1 our Sam, 3 L3 phase 1..5, 4 0/1 her body's hit watch, 7 s follow (the MULE's facing), 8 the visual stimuli read, 9 <0 remove | 1 her agent | 2 + Sam's message | 3 the decoy> her body's visual stimulus (round 20 M2).", false},
     &DoEnemyTarget},
    {{Action::enemy_own, Tab::tools, "Enemy own", "The host (enemy_owner; real games too since round 26): a forced hand-over: <id | 0 the nearest the host owns to the partner | -5 the nearest the guest owns> <1 its whole camp to the host | 2 its whole camp to the guest | 3 this one alone to the guest (a single take: the round-25 levers act on it, on by default; enemy_single_rule may hold it or take its camp instead) | 4 a single one back>.", false},
     &DoEnemyOwn},
    {{Action::enemy_camp, Tab::tools, "Enemy camp", "Hidden runs (enemy_owner, P1c): 0 the camp table (the host); 3 <id | 0 the look's> <k 0 faint | 1 sleep | 2 restrained> that outcome on this game's copy (the outcome setter).", false},
     &DoEnemyCamp},
    {{Action::enemy_restrain, Tab::tools, "Enemy restrain", "Hidden runs (round 23, the tie-up relay; the guest, or the host while it relays): <id | 0 the look's, else the nearest frozen copy not seated in a V3 truck> <0 native: k 2 on our copy, then the watch | 1 fallback: a synthetic strand HIT | 2 knockout: k 0 on our copy | 3 (round 45) bola fallback: a synthetic bola HIT>; the same send path as a real tie-up.", false},
     &DoEnemyRestrain},
    {{Action::enemy_m2, Tab::tools, "Enemy m2", "Hidden runs with enemy_m2_probes=1 (round 23 E, the M2 probes; '[probe] P<n> ...' lines; in a real game her single takes get P2 lever a by itself, round 26): 0 checks; 1 <id | 0> <s> a copy's knowledge (PlayerVisual of our Sam: fresh / stale / none); 2 <id | 0> <lever 0 a | 1 b | 2 c | 3 d'> the guest's push timing after a hand-over; 3 the perception reads; 4 <id | 0> <s> the raycast from a copy's eye to our Sam; 5 <id | 0> <s> the host's notice timing; 6 [id | 0] [m] a seated MULE's parent chain and ride fields.", false},
     &DoEnemyM2},
    {{Action::enemy_l1, Tab::tools, "Enemy l1", "Hidden runs only (round 27 M1, the L1 probe; '[probe] L1 ...' lines): 0 checks + reads; 1 <0 | 1> her stimulus off / L1; 2 <vis x100> her +0xA4 forced; 3 <id> <s> the watch; 4 <arm 1 A | 2 B | 3 C | 4 D | 7 G> <id> an arm starts; 5 <0 standing | 1 crouched> her own stimulus (the guest); 6 <id> [s] re-calm its camp; 7 <id> [attack] the melee query at her chest; 8 the arm ends; 9 stop.", false},
     &DoEnemyL1},
    {{Action::enemy_tgt, Tab::tools, "Enemy tgt", "Round 27 M2-M4 ('[enemy] pstim / tgt ...' lines; 0 any session, the rest hidden runs only): 0 status; 1 <0 | 1> the partner stimulus off / back to the key; 2 <vis x100> her +0xA4 forced (-1 back to SPV1); 3 <id> [s] the watch; 4 <arm 1..9> <id> a labelled arm; 5 <id> <0 | 1 her | 2 Sam> a forced pick; 6 <bits | -1> the redirect bits for this run (32 the shoot actor); 7 <id> [arm code] the geometry and shoot lines (its validity by that arm's rule); 8 the arm ends; 9 <n> create / remove cycles; 10 the crash-reporter guard test (a guarded fault); 11 <id> <arm 1..9> the arm at geometry: op 4 once her geometry is valid for the arm (or 2.5 s), our Sam placed first for TF0 / TF1 (170 m, 40 deg off her line) and CS (5 m along its facing); 12 [0 | 1] the destroy guard's removal simulated on the partner body (12 0 ends it); 13 the game's own removal of the partner body (ends her body: the last step); 14 <1 [s] | 0 | 2 | 3> the attack probe (session.ini enemy_phit_probe=1; '[phit] ...' lines): 1 the watch on for s seconds (default 60, max 300), 0 off + summary, 2 the summary now, 3 the status (in hidden runs the hooks go in first); the PHIT relay (round 28 E2, enemy_partner_melee != 0, hidden runs): 5 <m> the dodge test (0 off), 6 <attack> a local apply test on the guest, 7 the relay status, 8 <0 | 1 | 2 | -1> the apply mode for this run (-1 the key).", false},
     &DoEnemyTgt},
    {{Action::enemy_stall_test, Tab::tools, "Enemy stall test", "Round 34 H, hidden runs only (the boss watchdog's B1 test): <s> (0 ends it): the host sends no SEN1 for s seconds; the guest holds her mirrors' silence release for s seconds (a statue the watchdog must find: B1, then its fallback F1 releases it).", false},
     &DoEnemyStallTest},
    {{Action::odra, Tab::tools, "Odra",
      "Round 28 P4 / O3, the Odradek probe and scan sync (session.ini odradek_probe=1 or odradek_scan_sync=1; '[odra] ...' lines): 0 the state dump; 1 <0 | 1> the watch (the "
      "transition lines) off / on; 2 a local scan (hidden runs or dev_tools); 3 <m> [mode] the survey replayed m metres ahead of Sam "
      "(default 20; mode 1 forces mode 1, 0 or absent = op 4's mode); 4 <mode> the replay mode: 0 the survey component only, 1 the finished wave moved there first"
      "; 5 <m> [mask] a test partner scan m metres ahead shown here (probe); 6 <mask> the start steps (probe; 1 wave 2 emit dir 4 slot 8 sensor 16 front 32 system 64 survey, default 127); 7 the scan sync status; 8 <m> a test scan m metres ahead sent to the partner (needs odradek_probe=1 and odradek_scan_sync=1).",
      false},
     &DoOdra},
    {{Action::odra_replay, Tab::tools, "Odra replay",
      "Round 28 P4 (odradek_probe=1, hidden runs or dev_tools): x y z, the survey shown from that point (z 0: Sam's height); refused "
      "while the local scan or a survey runs, beyond 300 m, within 1.5 s of the last.",
      false},
     &DoOdraReplay},
    {{Action::dev_marker, Tab::dev, "Dev marker", "Map markers: 0 log them, 1 <m east> <m north> add one there through the game's own add (hidden runs only).", false},
     &DoDev<dev::Op::marker_test>},
    {{Action::dev_give, Tab::dev, "Dev give",
      "Give Sam gear (sandboxed saves only; up to dev_give_max_kg a press): 1 weapons, 2 throwables, 3 tools, 4 equipment, 5 supplies, 6 late, 7 custom, 0 <baggage code> [count].",
      false},
     &DoDev<dev::Op::give>},
    {{Action::dev_cargo, Tab::dev, "Dev cargo",
      "Delivery cargo on Sam (sandboxed saves only; dev_give's budget): 1 <n> [count] give list entry n, 6 <code> [count] by NameCode, 2 drop the newest given piece, 3 pick it up again, 4 status, 5 the game's cargo catalogue, 7 <percent> wear the newest given piece on Sam (contents life and coating), 11 <material 1..5> [n] the game's n-th raw material piece of that kind (round 45).",
      false},
     &DoDev<dev::Op::cargo>},
    {{Action::dev_kill, Tab::dev, "Dev kill",
      "Sam's health to 0 through the game's own health setter (0x1427400F0, byte-checked): he dies (round 38: the guest's down-in-the-open-world test; sandboxed saves only, never a real save; not while carried or in a goto). v0 > 0: his health to v0 instead (a damage below the current value; he lives).",
      false},
     &DoDev<dev::Op::kill>},
    {{Action::dev_gameover, Tab::dev, "Dev gameover",
      "The game's own GameOver request (DSMissionLogicCommand GameOver 0x1433C9A60, byte-checked: type 1, reason v0 or 13 as a voidout's, no mission): the Game Over screen follows (round 38: the guest's Game Over test; sandboxed saves only, never a real save; not while carried or in a goto; once per 20 s).",
      false},
     &DoDev<dev::Op::gameover>},
    {{Action::dev_faint, Tab::dev, "Dev faint",
      "The game's own Faint request (0x14341F3D0, byte-checked): the Faint flow runs as when MULEs knock Sam out (game state bit 14, the fade, Sam moved to the wake point, the fade in). v0 v1 [v2] the wake point (x y [z]); 0 0: the game's own (the player system's first valid candidate). Round 38: the faint regroup test; sandboxed saves only, never a real save; not while carried or in a goto; once per 30 s.",
      false},
     &DoDev<dev::Op::faint>},
    {{Action::dev_fasttravel, Tab::dev, "Dev fasttravel",
      "The game's own fast travel (DSMissionLogicCommand FastTravel 0x1433C9A10, byte-checked, as a mission script's): the FastTravel flow runs (game state bit 12, the fade, Sam put at the construction point, the fade in). v0 the point's id (a delivery point's locator id); 0: the nearest listed place of this area more than 1 km away. The point is looked up first (it must be a live point of this area). Round 41: the fast travel follow test; sandboxed saves only, never a real save; not while carried or in a goto; once per 30 s.",
      false},
     &DoDev<dev::Op::fasttravel>},
    {{Action::truck_v3, Tab::tools, "Truck v3",
      "session.ini vehicle_truck_probe=1 (round 28 P2, read-only; '[truckv3] ...' lines): 0 the watch off + status; 1 [s] the watch (board / leave / drive lines); 3 the V3 status (round 28 T1, vehicle_mule_v3; any probe key); 4 the T2 seat status (round 29, vehicle_mule_seat; any probe key); 8 the seated MULEs in their truck's frame + capsule; 9 the controller identity of every MULE-driven vehicle.",
      false},
     &DoTruckV3},
    {{Action::bt_sync, Tab::tools, "Bt sync", "BT field sync B1 (bt_sync=1|2 in session.ini): <op> 0 the status line ([bt] sync status), 1 FIELD at the next census; hidden runs: 3 a test VOID, 4 a test NOTICED, 5 a test TROUBLE sequence, 6 a test GZST to the partner, 7 hi16 lo16 a real kill of that gazer here (0 0 nearest; sandboxed save) sent as KILL. Round 31 (the feature modules): 8 [secs 8..120, default 20] test HUNT / PULLED, 8 -1 1|0 real-save rehearsal of the rain spots (bt_hunt); 9 [m] [mode] test voidout, 9 1|0 4 the real-save stand-in (bt_void); 10 [m] test catcher (hidden runs: a test Quad (lion) m ahead, default 20, 1..500; SPAWN 100/60/20 %, GONE at 4.5 s); 11 <sub> <arg>: bt_extra's test (0 [field] test RESPAWN on the host, 0 = the nearest gazer's field; 1 [s] the sky call for s seconds; 2 1|0 the real-save stand-in for the RESPAWN gate); 12 [x y | 0 1|0 2|0 3] test tar HUNT (bt_tar); 13 <m> the mirror test (bt_mirror: 0 status, 1 turn only as a real-save guest, 2 normal); hidden runs, a sandboxed save, <hi16 lo16> the gazer (0 0 = the nearest): 14 / 16 a test hurt of a half / 30 % of its health (18: the same as 16 at the next 4 s mark of the clock), 15 / 17 one real hit (blood grenade / blood bullet) on a realized gazer.", false},
     &DoBtSync},
    {{Action::scene, Tab::tools, "Scene",
      "Round 32 B, the cutscene presence ('[scene] ...' lines): 0 the state once (game state, Sam bound, frame / stop frame, root GUID, the partner's CUT, the hold); 1 <1 | 0> the probe on / off (every change logged with a timestamp); hidden runs or dev_tools: 2 [mode, default 3] open the cutscene pause (DemoPause), 3 close it (OnContinue), 4 skip the cutscene through the pause menu's Skip (while it is open; a linked guest's is refused). Round 32 C: 5 pause / 6 resume as the player's Options does (our own cutscene: open / close our pause, the partner follows; a guest held behind the host's cutscene: PAUSE / RESUME to the host). Round 32 E: 7 the linear section state once (the host's area tracker, AREA, the guest's section hold). Round 38: hidden runs only, the host: 8 <1 | 2 | 0> [s, default 20] the AREA carries a fake Game Over / Knot Space for s seconds (0 clears it; the host's game untouched); the guest: 9 Keep playing (as the F9 menu's button, while held behind the host's cutscene); 10 accept the open faint regroup offer (as F / the pad's X held; hidden runs only). Round 41 (G58), hidden runs only, the guest: 11 <s> [1] her area follow waits s seconds (0 releases it; no hold), 1: the next follow takes the host's pose as not fresh (the facility path).",
      false},
     &DoScene},
    {{Action::story_follow, Tab::tools, "Story follow",
      "Round 32 D, story follow in a host_save=1 session ('[coop] ... story ...' lines): 0 the state once (host: on/off, armed, the target, a "
      "queued save, the last offer; guest: the gate, the last verify). Hidden runs only, host: 9 a fake story change (the trigger arms; the "
      "game's next save, e.g. story_save 1, is offered as reason 6).",
      false},
     &DoStoryFollow},
    {{Action::mission, Tab::tools, "Mission",
      "Round 39 G45, the mission steps in a host_save=1 session ('[mission] ...' lines; mission_watch=1): 0 the status line (the world's nodes, "
      "runs, the ones ahead of the host, the refused ones; the host's NODE relay or the guest's feed); 2 the node tables to the log (this "
      "game's, the global handlers', the guest: the host's). Hidden runs or dev_tools, the guest: 1 <1|0> her hold on / off (mission_hold).",
      false},
     &DoMission},
    {{Action::dev_infolog, Tab::dev, "Dev infolog",
      "Round 40, the game's own info log (the small lines at the side of the screen; native_ui.cpp, '[nativeui] ...' lines): 0 the status "
      "line (the manager, its table, the ring count). Dev tools on a sandboxed save: 1 [n] post the test line 'Stranded Together: native "
      "info log test #n'; 2 <item> a localized line (0 order undertaken, 1 order completed, 2 delivered, 3 completed, 4 connection) with a "
      "test argument; 3 the test line twice (the second is dropped as a duplicate).",
      false},
     &DoDevInfolog},
    {{Action::order_track, Tab::dev, "Order track",
      "Round 40, the cuff order list's show / hide (order_relay.cpp, '[orders] track ...' lines): 0 this game's orders in progress with "
      "their hidden bit, flags and kind (the guest: the host's bit too), the destination marker count, the mirror's counts. Dev tools on "
      "a sandboxed save: 1 <mission id> <1 hide | 0 show> this game's order through the game's own setter (on the host: the guest's "
      "copy follows it).",
      false},
     &DoOrderTrack},
    {{Action::sub_relay, Tab::dev, "Sub relay",
      "Round 39 G48, the host's subtitle lines in the guest's own subtitles (sub_relay.cpp, '[sub] ...' lines): 0 the status line (lines "
      "sent / received / shown / not shown and why, the removals, the native path's checks). Dev tools or a hidden run: 1 [s] a test line "
      "'Stranded Together: subtitle test #n' in this game's own subtitles through the same native path as a relayed line (a text resource of "
      "the mod's, the game's own subtitle request), removed after s seconds (default 4). Round 18 (B3b), hidden runs, the host: 9 [s] one "
      "synthetic Kana line to the guest as a cutscene line of his (how her game draws it, sub_lang), its removal sent after s seconds (default 8).",
      false},
     &DoSubRelay},
    {{Action::timers, Tab::tools, "Timers",
      "Round 39 G46, the order timers ('[timers] ...' lines; cutscene_sync=1 and order_relay=1): 0 this game's mission and count timers "
      "with the wall-clock time each one ends (the guest: the host's as ORD1 counts them, and her copy of each compared with his). Hidden "
      "runs (sandboxed saves): 1 <s left> [mission id] set this game's running timer (its own SetCurTime), 3 <mission id> [timer id] start "
      "an idle one (its own Start). Hidden runs or dev_tools, the guest: 2 <1|0> her timer hold (timer_hold), 4 <1|0> her timer sync "
      "(timer_sync).",
      false},
     &DoTimers},
    {{Action::boss_hit, Tab::tools, "Boss hit", "Round 35 S1, hidden runs or dev_tools, the host or solo: credited hits on this game's Cliff with the host's apply code, 150 ms apart, gated as her relayed hits are ('[boss] hit test #n cliff <id> attack 0x..: applied (life a -> b)' or 'refused (why)'): <attack | 0 = 0x47> [count] [class: 0 any, 1 cliff, 2 higgs (S2; attack 0 = 0x104)].", false},
     &DoBossHit},
    {{Action::boss_hit_send, Tab::tools, "Boss hit send", "Round 35 S1, hidden runs or dev_tools, the guest with her Cliff copy frozen (shared): test hits at its chest relayed to the host as BHT1 ('[boss] her hit #n on cliff <id> ...: sent', then the host's result): <attack | 0 = 0x47> [count] [amount] (round 47: the hit's amount, at most 500; 0 or none: the attack's own).", false},
     &DoBossHitSend},
    {{Action::boss_share, Tab::tools, "Boss share", "Round 35 S1: the shared Cliff's status line ('[boss] share: role, mode, capability, mirror, frozen, place error, pose slot, life host / hers, hits, SBS1 / BHT1 counts').", false},
     &DoBossShare},
    {{Action::order_cargo, Tab::dev, "Order cargo",
      "Round 40 M6 G50, her copy of the host's order cargo (cargo_strip.cpp, '[cargo] ...' lines): 0 the status line (strip_order_cargo, "
      "the delete path's byte checks, passes, stripped / locked / left counts, broken orders) and a census of every piece this game's Sam "
      "carries with its verdict (order cargo: list item attribute 0 with an order link, not a gear case). Dev tools or a hidden run, a "
      "host_save=1 guest in the host's world: 1 the after-load pass now (strip_order_cargo decides: strip, lock or only log); 2 [mode] "
      "(round 19, bag_edit_gate) strip_order_cargo for this session (1 strip, 2 lock; 0 unchanged) and this world's pass re-armed through "
      "the gate (it waits while a terminal / cargo menu, a cutscene or a load is up). 0 also logs the gate's line.",
      false},
     &DoOrderCargo},
    {{Action::partner_map, Tab::dev, "Partner map",
      "Round 41 M7 G59, the host on the guest's map (partner_map.cpp, '[pmap] ...' lines): 0 the partner marker's state (its route, its "
      "place against the host's pose, why it is shown or not, the counts) and every user marker in this game's map pool; the guest: "
      "1 <0|1> the marker off (removed at once) / on for now. Never a marker on the host's map.",
      false},
     &DoPartnerMap},
    {{Action::ping, Tab::dev, "Ping",
      "Round 41 M7 G60, pings (ping_relay.cpp, '[ping] ...' lines): a user marker you place on the map pings the partner (the guest's "
      "game shows it 15 s as its own map marker, the host's game as one info-log line). 0 the state and every user marker in this "
      "game's map pool; 1 <m east> <m north> a test ping at that offset from Sam (no marker here).",
      false},
     &DoPing},
    {{Action::far_apart, Tab::dev, "Far apart",
      "Round 41 M7 G61, the players far apart (far_apart.cpp, '[far] ...' lines): 0 the guest's state (in range, far, another region), "
      "the host's distance and areas, the lines posted. Her info log says when the host is far (enemies and vehicles not shared) "
      "and back in range.",
      false},
     &DoFarApart},
    {{Action::guest_kit, Tab::dev, "Guest kit",
      "Round 42 M8 G62, her own kit across loads of the host's save (guest_kit.cpp, '[kit] ...' lines): 0 the status line (guest_kit, "
      "the add path's byte checks, passes, added / removed / kept counts, her snapshot) and a census of her kit on Sam (dev give's allow "
      "list, never order cargo). Dev tools or a hidden run, a host_save=1 guest in the host's world: 1 snapshot now, 2 the after-load "
      "pass now against the snapshot (guest_kit decides: restore or only log).",
      false},
     &DoGuestKit},
    {{Action::guest_cosmetics, Tab::dev, "Guest cosmetics",
      "GitHub issue #29, her own cosmetics across loads of the host's save (guest_cosmetics.cpp, '[cosmetics] ...' lines): 0 the status "
      "(guest_cosmetics, the byte checks, restores / writes, her look now read from her Sam's inventory and her snapshot). Dev tools or a "
      "hidden run, a host_save=1 guest in the host's world: 1 snapshot now, 2 the restore now against the snapshot.",
      false},
     &DoGuestCosmetics},
    {{Action::guest_state, Tab::dev, "Guest state",
      "Round 50 (r14), the guest's saved state on the host's machine (guest_state.cpp, '[gstate] ...' lines): 0 the status (guest_state, "
      "the stored state, the verdict for this world, what was put back). The guest: 1 compose and send her state now; 2 log her pack's "
      "customization block (read only). r15 (B4), dev tools or a hidden run: 3 <op> <a> <b> her pack's customization (guest_state_backpack): "
      "3 0 dump the block, 3 1 <colour> set the paint, 3 2 <0..8> set the figure, 3 3 [cell] move a 1x1 patch, 3 4 remove a grenade pouch, "
      "3 5 / 3 6 the guest: put on a test layout (6: with this world's latest figure and patch), 3 7 the unlock table.",
      false},
     &DoGuestState},
    {{Action::resource_ledger, Tab::dev, "Resource ledger",
      "Round 42 M8 G63, the host pays for what the guest spends (res_ledger.cpp, '[kit] ...' lines): 0 the status line (resource_ledger, "
      "the partner takes it, the spends sent / paid / short, resends answered seen before, this game's chiral crystals). Dev tools or a "
      "hidden run, a host_save=1 guest on her sandbox in the host's world: 1 resend the newest answered spend (the host must answer "
      "seen before, never a second debit), 2 <n> a test spend of n chiral crystals (AddChiralCrystalCount(-n), sent with the dev flag: "
      "the host pays it only while his saves are sandboxed); 3 the material pieces Sam carries (read only, any role; round 45).",
      false},
     &DoResourceLedger},
    {{Action::bb_state, Tab::dev, "BB state",
      "Round 42 M8 G64, the partner's BB on the partner body's pod (bb_state.cpp, '[bb] ...' lines; no UI): 0 the status line (own and "
      "partner state, BBS1 counts, the pod looks); 1 the probe (every BB field read, the pod-black bit, the pods' shader variables: "
      "read only); 2 <s> <leg> watch this game's BB s seconds (leg 1 control, 2 mirror); 3 <pct> dev tools or a hidden run, a "
      "sandboxed guest only: her stress set through the game's SetBBStressByRate; 4 <0|1> send the real pod light; 5 <mirror on> "
      "the kAgitOnHost gate verdict from the two legs.",
      false},
     &DoBbState},
    {{Action::hey, Tab::dev, "Hey",
      "Round 42, the 'Hey' call relayed (hey_relay.cpp, '[hey] ...' lines; no UI: the partner's game plays the shout from this "
      "player's body): 0 the status line (the watched shout sites, HEY1 sent / received / played); 1 [n] dev tools and redirected "
      "saves only: Sam shouts the on-foot call n (0..3) through the game's own voice enqueue, and it goes to the partner as a shout; "
      "2 <0|1> test only (the same gate): this player's shouts are sent as Sam's (a partner who is not Sam is never played).",
      false},
     &DoHey},
    {{Action::like_relay, Tab::dev, "Like relay",
      "Round 48 (M14 G123), the guest's likes shown on the host (like_relay.cpp, '[like] ...' lines; no UI of the mod's: the game's own "
      "like counter pop, Sam's ReceivedLike line, one info-log line a session; his likes and save never change): 0 the status line; "
      "1 [n] the guest, hidden runs or dev tools on redirected saves: n test likes (default 1) sent to the host as hers; 2 [n] the "
      "host, the same gate: n test likes shown here as if she sent them.",
      false},
     &DoLikeRelay},
    {{Action::look_sync, Tab::dev, "Look sync",
      "Round 48 (M14 G120 / G128), the partner's look (partner_look.cpp, '[plook] ...' lines; nothing drawn by the mod: the game's own "
      "skeleton light values put on the partner's skeleton pieces): 0 the status line; 1 the probe: our paint amounts, battery and every "
      "shader variable of Sam and of the partner body (read only); 2 <fraction> hidden runs or dev tools on redirected saves: our suit "
      "battery set to that fraction of its maximum; 3 <0|1> the partner's skeleton light off / on.",
      false},
     &DoLookSync},
    {{Action::settings_match, Tab::dev, "Settings match",
      "Round 48 (M14 G126), the game difficulty compared with the partner's (settings_match.cpp, '[settings] ...' lines; no UI of the "
      "mod's: one line in the game's own info log on a mismatch): 0 the status line; 1 <d> hidden runs or dev tools on redirected saves: "
      "our profile difficulty set to d (0 Very Easy .. 4 Very Hard; -1 one that differs from the partner's, -2 the partner's, -3 back to "
      "the value before the first test); 2 <0|1> the same gate: difficulty_follow off / on for this process (a sandboxed guest only).",
      false},
     &DoSettingsMatch},
    {{Action::npc_double, Tab::dev, "Npc double",
      "Round 48 (M14 G129), the NPC double guard (npc_double.cpp, '[double] ...' lines; nothing drawn: the partner body is swapped "
      "for the porter body while a story NPC of the partner's character is within 30 m): 0 the status line; 1 <m> hidden runs or dev "
      "tools on redirected saves: the next scans see a test double m metres from the partner body (-1 off); 2 one scan's entities "
      "within 40 m of the partner body to the log.",
      false},
     &DoNpcDouble},
    {{Action::throw_sync, Tab::dev, "Throw sync",
      "Round 46, throwables on the other screen (throw_sync.cpp, '[throw] ...' lines; no UI: the partner's throws are drawn as "
      "collision-off props along their arc): 0 the status line (watched, sent, the partner's drawn, the props); 1 <kind> [speed] "
      "hidden runs or dev tools on redirected saves: a test throw from Sam's hand (no game entity, a computed arc sent as THR1; "
      "kind 1 grenade, 2 hematic, 3 electric, 4 smoke, 5 EX, 6 shell, 7 spear), taken as her newest throw; 2 [kind | 0 all] the "
      "props of those kinds loaded now (hidden).",
      false},
     &DoThrowSync},
    {{Action::bt_sense, Tab::dev, "Bt sense",
      "Round 46 (M12 G103 / G104), BTs that sense the partner (bt_sense.cpp, '[bt] sense: ...' lines; no custom UI: the game's info log "
      "and, on a host_save=1 guest, one of her game's own user markers): 0 the status line and the sensing records (this game's gazers "
      "that sense the partner's body; HGZ sent / received; the host-only episode and its marker); 1 [m north] hidden runs, the host: a "
      "test HGZ with one host-only entry m north of her body (default 20), once a second for 10 s, then the end.",
      false},
     &DoBtSense},
    {{Action::catcher_link, Tab::dev, "Catcher link",
      "Round 46 (M12 G105), an open-world catcher fight shared by life (bt_catlink.cpp, '[bt] catlink: ...' lines; no UI; catcher_link=1 "
      "on both games): 0 the status line and every catcher record of this world (key, type, life / max, parameter radius, flags, "
      "distance); 1 <amount> [n] the host or solo, hidden runs or dev tools: n test applies on this game's nearest catcher through the "
      "host's apply (boss_hits_lethal=0: never below 1; =1: one that ends it leaves 0.01 and the game's own hematic hit finishes it); 2 <amount> [n] the guest, hidden runs or dev tools: n measured test hits (kind 4) relayed to the "
      "host's catcher (her pair's, else his nearest in her view); 3 <0|1> hidden runs: the catcher command (0 the open-world bring, "
      "1 all retreat) without a hook; 4 hidden runs, the guest: her paired catchers retreat now; 5 (round 47, M13 G106) the puppet's "
      "status and this world's catcher census (each record's catcher components and life, read only); 6 [attack] [amount] (round 47, "
      "M13 D2) the guest with host_save=1, hidden runs or dev tools on a sandboxed save: one real game hit (default attack 0x168) on her "
      "paired catcher through the game's OnHit, measured by her detour and relayed as hers.",
      false},
     &DoCatcherLink},
    {{Action::war_gimmicks, Tab::dev, "War gimmicks",
      "Round 47 (M13 G111), the war sections' gimmicks (war_gimmicks.cpp, '[war] ...' lines; no UI; war_gimmicks=1 on both games): 0 the "
      "status line (the fire detour, her launchers frozen or not, fires and holds) and this world's census (shell launchers, airplanes, "
      "fixed guns; the nearest launchers' state); 1 [shots] [radius m] hidden runs or dev tools on redirected saves: the nearest launcher "
      "that can aim (default within 600 m) gets a burst of shots (default 3, at most 10) that the game's own update fires (held on a "
      "frozen guest: no shell made).",
      false},
     &DoWarGimmicks},
    {{Action::section_content, Tab::dev, "Section content",
      "Round 47 (M13 G112 + G113), the story content beyond the follow and the DC rematches (section_content.cpp, '[content] ...' lines; "
      "no UI but the guest's one info-log line when the host starts one): 0 the status line (the catalogued missions in the host's "
      "orders, the post-game return's state, counters); 1 <id> a mission id's catalogue row and, a rematch, its co-op path with this "
      "game's session.ini; 2 <0|1> the host, hidden runs or dev tools on redirected saves: a stand-in staff roll on / off (only the "
      "post-game watch and the follow save's safe point see it; nothing in the game changes).",
      false},
     &DoSectionContent},
    {{Action::world_cargo, Tab::dev, "World cargo",
      "Round 43 (M9 G68), cargo on the ground in both worlds (world_cargo.cpp, '[wcargo] ...' lines; no UI: the partner's pieces "
      "are drawn as collision-off props): 0 the status line (the census, the props, the host's cargo table and its owners); 1 this "
      "game's census of cargo on the ground near its Sam in the log; 2 [sid] the guest asks the host for one of his pieces (the "
      "nearest drawn prop, or session id sid): the host's table answers (refused until G69's hand-over; one native info-log line); "
      "3 <0|1> the host, dev tools and redirected saves only: a grant is decided in the table only (tests of the pick-up race); 4 the "
      "guest's follows (GitHub issue #31); 5 [NameCode] [m] the guest, dev tools: her Sam put next to her copy of his piece, facing it; "
      "6 / 7 [NameCode] [m] the host next to his piece at her drop / held for her (else shown again after its hold); 8 <NameCode> [m] "
      "this world's pieces of a NameCode (a material's amount too); 9 (r15) the guest: her world epoch raised without a reload, CARRY now; "
      "10 the newest CARRY; 11 <NameCode> (r15, cargo_drop) the guest, dev tools: her next drop of that NameCode goes as thrown; 12 the "
      "host's cargo drop ledger / the guest's tracks in the log (0 also logs the cargo drop line); r16 (cargo_menu_ground, dev tools and "
      "redirected saves): 13 [NameCode] the cargo menu's put-down of the newest such piece on this Sam (into the menu's ground carrier); "
      "14 [slot | NameCode] [1] the menu-open adoption of a piece lying within 4 m (his held piece: also the menu's take, H5; 1: past "
      "cargo_hold_menu's filter); 15 [1] the menu-close release (1: the game's own close path); 16 (r20, cargo_hold_menu) the cargo "
      "menu, its ground column, its rows and the held pieces in the log (the guest: her keep of held cargo too, r16); 17 (r20) with a "
      "cargo menu up: its snapshot saved and restored (a cancelled preview).",
      false},
     &DoWorldCargo},
    {{Action::handover, Tab::dev, "Handover",
      "Round 43 (M9 G69), the hand-over (handover.cpp, '[hand] ...' lines; no UI but one line in the game's own info log): a piece "
      "of the host's order cargo granted to the guest stays where it lies in his world and is a proxy on her Sam until the grant "
      "ends (the link, her reload, his pick-up). 0 the status line (the host's holds, the guest's proxies, the counters); 1 "
      "<NameCode> the pieces of that NameCode in this world, on Sam / on the ground / elsewhere (read only: the save proof's count).",
      false},
     &DoHandover},
    {{Action::delivery, Tab::dev, "Delivery",
      "Round 43 (M9 G67 + G74), her delivery of the host's order cargo (delivery.cpp, '[dlv] ...' lines; no UI but one line in each "
      "game's own info log): her terminal never consumes a proxy of his piece; the host's game delivers his piece through the game's "
      "own terminal path, exactly once per delivery id. 0 the status line (the host's ledger, the guest's pending deliveries); 1 "
      "[sid] the guest: her proxy's delivery asked of the host without a terminal; 2 [sid] the guest: her game's own terminal path "
      "for that proxy (builder + evaluation through the detour; sandbox only); 3 <order id> the order's delivery point and state.",
      false},
     &DoDelivery},
    {{Action::store_guard, Tab::dev, "Store guard",
      "Round 43 (M9 G70 + G72 phase 1), the guest's lockers, postboxes, MULE posts and recycling refused in her sandbox "
      "(store_guard.cpp, '[store] ...' lines; no UI but one line in her game's own info log): the detour on the cargo menu's move "
      "refuses a take from or a store into them and a recycle. 0 the status line; 1 the census of this game's cargo by box and its "
      "fingerprint (read only); 2 <kind> the guest: a refused move through the game's own menu move (1 locker take, 2 locker store, "
      "3 recycle, 4 postbox take, 5 MULE post take; sandbox only; nothing moves).",
      false},
     &DoStoreGuard},
    {{Action::vehicle_cargo, Tab::dev, "Vehicle cargo",
      "Round 43 (M9 G71), the host's cargo in shared vehicles (vehicle_cargo.cpp, '[vcargo] ...' lines; no UI but one line in her "
      "game's own info log): his census of each shared vehicle's carrier is the truth, her copy is cleared of his pieces and draws "
      "them as props. 0 the status line; 1 the census (read only); 2 [k] [vehicle] the guest: her unload request for his k-th piece "
      "(a hand-over request); 3 [NameCode] [slot type] the host: a probe of the game's own cargo menu move into the nearest shared "
      "vehicle (sandboxed saves only; nothing moves: a capacity check); 4 the guest: her proxy's load into it through the store guard's detour (refused).",
      false},
     &DoVehicleCargo},
    {{Action::mule_theft, Tab::dev, "MULE theft",
      "Round 43 (M9 G73), a host MULE's grab at the guest steals her hand-over proxy into his MULE post (mule_theft.cpp, '[mtheft] ...' "
      "lines; no UI but one line in each game's own info log); her MULEs that are his frozen mirrors are told no when they ask to take a piece. 0 the "
      "status line; 1 the host: his live MULE posts and the nearest (read only); 2 the host: a simulated grab at her body (the real "
      "theft step: his piece into his nearest MULE post, her proxy removed; dev tools and redirected saves only); 3 [0 | 1] the guest: "
      "the MULE guard's check (a real frozen mirror, or with 1 a MULE she owns, asked for a real piece; nothing moves); 4 where this "
      "world's pieces lie (read only).",
      false},
     &DoMuleTheft},
    {{Action::bots, Tab::dev, "Bots",
      "Round 44 (M10 G75), buddy and delivery bots (bot_share.cpp, '[bots] ...' lines; no UI but one line in the guest's own info "
      "log when her bot dispatch is refused): the guest holds her sandbox's copies of the host's bots (hidden, asleep) and mirrors "
      "the ones he has out (BOT1). 0 the status line and one line per bot of this world; 1 the bot census (read only); 2 [radius m] "
      "the host: call his nearest bot to follow him (one in his hangar is placed beside him and launched with the game's own launch; "
      "then the game's AI-mode setter, Follow; dev tools and redirected saves only); 3 the place-error summary (v[1] = 1 resets it); "
      "4 [radius m] the guest: her own dispatch, simulated (her nearest hangar bot launched beside her; the next scan refuses it).",
      false},
     &DoBots},
    {{Action::carriers, Tab::dev, "Carriers",
      "Round 44 (M10 G76), floating carriers shared (carrier_share.cpp, '[carriers] ...' lines; no UI): the world whose Sam pulls / rides a "
      "carrier owns it (the guest's CLAIM, the host's GRANT); the owner's CAR1 frames pose the other world's copy (actor id + home). 0 the "
      "status line; 1 [m] the carrier census (read only); 2 [m] deploy (dev tools and redirected saves only): our nearest carrier placed "
      "3 m beside our Sam (a stand-in for a fresh deploy); 3 <1|0> pull (dev): the game's own cart attach with our Sam plus the dev tow "
      "(kept within 4 m of Sam, counted apart) / detach and the moved distance; 4 the place-error summary (v[1] = 1 resets it); 5 [id] "
      "a carrier's distance from its home; 6 <0|1> (the host, dev tools and redirected saves only; round 45) the stale-view test: 0 "
      "his ownership records start over as his world reload does, 1 he takes back hers as a link drop does.",
      false},
     &DoCarriers},
    {{Action::vehicle_battery, Tab::dev, "Vehicle battery",
      "Round 44 (M10 G83), a shared vehicle's battery follows its VOWN owner (vehicle_battery.cpp, '[vbat] ...' lines; no UI): VBT1 once "
      "a second and at each handoff, the game's battery notify. 0 the status line; 1 [m] read the nearest shared vehicle's battery and "
      "our VOWN view of it; 2 <fraction 0..1> [m] (dev tools and redirected saves only) set the nearest shared vehicle's battery.",
      false},
     &DoVehicleBattery},
    {{Action::garage, Tab::dev, "Garage",
      "Round 44 (M10 G82), the garages in co-op (garage_share.cpp, '[garage] ...' lines; no UI but one native info-log line): the host's "
      "parking census (PARK) against the guest's, her store of the host's vehicle refused in her sandbox. 0 the status line (with the online "
      "vehicles' counters); 1 our census now; 2 (guest) the compare with the host's newest PARK; 3 [m] the store decision for the nearest "
      "shared vehicle within m (default 30) as if it stood on the lift (read only; a refusal posts the guard's native line); round 45: 4 [kind] [m] "
      "(host; dev tools and redirected saves only) a vehicle (default 2 truck, variant 0) m ahead (default 8) through the game's own spawn, its "
      "request shaped like another player's online vehicle (flags 0xC0A: 0x800, category 2): the enqueue's admission, ADD ONLINE, her LOCAL mirror.",
      false},
     &DoGarage},
    {{Action::crash_test, Tab::dev, "Crash test",
      "Round 49 (M15 G132 + M2 G13), crash evidence (crash_dump.cpp, '[crash] ...' lines; no UI): 0 the status line (minidumps on or off, "
      "the folder, the dumps there); 1 hidden runs or dev tools on a sandboxed save: the next per-frame tick faults inside its guard "
      "('[crash] test: the per-frame tick faults now', then '[mod] EXCEPTION in the per-frame sync' and the emergency stop: co-op is off "
      "for the rest of the run, the game keeps running); 2 the same gate: a test minidump without a crash ('crash-<time>-<pid>-test.dmp' "
      "in the crash folder, for Collect logs).",
      false},
     &DoCrashTest},
    {{Action::steam_selftest, Tab::dev, "Steam selftest",
      "Round 49 (M15 G131), the one-PC proofs of the Steam path (steam_selftest.cpp, '[steamtest] ...' lines; no UI): 0 the last verdict; "
      "1 hidden runs or dev tools on a sandboxed save: on its own thread, Steam acquired (in a UDP game too), then P an in-process "
      "ISteamNetworkingSockets012 socket pair (no network loopback) with two of our SteamTransports on the connection leg (the "
      "session.ini send config applied through SetConfigValue) and two link v2 ends: handshake, 500 frames, 64 reliable messages in "
      "order, every message released; then M SendMessageToUser to our own SteamID on test channel 0x5354: delivered or not.",
      false},
     &DoSteamSelftest},
    {{Action::dev_flashback, Tab::dev, "Dev flashback",
      "GitHub issue #2 extra D3: in this game's own private room, the private room's flashback network (sqn_common_flashback) plays table row v0 "
      "(1..25, movie_follow_rules.hpp) as the guest's flashback follow does: the EnumFact ldfp_common_play_flashback_enum set to the row's entry, "
      "is_memory_of_cliff to v1 (0 / 1), ldfn_common_play_flashback to 1 (the game's own FactDatabase calls), then a watch ('[cut] flashback follow: "
      "...': the movie's begin, its GUID, its end). No movie function is called. Sandboxed saves only. -1 / 0: the status (the byte checks, the "
      "network, the facts, GameMovie, Sam's SequenceComponent and the room's exit facts) to the log. Refused while Sam is bound to a sequence or "
      "the room's exit runs (the set gate). v2 1: the room's EXIT path instead (the entry, ldfn_is_enabled_specified_flashback 1, "
      "ldf_common_play_exit_privateroom 1: the change-clothes network leaves the room with the flashback); refused while that network is not "
      "registered (the idle room).",
      false},
     &DoDevFlashback},
    {{Action::friendly_fire, Tab::tools, "Friendly fire",
      "The host's friendly-fire rule (friendly_fire.hpp): 0 the status line (the rule, the partner's CAPS3, the FHIT counts). Hidden runs or dev "
      "tools: 1 <attack> [owner 1 the partner body | 2 none | 3 our Sam] that attack struck on our own Sam as a received FHIT would (the health "
      "and stamina watch after); 2 <0|1> the capture probe (every query of our Sam's tested against the partner body, hit or miss, and every hit "
      "on it at OnHit, for 60 s); 3 <attack> [dx m] a test FHIT sent to the partner as if our Sam struck its body now (dx metres east of it).",
      false},
     &DoFriendlyFire},
    {{Action::move_fade, Tab::tools, "Move fade",
      "GitHub issue #27 (move_fade.hpp): 0 the status line (move_fade, the byte checks, the game's own screen fade state). 1 (hidden runs or dev "
      "tools): a test cover now, as before an automatic move: the game's own FadeOutScreen (Black, Immediately), FadeInScreen (Black, Middle) "
      "0.7 s later; the fade's states are logged ('[move] fade: test cover: ...').",
      false},
     &DoMoveFade},
    {{Action::visit_selftest, Tab::dev, "Visit selftest",
      "Friendly visits (visit.cpp, steam_lobby.cpp; '[visit] ...' and '[lobby] ...' lines; no UI): 0 the visit status (role, state, matchmaker) "
      "and the lobby selftest's last verdict; 1 hidden runs or dev tools on a sandboxed save: on its own thread, SteamMatchMaking009 and "
      "SteamUtils009 acquired (their exports byte-checked), a public lobby of our own created with st_selftest=1 and st_open=0 (no visitor "
      "ever matches it), its data read back, our membership and ownership, a chat line to ourselves read back, a lobby list with the "
      "selftest filter (whether Steam lists the account's own lobby is logged as it is), the lobby left. Refused while a visit uses the lobbies. "
      "2 (hidden runs, the visitor during a visit): the rule probe: as a modified visitor would, a forged LDG1 spend, a lethal HIT, a VOWN "
      "CLAIM and a CUTASK straight to the host, which must refuse each ('[visit] host: refused (...)' lines). 3 (the host): the counts of "
      "the visit ruleset's refusals.",
      false},
     &DoVisitSelftest},
    {{Action::perf, Tab::tools, "Perf",
      "Round 17 (R3, perf_cost.hpp; log only): 0 the mod's own cost in the current window now ('[perf] now (<s> s): mod tick mean / max, the "
      "ticks over 2 / 4 / 8 ms, the frames over 20 / 33 ms, the modules with a call over 2 ms', then '[actidx] now: ...' with the actor index's "
      "generations, reads per tick and each consumer's uses / fallbacks). 1 the machine benches again ('[perf] machine (the perf action): the "
      "CPU, a 2,000-call mem::Rd bench and a 2,000-call QPC bench'). The same lines come every 60 s in the world with perf_log=1.",
      true},
     &DoPerf},
    {{Action::cut_req, Tab::tools, "Cut req",
      "Round 18 (B1, the dead-copy escape; cut_follow.hpp): 0 the game's Cutscene and InGameCutscene request maps to the log ('[scene] cut requests: "
      "Cutscene n (0x<id> ref r owner <network guid|none>, ...); InGameCutscene m (...); gs cur 0x.. req 0x..'; read only, any session). 1 (hidden "
      "runs or dev tools, the guest): the dead-copy escape's act now on her current followed copy (the request her copy left dropped, the fade "
      "lifted, the resync asked); refused when the rule would not act (a sequence here, a terminal, nothing of hers). Round 19 (B2, hidden runs "
      "or dev tools, either role): 2 [1] the stall stand-in 0x5354DEAD raised (a rootless cutscene state, as the tester's stalled chain; 1: the "
      "test black too, refused while a sequence plays here); 3 it dropped and a black fade lifted ('[scene] cut requests: test request "
      "0x5354DEAD raised|dropped ...').",
      false},
     &DoCutReq},
    {{Action::fun, Tab::tools, "Fun",
      "The Fun modes (fun.hpp): 0 the status (the rule in effect, the modes acting now, the frames and events, each other player's newest state). "
      "Hidden runs or dev tools: 1 <bit> <0|1> a mode off or on now (0 the rope, 2 bonk, 3 speed, 4 shared pain, 5 moon boots; the "
      "host's rule changes for both games; in a solo game a rule of its own, as if a partner were there); 2 <kind 1 bonk | 2 pain> <player, -1 "
      "all> a test event to the others; 3 <percent> <seconds> the pace of our Sam; 4 <bit> <value> a mode's first option (the host).",
      false},
     &DoFun},
    {{Action::tether, Tab::tools, "Tether",
      "The rope of REALLY STRANDED TOGETHER (tether.hpp): 0 the status. Hidden runs or dev tools, with a test partner in place of a real one: "
      "1 <m east> <m up> he stands there; 2 <m> the rope's length; 3 <m/s> <s> a push; 4 <value> <s> a lean; 5 [reaction] a stumble; 6 <0|1> "
      "[ms] the probe lines, a trace every so many ms; 7 <0|1|2> he stands, pulls, hangs; 8 the test is over; 9 <0 no|1 let down|2 hold> [1 "
      "without the health window] a fall on the rope; 10 <m/s> <s> he walks; 11 <m> [m around] our Sam before the highest edge.", false}, &DoTether},
    {{Action::rope, Tab::tools, "Rope",
      "The drawn rope of REALLY STRANDED TOGETHER (rope_view.hpp): 0 the status (the ropes, their pose writes, the end gap, the cost). Hidden "
      "runs or dev tools: 1 <m> a rope that long to the partner's body without the rule (0: off again); 2 <n> <value> how it looks (0 half the "
      "turn's width, 1 half its depth, 2 its height over the hips, 3 the knot in front of it, 4 the thickness, 5 the "
      "loose tail); 3 <0|1> as if the model could not be used (the plain line); 4 <0|1> the ends moved on to where the bodies will be.",
      false},
     &DoRope},
    {{Action::split, Tab::tools, "Split",
      "Split screen (split_pads.hpp): 0 the status (the controller, the window, the sound); 1 <kind 0 none (keyboard and mouse) | 1 PlayStation | "
      "3 XInput> <index> this game's controller from now on; 2 <percent> <mute 0|1> its volume, as if the launcher had asked.",
      false},
     &DoSplit},
    {{Action::boss_state, Tab::tools, "Boss state",
      "Round 24 (hidden runs only; '[boss] boss_state ...'): the game's own boss notifies, no boss and no order: 0 BossBattle and AfterBeatBoss off, "
      "1 BossBattle on (as if a fight runs), 2 AfterBeatBoss on as well (as if the boss is beaten: the game takes the controls).",
      false},
     &DoBossState},
};
constexpr std::size_t kRowCount = sizeof(kRows) / sizeof(kRows[0]);
static_assert(kRowCount == static_cast<std::size_t>(Action::count), "every Action needs exactly one registry row");

template <std::size_t... I>
constexpr std::array<ActionInfo, kRowCount> MakeInfos(std::index_sequence<I...>) {
    return {{kRows[I].info...}};
}
constexpr std::array<ActionInfo, kRowCount> kInfos = MakeInfos(std::make_index_sequence<kRowCount>{});

Handler g_test_handlers[static_cast<std::size_t>(Action::count)] = {};

const Row* RowFor(Action a) noexcept {
    for (const Row& r : kRows)
        if (r.info.id == a) return &r;
    return nullptr;
}

// ------------------------------------------------------------------ queue
constexpr std::size_t kQueueCap = 64;
SRWLOCK g_queue_lock = SRWLOCK_INIT;
Request g_queue[kQueueCap];
std::size_t g_queue_count = 0;
std::uint32_t g_next_serial = 1;

constexpr std::size_t kResultCap = 32;
SRWLOCK g_result_lock = SRWLOCK_INIT;
Result g_results[kResultCap];
std::size_t g_result_head = 0, g_result_count = 0;
double g_last_tick_ms = 0;

void AddResult(const Result& r) noexcept {
    SrwGuard g(g_result_lock);
    g_results[(g_result_head + g_result_count) % kResultCap] = r;
    if (g_result_count < kResultCap) ++g_result_count;
    else g_result_head = (g_result_head + 1) % kResultCap;
}

// ------------------------------------------------------------------ snapshot
SRWLOCK g_snap_lock = SRWLOCK_INIT;
Snapshot g_snap;
std::uint64_t g_snap_serial = 0;
double g_next_publish_ms = 0;
char g_mod_state[96] = "starting";
char g_role[16] = "none";
volatile LONG g_menu_open = 0;

}  // namespace

const ActionInfo* Actions(std::size_t* count) noexcept {
    if (count) *count = kRowCount;
    return kInfos.data();
}

const ActionInfo* Find(Action a) noexcept {
    const Row* r = RowFor(a);
    return r ? &r->info : nullptr;
}

const char* ActionName(Action a) noexcept {
    const Row* r = RowFor(a);
    return r ? r->info.label : "?";
}

std::uint32_t Queue(const Request& in) noexcept {
    if (in.action >= Action::count) return 0;
    SrwGuard g(g_queue_lock);
    if (g_queue_count >= kQueueCap) return 0;
    Request r = in;
    r.serial = g_next_serial++;
    if (g_next_serial == 0) g_next_serial = 1;
    g_queue[g_queue_count++] = r;
    return r.serial;
}

std::uint32_t Queue(Action a) noexcept {
    Request r;
    r.action = a;
    return Queue(r);
}

std::size_t Pending() noexcept {
    SrwGuard g(g_queue_lock);
    return g_queue_count;
}

std::size_t Drain() noexcept {
    Request batch[kQueueCap];
    std::size_t n = 0;
    {
        SrwGuard g(g_queue_lock);
        n = g_queue_count;
        for (std::size_t i = 0; i < n; ++i) batch[i] = g_queue[i];
        g_queue_count = 0;
    }
    for (std::size_t i = 0; i < n; ++i) {
        const Request& r = batch[i];
        const Row* row = RowFor(r.action);
        if (!row) continue;
        Handler h = g_test_handlers[static_cast<std::size_t>(r.action)];
        if (!h) h = row->handler;
        Result res;
        res.serial = r.serial;
        res.action = r.action;
        res.time_ms = g_last_tick_ms;
        res.ok = h(r, res.text, sizeof(res.text));
        Log("[debug] action #%u %s: %s%s", r.serial, row->info.label, res.ok ? "" : "FAILED: ", res.text);
        AddResult(res);
    }
    return n;
}

void OnTick(double now_ms) noexcept {
    g_last_tick_ms = now_ms;
    game::ActionsTick(now_ms);  // resolves game_actions once, post-teleport checks
    dev::Tick(now_ms);          // the dev tools' checks, place list and page view
    bt::Tick(now_ms);           // the BT census / sync (round 28 P3 / B1): one flag test while off
    Drain();
    const bool open = MenuOpen();
    if (open || now_ms >= g_next_publish_ms) {
        g_next_publish_ms = now_ms + 500;
        Snapshot s;
        FillSnapshot(s, now_ms);
        Publish(s);
    }
}

namespace {
void FillSnapshot(Snapshot& s, double now_ms) {
    s.time_ms = now_ms;
    {
        SrwGuard g(g_snap_lock);  // SetRoleLabel writes g_role from another thread
        Copy(s.role, g_role);
    }
    sync::FillDebugSnapshot(s);
    game::ReadDiagnostics(&s.diag);
    s.heal_off = PlayerRowOff(Action::heal);  // round 42 G66: the Player tab draws these rows off with the reason
    s.time_off = PlayerRowOff(Action::set_time_of_day);
}

bool DoCopyDiagnostics(const Request&, char* msg, std::size_t cap) {
    Snapshot s;
    FillSnapshot(s, g_last_tick_ms);
    {
        SrwGuard g(g_snap_lock);
        Copy(s.mod_state, g_mod_state);
    }
    static char text[4096];
    const std::size_t n = FormatDiagnostics(s, text, sizeof(text));
    // One log line per report line.
    for (char* line = text; *line;) {
        char* end = std::strchr(line, '\n');
        if (end) *end = 0;
        Log("[debug] diag: %s", line);
        if (!end) break;
        *end = '\n';
        line = end + 1;
    }
    const bool ok = SetClipboardUtf8(text);
    std::snprintf(msg, cap, ok ? "%zu bytes copied to the clipboard (and the log)" : "clipboard busy; report written to the log", n);
    return ok;
}
}  // namespace

std::size_t FormatDiagnostics(const Snapshot& s, char* out, std::size_t cap) noexcept {
    if (!out || !cap) return 0;
    out[0] = 0;
    std::size_t n = 0;
    auto add = [&](const char* fmt, auto... args) {
        if (n + 1 >= cap) return;
        const int w = std::snprintf(out + n, cap - n, fmt, args...);
        if (w < 0) return;
        n += static_cast<std::size_t>(w);
        if (n >= cap) n = cap - 1;
    };
    const game::Diagnostics& d = s.diag;
    char a[192], b[192];
    add("Stranded Together diagnostics (tick %.0f ms)\n", s.time_ms);
    add("role=%s mod=%s link=%s %s %s peer=%s rtt=%u ms rx=%llu tx=%llu\n", s.role, s.mod_state, s.link_state, s.transport,
        s.route, s.peer[0] ? s.peer : "-", s.rtt_ms, static_cast<unsigned long long>(s.rx), static_cast<unsigned long long>(s.tx));
    add("sam=%p present=%d valid=%d awake=%d flags=0x%llX pos=(%.2f, %.2f, %.2f) speed=%.2f\n",
        reinterpret_cast<void*>(s.local_entity), s.local_present ? 1 : 0, s.local_valid ? 1 : 0, s.local_awake ? 1 : 0,
        static_cast<unsigned long long>(s.local_flags), s.local_pos[0], s.local_pos[1], s.local_pos[2], static_cast<double>(s.speed));
    add("partner=%p state=%s source=%s flags=0x%llX pos=(%.2f, %.2f, %.2f)%s remote=%s age=%.0f ms\n",
        reinterpret_cast<void*>(s.partner_entity), s.partner_state, s.partner_source[0] ? s.partner_source : "-",
        static_cast<unsigned long long>(s.partner_flags), s.partner_pos[0], s.partner_pos[1], s.partner_pos[2],
        s.partner_pos_valid ? "" : " (invalid)", s.remote_fresh ? "fresh" : "stale", s.remote_age_ms);
    // round 42 G66: the Player tab's rows in this session (Log status logs the "health" / "time" lines)
    add("health row (Heal): %s\n", s.heal_off ? s.heal_off : "allowed");
    add("time rows (time of day, Freeze time): %s\n", s.time_off ? s.time_off : "allowed");
    if (!d.resolved) {
        add("game: not read (no game)\n");
        return n;
    }
    add("game checks: features=0x%X%s%s\n", d.features, d.disabled[0] ? " disabled: " : " (all ok)", d.disabled);
    if (d.state_valid) {
        game::DescribeGameStateFlags(d.state_flags, a, sizeof(a));
        game::DescribeGameStateFlags(d.state_requested, b, sizeof(b));
        add("game state: 0x%llX [%s] requested 0x%llX [%s] phase %d%s\n", static_cast<unsigned long long>(d.state_flags), a,
            static_cast<unsigned long long>(d.state_requested), b, d.state_phase, d.state_phase == 2 ? " (setup)" : "");
    } else {
        add("game state: n/a\n");
    }
    if (d.module_valid) {
        game::DescribeLoadMask(d.load_mask, a, sizeof(a));
        add("load mask: 0x%X [%s] reason %u\n", d.load_mask, a, d.load_reason);
    } else {
        add("load mask: n/a\n");
    }
    if (d.player_system_valid) add("pushed player transform: %s\n", d.pushed_transform ? "PENDING" : "no");
    if (d.area_valid) {
        const char* an = game::AreaName(d.area);
        add("area: %u %s\n", d.area, an ? an : "?");
    } else {
        add("area: n/a (only read while an area change is active)\n");
    }
    if (d.tod_valid) {
        game::FormatClock(d.time_of_day, a, sizeof(a));
        add("time of day: %s (%.3f h) day %d, cycle %s\n", a, static_cast<double>(d.time_of_day), d.day,
            d.day_night_cycle ? "on" : "FROZEN");
    } else {
        add("time of day: n/a\n");
    }
    if (d.health_valid) add("health: %.1f / %.1f\n", static_cast<double>(d.health), static_cast<double>(d.health_max));
    else add("health: n/a\n");
    add("teleport: %s%s\n", d.teleport_ready ? "ready" : "blocked: ", d.teleport_ready ? "" : d.teleport_block);
    if (d.last_teleport[0]) add("last teleport: %s\n", d.last_teleport);
    return n;
}

std::size_t RecentResults(Result* out, std::size_t max) noexcept {
    SrwGuard g(g_result_lock);
    const std::size_t n = g_result_count < max ? g_result_count : max;
    const std::size_t skip = g_result_count - n;
    for (std::size_t i = 0; i < n; ++i) out[i] = g_results[(g_result_head + skip + i) % kResultCap];
    return n;
}

bool ResultFor(std::uint32_t serial, Result* out) noexcept {
    SrwGuard g(g_result_lock);
    for (std::size_t i = g_result_count; i-- > 0;) {
        const Result& r = g_results[(g_result_head + i) % kResultCap];
        if (r.serial == serial) {
            if (out) *out = r;
            return true;
        }
    }
    return false;
}

void Publish(const Snapshot& s) noexcept {
    SrwGuard g(g_snap_lock);
    g_snap = s;
    g_snap.serial = ++g_snap_serial;
    Copy(g_snap.mod_state, g_mod_state);
}

Snapshot GetSnapshot() noexcept {
    AcquireSRWLockShared(&g_snap_lock);
    Snapshot s = g_snap;
    ReleaseSRWLockShared(&g_snap_lock);
    if (s.serial == 0) {
        SrwGuard g(g_snap_lock);
        Copy(s.mod_state, g_mod_state);
        Copy(s.role, g_role);
    }
    return s;
}

void SetModState(const char* text) noexcept {
    SrwGuard g(g_snap_lock);
    Copy(g_mod_state, text);
    Copy(g_snap.mod_state, text);
}

// Round 42 (M8 G66): the session the Player tab's Heal and time rows are decided in. Set once at boot; the saves' state is read
// live (dev::RealSaveRefusal: the hidden-run real-save override counts as a real save).
namespace {
std::atomic<int> g_ptab_role{0}, g_ptab_wx{0}, g_ptab_time{0};
std::atomic<bool> g_ptab_host_save{false};
}  // namespace
void SetPlayerTabSession(int role, bool host_save, int bt_weather, int bt_sync, int time_sync) noexcept {
    g_ptab_role.store(role);
    g_ptab_host_save.store(host_save && (role == 1 || role == 2));
    g_ptab_wx.store(ptabrules::WeatherLevel(bt_weather, bt_sync));
    g_ptab_time.store(ptabrules::TimeLevel(time_sync, bt_sync));  // round 48 (M14 G115)
}
const char* PlayerRowOff(Action a) noexcept {
    ptabrules::Session s;
    s.role = g_ptab_role.load();
    s.host_save = g_ptab_host_save.load();
    s.saves_redirected = dev::RealSaveRefusal() == nullptr;
    s.wx_level = g_ptab_wx.load();
    s.time_level = g_ptab_time.load();
    switch (a) {
        case Action::heal: return ptabrules::Off(ptabrules::Row::heal, s);
        case Action::set_time_of_day:
        case Action::set_day_night_cycle: return ptabrules::Off(ptabrules::Row::time, s);
        case Action::teleport_to_partner: return ptabrules::Off(ptabrules::Row::teleport_to_partner, s);
        default: return nullptr;
    }
}

const char* RoleLabel() noexcept { return g_role; }
void SetRoleLabel(const char* role) noexcept {
    SrwGuard g(g_snap_lock);
    Copy(g_role, role);
}

void SetMenuOpen(bool open) noexcept { InterlockedExchange(&g_menu_open, open ? 1 : 0); }
bool MenuOpen() noexcept { return InterlockedCompareExchange(&g_menu_open, 0, 0) != 0; }

void SetHandlerForTest(Action a, Handler fn) noexcept {
    if (a < Action::count) g_test_handlers[static_cast<std::size_t>(a)] = fn;
}

void ResetForTest() noexcept {
    {
        SrwGuard g(g_queue_lock);
        g_queue_count = 0;
    }
    {
        SrwGuard g(g_result_lock);
        g_result_count = g_result_head = 0;
    }
    for (Handler& h : g_test_handlers) h = nullptr;
}

}  // namespace st::debug

