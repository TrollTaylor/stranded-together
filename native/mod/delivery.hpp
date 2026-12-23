// Round 43 (M9 G67 + G74, docs/coop-session.md "Deliveries"): her delivery of the host's order cargo, completed in HIS world.
//
// The guest carries a proxy of one of the host's pieces (handover.cpp, G69: his piece stays where he put it in his world).
//  * Her terminal: a detour on the game's delivery evaluation 0x1433B28E0 (guest only; byte-checked; every read and write under
//    __try) takes each order entry that holds one of her proxies out of that delivery (its selected bytes +0x40 / +0x44 cleared):
//    the evaluation, then the post 0x1433B5ED0, consume nothing of it and her sandbox's order does not complete; her other
//    deliveries go through as before. Her game then asks the host's (BAG1 type 6, delivery_rules.hpp) with a delivery id of hers;
//    one line in her game's own info log.
//  * The host checks it (his hold of that piece carried by her, the same NameCode, his order running, his piece where he put it),
//    then his game delivers HIS piece through the game's own terminal path: the terminal's request builder 0x1433BD3B0 at the order's own
//    delivery point (the order resource's destination), the evaluation 0x1433B28E0 (it marks the piece delivered, completes the
//    order) and the post 0x1433B5ED0, the request reset 0x1428BA220. Other orders' entries are taken out first. Her piece must be the
//    order entry's only piece (else refused 'wants more'; a dev request on a sandboxed host selects his others too) and no piece of
//    that order may lie elsewhere in his world (else refused 'cargo elsewhere': the order's completion deletes every piece of it).
//    Then the end the terminal gives a delivery: the result screen's order success 0x1433B79D0 / 0x1433B8C80 (its success event),
//    the leave's list resets 0x1433A1760 / 0x1433A1500 and, once the order's completion queued it, the deletion of the pieces
//    taken 0x1433B55E0 (without them his save processor drops every save). It waits while his own game holds a delivery open. His
//    hold ends (nothing goes back). He answers at once (accepted), then completed when his order's state says so (else delivered).
//  * Exactly once per delivery id: his ledger answers a resend from its record; his hold of that piece ends at the delivery, so a
//    new id for the same piece is refused. Her proxy is deleted on the final answer (the game's own DeleteBaggage). A link drop:
//    she asks again when the link is back (her wait counts link time only); a refusal or failure leaves both worlds unchanged.
//  * G74: after the host's final answer, one line in each game's own info log: "<guest> delivered the cargo for <host>'s order".
//    No banner, no summary box (native UI only). Grade fields are never written by the mod.
// The host's real save changes only through the game's own delivery and success path (the sanctioned effect (a)); his next save
// (the story follow's) carries it and her next follow load brings it. Only with delivery=1, the hand-over on, host_save=1 and a
// partner whose scene CAPS says kCap2Delivery (to an older build nothing is sent; logged).
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::delivery {

// Bootstrap thread (dllmain, after handover::Install): the gate, the byte checks, the guest's detour, the BAG1 handler. Logged.
void Install(const Config& cfg) noexcept;
// Any thread: this game takes the delivery (scene_sync's CAPS says kCap2Delivery only then).
bool Takes() noexcept;
// Round 50 (r14; any thread): the host takes CRD1 (delivery_likes_credit=1, its byte checks): his CAPS3 say kCap3DeliveryLikes.
bool TakesCredit() noexcept;
// r15 B3 (scene_sync's CAPS3): delivery_group=1 and the delivery on here: this game takes DLV2 (kCap3DeliveryGroup).
bool TakesGroup() noexcept;
// r16 (B3, delivery_lost=3; the host; game thread; world_cargo.cpp OnGoneMsg): her GONE "delivered in her sandbox" (id `gone`)
// for his piece held for her (table sid `sid`): his game delivers his held piece (a lost job: his own lost-cargo order made by
// the game's own handler, the terminal path at its point). 0 queued (the hold is pinned until LostJobEnd), 1 a duplicate (that
// GONE or hold has a job already: only noted), 2 not queued (`why`: the caller shows his piece again).
int QueueLostJob(std::uint32_t gone, std::uint16_t sid, std::uint16_t her_idx, std::uint32_t code, double now, const char** why) noexcept;
// r16 (B3; game thread): piece `idx`'s dynamic lost-cargo order made by the game's own handler 0x1433AF510 (MS, piece, 0) when its
// +0xB0 is 0 (byte-checked; dlvrules::LostPieceCheck first: never an online piece). True with `key` its order key (also when it
// had one). The guest's keep uses it in her sandbox for a re-taken lost twin without one.
bool LostOrderMake(int idx, std::uint64_t* key, const char** why) noexcept;
// Game thread, every tick (player_sync.cpp, after handover::Tick): her refusals sent, her resends, the host's job and watch.
void Tick(double now_ms) noexcept;
// Debug action "Delivery" (debug_actions.cpp; game thread): 0 status; 1 [sid] the guest: her proxy's delivery asked of the host
// without a terminal; 2 [sid] the guest: her game's own terminal path for her proxy (builder + evaluation through the detour; her
// sandbox only); 3 <order id> this game's order: its delivery point and state; 4 the guest: her last request sent again (the same
// delivery id: the host answers from his ledger); r23: 6 the results list and the recorded routes (read only), 7 the control runs of
// the lost job's clean-up (docs/debug-actions.md).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::delivery
