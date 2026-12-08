// Round 39 (M5 G47, docs/coop-session.md "After a followed cutscene"): what the guest's own copy of the mission graph does
// around a cutscene she follows (cut_follow). Read only, except the guest lock's wide window.
//
// Guest (role 2, host_save=1, cut_follow=1, cut_diff=1): right before cut_follow starts the host's cutscene here, a snapshot
// of her game (storyrules::SceneSnap): her story as 'story 0' reads it (story::ReadNow: episode, done crc, the orders in
// progress, main started, available, the state crc), every piece her Sam holds (orders::SamHeld: count, order pieces, an
// order-free CRC) and her chiral crystals (DSPlayerSystem [0x147BE7980] +0x1B7C, the field AddChiralCrystalCount 0x1426E6530
// adds to: its bytes and its RIP global are checked here, a mismatch leaves the crystals unread with one log line). Again
// when the followed cutscene ends here (the diff logged) and storyrules::kSceneDiffAfterMs (30 s) after its end (the diff
// against the snapshot before, the line a hidden run checks). A load of the host's save in between (coop::LocalWorldSerial)
// is not compared.
//
// The wide lock: from the end of a followed cutscene for cut_diff_lock_s (default 30; 0 off), storylock::SetWide makes the
// guest lock refuse every order's start and success (main and sub whatever story_guest_lock's bits, sub starts, standard
// orders, missions without an Order No.), each refusal logged by story_lock ("[story] guest lock (wide, ...)"). When the 30 s
// diff shows anything moved, the window runs once more for cut_diff_lock_s. It needs the guest lock's detours
// (story_guest_lock != 0); without them it is logged as not available. A next followed cutscene ends the window at its
// start (nothing is refused while a followed cutscene plays, beyond the bits).
//
// GitHub issue #2 r5 stage 3 (docs/coop-session.md "Containment and resync"): the containment and the resync window.
// Contain: a followed copy that may leave her world off the host's (her Scene forced, a mirrored success fact, a teleport to a
// mission not in progress here, the stuck-copy escape, cut_resync_all) holds her delivery / GBUILD / hand-over relays
// (RelaysHeld) and blocks the Steam stats (steamstats::SetResyncWindow) from its start to its end + 10 s (critic C10: not her
// real co-op actions for the whole window). ResyncAsked: after her RESYNC the wide lock and the stats block stay on until the
// next load of the host's save here (coop::LocalWorldSerial moves), at most cut_resync_lock_s (300..900): a next followed
// cutscene suspends the wide lock while it plays and its end re-opens it (critic C9); only the load or the cap ends it.
#pragma once

#include <cstdint>

#include "config.hpp"

namespace st::cutdiff {

// Bootstrap thread, from cutfollow::Install (the guest branch, after storylock::Install): the crystals' byte check, one line.
void Install(const Config& cfg) noexcept;
// Game thread, cut_follow's guest start: before FollowCutscene's call for host cut `cut_no` (the snapshot, once per cut).
void BeforeStart(double now_ms, std::uint32_t cut_no) noexcept;
// Game thread: cut_follow started it (`scene`: the demo scene's name). The before line; a running wide window ends.
void Started(double now_ms, std::uint32_t cut_no, const char* scene) noexcept;
// Game thread: the followed cutscene is over here (or its watch gave up): the end snapshot and diff, the wide lock. true: the
// end diff moved (compared, and anything moved: a cut resync's reason 4).
bool Ended(double now_ms, std::uint32_t cut_no) noexcept;
// GitHub issue #2 r5 stage 3 (game thread, cut_follow.cpp): the copy of host cut `cut_no` is contained from now (`why`: a static
// string) to its end (Ended, or EndContain) + 10 s.
void Contain(double now_ms, std::uint32_t cut_no, const char* why) noexcept;
// Its end when Ended is not called for it (the follow's watch saw no start here): the 10 s tail from now.
void EndContain(double now_ms, std::uint32_t cut_no) noexcept;
// A RESYNC went to the host for his cut `cut_no` (`why`: the reason's text): the resync window (the wide lock and the stats block
// until the next load of his save here, at most cut_resync_lock_s).
void ResyncAsked(double now_ms, std::uint32_t cut_no, const char* why) noexcept;
// His cut `cut_no` ended (his CUT went to 0) at end_ms: the window's cap counts from then when that is later than the ask.
void HostCutEnded(double end_ms, std::uint32_t cut_no) noexcept;
// Any thread: her relays (delivery requests, GBUILD / MATS, the hand-over's proxy states) are held now.
bool RelaysHeld() noexcept;
// The resync window is open (game thread).
bool ResyncPending() noexcept;
// Game thread, every cut_follow tick of the guest: the 30 s diff, the wide window's end.
void Tick(double now_ms) noexcept;

}  // namespace st::cutdiff
