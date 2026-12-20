// Round 40 (M6 G50, docs/coop-session.md "Order cargo is the host's"): her copy of the host's order cargo, after each load.
//
// The guest (host_save=1) plays a copy of the host's world: every load of his save (her late join, a story follow, a rejoin,
// a repatriation) puts on her Sam a copy of every piece his Sam carried at save time, his order cargo too. The user's cargo
// model: she keeps her own pack (equipment, materials, her non-order cargo); ORDER cargo is the host's (drawn on his partner
// body on her screen), so her copies of it go. Once per load (coop::LocalWorldSerial changes), 4 s after her world is ready
// (coop::WorldReady), the pass walks the baggage manager's array ([0x147BF4968] +0x20 + i * 0x240: +0x21 the state, +0x28
// the DSGameBaggageListItem, +0x80 == 1 held by Sam, +0xB0 the order) and classifies each held piece (cargo_rules.hpp
// Classify: list item attribute 0 + an order link, not a gear case = order cargo). strip_order_cargo=1 deletes each order
// piece through the game's own script export DeleteBaggage(u32 id) (thunk 0x142CD1460 -> 0x142CD6D40: a type 2 request on
// the manager's request array +0x46D9F0; the manager's update 0x142C95530 takes the piece off Sam, 0x142C50150, and queues its
// entity for deletion, 0x142CA00D0); 2 leaves it on her Sam (the guest lock refuses its delivery); 0 only logs it (the
// control run). 2.5 s later a census proves the order pieces gone and the rest kept (one retry), and 3 s / 15 s later her
// copy of each affected order is read: a strip that took it out of progress (storyrules state 4 / 0x800 -> anything else) is
// logged as BROKE and that order's pieces are locked, not stripped, for the rest of the session. A pass that stripped or
// locked anything is one line in her game's own info log for 8 s of coop_session's notice chain ("<host> carries the order
// cargo"); nothing is drawn.
//
// Every game read is SEH-safe (partner::mem); every call into ds.exe is byte-checked first (the export's thunk and body, its
// request push and the manager global it reads, the consumer's lookup, state test and type 2 branch) and made under __try on
// the game thread (the request array has no lock: the game thread only). A failed check locks instead of stripping, logged.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"

