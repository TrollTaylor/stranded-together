#include "config.hpp"

#include <windows.h>

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "boss_rules.hpp"
#include "bt_rules.hpp"
#include "bt_catlink_rules.hpp"
#include "config_values.hpp"
#include "cut_mirror_rules.hpp"
#include "fun_table.hpp"
#include "give_rules.hpp"
#include "loc_rules.hpp"
#include "log.hpp"
#include "room_outfit_rules.hpp"
#include "sandbox.hpp"
#include "scene_rules.hpp"
#include "split_rules.hpp"
#include "stcoop/link_protocol.hpp"
#include "story_rules.hpp"

namespace st {
namespace {

std::string Trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

bool ParseBool(const std::string& v) { return v == "1" || v == "true" || v == "yes" || v == "on"; }

// "F1".."F12" or a decimal/0x virtual-key code; 0 on anything else.
std::uint32_t ParseKey(const std::string& v) {
    if ((v.size() == 2 || v.size() == 3) && (v[0] == 'F' || v[0] == 'f')) {
        const int n = std::atoi(v.c_str() + 1);
        if (n >= 1 && n <= 12) return 0x70 + static_cast<std::uint32_t>(n - 1);
        return 0;
    }
    const unsigned long k = std::strtoul(v.c_str(), nullptr, 0);
    return k > 0 && k < 0xFF ? static_cast<std::uint32_t>(k) : 0;
}

}  // namespace

const char* RoleName(Role r) {
    switch (r) {
        case Role::host: return "host";
        case Role::guest: return "guest";
        case Role::echo: return "echo";
        case Role::solo: return "solo";
        default: return "none";
    }
}

const char* PartnerBodyName(PartnerBody b) {
    switch (b) {
        case PartnerBody::marker: return "marker";
        case PartnerBody::echo: return "echo";
        case PartnerBody::real: return "real";
        default: return "holo";
    }
}

Config LoadConfig(const std::wstring& dir) {
    Config c;
    std::ifstream in(dir + L"\\session.ini");
    if (!in) {
        Log("[config] no session.ini in mod folder: staying idle");
        return c;
    }
    c.present = true;
    // split_* as written; checked together after the last line (split_rules.hpp Check)
    struct {
        std::string rect, input, pad, control, audio, audio_peer;
        int player = 0, volume = 100;
        bool settings = false, second_instance = false;
    } split;
    std::string line;
    int lineno = 0;
    while (std::getline(in, line)) {
        ++lineno;
        // A UTF-8 BOM (EF BB BF): the same rule as DllMain's EarlyInit and automation::Init (automation.hpp StripBom).
        if (lineno == 1 && line.size() >= 3 && static_cast<unsigned char>(line[0]) == 0xEF && static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF)
            line = line.substr(3);
        line = Trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = Trim(line.substr(0, eq));
        const std::string v = Trim(line.substr(eq + 1));
        if (c.ini_keys.size() < 400) c.ini_keys.emplace_back(k, v);  // round 49 (M15 G132): the session header
        // Round 20 keys, outside the else-if chain below (MSVC's limit on nested blocks: C1061).
        if (k == "story_lab") {  // early keys: the else-if chain below is at the compiler's nesting limit
            c.story_lab = ParseBool(v);
            continue;
        }
        if (k == "relay_thin") {  // more than two players: link.cpp's relay
            c.relay_thin = ParseBool(v);
            continue;
        }
        if (k == "extra_gear") {  // more than two players: extra_gear.cpp
            c.extra_gear = ParseBool(v);
            continue;
        }
        // round 44 (M10 G77 / G79): world sync's pods, partner printer, refund and pick-up keys (world_share.cpp)
        if (k == "world_pods" || k == "world_partner_printer" || k == "world_refund" || k == "world_pickup_one") {
            const bool b = ParseBool(v);
            (k == "world_pods" ? c.world_pods : k == "world_partner_printer" ? c.world_partner_printer : k == "world_refund" ? c.world_refund : c.world_pickup_one) = b;
            continue;
        }
        if (k == "boss_probe") {  // round 34 P0a (boss_probe.hpp)
            c.boss_probe = ParseBool(v);
            continue;
        }
        if (cfgval::SetBossZeroKey(c.boss_probe_zero_amount, k, ParseBool(v))) continue;  // round 35 puppet probe 1 (boss_probe.cpp)
        if (cfgval::SetBossPuppetHitsKey(c.boss_puppet_hits, k, ParseBool(v))) continue;  // round 35 puppet phase 3 (boss_puppet.cpp)
        if (cfgval::SetBossPuppetLifeLineKey(c.boss_puppet_life_line, k, ParseBool(v))) continue;  // round 35 puppet (boss_puppet.cpp)
        if (cfgval::SetBossPuppetStoryKey(c.boss_puppet_tar, c.boss_puppet_tar_m, c.boss_puppet_fight_hits, k, v, ParseBool(v))) continue;  // round 47 M13 G109
        if (k == "enemy_hits_lethal_section") {  // round 34 E (erules::LethalAllowed)
            c.enemy_hits_lethal_section = ParseBool(v);
            continue;
        }
        if (k == "boss_watch") {  // round 34 H (boss_watch.hpp)
            c.boss_watch = ParseBool(v);
            continue;
        }
        if (k == "boss_fallback") {  // round 34 H (boss_watch.hpp)
            c.boss_fallback = ParseBool(v);
            continue;
        }
        if (k == "story_movie") {
            c.story_movie = ParseBool(v);
            continue;
        }
        // Round 40 (M6 G54) key, outside the else-if chain (C1061)
        if (k == "cargo_exact") {
            c.cargo_exact = ParseBool(v);
            continue;
        }
        if (k == "war_gimmicks") {  // round 47 (M13 G111): war_gimmicks.cpp (the war sections' launchers frozen on her side, his shells drawn)
            c.war_gimmicks = ParseBool(v);
            continue;
        }
        if (k == "section_content" || k == "postgame_follow") {  // round 47 (M13 G112 + G113): section_content.cpp
            (k == "section_content" ? c.section_content : c.postgame_follow) = ParseBool(v);
            continue;
        }
        if (k == "cargo_cond") {  // round 40 M6 G55 (partner_gear.cpp: the STC1 condition trailer)
            c.cargo_cond = ParseBool(v);
            continue;
        }
        // Friendly fire (friendly_fire.hpp), outside the else-if chain (C1061): the host's rule (a guest's is logged and ignored)
        if (k == "friendly_fire" || k == "ff_melee") {
            if (k == "friendly_fire") c.friendly_fire = ParseBool(v), c.friendly_fire_set = true;
            else c.ff_melee = ParseBool(v);
            continue;
        }
        // The Fun modes (fun_table.hpp), outside the else-if chain (C1061)
        if (k.rfind("fun_", 0) == 0) {
            const fun::Option* opt = nullptr;
            int n = 0;
            if (k == "fun_dev_tune") c.fun_dev_tune = v;
            else if (k != "fun_expected" && !fun::FindByKey(k, &opt)) Log("[config] session.ini:%d unknown key '%s' ignored", lineno, k.c_str());
            else if (!split::ParseInt(v, -999999, 999999, &n)) Log("[config] %s=%s ignored (a whole number)", k.c_str(), v.c_str());
            else if (k == "fun_expected") c.fun_expected = n & static_cast<int>(fun::kAllModes);
            else {
                const int to = opt ? fun::ClampOption(*opt, n) : n != 0 ? 1 : 0;
                if (opt && to != n) Log("[config] %s=%d: %d taken (%d to %d)", k.c_str(), n, to, opt->min, opt->max);
                c.fun[k] = to;
            }
            continue;
        }
        // Split screen (split_rules.hpp), outside the else-if chain (C1061)
        if (k == "split_player" || k == "split_volume") {
            if (!split::ParseInt(v, -999999, 999999, k == "split_player" ? &split.player : &split.volume)) (k == "split_player" ? split.player : split.volume) = -1;
            continue;
        }
        if (k == "split_rect" || k == "split_input" || k == "split_pad" || k == "split_control") {
            (k == "split_rect" ? split.rect : k == "split_input" ? split.input : k == "split_pad" ? split.pad : split.control) = v;
            continue;
        }
        if (k == "split_audio" || k == "split_audio_peer") {
            (k == "split_audio" ? split.audio : split.audio_peer) = v;
            continue;
        }
        if (k == "second_instance") split.second_instance = ParseBool(v);  // automation.cpp acts on it (DllMain); here for split_settings only
        if (k == "split_settings") {
            split.settings = ParseBool(v);
            continue;
        }
        // Round 34 F / G keys (boss_sync.hpp, boss_buff.hpp), outside the else-if chain (C1061)
        if (k == "boss_sync" || k == "boss_status_banner" || k == "boss_hits_lethal" || k == "boss_buff" || k == "boss_buff_test_partner" ||
            k == "boss_share" || k == "boss_link_census") {
            bool& f = k == "boss_sync" ? c.boss_sync : k == "boss_status_banner" ? c.boss_status_banner : k == "boss_hits_lethal" ? c.boss_hits_lethal
                    : k == "boss_buff" ? c.boss_buff : k == "boss_share" ? c.boss_share : k == "boss_link_census" ? c.boss_link_census  // round 47 (M13 G106)
                    : c.boss_buff_test_partner;
            f = ParseBool(v);
            continue;
        }
        {
            unsigned bad = 0;
            std::uint32_t dropped = 0;
            if (cfgval::SetBossPuppetClassesKey(c.boss_puppet_classes, k, v, &bad, &dropped)) {  // round 35 puppet phase 2
                if (bad) Log("[config] boss_puppet_classes: %u unknown class name(s) ignored", bad);
                if (dropped) {
                    char t[64];
                    boss::ClassesText(dropped, t, sizeof(t));
                    Log("[config] boss_puppet_classes: %s cannot be a puppet (only higgs): ignored", t);
                }
                continue;
            }
        }
        if (k == "catcher_link_types") {  // round 47 (M13 G106 / G107): the catcher types the link pairs and the puppet draws
            unsigned bad = 0;
            c.catcher_link_types = btrules::catlink::ParseTypes(v.c_str(), &bad);
            if (bad) Log("[config] catcher_link_types: %u unknown type name(s) ignored (octopus, quad, whale, titan, ghost, all, none)", bad);
            continue;
        }
        if (k == "boss_shared_classes" || k == "boss_buff_classes") {
            unsigned bad = 0;
            (k == "boss_shared_classes" ? c.boss_shared_classes : c.boss_buff_classes) = boss::ParseClasses(v.c_str(), &bad);
            if (bad) Log("[config] %s: %u unknown class name(s) ignored", k.c_str(), bad);
            continue;
        }
        if (k == "boss_health_mult") {
            c.boss_health_mult = boss::ClampMult(std::atof(v.c_str()));
            continue;
        }
        if (k == "boss_buff_when") {
            c.boss_buff_when = std::atoi(v.c_str()) == 2 ? 2 : 1;
            continue;
        }
        if (k == "fragile_logo") {
            c.fragile_logo = ParseBool(v);
            continue;
        }
        if (k == "exo_track") {  // issue #28 (section 49)
            const int m = std::atoi(v.c_str());
            if (m >= 0 && m <= 15 && !v.empty()) c.exo_track = m;
            else Log("[config] exo_track=%s is not 0..15: %d", v.c_str(), c.exo_track);
            continue;
        }
        // Round 32 keys (section 43; roomoutfit::ParseSelfCutscene: unit-tested).
        if (k == "self_cutscene") {
            const int m = roomoutfit::ParseSelfCutscene(v.c_str(), -1);
            if (m < 0) Log("[config] self_cutscene=%s is not 1 / 2: %d", v.c_str(), c.self_cutscene);
            else if (m != roomoutfit::ClampSelfCutscene(m))
                // character choice D5 e: either player may be Fragile, and no cutscene shows her in place of Sam
                Log("[config] self_cutscene=%s ignored: cutscenes always show Sam (the rule stays %d)", v.c_str(), c.self_cutscene);
            else c.self_cutscene = m;
            continue;
        }
        if (k == "partner_cutscene_hide") {
            c.partner_cutscene_hide = ParseBool(v);
            continue;
        }
        if (k == "partner_room_hide") {  // round 42 (M8 G65)
            c.partner_room_hide = ParseBool(v);
            continue;
        }
        if (k == "partner_activity_notice") {  // round 48 (M14 G122): presence_rules.hpp (opt-in info-log line after 30 s)
            c.partner_activity_notice = ParseBool(v);
            continue;
        }
        if (k == "npc_double_guard") {  // round 48 (M14 G129): npc_double.cpp
            c.npc_double_guard = ParseBool(v);
            continue;
        }
        if (k == "cutscene_sync") {  // round 32 B (section 44)
            c.cutscene_sync = ParseBool(v);
            continue;
        }
        if (k == "cutscene_hold") {
            c.cutscene_hold = ParseBool(v);
            continue;
        }
        if (k == "cutscene_hold_max_s") {  // round 38 (M4 G33)
            const int s = scenerules::ParseHoldMaxS(v.c_str());
            if (s < 0) Log("[config] cutscene_hold_max_s=%s is not 0 or 10..600: %d", v.c_str(), c.cutscene_hold_max_s);
            else c.cutscene_hold_max_s = s;
            continue;
        }
        if (k == "cutscene_terminal_free") {  // v1.5.3
            c.cutscene_terminal_free = ParseBool(v);
            continue;
        }
        if (k == "story_follow") {  // round 32 D (docs/coop-session.md "Story follow")
            c.story_follow = ParseBool(v);
            continue;
        }
        if (k == "story_follow_wait_s") {
            const int s = std::atoi(v.c_str());
            if (s < 10 || s > 900) Log("[config] story_follow_wait_s=%s is not 10..900: %d", v.c_str(), c.story_follow_wait_s);
            else c.story_follow_wait_s = s;
            continue;
        }
        if (k == "story_follow_quicksave") {  // round 39 G42: the host's follow save after an order edge
            c.story_follow_quicksave = ParseBool(v);
            continue;
        }
        if (k == "story_follow_quick_s") {  // r25: coop_session.cpp HostStoryTick (rules::StoryQuickDue)
            const int s = std::atoi(v.c_str());
            if ((s != 0 && (s < 10 || s > 600)) || (s == 0 && v != "0")) Log("[config] story_follow_quick_s=%s is not 0 or 10..600: %d", v.c_str(), c.story_follow_quick_s);
            else c.story_follow_quick_s = s;
            continue;
        }
        if (k == "follow_skip_order_start") {  // GitHub issue #37: coop_session.cpp HostOrderEdge (an order start alone: no follow)
            c.follow_skip_order_start = ParseBool(v);
            continue;
        }
        if (k == "order_cargo_once") {  // GitHub issue #37: story_lock.cpp + cargo_strip.cpp (the host's order cargo exists once)
            c.order_cargo_once = ParseBool(v);
            continue;
        }
        if (k == "follow_keep_pack") {  // GitHub issue #37: guest_kit.cpp (her own pack across loads of the host's save)
            c.follow_keep_pack = ParseBool(v);
            continue;
        }
        if (k == "story_progress_gap_s") {  // round 39 G44: the world progress's low-priority story follow (0 off)
            const int s = std::atoi(v.c_str());
            if (s != 0 && (s < 30 || s > 3600)) Log("[config] story_progress_gap_s=%s is not 0 or 30..3600: %d", v.c_str(), c.story_progress_gap_s);
            else c.story_progress_gap_s = s;
            continue;
        }
        if (k == "road_follow") {  // round 44 M10 G80: a completed auto-paver arms the story follow
            c.road_follow = ParseBool(v);
            continue;
        }
        if (k == "road_contrib") {  // round 45 M10 G80 phase B: her auto-paver devotes go to the host (host pays)
            c.road_contrib = ParseBool(v);
            continue;
        }
        if (k == "enemy_idtab") {  // round 45 M11 G87: the open world's per-GUID enemy id table
            c.enemy_idtab = ParseBool(v);
            continue;
        }
        if (k == "enemy_reinforce_guard") {  // round 45 M11 G87: her reinforcement calls refused while synced
            c.enemy_reinforce_guard = ParseBool(v);
            continue;
        }
        if (k == "enemy_corpses") {  // round 45 M11 G90: the host's corpses kept lying on her mirrors (SCB1 CORPSE)
            c.enemy_corpses = ParseBool(v);
            continue;
        }
        if (k == "enemy_hits_lethal_stagger") {  // round 45 M11 G89 (opt-in, only with enemy_hits_lethal=0): her refused lethal rounds sent as non-lethal staggers
            c.enemy_hits_lethal_stagger = ParseBool(v);
            continue;
        }
        if (k == "enemy_owned_lethal_guard") {  // round 45 M11 G90: her lethal rounds on the enemies she owns dropped (lethal refused)
            c.enemy_owned_lethal_guard = ParseBool(v);
            continue;
        }
        if (k == "enemy_melee_more") {  // round 45 M11 G93: the PHIT relay's more strikes (0x15E, 0x17B, grabs as a held escape)
            c.enemy_melee_more = ParseBool(v);
            continue;
        }
        if (k == "enemy_truck_rams") {  // round 45 M11 G99: a truck the host's MULE drives hits her Sam (her V3 follower; STH1 to the host)
            c.enemy_truck_rams = ParseBool(v);
            continue;
        }
        if (k == "enemy_mirror_separate") {  // issue #30: her mirrors kept out of her Sam's body
            c.enemy_mirror_separate = ParseBool(v);
            continue;
        }
        if (k == "enemy_hit_feedback") {  // round 45 M11 G97: the MULE she hits posed first (the host) and her feedback line (the guest)
            c.enemy_hit_feedback = ParseBool(v);
            continue;
        }
        if (k == "enemy_tie_keep") {  // round 45 M11 G91: a partner's tie-up kept full this many seconds (0..600; 0: the one fill only)
            const int t = std::atoi(v.c_str());
            c.enemy_tie_keep = t < 0 ? 0 : t > 600 ? 600 : t;  // (erules::ClampTieKeep)
            continue;
        }
        if (k == "enemy_carry") {  // round 45 M11 G100: the host's carried down MULEs hidden on her mirrors (CORPSE kCorpseDown)
            c.enemy_carry = ParseBool(v);
            continue;
        }
        if (k == "enemy_menu_keep") {  // round 17 (R2): knocked-down MULEs kept lying on the guest while either player is in a menu
            c.enemy_menu_keep = ParseBool(v);
            continue;
        }
        if (k == "enemy_pause_keep_s") {  // round 45 M11 G94: her camps kept while her game is stopped (0..600 s; 0: the old rules)
            const int t = std::atoi(v.c_str());
            c.enemy_pause_keep_s = t < 0 ? 0 : t > 600 ? 600 : t;  // (erules::ClampPauseKeepS)
            continue;
        }
        if (k == "shots_partner_aim") {  // r13 ff: our rounds re-aimed onto a partner the camera ray passes through (friendly fire)
            c.shots_partner_aim = ParseBool(v);
            continue;
        }
        if (k == "shots_replay_noise") {  // round 45 M11 G98: 0 drops a replay's impact noise (outside the else-if chain: C1061)
            c.shots_replay_noise = ParseBool(v);
            continue;
        }
        if (k == "enemy_camp_alert") {  // round 45 M11 G95: her camp alert on a host-owned camp relayed (ALERT)
            c.enemy_camp_alert = ParseBool(v);
            continue;
        }
        if (k == "enemy_vitals") {  // round 49 (r12-health): the owner's MULE vitals mirrored onto the other game's frozen copy (VITALS)
            c.enemy_vitals = ParseBool(v);
            continue;
        }
        if (k == "story_guest_lock") {  // round 39 G41: bits 1 main, 2 sub (storyrules::ParseLockBits)
            const int b = storyrules::ParseLockBits(v.c_str());
            if (b < 0) Log("[config] story_guest_lock=%s is not 0..3: %d", v.c_str(), c.story_guest_lock);
            else c.story_guest_lock = b;
            continue;
        }
        if (k == "story_guest_order_mirror") {  // GitHub issue #2 extra D2: the host's main order start mirrored in her world
            const int m = storyrules::ParseOrderMirror(v.c_str());
            if (m < 0) Log("[config] story_guest_order_mirror=%s is not 0..3: %d", v.c_str(), c.story_guest_order_mirror);
            else c.story_guest_order_mirror = m;
            continue;
        }
        if (k == "story_warn") {
            c.story_warn = ParseBool(v);
            continue;
        }
        if (k == "section_follow") {  // round 32 E (section 46)
            c.section_follow = ParseBool(v);
            continue;
        }
        if (k == "section_hold") {
            c.section_hold = ParseBool(v);
            continue;
        }
        if (k == "guest_save_refuse") {  // round 33 S1: save_guard.cpp InstallGuestRefuse (a host-held save guest only)
            c.guest_save_refuse = ParseBool(v);
            continue;
        }
        if (k == "gate_test_late") {  // M1 (round 36): online_gate.cpp, hidden runs only
            c.gate_test_late = ParseBool(v);
            continue;
        }
        if (k == "gate_host_vanilla") {  // GitHub #32: online_gate.cpp, the host's vanilla structures always register / drain
            c.gate_host_vanilla = ParseBool(v);
            continue;
        }
        if (k == "net_probe") {  // GitHub #32: online_gate.cpp, the game's 'connecting' icon probe (read only)
            c.net_probe = ParseBool(v);
            continue;
        }
        if (k == "login_ticket_guard") {  // round 12 (GitHub #32): online_gate.cpp, the login manager takes only its own ticket answer
            c.login_ticket_guard = ParseBool(v);
            continue;
        }
        if (k == "guest_stats") {  // M1 G03: steam_stats.cpp (a host-held save guest; hidden runs always block)
            c.guest_stats = ParseBool(v);
            continue;
        }
        if (k == "cut_follow") {  // round 33 S3: cut_follow.cpp
            c.cut_follow = ParseBool(v);
            continue;
        }
        if (k == "cut_relay") {  // GitHub issue #2: cut_follow.cpp (the guest's held trigger)
            c.cut_relay = ParseBool(v);
            continue;
        }
        if (k == "cut_relay_wait_s") {
            c.cut_relay_wait_s = std::atoi(v.c_str());
            if (c.cut_relay_wait_s < 0) c.cut_relay_wait_s = 0;
            if (c.cut_relay_wait_s > 600) c.cut_relay_wait_s = 600;
            continue;
        }
        if (k == "cut_pull") {  // GitHub issue #2: cut_follow.cpp (the pull)
            c.cut_pull = ParseBool(v);
            continue;
        }
        if (k == "cut_pull_fire_s") {
            c.cut_pull_fire_s = std::atoi(v.c_str());
            if (c.cut_pull_fire_s < 1) c.cut_pull_fire_s = 1;
            if (c.cut_pull_fire_s > 20) c.cut_pull_fire_s = 20;
            continue;
        }
        if (k == "cut_pull_lead_m") {
            const double m = std::atof(v.c_str());
            c.cut_pull_lead_m = std::isfinite(m) ? (m < 0 ? 0 : m > 3 ? 3 : m) : 0.75;
            continue;
        }
        if (k == "cut_pull_max_m") {
            const double m = std::atof(v.c_str());
            c.cut_pull_max_m = std::isfinite(m) ? (m < 0 ? 0 : m > 20000 ? 20000 : m) : 0;
            continue;
        }
        if (k == "cut_follow_stream_s") {
            c.cut_follow_stream_s = std::atoi(v.c_str());
            if (c.cut_follow_stream_s < 3) c.cut_follow_stream_s = 3;
            if (c.cut_follow_stream_s > 60) c.cut_follow_stream_s = 60;
            continue;
        }
        if (k == "cut_rows") {  // GitHub issue #2 stage 2: storycat::DemoInRows
            c.cut_rows = std::atoi(v.c_str());
            if (c.cut_rows < 0) c.cut_rows = 0;
            if (c.cut_rows > 4) c.cut_rows = 4;  // 4: issue #2 r5 stage 0 i, storycat::kRowsReviewed
            continue;
        }
        if (k == "cut_pull_kind1") {  // GitHub issue #2 stage 3: the kind 1 pull by runtime root (cut_follow.cpp)
            c.cut_pull_kind1 = ParseBool(v);
            continue;
        }
        if (k == "cut_pull_root_ms") {
            c.cut_pull_root_ms = std::atoi(v.c_str());
            if (c.cut_pull_root_ms < 500) c.cut_pull_root_ms = 500;
            if (c.cut_pull_root_ms > 10000) c.cut_pull_root_ms = 10000;
            continue;
        }
        if (k == "cut_active_gate") {  // GitHub issue #2 r5 stage 2: CutFollowNext / CutPullGate's Scene activation predicate
            c.cut_active_gate = ParseBool(v);
            continue;
        }
        if (k == "cut_follow_back") {  // GitHub issue #2 r5 stage 2: the put-back after a held follow's own teleport
            c.cut_follow_back = ParseBool(v);
            continue;
        }
        if (k == "cut_resync") {  // GitHub issue #2 r5 stage 3: RESYNC after a diverged followed cutscene (cut_follow.cpp, coop_session.cpp)
            c.cut_resync = ParseBool(v);
            continue;
        }
        if (k == "cut_resync_lock_s") {  // the resync window's cap (cut_diff.cpp): never less than the host's follow save wait
            const int s = std::atoi(v.c_str());
            c.cut_resync_lock_s = storyrules::ClampResyncLockS(s);
            if (s != c.cut_resync_lock_s) Log("[config] cut_resync_lock_s=%s is not %d..%d: %d", v.c_str(), storyrules::kResyncLockMinS, storyrules::kResyncLockMaxS, c.cut_resync_lock_s);
            continue;
        }
        if (k == "cut_resync_stuck_s") {  // the stuck-copy escape (cut_follow.cpp; 0 log only)
            c.cut_resync_stuck_s = std::atoi(v.c_str());
            if (c.cut_resync_stuck_s < 0) c.cut_resync_stuck_s = 0;
            if (c.cut_resync_stuck_s > scenerules::kCutStuckMaxS) c.cut_resync_stuck_s = scenerules::kCutStuckMaxS;
            continue;
        }
        if (k == "cut_resync_all") {  // test only (hidden runs): every followed cutscene asks for a resync
            c.cut_resync_all = ParseBool(v);
            continue;
        }
        if (k == "cut_mirror") {  // GitHub issue #2 r5 stage 4: the fact mirror (cut_mirror.cpp): 0 off, 1 log only, 2 apply
            const int m = std::atoi(v.c_str());
            c.cut_mirror = m < 0 ? 0 : m > 2 ? 2 : m;
            if (m != c.cut_mirror) Log("[config] cut_mirror=%s is not 0..2: %d", v.c_str(), c.cut_mirror);
            continue;
        }
        if (k == "cut_mirror_hz") {  // the host's fact poll and the guest's apply rate
            const int h = std::atoi(v.c_str());
            c.cut_mirror_hz = h < st::cutmirror::kMirrorHzMin ? st::cutmirror::kMirrorHzMin : h > st::cutmirror::kMirrorHzMax ? st::cutmirror::kMirrorHzMax : h;
            if (h != c.cut_mirror_hz) Log("[config] cut_mirror_hz=%s is not %d..%d: %d", v.c_str(), st::cutmirror::kMirrorHzMin, st::cutmirror::kMirrorHzMax, c.cut_mirror_hz);
            continue;
        }
        if (k == "cut_mirror_flags") {  // the mirror's F class (an earlier demo's flags)
            c.cut_mirror_flags = ParseBool(v);
            continue;
        }
        if (k == "cut_mirror_int") {  // the mirror's G class (ldf_story_progression_int)
            c.cut_mirror_int = ParseBool(v);
            continue;
        }
        if (k == "cut_mirror_success") {  // critic C15: success facts while their mission may be in progress here
            c.cut_mirror_success = ParseBool(v);
            continue;
        }
        if (k == "cut_force") {  // GitHub issue #2 r5 stage 5: route R2, the Scene condition-cache override in the guest's follow
            c.cut_force = ParseBool(v);
            continue;
        }
        if (k == "cut_follow_area_s") {  // GitHub issue #2 r5 stage 6: the area-arrival window (0 = as before)
            const int a = std::atoi(v.c_str());
            c.cut_follow_area_s = st::scenerules::ClampCutAreaS(a);
            if (a != c.cut_follow_area_s) Log("[config] cut_follow_area_s=%s is not %d..%d: %d", v.c_str(), st::scenerules::kCutAreaMinS, st::scenerules::kCutAreaMaxS, c.cut_follow_area_s);
            continue;
        }
        if (k == "cut_follow_area_early") {  // review fix (r5 finding 7): the early section follow, its own key (default 0)
            c.cut_follow_area_early = ParseBool(v);
            continue;
        }
        if (k == "cut_arm_script") {  // GitHub issue #2 r5 stage 7: her script-set rows' sets held too (short hold)
            c.cut_arm_script = ParseBool(v);
            continue;
        }
        if (k == "cut_follow_max_m") {  // review fix (#27): the story cutscene follow's teleport from at most this far (0: no limit)
            const double m = std::atof(v.c_str());
            c.cut_follow_max_m = std::isfinite(m) ? (m < 0 ? 0 : m > 20000 ? 20000 : m) : 0;
            continue;
        }
        if (k == "cut_short_s") {  // GitHub issue #27: a shorter cutscene moves nobody
            const int s = std::atoi(v.c_str());
            if (s < 0 || s > 120) Log("[config] cut_short_s=%s is not 0..120: %d", v.c_str(), c.cut_short_s);
            else c.cut_short_s = s;
            continue;
        }
        if (k == "move_room_guard") {  // GitHub issue #27: no automatic move around a private room
            c.move_room_guard = ParseBool(v);
            continue;
        }
        if (k == "cut_room_own") {  // v1.5.3: the private room's demos are each player's own
            c.cut_room_own = ParseBool(v);
            continue;
        }
        if (k == "cut_void_back") {  // v1.5.3: back from the world's origin after a broken cutscene chain
            c.cut_void_back = ParseBool(v);
            continue;
        }
        if (k == "cut_plan_late") {  // v1.5.3: a plan for a play fact after the re-opened decision
            c.cut_plan_late = ParseBool(v);
            continue;
        }
        if (k == "story_follow_near_m") {  // GitHub issue #27: no teleport after a story follow's load when this near
            const double m = std::atof(v.c_str());
            if (!std::isfinite(m) || m < 0 || m > 200) Log("[config] story_follow_near_m=%s is not 0..200: %.0f", v.c_str(), c.story_follow_near_m);
            else c.story_follow_near_m = m;
            continue;
        }
        if (k == "move_fade") {  // GitHub issue #27: the game's own screen fade around an automatic move
            c.move_fade = ParseBool(v);
            continue;
        }
        if (k == "cut_movie_follow") {  // GitHub issue #2 extra D3: the host's private-room flashbacks in her own room
            c.cut_movie_follow = ParseBool(v);
            continue;
        }
        if (k == "cut_pull_beats") {  // GitHub issue #2 extra D4: the cs5x-cs7x beats pulled both ways
            c.cut_pull_beats = ParseBool(v);
            continue;
        }
        if (k == "cut_arm_beats") {  // GitHub issue #2 extra D4 review fix: rows 189-194 armed for guest-first (own key, default 0)
            c.cut_arm_beats = ParseBool(v);
            continue;
        }
        if (k == "cut_relay_script_s") {  // GitHub issue #2 r5 stage 7: that hold's length
            const int s = std::atoi(v.c_str());
            c.cut_relay_script_s = st::scenerules::ClampRelayScriptS(s);
            if (s != c.cut_relay_script_s)
                Log("[config] cut_relay_script_s=%s is not %d..%d: %d", v.c_str(), st::scenerules::kRelayScriptMinS, st::scenerules::kRelayScriptMaxS, c.cut_relay_script_s);
            continue;
        }
        if (k == "cut_skip_relay_test") {  // test only (hidden runs): the host's skip does not reach the guest
            c.cut_skip_relay_test = ParseBool(v);
            continue;
        }
        if (k == "cut_dead_escape") {  // round 18 (B1): the guest's dead-copy escape (0 log only)
            c.cut_dead_escape = ParseBool(v);
            continue;
        }
        if (k == "cut_dead_test") {  // round 18 (B1), test only (hidden runs, the guest): 0..3
            const int t = std::atoi(v.c_str());
            c.cut_dead_test = t < 0 || t > 3 ? 0 : t;
            if (t != c.cut_dead_test) Log("[config] cut_dead_test=%s is not 0..3: 0", v.c_str());
            continue;
        }
        if (k == "cut_black_lift") {  // round 18 (B2c): the guest's black-screen lift (0 log only)
            c.cut_black_lift = ParseBool(v);
            continue;
        }
        if (k == "cut_black_test") {  // round 18 (B2c), test only (hidden runs, the guest): a black fade when her followed copy ends
            c.cut_black_test = ParseBool(v);
            continue;
        }
        if (k == "cut_stall_rescue") {  // round 19 (B2): the guest's chained-sequence rescue (0: its triggers logged only)
            c.cut_stall_rescue = ParseBool(v);
            continue;
        }
        if (k == "newgame_together") {  // GitHub issue #3: newgame_together.cpp
            c.newgame_together = ParseBool(v);
            continue;
        }
        if (k == "newgame_together_wait_s") {
            const int s = std::atoi(v.c_str());
            if (s < 30 || s > 600) Log("[config] newgame_together_wait_s=%s is not 30..600: %d", v.c_str(), c.newgame_together_wait_s);
            else c.newgame_together_wait_s = s;
            continue;
        }
        if (k == "newgame_together_adopt") {
            c.newgame_together_adopt = ParseBool(v);
            continue;
        }
        if (k == "newgame_together_auto") {  // GitHub issue #5: the guest starts with the host's difficulty, no pages
            c.newgame_together_auto = ParseBool(v);
            continue;
        }
        if (k == "world_mirror_loaded") {  // round 39 G49: world_share.cpp (the guest's mirrors 'loaded', +0x644)
            c.world_mirror_loaded = ParseBool(v);
            continue;
        }
        if (k == "cut_diff") {  // round 39 G47: cut_diff.cpp
            c.cut_diff = ParseBool(v);
            continue;
        }
        if (k == "cut_diff_lock_s") {  // round 39 G47: the wide guest lock after a followed cutscene (0 off)
            const int s = std::atoi(v.c_str());
            if (s < 0 || s > 300) Log("[config] cut_diff_lock_s=%s is not 0..300: %d", v.c_str(), c.cut_diff_lock_s);
            else c.cut_diff_lock_s = s;
            continue;
        }
        if (k == "section_follow_area") {  // round 33 S2
            c.section_follow_area = ParseBool(v);
            continue;
        }
        if (k == "section_intro_link") {  // round 34: scene_sync.cpp (the guest's section intro link)
            c.section_intro_link = ParseBool(v);
            continue;
        }
        if (k == "section_rescue") {  // round 35 S0: scene_sync.cpp (the guest's fall rescue, death guard and down timeout)
            c.section_rescue = ParseBool(v);
            continue;
        }
        if (k == "down_rejoin") {  // round 38 G31: scene_sync.cpp / coop_session.cpp (the guest down in the open world)
            c.down_rejoin = ParseBool(v);
            continue;
        }
        if (k == "boss_end_follow") {  // round 24 (r24): coop_session.cpp (her boss state after its order was refused)
            c.boss_end_follow = ParseBool(v);
            continue;
        }
        if (k == "down_story_seam") {  // round 24 (r24): scene_sync.cpp (the scripted Seam after a shared story cutscene)
            c.down_story_seam = ParseBool(v);
            continue;
        }
        if (k == "ft_follow") {  // round 41 G57: scene_sync.cpp (fast travel followed)
            c.ft_follow = ParseBool(v);
            continue;
        }
        if (k == "ft_room_offer") {  // GitHub issue #27 follow-up: scene_sync.cpp (the follow held by his room becomes the offer)
            c.ft_room_offer = ParseBool(v);
            continue;
        }
        if (k == "partner_map_marker") {  // round 41 G59: partner_map.cpp (the host on the guest's map)
            c.partner_map_marker = ParseBool(v);
            continue;
        }
        if (k == "world_cargo") {  // round 43 (M9 G68): world_cargo.cpp (cargo on the ground in both worlds)
            c.world_cargo = ParseBool(v);
            continue;
        }
        if (k == "cargo_pick_newest") {  // v1.5.3: world_cargo.cpp (which of the host's pick-ups his census lists)
            c.cargo_pick_newest = ParseBool(v);
            continue;
        }
        if (k == "cargo_follow") {  // GitHub issue #31: world_cargo.cpp (her own copy follows the host's piece)
            c.cargo_follow = ParseBool(v);
            continue;
        }
        if (k == "guest_title_early") {  // GitHub issue #35: coop_session.cpp Install (the guest's waiting title from the start)
            c.guest_title_early = ParseBool(v);
            continue;
        }
        if (k == "cargo_spawn") {  // v1.0.6 Local test report: world_cargo.cpp (a piece of his with no copy of hers made in her sandbox)
            c.cargo_spawn = ParseBool(v);
            continue;
        }
        if (k == "cargo_give") {  // GitHub issue #36: world_cargo.cpp (her drop a real piece for the host; his pick-up deletes hers)
            c.cargo_give = ParseBool(v);
            continue;
        }
        if (k == "lost_take") {  // round 50 (r14): world_cargo.cpp (her pick-up of a world piece holds and hides his)
            c.lost_take = ParseBool(v);
            continue;
        }
        if (k == "cargo_hold_keep") {  // r16 (B1): world_cargo.cpp (her held cargo taken back onto her Sam after a load of his save)
            c.cargo_hold_keep = ParseBool(v);
            continue;
        }
        if (k == "follow_tp_beside") {  // r16 (B1): coop_session.cpp (the teleport to the host lands at his side, his newest pose)
            c.follow_tp_beside = ParseBool(v);
            continue;
        }
        if (k == "cargo_menu_ground") {  // r16 (B2): world_cargo.cpp (a piece in the cargo menu's ground carrier lies on the ground)
            c.cargo_menu_ground = ParseBool(v);
            continue;
        }
        if (k == "cargo_hold_menu") {  // r20 (B1): world_cargo.cpp (a cargo menu and the pieces held for her: the ds.exe+0x3124365 crash)
            c.cargo_hold_menu = ParseBool(v);
            continue;
        }
        if (k == "cargo_drop") {  // r15 (B2): world_cargo.cpp (her PICK / DROP / GONE; the host's ledger)
            c.cargo_drop = ParseBool(v);
            continue;
        }
        if (k == "cargo_story_lock") {  // r15 (B2): the guest's pick-up of story cargo refused
            c.cargo_story_lock = ParseBool(v);
            continue;
        }
        if (k == "guest_pack_clean") {  // r15 (B2): her copy of his pack deleted at her first load
            c.guest_pack_clean = ParseBool(v);
            continue;
        }
        if (k == "cargo_gone_delete") {  // r15 (B2): her GONE (used / destroyed) deletes his held piece
            c.cargo_gone_delete = ParseBool(v);
            continue;
        }
        if (k == "deliverable_notice") {  // round 50 (r14): delivery.cpp NoticeTick (the partner's deliverable cargo near a facility)
            c.deliverable_notice = ParseBool(v);
            continue;
        }
        if (k == "handover") {  // round 43 (M9 G69): handover.cpp (one of the host's pieces carried by the guest as a proxy)
            c.handover = ParseBool(v);
            continue;
        }
        if (k == "delivery") {  // round 43 (M9 G67): delivery.cpp (her delivery of the host's piece completed in his world)
            c.delivery = ParseBool(v);
            continue;
        }
        if (k == "delivery_likes_show") {  // round 50 (r14): delivery.cpp + like_relay.cpp (the Likes his game counted, shown)
            c.delivery_likes_show = ParseBool(v);
            continue;
        }
        if (k == "delivery_likes_credit") {  // round 50 (r14): delivery.cpp (her own standard order's Likes credited to the host)
            c.delivery_likes_credit = ParseBool(v);
            continue;
        }
        if (k == "delivery_group") {  // r15 B3: delivery.cpp (her whole entry as one DLV2; his pieces joined)
            c.delivery_group = ParseBool(v);
            continue;
        }
        if (k == "delivery_lost") {  // r15 B3 / r16 B3: delivery.cpp + world_cargo.cpp (lost cargo she delivers: 0 off, 2 her sandbox, his deleted; 3 his game delivers his)
            const int m = std::atoi(v.c_str());
            if (m == 0 || m == 2 || m == 3) c.delivery_lost = m;  // dlvrules::LostModeOk
            else Log("[config] delivery_lost=%s is not 0, 2 or 3 (mode 1 is not built): %d kept", v.c_str(), c.delivery_lost);
            continue;
        }
        if (k == "vehicle_cargo") {  // round 43 (M9 G71): vehicle_cargo.cpp (the host's cargo in shared vehicles)
            c.vehicle_cargo = ParseBool(v);
            continue;
        }
        if (k == "vehicle_cargo_seat") {  // round 50 (r14): vehicle_cargo.cpp (slot type 69 is the driver's pack, not vehicle cargo)
            c.vehicle_cargo_seat = ParseBool(v);
            continue;
        }
        if (k == "ride_pass_pack") {  // round 50 (r14): ride_together.cpp (the carried passenger's own pack hidden)
            c.ride_pass_pack = ParseBool(v);
            continue;
        }
        if (k == "ride_cargo_guard") {  // round 50 (r14): store_guard.cpp + ride_together.cpp (the carried passenger's menu moves refused)
            c.ride_cargo_guard = ParseBool(v);
            continue;
        }
        if (k == "store_guard") {  // round 43 (M9 G70 + G72): store_guard.cpp (her lockers, posts and recycling refused)
            c.store_guard = ParseBool(v);
            continue;
        }
        if (k == "mule_theft") {  // round 43 (M9 G73; opt-in since the round 43 review fix): mule_theft.cpp (a MULE's grab steals her proxy into his MULE post)
            c.mule_theft = ParseBool(v);
            continue;
        }
        if (k == "mule_guard") {  // round 43 (M9 G73 review fix): mule_theft.cpp (her MULEs that are his frozen mirrors told no when they ask to take a piece)
            c.mule_guard = ParseBool(v);
            continue;
        }
        if (k == "bot_sync") {  // round 44 (M10 G75): bot_share.cpp (her copies of the host's bots held / mirrored; her dispatch refused)
            c.bot_sync = ParseBool(v);
            continue;
        }
        if (k == "carrier_sync") {  // round 44 (M10 G76): carrier_share.cpp (the floating carriers shared: CAR1, claims, mirrors)
            c.carrier_sync = ParseBool(v);
            continue;
        }
        if (k == "carrier_ride") {  // carrier ride: carrier_share.cpp (ranked holds, SEAT, the detach after a ride, her spare copies)
            c.carrier_ride = ParseBool(v);
            continue;
        }
        if (k == "carrier_guard") {  // round 50 (r14): carrier_share.cpp (the owner's frames only while deployed, GONE, the jump filter)
            c.carrier_guard = ParseBool(v);
            continue;
        }
        if (k == "carrier_copy") {  // round 50 (r14): carrier_share.cpp (the host's drawn copy of the guest's own carrier)
            c.carrier_copy = ParseBool(v);
            continue;
        }
        if (k == "carrier_spares") {  // round 50 (r14): carrier_share.cpp (the guest draws the host's new carriers without carrier_ride)
            c.carrier_spares = ParseBool(v);
            continue;
        }
        if (k == "vehicle_battery_sync") {  // round 44 (M10 G83): vehicle_battery.cpp (the VOWN owner's battery, VBT1)
            c.vehicle_battery_sync = ParseBool(v);
            continue;
        }
        if (k == "garage_sync") {  // round 44 (M10 G82): garage_share.cpp (PARK, the parking census)
            c.garage_sync = ParseBool(v);
            continue;
        }
        if (k == "garage_guard") {  // round 44 (M10 G82): garage_share.cpp (her store of a shared vehicle refused)
            c.garage_guard = ParseBool(v);
            continue;
        }
        if (k == "vehicle_online_share") {  // round 44 (M10 G85): vehicle_share.cpp (the host admits online vehicles, the guest mirrors)
            c.vehicle_online_share = ParseBool(v);
            continue;
        }
        if (k == "vehicle_battery_guest_charge") {  // round 44 (M10 G83): the host takes her charge too (default 1 since round 45: the user's decision 2026-12-05)
            c.vehicle_battery_guest_charge = ParseBool(v);
            continue;
        }
        if (k == "hey_relay") {  // round 42 (G60 follow-up): hey_relay.cpp (the 'Hey' call played from the partner body)
            c.hey_relay = ParseBool(v);
            continue;
        }
        if (k == "steam_send_rate_min_kbs" || k == "steam_send_rate_max_kbs" || k == "steam_send_buffer_kb") {  // round 49 (M15 G131)
            const unsigned long n = std::strtoul(v.c_str(), nullptr, 10);
            const unsigned kb = n > 65536 ? 65536u : static_cast<unsigned>(n);  // at most 64 MB/s or 64 MB
            (k == "steam_send_rate_min_kbs" ? c.steam_send_rate_min_kbs : k == "steam_send_rate_max_kbs" ? c.steam_send_rate_max_kbs : c.steam_send_buffer_kb) = kb;
            continue;
        }
        if (k == "pin_guest") {  // round 48 (M14 G24): link.cpp (the Steam host takes only its first guest SteamID)
            c.pin_guest = ParseBool(v);
            continue;
        }
        if (k == "max_players") {  // more than two players, stage 0: link.cpp (the host's star)
            const long n = std::strtol(v.c_str(), nullptr, 10);
            constexpr long kMost = static_cast<long>(stcoop::link::kOfferedPlayers);
            c.max_players = static_cast<int>(n < 2 ? 2 : n > kMost ? kMost : n);
            if (c.max_players != n) Log("[config] max_players=%s is not 2..%ld: %d", v.c_str(), kMost, c.max_players);
            continue;
        }
        if (k == "visits" || k == "visit" || k == "visit_lobby" || k == "visit_test_broker") {  // friendly visits (visit.cpp)
            (k == "visits" ? c.visits : k == "visit" ? c.visit : k == "visit_lobby" ? c.visit_lobby : c.visit_test_broker) = ParseBool(v);
            continue;
        }
        if (k == "visit_len_s" || k == "visit_cooldown_s" || k == "visit_ep_max") {  // friendly visits
            const long n = std::strtol(v.c_str(), nullptr, 10);
            const long lo = k == "visit_len_s" ? 30 : 0, hi = k == "visit_len_s" ? 7200 : k == "visit_cooldown_s" ? 86400 : 15;
            const int clamped = static_cast<int>(n < lo ? lo : n > hi ? hi : n);
            (k == "visit_len_s" ? c.visit_len_s : k == "visit_cooldown_s" ? c.visit_cooldown_s : c.visit_ep_max) = clamped;
            if (clamped != n) Log("[config] %s=%s is not %ld..%ld: %d", k.c_str(), v.c_str(), lo, hi, clamped);
            continue;
        }
        if (k == "visit_blocked") {  // friendly visits: the block list (visit_rules.hpp ParseBlockList)
            c.visit_blocked = v;
            continue;
        }
        if (k == "log_redact") {  // round 48 (M14 G24): log.cpp (no SteamID, public IP or code in the raw log)
            c.log_redact = ParseBool(v);
            continue;
        }
        if (k == "steam_invite") {  // round 48 (M14 G25): steam_invite.cpp (rich presence, Join Game)
            c.steam_invite = ParseBool(v);
            continue;
        }
        if (k == "settings_match") {  // round 48 (M14 G126): settings_match.cpp (the difficulty compared between the two games)
            c.settings_match = ParseBool(v);
            continue;
        }
        if (k == "difficulty_follow") {  // round 48 (M14 G126): settings_match.cpp (opt-in: a sandboxed guest follows the host's difficulty)
            c.difficulty_follow = ParseBool(v);
            continue;
        }
        if (k == "look_sync") {  // round 48 (M14 G120 / G128): partner_look.cpp (the partner's skeleton light and paint, presentation only)
            c.look_sync = ParseBool(v);
            continue;
        }
        if (k == "like_relay") {  // round 48 (M14 G123): like_relay.cpp (the guest's likes shown on the host, presentation only)
            c.like_relay = ParseBool(v);
            continue;
        }
        if (k == "throw_sync") {  // round 46 (M12 G101): throw_sync.cpp (the partner's throws drawn as props along their arc)
            c.throw_sync = ParseBool(v);
            continue;
        }
        if (k == "held_stream") {  // round 46 (M12 G102): held_items.cpp (an item in the partner's hand we do not own: streamed by GUID)
            c.held_stream = v == "2" || v == "fallback" ? 2 : (ParseBool(v) ? 1 : 0);
            continue;
        }
        if (k == "ping_relay") {  // round 41 G60: ping_relay.cpp (a new map marker pings the partner)
            c.ping_relay = ParseBool(v);
            continue;
        }
        if (k == "far_notice") {  // round 41 G61: far_apart.cpp (the host far away / back in range)
            c.far_notice = ParseBool(v);
            continue;
        }
        if (k == "frange_follow") {  // round 41 G58: scene_sync.cpp (Frange followed; 0 the safe default)
            c.frange_follow = ParseBool(v);
            continue;
        }
        if (k == "faint_regroup") {  // round 38 G35: scene_sync.cpp (the faint's banner and the regroup after it)
            c.faint_regroup = ParseBool(v);
            continue;
        }
        if (k == "order_relay") {  // round 39 G40: order_relay.cpp (the host's orders on the guest's screen)
            c.order_relay = ParseBool(v);
            continue;
        }
        if (k == "order_track_mirror") {  // round 40: order_relay.cpp (her order list follows the host's show / hide)
            c.order_track_mirror = ParseBool(v);
            continue;
        }
        if (k == "seq_null_guard") {  // seq_null_clip.cpp
            c.seq_null_guard = ParseBool(v);
            continue;
        }
        if (k == "bag_edit_gate") {  // round 19 (B1): cargo_strip.cpp (no mod DeleteBaggage under a cargo screen)
            c.bag_edit_gate = ParseBool(v);
            continue;
        }
        if (k == "strip_order_cargo") {  // round 40 M6 G50: cargo_strip.cpp (her copy of the order cargo after each load)
            if (v == "0" || v == "1" || v == "2") c.strip_order_cargo = v[0] - '0';
            else Log("[config] strip_order_cargo=%s is not 0..2: %d", v.c_str(), c.strip_order_cargo);
            continue;
        }
        if (k == "guest_kit") {  // round 42 M8 G62: guest_kit.cpp (her own kit across loads of the host's save)
            if (v == "0" || v == "1" || v == "2") c.guest_kit = v[0] - '0';
            else Log("[config] guest_kit=%s is not 0..2: %d", v.c_str(), c.guest_kit);
            continue;
        }
        if (k == "guest_cosmetics") {  // GitHub issue #29: guest_cosmetics.cpp (her own cosmetics across loads of the host's save)
            if (v == "0" || v == "1" || v == "2") c.guest_cosmetics = v[0] - '0';
            else Log("[config] guest_cosmetics=%s is not 0..2: %d", v.c_str(), c.guest_cosmetics);
            continue;
        }
        if (k == "guest_state") {  // round 50 (r14): guest_state.cpp (the guest's saved state on the host's machine)
            c.guest_state = ParseBool(v);
            continue;
        }
        if (k == "guest_state_pos") {
            c.guest_state_pos = ParseBool(v);
            continue;
        }
        if (k == "guest_state_pos_max_m") {
            const double m = std::atof(v.c_str());
            if (m >= 50.0 && m <= 20000.0) c.guest_state_pos_max_m = m;
            else Log("[config] guest_state_pos_max_m=%s is not 50..20000: %.0f", v.c_str(), c.guest_state_pos_max_m);
            continue;
        }
        if (k == "guest_state_backpack") {
            if (v == "0" || v == "1") c.guest_state_backpack = v[0] - '0';
            else Log("[config] guest_state_backpack=%s is not 0..1: %d", v.c_str(), c.guest_state_backpack);
            continue;
        }
        if (k == "bb_state") {  // round 42 M8 G64: bb_state.cpp (the partner's BB on the partner body's pod)
            if (v == "0" || v == "1") c.bb_state = v[0] - '0';
            else Log("[config] bb_state=%s is not 0..1: %d", v.c_str(), c.bb_state);
            continue;
        }
        if (k == "resource_ledger") {  // round 42 M8 G63: res_ledger.cpp (the host pays for what the guest spends)
            if (v == "0" || v == "1") c.resource_ledger = v[0] - '0';
            else Log("[config] resource_ledger=%s is not 0..1: %d", v.c_str(), c.resource_ledger);
            continue;
        }
        if (k == "sub_relay") {  // round 39 G48: sub_relay.cpp (the host's subtitle lines in the guest's own subtitles)
            c.sub_relay = ParseBool(v);
            continue;
        }
        if (k == "sub_stall_show") {  // round 19 (B3): sub_relay.cpp (her stalled cutscene state no longer refuses the host's lines)
            c.sub_stall_show = ParseBool(v);
            continue;
        }
        if (k == "sub_lang") {  // round 18 (B3b): the language in SETS and the guest's note (0 off)
            c.sub_lang = ParseBool(v);
            continue;
        }
        if (k == "sub_lang_test") {  // round 18 (B3b), test only (hidden runs): the written language this game reports
            const int t = std::atoi(v.c_str());
            c.sub_lang_test = t < 0 || t > 25 ? 0 : t;
            if (t != c.sub_lang_test) Log("[config] sub_lang_test=%s is not 0..25: 0", v.c_str());
            continue;
        }
        if (k == "native_notices") {  // round 40: native_ui.cpp (the mod's notices in the game's info log)
            c.native_notices = ParseBool(v);
            continue;
        }
        if (k == "notice_language") {  // round 48 (M14 G124): loc_rules.hpp (auto | en | ja)
            c.notice_language = loc::ParseNoticeLanguage(v.c_str(), c.notice_language);
            continue;
        }
        if (k == "overlay_banners") {  // round 40: the old banner box, a developer view (overlay.cpp DrawCoopBanner)
            c.overlay_banners = ParseBool(v);
            continue;
        }
        // GitHub issue #6: Sam's story suit on both screens (docs/real-partner-body.md sections 9.4 and 27.2)
        if (k == "partner_sam_variant") {
            c.partner_sam_variant = ParseBool(v);
            continue;
        }
        if (k == "fragile_start_colour") {
            const int n = std::atoi(v.c_str());
            if (!v.empty() && n >= -1 && n <= 16) c.fragile_start_colour = n;
            else Log("[config] fragile_start_colour=%s is not -1..16: -1 (the measured light grey)", v.c_str());
            continue;
        }
        // GitHub issue #1: the self view's loads (self_load_rules.hpp, docs/real-partner-body.md section 8.8)
        if (k == "self_keep_load") {
            c.self_keep_load = ParseBool(v);
            continue;
        }
        if (k == "body_load_tries") {
            c.body_load_tries = std::atoi(v.c_str());
            if (c.body_load_tries < 1) c.body_load_tries = 1;
            if (c.body_load_tries > 10) c.body_load_tries = 10;
            continue;
        }
        if (k == "body_load_fast") {  // GitHub issue #33
            c.body_load_fast = ParseBool(v);
            continue;
        }
        if (k == "body_wait_stopped") {  // round 13 (the hologram report): presence::WaitFirstJoints
            c.body_wait_stopped = ParseBool(v);
            continue;
        }
        if (k == "body_pause_defer") {  // round 13: no partner body load while this game is stopped; load clocks held
            c.body_pause_defer = ParseBool(v);
            continue;
        }
        if (k == "body_recover") {  // round 13: transient partner-slot refusals, the climb back to the real body
            c.body_recover = ParseBool(v);
            continue;
        }
        if (k == "body_ui_hold") {  // round 17 (R1): no partner body load in a terminal UI; the partner's body kept at its terminal
            c.body_ui_hold = ParseBool(v);
            continue;
        }
        if (k == "perf_log") {  // round 17 (R3): the mod's own cost in its log ('[perf]' lines)
            c.perf_log = ParseBool(v);
            continue;
        }
        if (k == "perf_alone") {  // round 17 (R3): no MULE table walk, a slower gear read and carriers' walk with no partner
            c.perf_alone = ParseBool(v);
            continue;
        }
        if (k == "actor_index") {  // round 17 (R3): one shared registry index, read a slice per frame
            c.actor_index = ParseBool(v);
            continue;
        }
        if (k == "body_collision_off") {  // round 13 (the guest flying): the self body's collision off at its realize
            c.body_collision_off = ParseBool(v);
            continue;
        }
        if (k == "self_throw_guard") {  // round 13: 0 off, 1 log, 2 the self body goes when Sam is thrown
            c.self_throw_guard = std::atoi(v.c_str());
            if (c.self_throw_guard < 0) c.self_throw_guard = 0;
            if (c.self_throw_guard > 2) c.self_throw_guard = 2;
            continue;
        }
        if (k == "body_stall_ms") {
            c.body_stall_ms = std::atoi(v.c_str());
            if (c.body_stall_ms < 0) c.body_stall_ms = 0;
            if (c.body_stall_ms > 20000) c.body_stall_ms = 20000;
            continue;
        }
        if (k == "overlay_layers") {  // GitHub issue #4: draw over OptiScaler / frame generation anyway (overlay_layer_rules.hpp)
            c.overlay_layers = ParseBool(v);
            continue;
        }
        if (k == "startup_hint") {  // round 40: the "F9: debug menu" toast (default off; the Local test keeps it)
            c.startup_hint = ParseBool(v);
            continue;
        }
        if (k == "mission_watch") {  // round 39 G45: mission_watch.cpp (the mission steps, NODE)
            c.mission_watch = ParseBool(v);
            continue;
        }
        if (k == "mission_hold") {  // round 39 G45: mission_watch.cpp (the guest's hold at the host's order steps)
            c.mission_hold = ParseBool(v);
            continue;
        }
        if (k == "timer_hold") {  // round 39 G46: order_timers.cpp (the guest's timer waits for the host's)
            c.timer_hold = ParseBool(v);
            continue;
        }
        if (k == "timer_sync") {  // round 39 G46: order_timers.cpp (her native timer follows the host's)
            c.timer_sync = ParseBool(v);
            continue;
        }
        if (k == "cutscene_pause_sync") {  // round 32 C (section 45)
            c.cutscene_pause_sync = ParseBool(v);
            continue;
        }
        if (k == "cutscene_guest_skip") {
            const int m = scenerules::ParseGuestSkip(v.c_str());
            if (m < 0) Log("[config] cutscene_guest_skip=%s is not never / solo: %s", v.c_str(), scenerules::GuestSkipName(c.cutscene_guest_skip));
            else c.cutscene_guest_skip = m;
            continue;
        }
        if (k == "vehicle_truck_probe") {
            c.vehicle_truck_probe = ParseBool(v);
            continue;
        }
        if (k == "vehicle_mule_v3") {
            c.vehicle_mule_v3 = ParseBool(v);
            continue;
        }
        if (k == "vehicle_mule_seat") {
            c.vehicle_mule_seat = ParseBool(v);
            continue;
        }
        if (k == "enemy_host_hide") {
            c.enemy_host_hide = ParseBool(v);
            continue;
        }
        // Round 22 keys (dev give), outside the chain too (giverules: unit-tested).
        if (k == "dev_give") {
            c.dev_give = ParseBool(v);
            continue;
        }
        if (k == "dev_give_max_kg") {
            c.dev_give_max_kg = giverules::MaxKg(v, c.dev_give_max_kg);
            continue;
        }
        if (k == "dev_give_per_frame") {
            c.dev_give_per_frame = giverules::PerFrame(v, c.dev_give_per_frame);
            continue;
        }
        if (k == "dev_give_slot") {
            c.dev_give_slot = giverules::Slot(v, c.dev_give_slot);
            continue;
        }
        // Round 21 keys (P1c), outside the chain too (cfgval::SetOwnerKey: unit-tested).
        {
            cfgval::OwnerKeys ok{c.enemy_owner_outcomes, c.enemy_follow_guard, c.enemy_attack_registry, c.enemy_owner_hits};
            if (cfgval::SetOwnerKey(ok, k, ParseBool(v))) {
                c.enemy_owner_outcomes = ok.outcomes, c.enemy_follow_guard = ok.follow_guard, c.enemy_attack_registry = ok.attack_registry,
                c.enemy_owner_hits = ok.hits;
                continue;
            }
        }
        // Round 23 keys (cfgval::SetRestrainKey: unit-tested).
        {
            cfgval::RestrainKeys rk{c.enemy_restrain_relay, c.enemy_replay_flush};
            if (cfgval::SetRestrainKey(rk, k, ParseBool(v))) {
                c.enemy_restrain_relay = rk.relay, c.enemy_replay_flush = rk.flush;
                continue;
            }
            cfgval::MirrorKeys mk{c.enemy_mirror_hold_check, c.enemy_mirror_vehicle};
            if (cfgval::SetMirrorKey(mk, k, ParseBool(v))) {
                c.enemy_mirror_hold_check = mk.hold_check, c.enemy_mirror_vehicle = mk.vehicle;
                continue;
            }
            cfgval::TruckKeys tk{c.vehicle_mule_log, c.vehicle_mule_hold};
            if (cfgval::SetTruckKey(tk, k, ParseBool(v))) {
                c.vehicle_mule_log = tk.log, c.vehicle_mule_hold = tk.hold;
                continue;
            }
            if (cfgval::SetDownKey(c.enemy_down_hold, k, ParseBool(v))) continue;
            if (cfgval::SetProbeKey(c.enemy_m2_probes, k, ParseBool(v))) continue;
            if (cfgval::SetPhitKey(c.enemy_phit_probe, k, ParseBool(v))) continue;
            if (cfgval::SetPartnerMeleeKey(c.enemy_partner_melee, c.enemy_melee_face, k, v, ParseBool(v))) continue;
            if (k == "odradek_probe") {
                c.odradek_probe = ParseBool(v);
                continue;
            }
            if (k == "odradek_gear") {
                c.odradek_gear = ParseBool(v);
                continue;
            }
            if (k == "head_cover") {
                c.head_cover = ParseBool(v);
                continue;
            }
            if (k == "hood_suit_only") {  // GitHub #34: partner_gear.cpp HoodBodyOk
                c.hood_suit_only = ParseBool(v);
                continue;
            }
            if (k == "odradek_pose") {
                c.odradek_pose = ParseBool(v);
                continue;
            }
            if (k == "odradek_scan_sync") {
                c.odradek_scan_sync = ParseBool(v);
                continue;
            }
            if (k == "odradek_scan_watch") {  // round 50 (r14): odradek_sync.cpp (own-scan lines and the R1 probe, log only)
                c.odradek_scan_watch = ParseBool(v);
                continue;
            }
            if (k == "bt_probe") {  // round 28 P3 (here: the else-if chain below is at the compiler's nesting limit)
                c.bt_probe = btrules::ProbeMode(std::atof(v.c_str()));  // the tested rule: 0..2, malformed / negative 0
                continue;
            }
            if (k == "bt_sync") {  // round 28 lane B1: 0..2, malformed / negative 0
                c.bt_sync = btrules::SyncLevel(std::atof(v.c_str()));
                continue;
            }
            if (k == "bt_trouble") {  // round 30 BT S1 (its own block: the else-if chain is at the nesting limit)
                c.bt_trouble = ParseBool(v);
                continue;
            }
            if (k == "bt_markers") {  // round 30 BT S1
                c.bt_markers = ParseBool(v);
                continue;
            }
            if (k == "bt_kill") {  // round 30 BT S2: 0..2, malformed / negative 0
                c.bt_kill = btrules::SyncLevel(std::atof(v.c_str()));
                continue;
            }
            {  // round 31 BT: the level keys, each 0..its most (malformed / negative 0)
                struct LevelKey {
                    const char* name;
                    int Config::*field;
                    int max;
                };
                static const LevelKey kLevels[] = {
                    {"bt_weather", &Config::bt_weather, 2}, {"bt_rain", &Config::bt_rain, 1},       {"bt_tar", &Config::bt_tar, 2},
                    {"bt_rain_cargo", &Config::bt_rain_cargo, 1},  // round 40 M6 G55
                    {"bt_gazer_mirror", &Config::bt_gazer_mirror, 1}, {"bt_void", &Config::bt_void, 2}, {"bt_catcher", &Config::bt_catcher, 1},
                    {"bt_crystals", &Config::bt_crystals, 1}, {"bt_respawn", &Config::bt_respawn, 1}, {"bt_sky", &Config::bt_sky, 1},
                    {"bt_kill_look", &Config::bt_kill_look, 1},
                    {"bt_hp", &Config::bt_hp, 1},                                                  // round 49 (r12-health)
                    {"bt_damage", &Config::bt_damage, 1}, {"bt_kill_near", &Config::bt_kill_near, 1},  // round 20
                    {"bt_sense", &Config::bt_sense, 1}, {"bt_sense_marker", &Config::bt_sense_marker, 1},  // round 46 M12 G103 / G104
                    {"bt_sense_hunt", &Config::bt_sense_hunt, 1},                                  // round 47 M13 D3
                    {"bt_sense_hunt_hold", &Config::bt_sense_hunt_hold, 1},                        // round 48 (M13 D3 carry-over)
                    {"time_sync", &Config::time_sync, 1},                                          // round 48 (M14 G115)
                    {"catcher_link", &Config::catcher_link, 1},                                    // round 46 M12 G105
                    {"catcher_end", &Config::catcher_end, 1},                                      // r20
                    {"catcher_puppet", &Config::catcher_puppet, 2}};                               // round 47 M13 G106
                bool took = false;
                for (const LevelKey& lk : kLevels)
                    if (k == lk.name) {
                        c.*lk.field = btrules::CfgLevel(std::atof(v.c_str()), lk.max);
                        took = true;
                        break;
                    }
                if (took) continue;
            }
            if (k == "bt_test_real_save") {  // round 31: a hidden-run guest's real-save stand-in (bt_sync.cpp SandboxedHere)
                c.bt_test_real_save = ParseBool(v);
                continue;
            }
            if (k == "bt_void_flash_m") {  // round 31: 0..5000, malformed / negative the default 150
                c.bt_void_flash_m = btrules::FlashStartM(std::atof(v.c_str()));
                continue;
            }
            {
                cfgval::TakeKeys tk2{c.enemy_take_know, c.enemy_take_know_secs, c.enemy_take_camp, c.enemy_ticket_return,
                                     c.enemy_single_hold_vehicle, c.enemy_single_rule, c.enemy_take_role, c.enemy_take_face};
                if (cfgval::SetTakeKey(tk2, k, v)) {
                    c.enemy_take_know = tk2.know, c.enemy_take_know_secs = tk2.know_secs, c.enemy_take_camp = tk2.camp;
                    c.enemy_ticket_return = tk2.tickets, c.enemy_single_hold_vehicle = tk2.hold_vehicle, c.enemy_single_rule = tk2.rule;
                    c.enemy_take_role = tk2.role, c.enemy_take_face = tk2.face;
                    continue;
                }
            }
            if (k == "enemy_down_hold_radius") {
                c.enemy_down_hold_radius = cfgval::DownRadius(v, c.enemy_down_hold_radius);
                continue;
            }
            {
                cfgval::TargetKeys tg{c.enemy_partner_stim, c.enemy_partner_vis, c.enemy_partner_stim_radius, c.enemy_target_pick,
                                      c.enemy_target_redirect, c.enemy_target_fresh_ms};
                if (cfgval::SetTargetKey(tg, k, v)) {
                    c.enemy_partner_stim = tg.stim, c.enemy_partner_vis = tg.vis, c.enemy_partner_stim_radius = tg.radius;
                    c.enemy_target_pick = tg.pick, c.enemy_target_redirect = tg.redirect, c.enemy_target_fresh_ms = tg.fresh_ms;
                    c.enemy_partner_stim_set |= tg.stim_set, c.enemy_target_pick_set |= tg.pick_set, c.enemy_target_redirect_set |= tg.red_set;
                    continue;
                }
            }
        }
        if (k == "role") {
            c.role = v == "host"    ? Role::host
                     : v == "guest" ? Role::guest
                     : v == "echo"  ? Role::echo
                     : v == "solo"  ? Role::solo
                                    : Role::none;
        } else if (k == "transport") {
            c.transport = v == "udp" ? Transport::udp : Transport::steam;
        } else if (k == "peer_steamid") {
            c.peer_steam_id = std::strtoull(v.c_str(), nullptr, 10);
        } else if (k == "secret") {
            c.secret = v;
        } else if (k == "udp_peer") {
            c.udp_peer = v;
        } else if (k == "udp_port_local") {
            c.udp_port_local = static_cast<std::uint16_t>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (k == "udp_port_peer") {
            c.udp_port_peer = static_cast<std::uint16_t>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (k == "send_hz") {
            c.send_hz = static_cast<std::uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (k == "interp_delay_ms") {
            c.interp_delay_ms = static_cast<std::uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (k == "echo_delay_s") {
            c.echo_delay_s = std::strtof(v.c_str(), nullptr);
        } else if (k == "echo_offset_m") {
            c.echo_offset_m = std::strtof(v.c_str(), nullptr);
        } else if (k == "partner_activate") {
            c.partner_activate = ParseBool(v);
        } else if (k == "partner_body") {
            if (v == "holo" || v == "hologram") c.partner_body = PartnerBody::holo;
            else if (v == "marker") c.partner_body = PartnerBody::marker;
            else if (v == "echo") c.partner_body = PartnerBody::echo;
            else if (v == "real" || v == "solid") c.partner_body = PartnerBody::real;
            else Log("[config] session.ini:%d partner_body '%s' not understood; keeping holo", lineno, v.c_str());
        } else if (k == "partner_holo") {
            // Exactly 8 hex digits = hex, as the mod's log prints HashIds ("0089ABCD"); otherwise
            // C syntax ("0x89ABCD" or decimal).
            const bool hex8 = v.size() == 8 && v.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
            c.partner_holo = static_cast<std::uint32_t>(std::strtoul(v.c_str(), nullptr, hex8 ? 16 : 0));
        } else if (k == "partner_marker") {
            c.partner_marker = std::atoi(v.c_str());
            if (c.partner_marker < -1 || c.partner_marker > 255) c.partner_marker = -1;
        } else if (k == "partner_voice") {
            c.partner_voice = ParseBool(v);
        } else if (k == "partner_character") {
            c.partner_character = v;
        } else if (k == "my_character") {
            c.my_character = v;
        } else if (k == "self_character") {
            c.self_character = ParseBool(v);
        } else if (k == "self_fit") {
            c.self_fit = ParseBool(v);
        } else if (k == "self_headgear") {
            c.self_headgear = ParseBool(v);
        } else if (k == "self_feet_hide") {
            c.self_feet_hide = ParseBool(v);
        } else if (k == "textures_dir") {
            c.textures_dir = v;
        } else if (k == "fragile_suit_colour") {
            c.fragile_suit_colour = ParseBool(v);
        } else if (k == "fragile_textures") {
            c.fragile_textures = ParseBool(v);
        } else if (k == "textures_send") {
            c.textures_send = ParseBool(v);
        } else if (k == "textures_receive") {
            c.textures_receive = ParseBool(v);
        } else if (k == "textures_hot_reload") {
            c.textures_hot_reload = ParseBool(v);
        } else if (k == "textures_free") {
            c.textures_free = ParseBool(v);
        } else if (k == "textures_defaults") {
            c.textures_defaults = ParseBool(v);
        } else if (k == "boots_sync") {
            c.boots_sync = ParseBool(v);
        } else if (k == "boots_look") {
            if (v == "own" || v == "1") c.boots_look_own = true;
            else if (v == "prop" || v == "0") c.boots_look_own = false;
            else Log("[config] boots_look=%s is not own / prop: own", v.c_str());
        } else if (k == "boots_own_porter") {
            c.boots_own_porter = ParseBool(v);
        } else if (k == "room_outfit") {
            roomoutfit::Choice ch = roomoutfit::Choice::black;
            if (roomoutfit::ParseChoice(v.c_str(), &ch)) c.room_outfit_black = ch == roomoutfit::Choice::black;
            else Log("[config] room_outfit=%s is not black / suit: black", v.c_str());
        } else if (k == "exo_carrier") {
            c.exo_carrier = ParseBool(v);
        } else if (k == "exo_rig") {
            c.exo_rig = ParseBool(v);
        } else if (k == "exo_rig_extra") {
            c.exo_rig_extra = cfgval::RigExtra(v, c.exo_rig_extra);
        } else if (k == "fragile_hood") {
            c.fragile_hood = v == "2" || v == "unfold" ? 2 : v == "1" || v == "swap" ? 1 : v == "0" || v == "off" ? 0 : (ParseBool(v) ? 2 : 0);
        } else if (k == "hood_hair") {
            c.hood_hair = ParseBool(v);
        } else if (k == "hood_colour") {
            c.hood_colour = ParseBool(v);
        } else if (k == "hood_fold_hide") {
            c.hood_fold_hide = ParseBool(v);
        } else if (k == "waist_cargo") {
            c.waist_cargo = ParseBool(v);
        } else if (k == "cargo_cases_any_slot") {
            c.cargo_cases_any_slot = ParseBool(v);
        } else if (k == "held_items") {
            c.held_items = v == "2" || v == "all" ? 2 : v == "1" || v == "tools" ? 1 : (ParseBool(v) ? 2 : 0);
        } else if (k == "vehicle_sync") {
            c.vehicle_sync = v == "2" ? 2 : v == "3" ? 3 : v == "4" ? 4 : v == "5" || v == "real" ? 5 : (ParseBool(v) ? 1 : 0);
            c.vehicle_sync_set = true;
        } else if (k == "world_sync") {
            c.world_sync = ParseBool(v);
            c.world_sync_set = true;
        } else if (k == "world_anim") {
            c.world_anim = v == "bits" ? 1 : v == "loaded" ? 2 : v == "off" ? 3 : 0;
        } else if (k == "world_contrib") {
            c.world_contrib = ParseBool(v);
        } else if (k == "world_ladders") {
            c.world_ladders = ParseBool(v);
        } else if (k == "world_ziplines") {
            c.world_ziplines = ParseBool(v);
        } else if (k == "world_test_fail") {
            c.world_test_fail = v;
        } else if (k == "vehicle_real_native") {
            c.vehicle_real_native = ParseBool(v);
        } else if (k == "ride_together") {
            c.ride_together = ParseBool(v);
        } else if (k == "ride_hide_pack") {
            c.ride_hide_pack = ParseBool(v);
        } else if (k == "ride_pose") {
            c.ride_pose = ParseBool(v) ? 1 : 0;
        } else if (k == "ride_camera") {
            c.ride_camera = ParseBool(v);
        } else if (k == "partner_vehicle_damage") {
            c.partner_vehicle_damage = ParseBool(v);
        } else if (k == "shots_sync") {
            c.shots_sync = ParseBool(v);
        } else if (k == "shots_muzzle") {
            c.shots_muzzle = ParseBool(v);
        } else if (k == "shots_sound") {
            c.shots_sound = cfgval::ShotsSound(v);
        } else if (k == "shots_friendly_fire") {
            c.shots_friendly_fire = ParseBool(v);
        } else if (k == "shots_npc_drop") {
            c.shots_npc_drop = ParseBool(v);
        } else if (k == "shots_hit_drop") {
            c.shots_hit_drop = ParseBool(v);
        } else if (k == "shots_bt_drop") {
            c.shots_bt_drop = ParseBool(v);
        } else if (k == "enemy_sync") {
            c.enemy_sync = ParseBool(v);
            c.enemy_sync_set = true;
        } else if (k == "enemy_freeze") {
            c.enemy_freeze = cfgval::EnemyFreeze(v);
        } else if (k == "enemy_mirror_radius") {
            c.enemy_mirror_radius = cfgval::MirrorRadius(v, c.enemy_mirror_radius);
        } else if (k == "enemy_pose_count") {
            c.enemy_pose_count = cfgval::PoseCount(v, c.enemy_pose_count);
        } else if (k == "enemy_place_far") {
            c.enemy_place_far = ParseBool(v);
        } else if (k == "enemy_shots") {
            c.enemy_shots = ParseBool(v);
        } else if (k == "enemy_shots_hurt") {
            c.enemy_shots_hurt = ParseBool(v);
        } else if (k == "enemy_shots_sound") {
            c.enemy_shots_sound = ParseBool(v);
        } else if (k == "enemy_mirror_guard") {
            c.enemy_mirror_guard = ParseBool(v);
        } else if (k == "enemy_host_guard") {
            c.enemy_host_guard = ParseBool(v);
        } else if (k == "enemy_entry_err_max") {
            c.enemy_entry_err_max = cfgval::EntryErrMax(v, c.enemy_entry_err_max);
        } else if (k == "enemy_host_far") {
            c.enemy_host_far = cfgval::HostFar(v, c.enemy_host_far);
        } else if (k == "enemy_hits") {
            c.enemy_hits = ParseBool(v);
            c.enemy_hits_set = true;
        } else if (k == "enemy_hit_owner") {
            c.enemy_hit_owner = cfgval::HitOwner(v, c.enemy_hit_owner);
        } else if (k == "enemy_hit_path") {
            c.enemy_hit_path = cfgval::HitPath(v, c.enemy_hit_path);
        } else if (k == "enemy_hits_lethal") {
            c.enemy_hits_lethal = ParseBool(v);
        } else if (k == "enemy_hit_rate") {
            c.enemy_hit_rate = cfgval::HitRate(v, c.enemy_hit_rate);
        } else if (k == "enemy_owner") {
            c.enemy_owner = ParseBool(v);
            c.enemy_owner_set = true;
        } else if (k == "vehicle_overlap_hide") {
            c.vehicle_overlap_hide = ParseBool(v);
        } else if (k == "vehicle_look") {
            c.vehicle_look = ParseBool(v);
        } else if (k == "vehicle_packs") {
            c.vehicle_packs = ParseBool(v);
        } else if (k == "pose_hook") {
            c.pose_hook = ParseBool(v);
        } else if (k == "verbose") {
            c.verbose = ParseBool(v);
        } else if (k == "debug_menu") {
            c.debug_menu = ParseBool(v);
        } else if (k == "dev_tools") {
            c.dev_tools = ParseBool(v);
        } else if (k == "debug_menu_key") {
            const std::uint32_t vk = ParseKey(v);
            if (vk) c.debug_menu_vk = vk;
            else Log("[config] session.ini:%d debug_menu_key '%s' not understood; keeping F9", lineno, v.c_str());
        } else if (k == "automation" || k == "automation_mute" || k == "automation_save_root" || k == "automation_foreign_saves" ||
                   k == "automation_isolate" || k == "automation_exit_trace" || k == "sandbox_foreign_saves" || k == "appdir_settings" ||
                   k == "second_instance" || k == "instance_number") {
            // read by automation.cpp before the one-shot rename (DllMain)
        } else if (k == "automation_run_dir") {
            c.automation_run_dir = v;  // hidden runs: the run's folder (only a textures_dir inside it is read)
        } else if (k == "sandbox_saves") {
            c.sandbox_saves = v;  // the redirect itself is installed in DllMain (automation.cpp)
        } else if (k == "host_save") {
            c.host_save = ParseBool(v);  // a guest's redirect rule is DllMain's (automation.cpp)
            c.host_save_set = true;
        } else if (k == "coop_test_build") {
            c.coop_test_build = v.substr(0, 24);  // hidden tests only (coop_session.cpp checks automation)
        } else if (k == "coop_test_title_off") {
            c.coop_test_title_off = ParseBool(v);  // hidden tests only (coop_session.cpp checks automation)
        } else if (k == "guest_skip_logos") {
            c.guest_skip_logos = ParseBool(v);
        } else if (k == "frame_cap") {
            const unsigned long fc = std::strtoul(v.c_str(), nullptr, 10);
            c.frame_cap = fc == 0 ? 0u : static_cast<unsigned>(fc < 15 ? 15 : fc > 240 ? 240 : fc);
        } else if (k == "local_window") {
            if (v == "left" || v == "right") c.local_window = v;
        } else if (k == "mouse_lock") {
            c.mouse_lock = ParseBool(v);
        } else if (k == "test_net_latency_ms" || k == "test_net_jitter_ms" || k == "test_net_loss_permille" || k == "test_net_burst") {
            unsigned long n = std::strtoul(v.c_str(), nullptr, 10);
            if (n > 1000) n = 1000;  // hidden tests only (link.cpp checks automation)
            (k == "test_net_latency_ms" ? c.test_net_latency_ms : k == "test_net_jitter_ms" ? c.test_net_jitter_ms : k == "test_net_loss_permille" ? c.test_net_loss_permille : c.test_net_burst) =
                static_cast<unsigned>(n);
        } else if (k == "local_input") {
            if (v == "host" || v == "host_pad" || v == "guest") c.local_input = v;
            else Log("[config] session.ini:%d local_input '%s' not understood; ignored", lineno, v.c_str());
        } else if (k == "one_shot") {
            c.one_shot = ParseBool(v);
        } else if (k == "name") {
            c.player_name = v;
        } else if (k == "name_tags") {
            c.name_tags = ParseBool(v);
        } else if (k == "partner_collision") {
            c.partner_collision = ParseBool(v);
        } else if (k == "partner_gear") {
            c.partner_gear = ParseBool(v);
        } else if (k == "smooth_pose") {
            c.smooth_pose = ParseBool(v);
        } else if (k == "audio_probe") {
            c.audio_probe = ParseBool(v);
        } else if (k == "voice_sync") {
            c.voice_sync = ParseBool(v);
        } else if (k == "voice_subtitles") {
            c.voice_subtitles = ParseBool(v);
        } else if (k == "sound_sync") {
            c.sound_sync = ParseBool(v);
        } else if (k == "sound_steps") {
            c.sound_steps = ParseBool(v);
        } else if (k == "vehicle_sound") {
            c.vehicle_sound = ParseBool(v);
        } else if (k == "partner_volume") {
            char* end = nullptr;
            const long pv = std::strtol(v.c_str(), &end, 10);
            if (end == v.c_str() || *end != '\0' || pv < 0 || pv > 100) Log("[config] session.ini:%d partner_volume '%s' ignored (0..100)", lineno, v.c_str());
            else c.partner_volume = static_cast<int>(pv);
        } else if (k == "self_voice") {
            if (!selfvoice::ParseMode(v, &c.self_voice)) Log("[config] session.ini:%d self_voice '%s' not understood (auto, sam or mute); keeping sam", lineno, v.c_str());
        } else if (k == "partner_collision_layer") {
            const int layer = std::atoi(v.c_str());
            if (layer == 9 || layer == 10 || layer == 25) c.partner_collision_layer = layer;
            else Log("[config] partner_collision_layer=%s ignored (25, 10 or 9)", v.c_str());
        } else if (k == "partner_collision_height") {
            const float h = static_cast<float>(std::atof(v.c_str()));
            if (h == 0.0f || (h >= 1.0f && h <= 6.0f)) c.partner_collision_height = h;
            else Log("[config] partner_collision_height=%s ignored (0, or 1 to 6 m)", v.c_str());
        } else if (k == "name_tag_font") {
            if (v == "game" || v == "1") c.name_tag_game_font = true;
            else if (v == "default" || v == "0") c.name_tag_game_font = false;
            else Log("[config] name_tag_font=%s ignored (game or default)", v.c_str());
        } else {
            Log("[config] session.ini:%d unknown key '%s' ignored", lineno, k.c_str());
        }
    }
    in.close();
    if (c.one_shot) {
        const std::wstring from = dir + L"\\session.ini", to = dir + L"\\session.last.ini";
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING))
            Log("[config] one-shot session: consumed (renamed to session.last.ini)");
        else
            Log("[config] one-shot session: could not rename session.ini (error %lu)", GetLastError());
    }
    if (c.send_hz < 1 || c.send_hz > 120) c.send_hz = 30;
    if (c.interp_delay_ms > 1000) c.interp_delay_ms = 100;
    if (!(c.echo_delay_s >= 0.0f && c.echo_delay_s <= 10.0f)) c.echo_delay_s = 2.0f;
    if (!(c.echo_offset_m >= -50.0f && c.echo_offset_m <= 50.0f)) c.echo_offset_m = 0.0f;
    // Round 33: the guest never has a save. A guest ini without host_save is a host-held save guest (the host's default stays
    // off); every default below that follows host_save sees the effective value.
    c.host_save = sandbox::EffectiveHostSave(c.role == Role::guest, c.host_save_set, c.host_save);
    // Shared structures, ladders and ropes (W3, docs/world-sync.md): on by default in a host-held save session (host_save=1);
    // world_sync=0 turns it off (the launcher's Co-op option "Share structures, ladders and ropes").
    if (!c.world_sync_set) c.world_sync = c.host_save;
    // Enemy sync P1a (docs/enemy-sync.md 8): on by default in a host-held save session as well (round 16b: the mirrors, the
    // host MULEs' gunfire on the guest's screen and the guard proven in run 20261124-124658); enemy_sync=0 turns it off. It needs
    // host_save (its install refuses without it), so the default follows it.
    // Enemy sync P2 (round 17, docs/enemy-sync.md 9): her hits on the host's enemies follow enemy sync (both games need it).
    // Enemy sync P1b (round 17, docs/enemy-sync.md 10): ownership by proximity, off by default this round (enemy_owner=1 turns it
    // on; both games need it: SEH1 parts bit3). The rule is cfgval::EnemyDefaults (tested in st_enemy_rules_tests).
    {
        const cfgval::EnemyKeys k = cfgval::EnemyDefaults(c.host_save, c.enemy_sync_set, c.enemy_sync, c.enemy_hits_set, c.enemy_hits, c.enemy_owner_set,
                                                          c.enemy_owner);
        c.enemy_sync = k.sync, c.enemy_hits = k.hits, c.enemy_owner = k.owner;
        // more than two players: the host keeps all his enemies (handing them over is made for one partner)
        if (c.enemy_owner && !cfgval::EnemyOwnerAllowed(c.role == Role::host, c.max_players)) {
            c.enemy_owner = false;
            Log("[config] enemy_owner off: with more than two players the host keeps all enemies");
        }
    }
    // Round 27 M4 (docs/enemy-sync.md 16.1): enemy targeting follows enemy_hits (enemy_partner_stim 1, enemy_target_pick 71,
    // enemy_target_redirect 35); a key given is kept (cfgval::TargetDefaults, tested in st_enemy_target_rules_tests)
    {
        cfgval::TargetKeys tg;
        tg.stim = c.enemy_partner_stim, tg.pick = c.enemy_target_pick, tg.redirect = c.enemy_target_redirect;
        tg = cfgval::TargetDefaults(c.enemy_hits, tg, c.enemy_partner_stim_set, c.enemy_target_pick_set, c.enemy_target_redirect_set);
        c.enemy_partner_stim = tg.stim, c.enemy_target_pick = tg.pick, c.enemy_target_redirect = tg.redirect;
    }
    // Split screen: the keys are one setting. A bad one turns the whole of it off, so no game ever half believes in a split session.
    if (split.player != 0) {
        split::Raw raw;
        raw.player = split.player, raw.volume = split.volume, raw.settings = split.settings;
        raw.rect = split.rect, raw.input = split.input, raw.pad = split.pad, raw.control = split.control;
        raw.audio = split.audio, raw.audio_peer = split.audio_peer;
        raw.host = c.role == Role::host, raw.guest = c.role == Role::guest;
        raw.sandbox = !c.sandbox_saves.empty(), raw.second_instance = split.second_instance;
        const char* why = nullptr;
        if (!split::Check(raw, &c.split, &why)) Log("[config] split screen off: %s", why);
        else {
            Log("[config] split player=%d rect=%d,%d,%d,%d input=%s pad=%s volume=%d control=%s settings=%d%s%s", c.split.player, c.split.rect.x, c.split.rect.y,
                c.split.rect.w, c.split.rect.h, split::InputName(c.split.input), split::PadName(c.split.pad).c_str(), c.split.volume,
                c.split.control[0] ? c.split.control : "-", c.split.settings ? 1 : 0, c.split.audio[0] ? " audio=set" : "", c.split.audio_peer[0] ? " audio_peer=set" : "");
            if (why) Log("[config] split_settings ignored: %s", why);
            if (!c.local_input.empty() || !c.local_window.empty()) {
                // One place for the window and one rule for the input: the Local test's keys give way (mouse_lock works with both).
                Log("[config] local_input and local_window ignored: split screen places the window and shares out the input");
                c.local_input.clear();
                c.local_window.clear();
            }
        }
    } else if (split.settings || !split.rect.empty() || !split.input.empty() || !split.pad.empty() || !split.control.empty() || !split.audio.empty() ||
               !split.audio_peer.empty()) {
        Log("[config] split_ keys ignored: no split_player");
    }
    // Friendly visits (visit_rules.hpp kVisitRules): a visitor game forces the visit ruleset on itself, whatever the ini says. The
    // host enforces the same on its side (each module's visit::RulesOn refusal), so a modified visitor gets nothing more.
    if (c.role == Role::guest && c.visit) {
        c.friendly_fire = false;
        c.ff_melee = false;
        c.shots_friendly_fire = false;
        c.partner_vehicle_damage = false;
        c.enemy_hits_lethal = false;
        c.resource_ledger = 0;
        c.cut_pull = false;
        c.cut_relay = false;
        c.store_guard = true;
        c.story_guest_order_mirror = 0;
        c.newgame_together = false;
        Log("[config] visit=1 (a visitor): the visit ruleset forced here: friendly_fire=0 ff_melee=0 shots_friendly_fire=0 partner_vehicle_damage=0 "
            "enemy_hits_lethal=0 resource_ledger=0 cut_pull=0 cut_relay=0 store_guard=1 story_guest_order_mirror=0 newgame_together=0");
    }
    Log("[config] role=%s transport=%s peer=%llu udp=%s:%u->%u send_hz=%u interp=%ums debug_menu=%d key=0x%X",
        RoleName(c.role), c.transport == Transport::udp ? "udp" : "steam",
        static_cast<unsigned long long>(c.peer_steam_id), c.udp_peer.c_str(), c.udp_port_local, c.udp_port_peer,
        c.send_hz, c.interp_delay_ms, c.debug_menu ? 1 : 0, c.debug_menu_vk);
    if (c.host_save)
        Log("[config] host_save=1: host-held save session (%s)", c.role == Role::guest ? "guest: runs only on the redirected co-op folder"
                                                              : c.role == Role::host ? "host: plays on its own saves, offers them read only"
                                                                                     : "ignored for this role");
    if (c.role == Role::guest && c.host_save && !c.host_save_set)
        Log("[config] host_save absent on a guest: host_save=1 (the guest never has a save; it plays on the host's save)");
    if (c.role == Role::guest && c.host_save)
        Log("[config] guest_save_refuse=%d%s", c.guest_save_refuse ? 1 : 0,
            c.guest_save_refuse ? " (the game's own saves on this guest are refused: the host holds the save)" : " (the game saves into the dummy folder)");
    if (c.role == Role::guest && c.host_save)
        Log("[config] guest_stats=%d%s", c.guest_stats ? 1 : 0,
            c.guest_stats ? " (her game's achievements and stats are logged and reach her Steam account)"
                          : " (her game's achievements and stats are logged and blocked)");
    if (!c.sandbox_saves.empty() || !c.local_input.empty())
        Log("[config] test save sandbox=%s local_input=%s", c.sandbox_saves.empty() ? "-" : c.sandbox_saves.c_str(),
            c.local_input.empty() ? "-" : c.local_input.c_str());
    if (c.mouse_lock) Log("[config] mouse_lock=1: the cursor stays inside the game window that is in front");
    Log("[config] partner_body=%s partner_holo=%08X partner_marker=%d partner_voice=%d partner_character=%s my_character=%s "
        "self_character=%d self_fit=%d self_keep_load=%d body_load_tries=%d body_stall_ms=%d body_load_fast=%d pose_hook=%d",
        PartnerBodyName(c.partner_body), c.partner_holo, c.partner_marker, c.partner_voice ? 1 : 0,
        c.partner_character.empty() ? "-" : c.partner_character.c_str(), c.my_character.empty() ? "-" : c.my_character.c_str(),
        c.self_character ? 1 : 0, c.self_fit ? 1 : 0, c.self_keep_load ? 1 : 0, c.body_load_tries, c.body_stall_ms, c.body_load_fast ? 1 : 0, c.pose_hook ? 1 : 0);
    Log("[config] body_wait_stopped=%d body_pause_defer=%d body_recover=%d (round 13: the partner body chain)", c.body_wait_stopped ? 1 : 0,
        c.body_pause_defer ? 1 : 0, c.body_recover ? 1 : 0);
    Log("[config] body_ui_hold=%d (round 17: terminals and the cargo menu: no partner body load there, the partner's body kept at its terminal)",
        c.body_ui_hold ? 1 : 0);
    Log("[config] perf_log=%d perf_alone=%d actor_index=%d (round 17: the mod's own cost logged, the alone gates, the shared actor index)",
        c.perf_log ? 1 : 0, c.perf_alone ? 1 : 0, c.actor_index ? 1 : 0);
    Log("[config] body_collision_off=%d self_throw_guard=%d (round 13: the self body throwing Sam)", c.body_collision_off ? 1 : 0, c.self_throw_guard);
    Log("[config] name_tags=%d font=%s name=%s", c.name_tags ? 1 : 0, c.name_tag_game_font ? "game" : "default", c.player_name.empty() ? "- (Steam name)" : "set");
    Log("[config] partner_collision=%d layer=%d height=%.2f", c.partner_collision ? 1 : 0, c.partner_collision_layer,
        static_cast<double>(c.partner_collision_height));
    Log("[config] partner_gear=%d smooth_pose=%d self_headgear=%d self_feet_hide=%d boots_sync=%d boots_look=%s boots_own_porter=%d fragile_suit_colour=%d exo_carrier=%d "
        "room_outfit=%s fragile_hood=%d hood_hair=%d",
        c.partner_gear ? 1 : 0, c.smooth_pose ? 1 : 0, c.self_headgear ? 1 : 0, c.self_feet_hide ? 1 : 0, c.boots_sync ? 1 : 0, c.boots_look_own ? "own" : "prop",
        c.boots_own_porter ? 1 : 0, c.fragile_suit_colour ? 1 : 0, c.exo_carrier ? 1 : 0, c.room_outfit_black ? "black" : "suit",
        c.fragile_hood, c.hood_hair ? 1 : 0);
    Log("[config] hood_colour=%d hood_fold_hide=%d fragile_logo=%d", c.hood_colour ? 1 : 0, c.hood_fold_hide ? 1 : 0, c.fragile_logo ? 1 : 0);
    Log("[config] partner_sam_variant=%d fragile_start_colour=%d", c.partner_sam_variant ? 1 : 0, c.fragile_start_colour);
    Log("[config] self_cutscene=%d (%s) partner_cutscene_hide=%d partner_room_hide=%d partner_activity_notice=%d npc_double_guard=%d", c.self_cutscene,
        roomoutfit::SelfCutsceneName(c.self_cutscene), c.partner_cutscene_hide ? 1 : 0, c.partner_room_hide ? 1 : 0,
        c.partner_activity_notice ? 1 : 0, c.npc_double_guard ? 1 : 0);
    Log("[config] cutscene_sync=%d cutscene_hold=%d cutscene_pause_sync=%d cutscene_guest_skip=%s", c.cutscene_sync ? 1 : 0, c.cutscene_hold ? 1 : 0,
        c.cutscene_pause_sync ? 1 : 0, scenerules::GuestSkipName(c.cutscene_guest_skip));
    Log("[config] cutscene_hold_max_s=%d", c.cutscene_hold_max_s);
    Log("[config] cutscene_terminal_free=%d", c.cutscene_terminal_free ? 1 : 0);
    // (story_follow_quicksave last: the older scenarios match the line's start)
    Log("[config] story_follow=%d story_follow_wait_s=%d story_guest_lock=%d story_warn=%d story_follow_quicksave=%d story_progress_gap_s=%d "
        "story_guest_order_mirror=%d",
        c.story_follow ? 1 : 0, c.story_follow_wait_s, c.story_guest_lock, c.story_warn ? 1 : 0, c.story_follow_quicksave ? 1 : 0,
        c.story_progress_gap_s, c.story_guest_order_mirror);
    Log("[config] story_follow_quick_s=%d", c.story_follow_quick_s);  // r25
    Log("[config] road_follow=%d road_contrib=%d", c.road_follow ? 1 : 0, c.road_contrib ? 1 : 0);
    Log("[config] section_follow=%d section_hold=%d section_follow_area=%d", c.section_follow ? 1 : 0, c.section_hold ? 1 : 0,
        c.section_follow_area ? 1 : 0);
    Log("[config] cut_follow=%d", c.cut_follow ? 1 : 0);
    Log("[config] cut_relay=%d cut_relay_wait_s=%d", c.cut_relay ? 1 : 0, c.cut_relay_wait_s);
    Log("[config] cut_room_own=%d cut_void_back=%d cut_plan_late=%d", c.cut_room_own ? 1 : 0, c.cut_void_back ? 1 : 0, c.cut_plan_late ? 1 : 0);
    // (issue #2 r5: its later keys are appended at the end: the scenarios match the line's start)
    Log("[config] cut_pull=%d cut_pull_max_m=%.0f cut_pull_fire_s=%d cut_pull_lead_m=%.2f cut_follow_stream_s=%d cut_rows=%d cut_pull_kind1=%d cut_pull_root_ms=%d "
        "cut_active_gate=%d cut_follow_back=%d cut_resync=%d cut_resync_lock_s=%d cut_resync_stuck_s=%d cut_resync_all=%d cut_skip_relay_test=%d "
        "cut_mirror=%d cut_mirror_hz=%d cut_mirror_flags=%d cut_mirror_int=%d cut_mirror_success=%d cut_force=%d cut_follow_area_s=%d cut_arm_script=%d "
        "cut_relay_script_s=%d cut_follow_area_early=%d cut_pull_beats=%d cut_movie_follow=%d cut_arm_beats=%d cut_short_s=%d cut_follow_max_m=%.0f move_room_guard=%d "
        "story_follow_near_m=%.0f move_fade=%d",
        c.cut_pull ? 1 : 0, c.cut_pull_max_m, c.cut_pull_fire_s, c.cut_pull_lead_m, c.cut_follow_stream_s, c.cut_rows, c.cut_pull_kind1 ? 1 : 0,
        c.cut_pull_root_ms, c.cut_active_gate ? 1 : 0, c.cut_follow_back ? 1 : 0, c.cut_resync ? 1 : 0, c.cut_resync_lock_s, c.cut_resync_stuck_s,
        c.cut_resync_all ? 1 : 0, c.cut_skip_relay_test ? 1 : 0, c.cut_mirror, c.cut_mirror_hz, c.cut_mirror_flags ? 1 : 0, c.cut_mirror_int ? 1 : 0,
        c.cut_mirror_success ? 1 : 0, c.cut_force ? 1 : 0, c.cut_follow_area_s, c.cut_arm_script ? 1 : 0, c.cut_relay_script_s,
        c.cut_follow_area_early ? 1 : 0, c.cut_pull_beats ? 1 : 0, c.cut_movie_follow ? 1 : 0, c.cut_arm_beats ? 1 : 0, c.cut_short_s, c.cut_follow_max_m,
        c.move_room_guard ? 1 : 0, c.story_follow_near_m, c.move_fade ? 1 : 0);
    Log("[config] newgame_together=%d newgame_together_wait_s=%d newgame_together_adopt=%d newgame_together_auto=%d", c.newgame_together ? 1 : 0,
        c.newgame_together_wait_s, c.newgame_together_adopt ? 1 : 0, c.newgame_together_auto ? 1 : 0);
    Log("[config] guest_skip_logos=%d guest_title_early=%d", c.guest_skip_logos ? 1 : 0, c.guest_title_early ? 1 : 0);  // GitHub issue #35
    Log("[config] cut_diff=%d cut_diff_lock_s=%d", c.cut_diff ? 1 : 0, c.cut_diff_lock_s);
    Log("[config] cut_dead_escape=%d cut_dead_test=%d", c.cut_dead_escape ? 1 : 0, c.cut_dead_test);  // round 18 (B1): its own line
    Log("[config] cut_black_lift=%d cut_black_test=%d", c.cut_black_lift ? 1 : 0, c.cut_black_test ? 1 : 0);  // round 18 (B2c): its own line
    Log("[config] seq_null_guard=%d", c.seq_null_guard ? 1 : 0);
    Log("[config] bag_edit_gate=%d", c.bag_edit_gate ? 1 : 0);  // round 19 (B1): its own line
    Log("[config] cut_stall_rescue=%d", c.cut_stall_rescue ? 1 : 0);  // round 19 (B2): its own line
    Log("[config] sub_stall_show=%d", c.sub_stall_show ? 1 : 0);  // round 19 (B3): its own line
    Log("[config] section_intro_link=%d", c.section_intro_link ? 1 : 0);
    Log("[config] section_rescue=%d", c.section_rescue ? 1 : 0);
    Log("[config] down_rejoin=%d", c.down_rejoin ? 1 : 0);
    Log("[config] boss_end_follow=%d down_story_seam=%d", c.boss_end_follow ? 1 : 0, c.down_story_seam ? 1 : 0);  // round 24 (r24)
    Log("[config] faint_regroup=%d", c.faint_regroup ? 1 : 0);
    Log("[config] ft_follow=%d ft_room_offer=%d", c.ft_follow ? 1 : 0, c.ft_room_offer ? 1 : 0);
    Log("[config] frange_follow=%d", c.frange_follow ? 1 : 0);
    Log("[config] partner_map_marker=%d", c.partner_map_marker ? 1 : 0);
    Log("[config] ping_relay=%d", c.ping_relay ? 1 : 0);
    Log("[config] hey_relay=%d", c.hey_relay ? 1 : 0);
    Log("[config] like_relay=%d", c.like_relay ? 1 : 0);  // round 48 (M14 G123)
    Log("[config] look_sync=%d", c.look_sync ? 1 : 0);    // round 48 (M14 G120 / G128)
    Log("[config] settings_match=%d difficulty_follow=%d", c.settings_match ? 1 : 0, c.difficulty_follow ? 1 : 0);  // round 48 (M14 G126)
    Log("[config] pin_guest=%d log_redact=%d steam_invite=%d", c.pin_guest ? 1 : 0, c.log_redact ? 1 : 0, c.steam_invite ? 1 : 0);  // round 48 (M14 G24 / G25)
    if (!c.extra_gear) Log("[config] extra_gear=0");
    if (c.max_players > 2) Log("[config] max_players=%d relay_thin=%d", c.max_players, c.relay_thin ? 1 : 0);
    else Log("[config] max_players=%d", c.max_players);  // more than two players, stage 0
    Log("[config] visits=%d visit=%d visit_len_s=%d visit_cooldown_s=%d visit_ep_max=%d visit_lobby=%d visit_test_broker=%d visit_blocked=%s",
        c.visits ? 1 : 0, c.visit ? 1 : 0, c.visit_len_s, c.visit_cooldown_s, c.visit_ep_max, c.visit_lobby ? 1 : 0, c.visit_test_broker ? 1 : 0,
        c.visit_blocked.empty() ? "-" : "(set)");  // friendly visits
    Log("[config] steam_send_rate_min_kbs=%u steam_send_rate_max_kbs=%u steam_send_buffer_kb=%u", c.steam_send_rate_min_kbs, c.steam_send_rate_max_kbs,
        c.steam_send_buffer_kb);  // round 49 (M15 G131)
    Log("[config] throw_sync=%d war_gimmicks=%d", c.throw_sync ? 1 : 0, c.war_gimmicks ? 1 : 0);  // round 47 (M13 G111): war_gimmicks
    Log("[config] section_content=%d postgame_follow=%d", c.section_content ? 1 : 0, c.postgame_follow ? 1 : 0);  // round 47 (M13 G112 + G113)
    Log("[config] world_cargo=%d", c.world_cargo ? 1 : 0);
    Log("[config] cargo_follow=%d", c.cargo_follow ? 1 : 0);
    Log("[config] cargo_pick_newest=%d", c.cargo_pick_newest ? 1 : 0);
    Log("[config] cargo_spawn=%d", c.cargo_spawn ? 1 : 0);
    Log("[config] cargo_give=%d", c.cargo_give ? 1 : 0);
    Log("[config] lost_take=%d deliverable_notice=%d", c.lost_take ? 1 : 0, c.deliverable_notice ? 1 : 0);  // round 50 (r14)
    Log("[config] cargo_hold_keep=%d follow_tp_beside=%d", c.cargo_hold_keep ? 1 : 0, c.follow_tp_beside ? 1 : 0);  // r16 (B1)
    Log("[config] cargo_menu_ground=%d", c.cargo_menu_ground ? 1 : 0);  // r16 (B2)
    Log("[config] cargo_hold_menu=%d", c.cargo_hold_menu ? 1 : 0);  // r20 (B1): its own line
    Log("[config] cargo_drop=%d cargo_story_lock=%d guest_pack_clean=%d cargo_gone_delete=%d", c.cargo_drop ? 1 : 0, c.cargo_story_lock ? 1 : 0,  // r15 (B2)
        c.guest_pack_clean ? 1 : 0, c.cargo_gone_delete ? 1 : 0);
    Log("[config] handover=%d", c.handover ? 1 : 0);
    Log("[config] delivery=%d", c.delivery ? 1 : 0);
    Log("[config] delivery_likes_show=%d delivery_likes_credit=%d", c.delivery_likes_show ? 1 : 0, c.delivery_likes_credit ? 1 : 0);  // round 50 (r14)
    Log("[config] delivery_group=%d delivery_lost=%d story_guest_order_mirror=%d", c.delivery_group ? 1 : 0, c.delivery_lost, c.story_guest_order_mirror);  // r15 B3
    Log("[config] store_guard=%d", c.store_guard ? 1 : 0);
    Log("[config] mule_theft=%d", c.mule_theft ? 1 : 0);
    Log("[config] mule_guard=%d", c.mule_guard ? 1 : 0);
    Log("[config] bot_sync=%d", c.bot_sync ? 1 : 0);
    Log("[config] carrier_sync=%d carrier_ride=%d carrier_guard=%d carrier_copy=%d carrier_spares=%d", c.carrier_sync ? 1 : 0, c.carrier_ride ? 1 : 0,
        c.carrier_guard ? 1 : 0, c.carrier_copy ? 1 : 0, c.carrier_spares ? 1 : 0);
    Log("[config] vehicle_battery_sync=%d vehicle_battery_guest_charge=%d", c.vehicle_battery_sync ? 1 : 0, c.vehicle_battery_guest_charge ? 1 : 0);
    Log("[config] garage_sync=%d garage_guard=%d vehicle_online_share=%d", c.garage_sync ? 1 : 0, c.garage_guard ? 1 : 0, c.vehicle_online_share ? 1 : 0);
    Log("[config] vehicle_cargo=%d", c.vehicle_cargo ? 1 : 0);
    Log("[config] vehicle_cargo_seat=%d ride_pass_pack=%d ride_cargo_guard=%d odradek_scan_watch=%d", c.vehicle_cargo_seat ? 1 : 0, c.ride_pass_pack ? 1 : 0,
        c.ride_cargo_guard ? 1 : 0, c.odradek_scan_watch ? 1 : 0);  // round 50 (r14)
    Log("[config] far_notice=%d", c.far_notice ? 1 : 0);
    Log("[config] order_relay=%d order_track_mirror=%d", c.order_relay ? 1 : 0, c.order_track_mirror ? 1 : 0);
    Log("[config] strip_order_cargo=%d", c.strip_order_cargo);
    Log("[config] guest_kit=%d", c.guest_kit);
    Log("[config] order_cargo_once=%d follow_keep_pack=%d follow_skip_order_start=%d", c.order_cargo_once ? 1 : 0, c.follow_keep_pack ? 1 : 0,
        c.follow_skip_order_start ? 1 : 0);  // GitHub issue #37
    Log("[config] guest_cosmetics=%d", c.guest_cosmetics);
    Log("[config] guest_state=%d guest_state_pos=%d guest_state_pos_max_m=%.0f guest_state_backpack=%d", c.guest_state ? 1 : 0,  // round 50 (r14)
        c.guest_state_pos ? 1 : 0, c.guest_state_pos_max_m, c.guest_state_backpack);
    Log("[config] resource_ledger=%d", c.resource_ledger);
    Log("[config] bb_state=%d", c.bb_state);
    Log("[config] sub_relay=%d", c.sub_relay ? 1 : 0);
    Log("[config] sub_lang=%d sub_lang_test=%d", c.sub_lang ? 1 : 0, c.sub_lang_test);  // round 18 (B3b): its own line
    Log("[config] mission_watch=%d mission_hold=%d", c.mission_watch ? 1 : 0, c.mission_hold ? 1 : 0);
    Log("[config] timer_hold=%d timer_sync=%d", c.timer_hold ? 1 : 0, c.timer_sync ? 1 : 0);
    Log("[config] native_notices=%d overlay_banners=%d overlay_layers=%d startup_hint=%d notice_language=%s", c.native_notices ? 1 : 0, c.overlay_banners ? 1 : 0, c.overlay_layers ? 1 : 0,
        c.startup_hint ? 1 : 0, c.notice_language < 0 ? "auto" : c.notice_language == loc::kJapanese ? "ja" : "en");
    Log("[config] held_items=%d (%s)", c.held_items,
        c.held_items == 2 ? "every item in a hand drawn on the other screen" : c.held_items == 1 ? "ladder, PCC, climbing anchor" : "off: cutscene-prop weapons only");
    Log("[config] held_stream=%d (%s)", c.held_stream,
        c.held_stream == 2 ? "an item we do not own: its class fallback prop only"
        : c.held_stream == 1 ? "an item we do not own: streamed by GUID, else its class fallback prop"
                             : "off: an item we do not own is not drawn");
    Log("[config] waist_cargo=%d cargo_cases_any_slot=%d cargo_exact=%d", c.waist_cargo ? 1 : 0, c.cargo_cases_any_slot ? 1 : 0, c.cargo_exact ? 1 : 0);
    Log("[config] exo_rig=%d exo_rig_extra=%d", c.exo_rig ? 1 : 0, c.exo_rig_extra);
    Log("[config] shots_sync=%d shots_muzzle=%d shots_sound=%d shots_friendly_fire=%d shots_npc_drop=%d shots_hit_drop=%d shots_bt_drop=%d", c.shots_sync ? 1 : 0,
        c.shots_muzzle ? 1 : 0, c.shots_sound, c.shots_friendly_fire ? 1 : 0, c.shots_npc_drop ? 1 : 0, c.shots_hit_drop ? 1 : 0, c.shots_bt_drop ? 1 : 0);
    if (c.role == Role::guest)
        Log("[config] friendly_fire=%d%s", c.friendly_fire ? 1 : 0,
            c.friendly_fire_set ? " ignored on the guest: the host decides (CAPS3)" : " (the guest follows the host's rule over the link)");
    else
        Log("[config] friendly_fire=%d (%s)", c.friendly_fire ? 1 : 0, c.role == Role::host ? "the host's rule: the guest follows it" : "no partner: off");
    Log("[config] enemy_sync=%d%s freeze=%s radius=%.0f poses=%d place_far=%d shots=%d hurt=%d sound=%d guard=%d", c.enemy_sync ? 1 : 0,
        c.enemy_sync_set ? "" : " (default: on with host_save=1)", c.enemy_freeze == 1 ? "occupied" : "not built (off)", c.enemy_mirror_radius, c.enemy_pose_count,
        c.enemy_place_far ? 1 : 0, c.enemy_shots ? 1 : 0, c.enemy_shots_hurt ? 1 : 0, c.enemy_shots_sound ? 1 : 0, c.enemy_mirror_guard ? 1 : 0);
    Log("[config] enemy_host_guard=%d enemy_entry_err_max=%.0f enemy_host_far=%.0f enemy_host_hide=%d", c.enemy_host_guard ? 1 : 0, c.enemy_entry_err_max,
        c.enemy_host_far, c.enemy_host_hide ? 1 : 0);
    Log("[config] enemy_idtab=%d enemy_reinforce_guard=%d", c.enemy_idtab ? 1 : 0, c.enemy_reinforce_guard ? 1 : 0);
    Log("[config] enemy_corpses=%d enemy_hits_lethal_stagger=%d enemy_owned_lethal_guard=%d", c.enemy_corpses ? 1 : 0, c.enemy_hits_lethal_stagger ? 1 : 0,
        c.enemy_owned_lethal_guard ? 1 : 0);
    Log("[config] enemy_tie_keep=%d enemy_carry=%d", c.enemy_tie_keep, c.enemy_carry ? 1 : 0);
    Log("[config] enemy_pause_keep_s=%d enemy_camp_alert=%d shots_replay_noise=%d shots_partner_aim=%d", c.enemy_pause_keep_s, c.enemy_camp_alert ? 1 : 0,
        c.shots_replay_noise ? 1 : 0, c.shots_partner_aim ? 1 : 0);
    Log("[config] enemy_vitals=%d", c.enemy_vitals ? 1 : 0);  // round 49 (r12-health)
    Log("[config] enemy_menu_keep=%d (round 17: knocked-down MULEs kept lying on the guest while either player is in a menu)", c.enemy_menu_keep ? 1 : 0);
    Log("[config] enemy_hits=%d%s owner=%s path=%s lethal=%d rate=%d", c.enemy_hits ? 1 : 0, c.enemy_hits_set ? "" : " (default: on with enemy_sync)",
        cfgval::HitOwnerName(c.enemy_hit_owner), c.enemy_hit_path == 1 ? "query" : "direct", c.enemy_hits_lethal ? 1 : 0, c.enemy_hit_rate);
    Log("[config] enemy_owner=%d%s outcomes=%d hits=%d follow_guard=%d attack_registry=%d", c.enemy_owner ? 1 : 0,
        c.enemy_owner_set ? "" : cfgval::kOwnerDefaultOn ? " (default: on with enemy_hits)" : " (default: off)", c.enemy_owner_outcomes ? 1 : 0,
        c.enemy_owner_hits ? 1 : 0, c.enemy_follow_guard ? 1 : 0, c.enemy_attack_registry ? 1 : 0);
    Log("[config] enemy_restrain_relay=%d enemy_replay_flush=%d", c.enemy_restrain_relay ? 1 : 0, c.enemy_replay_flush ? 1 : 0);
    Log("[config] enemy_mirror_hold_check=%d enemy_mirror_vehicle=%d", c.enemy_mirror_hold_check ? 1 : 0, c.enemy_mirror_vehicle ? 1 : 0);
    Log("[config] vehicle_mule_log=%d vehicle_mule_hold=%d", c.vehicle_mule_log ? 1 : 0, c.vehicle_mule_hold ? 1 : 0);
    Log("[config] vehicle_truck_probe=%d", c.vehicle_truck_probe ? 1 : 0);
    Log("[config] vehicle_mule_v3=%d vehicle_mule_seat=%d", c.vehicle_mule_v3 ? 1 : 0, c.vehicle_mule_seat ? 1 : 0);
    Log("[config] enemy_down_hold=%d enemy_down_hold_radius=%.0f", c.enemy_down_hold ? 1 : 0, c.enemy_down_hold_radius);
    Log("[config] enemy_m2_probes=%d", c.enemy_m2_probes ? 1 : 0);
    Log("[config] enemy_phit_probe=%d", c.enemy_phit_probe ? 1 : 0);
    Log("[config] enemy_partner_melee=%d enemy_melee_face=%d enemy_melee_more=%d enemy_hit_feedback=%d", c.enemy_partner_melee, c.enemy_melee_face ? 1 : 0,
        c.enemy_melee_more ? 1 : 0, c.enemy_hit_feedback ? 1 : 0);
    Log("[config] enemy_mirror_separate=%d", c.enemy_mirror_separate ? 1 : 0);
    Log("[config] odradek_probe=%d", c.odradek_probe ? 1 : 0);
    Log("[config] boss_probe=%d boss_probe_zero_amount=%d", c.boss_probe ? 1 : 0, c.boss_probe_zero_amount ? 1 : 0);
    {
        char sh[64], bc[64];
        boss::ClassesText(c.boss_shared_classes, sh, sizeof(sh));
        boss::ClassesText(c.boss_buff_classes, bc, sizeof(bc));
        Log("[config] boss_sync=%d boss_shared_classes=%s boss_status_banner=%d boss_hits_lethal=%d boss_share=%d", c.boss_sync ? 1 : 0,
            c.boss_shared_classes ? sh : "(none)", c.boss_status_banner ? 1 : 0, c.boss_hits_lethal ? 1 : 0, c.boss_share ? 1 : 0);
        Log("[config] boss_buff=%d boss_health_mult=%.2f boss_buff_classes=%s boss_buff_when=%d boss_buff_test_partner=%d", c.boss_buff ? 1 : 0,
            c.boss_health_mult, bc, c.boss_buff_when, c.boss_buff_test_partner ? 1 : 0);
        char pc[64];
        boss::ClassesText(c.boss_puppet_classes, pc, sizeof(pc));
        Log("[config] boss_puppet_classes=%s boss_puppet_hits=%d boss_puppet_life_line=%d", pc, c.boss_puppet_hits ? 1 : 0,
            c.boss_puppet_life_line ? 1 : 0);
        Log("[config] boss_puppet_tar=%d boss_puppet_tar_m=%.1f boss_puppet_fight_hits=%d", c.boss_puppet_tar ? 1 : 0,
            static_cast<double>(c.boss_puppet_tar_m), c.boss_puppet_fight_hits ? 1 : 0);
    }
    Log("[config] enemy_hits_lethal_section=%d boss_watch=%d boss_fallback=%d", c.enemy_hits_lethal_section ? 1 : 0, c.boss_watch ? 1 : 0,
        c.boss_fallback ? 1 : 0);
    Log("[config] odradek_gear=%d", c.odradek_gear ? 1 : 0);
    Log("[config] head_cover=%d", c.head_cover ? 1 : 0);
    Log("[config] hood_suit_only=%d", c.hood_suit_only ? 1 : 0);  // GitHub #34
    Log("[config] odradek_pose=%d", c.odradek_pose ? 1 : 0);
    Log("[config] odradek_scan_sync=%d", c.odradek_scan_sync ? 1 : 0);
    Log("[config] enemy_take_know=%d enemy_take_know_secs=%.0f enemy_take_camp=%d enemy_ticket_return=%d enemy_single_hold_vehicle=%d "
        "enemy_single_rule=%d enemy_take_role=%d enemy_take_face=%d",
        c.enemy_take_know, c.enemy_take_know_secs, c.enemy_take_camp, c.enemy_ticket_return ? 1 : 0, c.enemy_single_hold_vehicle ? 1 : 0,
        c.enemy_single_rule ? 1 : 0, c.enemy_take_role ? 1 : 0, c.enemy_take_face ? 1 : 0);
    {
        auto dflt = [&](bool set) { return set ? "" : c.enemy_hits ? " (default: on with enemy_hits)" : " (default: off)"; };
        Log("[config] enemy_partner_stim=%d%s enemy_partner_vis=%d enemy_partner_stim_radius=%.0f enemy_target_pick=%d%s enemy_target_redirect=%d%s "
            "enemy_target_fresh_ms=%d",
            c.enemy_partner_stim, dflt(c.enemy_partner_stim_set), c.enemy_partner_vis ? 1 : 0, c.enemy_partner_stim_radius, c.enemy_target_pick,
            dflt(c.enemy_target_pick_set), c.enemy_target_redirect, dflt(c.enemy_target_redirect_set), c.enemy_target_fresh_ms);
    }
    // Fragile's textures: only whether a folder came and its length (the path itself names the Windows user).
    Log("[config] textures_dir=%s", c.textures_dir.empty() ? "- (none)" : ("set (" + std::to_string(c.textures_dir.size()) + " bytes)").c_str());
    Log("[config] fragile_textures=%d textures_send=%d textures_receive=%d textures_hot_reload=%d textures_free=%d textures_defaults=%d", c.fragile_textures ? 1 : 0,
        c.textures_send ? 1 : 0, c.textures_receive ? 1 : 0, c.textures_hot_reload ? 1 : 0, c.textures_free ? 1 : 0, c.textures_defaults ? 1 : 0);
    Log("[config] vehicle_sync=%d%s vehicle_overlap_hide=%d vehicle_look=%d vehicle_packs=%d vehicle_real_native=%d", c.vehicle_sync,
        c.vehicle_sync_set ? "" : " (default: 5 real with host_save=1 when its checks pass, else 1)", c.vehicle_overlap_hide ? 1 : 0,
        c.vehicle_look ? 1 : 0, c.vehicle_packs ? 1 : 0, c.vehicle_real_native ? 1 : 0);
    Log("[config] ride_together=%d ride_pose=%d ride_camera=%d ride_hide_pack=%d partner_vehicle_damage=%d enemy_truck_rams=%d", c.ride_together ? 1 : 0, c.ride_pose,
        c.ride_camera ? 1 : 0, c.ride_hide_pack ? 1 : 0, c.partner_vehicle_damage ? 1 : 0, c.enemy_truck_rams ? 1 : 0);
    Log("[config] world_sync=%d%s contrib=%d ladders=%d ziplines=%d pods=%d anim=%s mirror_loaded=%d partner_printer=%d refund=%d pickup_one=%d%s%s",
        c.world_sync ? 1 : 0, c.world_sync_set ? "" : " (default: on with host_save=1)",
        c.world_contrib ? 1 : 0, c.world_ladders ? 1 : 0, c.world_ziplines ? 1 : 0, c.world_pods ? 1 : 0,
        c.world_anim == 1 ? "bits" : c.world_anim == 2 ? "loaded" : c.world_anim == 3 ? "off" : "645", c.world_mirror_loaded ? 1 : 0,
        c.world_partner_printer ? 1 : 0, c.world_refund ? 1 : 0, c.world_pickup_one ? 1 : 0,
        c.world_test_fail.empty() ? "" : " test_fail=", c.world_test_fail.c_str());
    if (c.audio_probe) Log("[config] audio_probe=1 (logging only)");
    if (c.bt_probe) Log("[config] bt_probe=%d (BT census, logging only)", c.bt_probe);
    if (c.bt_sync) Log("[config] bt_sync=%d (BT field sync: FIELD / NOTICED / VOID%s)", c.bt_sync, c.bt_sync >= 2 ? " / RESET applied on the guest" : "");
    if (c.bt_sync) Log("[config] bt_trouble=%d bt_markers=%d bt_kill=%d (%s)", c.bt_trouble ? 1 : 0, c.bt_markers ? 1 : 0, c.bt_kill,
                       c.bt_kill >= 2 ? "partner kills applied" : c.bt_kill == 1 ? "kills relayed, not applied" : "kills off");
    if (c.bt_sync)
        Log("[config] bt_weather=%d bt_rain=%d bt_rain_cargo=%d bt_tar=%d bt_gazer_mirror=%d bt_void=%d bt_catcher=%d bt_crystals=%d bt_respawn=%d bt_sky=%d "
            "bt_kill_look=%d bt_void_flash_m=%d bt_test_real_save=%d%s",
            c.bt_weather, c.bt_rain, c.bt_rain_cargo, c.bt_tar, c.bt_gazer_mirror, c.bt_void, c.bt_catcher, c.bt_crystals, c.bt_respawn, c.bt_sky, c.bt_kill_look,
            c.bt_void_flash_m, c.bt_test_real_save ? 1 : 0, c.bt_test_real_save ? " (a hidden-run guest counts as on her own real save)" : "");
    if (c.bt_sync) Log("[config] bt_sense=%d bt_sense_marker=%d bt_sense_hunt=%d catcher_link=%d", c.bt_sense, c.bt_sense_marker, c.bt_sense_hunt, c.catcher_link);  // round 46 (M12 G103-G105)
    if (c.bt_sync) Log("[config] time_sync=%d", c.time_sync);  // round 48 (M14 G115)
    if (c.bt_sync) Log("[config] bt_hp=%d", c.bt_hp);            // round 49 (r12-health)
    if (c.bt_sync) Log("[config] bt_damage=%d bt_kill_near=%d", c.bt_damage, c.bt_kill_near);  // round 20
    if (c.bt_sync) {  // round 47 (M13 G106 / G107)
        char ty[64];
        btrules::catlink::TypesText(c.catcher_link_types, ty, sizeof(ty));
        Log("[config] catcher_link_types=%s catcher_puppet=%d boss_link_census=%d", ty, c.catcher_puppet, c.boss_link_census ? 1 : 0);
        Log("[config] catcher_end=%d", c.catcher_end);  // r20
    }
    Log("[config] self_voice=%s voice_sync=%d voice_subtitles=%d sound_sync=%d sound_steps=%d partner_volume=%d vehicle_sound=%d",
        selfvoice::ModeName(c.self_voice), c.voice_sync ? 1 : 0, c.voice_subtitles ? 1 : 0, c.sound_sync ? 1 : 0, c.sound_steps ? 1 : 0, c.partner_volume,
        c.vehicle_sound ? 1 : 0);

    return c;
}

}  // namespace st
