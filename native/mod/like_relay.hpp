// Round 48 (M14 G123, docs/coop-session.md "Likes from the guest"): the guest's likes shown on the host, presentation only.
//
// The guest: her world is a copy of the host's save, so the online gate drops her likes manager's sendLike (W2). In that drop
// (online_gate.cpp H_like) NoteGameLike reads how many likes the dropped record carried (fault-free reads of the likes manager's
// queue entry, byte-checked at Install) and Tick sends them as LIKE (SCN1 type 12) to a host whose scene CAPS say kCap2Like (an
// older host or like_relay=0 there: nothing sent, logged once).
// The host: each LIKE is taken once (its id), the likes summed and shown while his world is played: the game's own like-counter pop
// (its HUD record queued with 0x143092810, as the game's like add 0x142E07580 does: the counter from its current value, +n),
// Sam's own ReceivedLike line (the game's voice path, audio_probe's TestSituation; at most every 30 s) and once a session one line
// in the game's info log. The likes manager is only read (its counter before and 3 s after, logged): nothing is added to his
// likes, his save, or the game server. No banner, box or icon of the mod's (the user's native-UI rule).
// session.ini like_relay (default 1; the launcher writes none). Every ds.exe site is byte-checked; a failed check turns that side
// off with one "[like] ..." line; every call is SEH-guarded.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"
#include "scene_rules.hpp"

namespace st::likes {

// Bootstrap thread (dllmain): the role, like_relay and the byte checks. Logged either way.
void Install(const Config& cfg) noexcept;
// Any thread: this game shows the partner's likes (the host, its checks passed): scene_sync's CAPS say kCap2Like only then.
bool Takes() noexcept;
// Any thread: this game takes part (a host that shows them, or a guest that sends hers).
bool On() noexcept;
// Any thread (the online gate's sendLike detour, a guest's drop): one of her likes manager's queued items the gate dropped. Reads only.
void NoteGameLike(std::uintptr_t mgr, const void* item) noexcept;
// Game thread (scene_sync's SCN1 drain, the host): a LIKE from the guest.
void OnPartnerLike(const scenerules::LikeMsg& m, std::uint32_t gen, double now_ms) noexcept;
// Game thread, every tick (player_sync.cpp): the guest's likes out; the host's shown.
void Tick(game::Entity* local, bool local_ok, double now_ms) noexcept;
// Debug action like_relay (debug_actions.cpp; game thread): 0 the status to the log; 1 [n] (the guest) n test likes (default 1)
// sent as hers; 2 [n] (the host) show n test likes here as if she sent them. 1 and 2: a hidden run, or dev tools with this game's
// saves redirected.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;

// ---- friendly visits: the host's thank-you at the visit's end (visit_rules.hpp ThanksLikes; the reverse direction, host -> guest)
// Any thread: a visitor game (visit=1) shows the host's thank-you here (its show path's byte checks passed): scene_sync's CAPS3 say
// kCap3VisitLike only then. VisitShows: the same (visit.cpp holds the Quit Game a few seconds for it).
bool TakesVisitThanks() noexcept;
bool VisitShows() noexcept;
// Game thread (scene_sync's SCN1 drain, the visitor): the host's thank-you LIKE.
void OnHostThanks(const scenerules::LikeMsg& m, std::uint32_t gen, double now_ms) noexcept;
// Game thread (visit.cpp, the host at the visit's end): `likes` sent to the visitor (false with why: no kCap3VisitLike, the link).
bool SendVisitThanks(unsigned likes, const char** why) noexcept;

// ---- round 50 (r14, Discord "Host does not appear to get receipt for Likes received from a Guest delivery submission";
// docs/coop-session.md "Deliveries", the Likes). session.ini delivery_likes_show (both games).
// Any thread: the likes manager's counter (+0x18 + +0x20), read only; its global checked once (the load at 0x142E4EF17).
bool ReadCounter(std::int64_t* counter) noexcept;
// Game thread (delivery.cpp, the host, after his game's completion of her relayed delivery): the `n` Likes his game counted
// silently (the completion adds them with flags 0) shown with the game's own like-counter pop, animating from `before` (the counter
// before the completion). Nothing is added. false and why: off (delivery_likes_show=0 / a byte check), n == 0, the HUD.
bool ShowCounted(unsigned n, std::int64_t before, char* why, std::size_t cap) noexcept;
// Any thread: the guest shows the host's delivery receipt (delivery_likes_show=1, the checks passed): her CAPS3 say
// kCap3DeliveryLikes only then. ShowsDeliveryLikes: either role's show path is on.
bool TakesDeliveryLikes() noexcept;
bool ShowsDeliveryLikes() noexcept;
// Game thread (delivery.cpp, the host): her receipt: LIKE with kLikeFlagDelivery (host -> guest; only to a guest whose CAPS3 say
// kCap3DeliveryLikes); `dlv` the delivery id (the message id). false and why otherwise.
bool SendDeliveryLikes(unsigned likes, std::uint32_t dlv, const char** why) noexcept;

}  // namespace st::likes