namespace st::cargostrip {

// Bootstrap thread (dllmain, after orders::Install): the role and the switch; the byte checks run on the first guest pass.
void Install(const Config& cfg) noexcept;
// Game thread, every tick (player_sync.cpp, after orders::Tick).
void Tick(double now_ms) noexcept;
// Any thread: the info-log line of the newest pass that stripped or locked order cargo, for 8 s after it (false and "" otherwise);
// `serial` (optional) numbers those passes (1, 2, ...).
bool CurrentNote(const char* host, char* out, std::size_t cap, unsigned* serial = nullptr) noexcept;
// Debug action "Order cargo" (debug_actions.cpp; game thread): 0 status and a census of what her Sam carries (each piece's
// verdict); 1 run the after-load pass now (a guest in a session: dev_tools=1 or a hidden run); 2 [mode] (round 19, the same
// gate) set strip_order_cargo for this session (1 strip, 2 lock; 0 / none: unchanged) and re-arm this world's after-load pass
// through Tick's gated path (it waits while a cargo screen is up).
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// Round 40 (M6 G52; dev_tools.cpp dev_cargo 9, sandboxed saves only, the caller's gate): delete baggage `idx` through the game's
// own DeleteBaggage (the same byte checks and __try as the pass), on any role: how a test makes the host's bomb "disposed"
// without a tar belt. Game thread. false (with why) when the delete path is not verified or the call faulted.
bool DevDelete(std::uint32_t idx, const char** why) noexcept;
// Review (round 40; dev_cargo 9 1): the story-cargo piece (a body bag, a bomb or living cargo; attribute 0) Sam holds with the
// highest baggage index, whoever made it (a story seed's piece, not only dev_cargo's). Game thread. false when none is held or
// the baggage array is not verified. `kind` (optional): cargorules::Story as an int.
bool HeldStory(std::uint32_t* idx, std::uint32_t* code, int* kind) noexcept;

// Round 42 (M8 G62, guest_kit.cpp): her own kit across loads. One piece Sam holds, as the pass reads it.
struct HeldPiece {
    std::uint32_t idx = 0, code = 0;
    std::uint64_t mission = 0;  // +0xB0 raw (cargorules::OrderIdOf)
    std::uint8_t use = 0, attr = 0, kase = 0, contents = 0;
    bool item_ok = false;       // the list item is a DSGameBaggageListItem and its fields were read
    float amount = 0;           // round 42 (G63, res_ledger.cpp): the slot's +0x100 (a material piece's amount)
};
// Game thread. Every piece Sam holds (+0x21 in use, +0x80 == 1), up to `cap` in `out` (`n`; `total` every held piece). false
// when the baggage array's byte checks failed or the manager was not read (no world).
bool ReadSamPieces(HeldPiece* out, int cap, int* n, int* total) noexcept;
// Game thread. Piece `idx` deleted through the game's own DeleteBaggage (the pass's byte checks and __try), only while it is
// still held by Sam with NameCode `code` and in a state the delete request takes. false (with why) otherwise.
bool KitDelete(std::uint32_t idx, std::uint32_t code, const char** why) noexcept;
// Round 43 (M9 G69, handover.cpp): the guest's proxy of a host piece deleted when its grant ends, through the same DeleteBaggage
// checks and __try: piece `idx` still in use with NameCode `code` (on her Sam or wherever she put it) and in a state the delete
// request takes. Game thread. false (with why) otherwise.
bool ProxyDelete(std::uint32_t idx, std::uint32_t code, const char** why) noexcept;
// Round 43 (M9 G71, vehicle_cargo.cpp): the guest's sandbox copy of a host piece in a shared vehicle's carrier deleted, through
// ProxyDelete's checks, only while its +0x80 flag is set and its holder slot's +0x28 is `carrier` (DeleteBaggage takes it out of
// that slot then). Game thread. false (with why) otherwise.
bool CarrierDelete(std::uint32_t idx, std::uint32_t code, std::uintptr_t carrier, const char** why) noexcept;
// Game thread. The after-load pass for load `serial` ran and its check is done (true too when no pass runs on this game).
bool PassSettled(std::uint32_t serial) noexcept;
// GitHub issue #2 extra D2 (story_lock.cpp, the order mirror): one piece of an order anywhere in this game's baggage array.
struct OrderPiece {
    std::uint32_t idx = 0, code = 0;
    std::uint8_t use = 0, holder = 0;  // +0x21 the state, +0x80 the holder's kind (1 Sam)
    std::uint8_t attr = 0, kase = 0, contents = 0;
    bool item_ok = false;
};
// Game thread. Every in-use piece whose order (+0xB0) is `order`, held or not, up to `cap` in `out`. Returns the count (all of
// them, even past `cap`), -1 when the baggage array's byte checks failed, no world, or any chunk of the array was unreadable.
int OrderPieces(std::uint32_t order, OrderPiece* out, int cap) noexcept;
// Game thread. Her world's copy of the host's order cargo that the mirrored order start made, deleted through the game's own
// DeleteBaggage (the pass's byte checks and __try): piece `idx` still in use with NameCode `code`, not on her Sam (+0x80 != 1),
// not a granted proxy of the host's piece (G69), in a state the delete request takes. false (with why) otherwise.
bool MirrorDelete(std::uint32_t idx, std::uint32_t code, const char** why) noexcept;
// strip_order_cargo as read (cargorules::StripMode as an int: 0 off / log, 1 strip, 2 lock).
int StripModeNow() noexcept;

// Round 19 (B1, bag_edit_gate; docs/coop-session.md "The baggage-edit gate (r19)"): no mod DeleteBaggage while a screen that
// lists cargo slots (a terminal, its hand-over, the cargo menu, the map) is up in this game, and for 1.5 s after it closed (the
// guest's crash at ds.exe+0x319A0C0). Game thread, reads only. `pass`: the after-load work's wider set (a cutscene, a load,
// Game Over block too). true (with `why`, cargorules::BagEditWhy) while blocked; always false with bag_edit_gate=0.
bool BagEditBlocked(bool pass, const char** why) noexcept;
// KitDelete / ProxyDelete / CarrierDelete under a cargo screen: the piece is checked as always, queued, and deleted once the
// screen closed (the slot checked again right before the call); they return true with *why == kDeferred (compare the pointer:
// every non-deferred line stays as it was).
inline constexpr char kDeferred[] = "deferred: a cargo screen is up";
// Game thread. Piece `idx` with NameCode `code` waits in that queue (a post-delete check treats it as pending, not as kept).
bool DeletePending(std::uint32_t idx, std::uint32_t code) noexcept;
// " (deferred: a cargo screen is up)" when `why` is kDeferred, else "": a caller's "removed" line suffix.
inline const char* DeferredSuffix(const char* why) noexcept { return why == kDeferred ? " (deferred: a cargo screen is up)" : ""; }

}  // namespace st::cargostrip
