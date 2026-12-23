// The players past the first partner, for the modules that need their bodies (docs/coop-session.md "More than two players"). Implemented
// in player_sync.cpp. Game thread. `p`: 0 the host, 1..7 the guests (player_roster.hpp). The first partner is not here: his place and
// body are player_sync's own (sync::PartnerPosePlace; the first partner of the host is p 1, of every guest p 0).
#pragma once

namespace st::game {
using Entity = void;  // (game_api.hpp)
}

namespace st::extras {

game::Entity* Body(unsigned p) noexcept;                              // live and shown, else nullptr
bool Place(unsigned p, double (&pos)[3], double* age_ms) noexcept;    // the newest pose's place, with a body or not

// A host: where the guest of this link slot is (slot 0: the first partner, slot k: player k + 1), for a message that link::RxSlot
// says is hers. False when nothing newer than 5 s says it (a load, a cutscene, the private room, she is gone).
bool PlaceOfSlot(unsigned slot, double (&pos)[3]) noexcept;

// `fn` is called before a further player's live body goes, whatever takes it down: give back what you hung on it and forget the
// entity. `e` is nullptr when the game has the body already: only forget it then, touch nothing of it. Call this once, at the start.
void OnBodyGoing(void (*fn)(unsigned p, game::Entity* e)) noexcept;

}  // namespace st::extras
