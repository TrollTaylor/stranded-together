// Round 46 (M12 G105; docs/coop-session.md "Catcher fights after a capture", docs/enemy-sync.md section 26.9): bt_catlink, the
// open-world catcher fight shared by LIFE (design35b S3b "link": no freeze lever exists, each world runs its own catcher AI). A BT
// feature module on bt_sync (bt_feature.hpp); the pure part is bt_catlink_rules.hpp (tests/bt_catlink_rules_tests.cpp).
//
//   host    takes the guest's relayed hits on his catchers (BHT1 class catcher / quad with kBhtMeasured, handed over by boss_share's
//           BHT1 drain): once per hit seq, gated (catlink::HostGate: the link on, a live record of that key with its
//           DSCatcherBaseComponent, not retreating, the amount capped to 25 points / a quarter of max, 10 a second, the floor), his
//           life written max(life - d, 1) with boss_hits_lethal=0 on the game thread (the catcher update FUN_142A56D30 reads +0x13C
//           and never writes it; only the apply 0x142A68DA0 does), read back, the result sent back as BHT1. Round 47 (M13 D2):
//           with boss_hits_lethal=1 (the default) a hit that would end it writes 0.01 and the end is the game's own: one real hematic
//           DamageInfo through the game's OnHit (ecombat::BossApply) at the next ticks (up to 3, 1 s apart), so the apply takes it
//           to 0 and runs its death (DEFEAT); a Titan at its phase floor gets the same game hit (its own update decides).
//   guest   (host_save=1 only: her sandbox world) pairs her catcher records with his (bt_catcher's CATCH view: key, class, place,
//           hp %) by class and place (catlink::PairCatchers, 60 m, one to one); her paired catcher's life follows his (clamped to
//           [1, max]); her hits on it are measured inside a byte-checked detour on the apply 0x142A68DA0 (life raised to max, the
//           game's own apply, the drop read, life and the ratio step +0x2C4 put back; any thread: atomics and a lock-free ring) and
//           relayed as BHT1 (kind 3, kBhtMeasured); when his catcher is gone from her view (or the link drops) her paired one
//           retreats once through the game's own single-target DsNotify 0x3DC0213F (FUN_142A6CF20(cm, key, &hash, 0, 0), as the
//           catcher command 1 does for all: GONE, no mission notify, no stat).
//   one-sided  his catcher, none in her world (the common case: only he was caught): no pair, nothing changes in her world (her
//           catcher marker and edges stay bt_catcher's); her test hits (catcher_link 2) can still reach his. A puppet catcher for
//           her screen is NOT built (no catcher cutscene body is known: M13 G106). Round 47: built (bt_catpuppet).
//   Titan   round 47 (M13 G108): never paired (its life is its own damage component's); with "titan" in catcher_link_types the host
//           takes her relayed (test) hits on his Titan record: [DSCatcherTitanDamageComponent+0x880]+0x50, never across its current
//           phase entry (catlink::TitanHostApply), and her screen draws its puppet (demo_ctt_main_def_new). CAPS kCap2TitanLink.
// Capability: the scene CAPS bit kCap2CatcherLink (0x200000); catcher_link=1 on both games. Default 1 since 2026-12-06 (the user's
// decision; 0 is the opt-out); the types it takes by default are catcher_link_types' (the Quad). No custom UI: log lines only.
// Every line starts "[bt] catlink:".
#pragma once

#include <cstddef>
#include <cstdint>

#include "bt_feature.hpp"

namespace st::bshare {
struct Bht;
}

namespace st::bt::catlink {

void Install(const Config& config) noexcept;  // bootstrap thread, once, after bt_sync's own Install
void Tick(const TickCtx& ctx) noexcept;       // game thread, every BT tick
void OnWorldEvent(WorldEvent e, double now_ms) noexcept;  // game thread: load start / end, link lost, partner gone
void EmergencyStop() noexcept;                // any thread, synchronous: the detour passes through, nothing more is written or sent
void Status(char* out, std::size_t cap) noexcept;  // one line for the BT status (no "[bt]" prefix)

// Any thread: this game takes the catcher link (catcher_link=1, bt_sync >= 1, a host or guest, its byte checks passed): the scene
// CAPS say kCap2CatcherLink only then.
bool Takes() noexcept;
// Round 20: Takes() with `octopus` in this game's catcher_link_types: its scene CAPS3 say kCap3OctopusLink. The guest pairs an Octopus only
// with a host that says it (an older host refuses her hits on it, while her copy would follow his life: she could not hurt it at all).
bool TakesOctopus() noexcept;
// Round 47 (M13 G108; any thread): this game takes the Titan link (Takes, "titan" in catcher_link_types, the Titan byte checks
// passed): the scene CAPS say kCap2TitanLink only then. The host applies her relayed hits on his Titan; the guest sends them.
bool TakesTitan() noexcept;
// Game thread (boss_share's BHT1 drain): a BHT1 of a class this module owns (catcher_base, quad: btrules::catlink::TakesClass).
// The host applies a hit and answers; the guest logs the host's result. Always taken (an off module answers "off").
void OnBht(const bshare::Bht& h, double now_ms) noexcept;

// Debug action "catcher_link" (debug_actions.cpp; game thread): 0 the status and every catcher record of this world in the log
// (key, type, life / max, the parameter radius, flags, distance); 1 <amount> [n] (the host or solo; hidden runs or dev_tools) n
// direct test applies of amount on this game's own nearest catcher through the host's apply; 2 <amount> [n] (the guest; hidden runs
// or dev_tools) n measured test hits (kind 4) relayed to the host's catcher (her pair's, else his nearest in her view); 3 <cmd>
// (hidden runs only) the catcher command FUN_142A928C0(cmd) without a hook (0 the open-world bring, 1 all retreat); 4 (the guest,
// hidden runs) her paired catchers retreat now (the single-target DsNotify); 5 (round 47) the puppet's status and this world's census records;
// 6 [attack] [amount] (round 47 M13 D2; the guest with host_save=1; hidden runs or dev tools on a sandboxed save) one real game hit
// (ecombat::TestHitEntity: a DamageInfo of `attack`, default 0x168, no owner, through the game's OnHit) on her first paired
// catcher: her measure detour takes it as a hit of hers and relays it (kind 3, with its attack).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

// Round 47 (M13 G106, design35b S3-0; boss_sync's census, game thread, read only): this world's live catcher records (any type, with
// or without catcher_link): key, type, place, the life from its base component (the Titan: its damage component's [+0x880]+0x50 /
// +0x54; else the record's percent of 100) and the catcher components its entity carries (bit j of comps: base, quad damage, titan
// damage, octopus body, whale, ghost, titan). Each record's components are logged once per key and entity
// ("[bt] catlink: census: record ..."). -1: no catcher manager (or stopped).
struct CensusRec {
    std::uint32_t key = 0;
    std::uint8_t class1 = 0, comps = 0;
    bool pos_ok = false;
    double pos[3] = {0, 0, 0};
    float health = -1, max = -1;
    const char* src = "none";
};
int CensusRecords(CensusRec* out, int cap) noexcept;
// Round 47 (M13 G106; game thread): one of the host's catchers in the guest's link now: paired with hers, or standing on her screen
// as a puppet (bt_catpuppet). Both false on the host and with the link off.
void HostKeyState(std::uint32_t host_key, bool* paired, bool* puppet) noexcept;

}  // namespace st::bt::catlink
