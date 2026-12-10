// GitHub issue #2 extra D3: the host's private-room flashback movies played in the guest's own private room (docs/coop-session.md
// "Flashback movies together (D3)"; the rules: movie_follow_rules.hpp). cut_movie_follow=1 in a host_save=1 session:
//   the host's game (read only) sees his flashback (game state PrivateRoom and Movie, his GameMovie +0x10 a MovieResource of the
//   25 flashback movies) and sends MOVIE (SCN1 type 21) to a guest whose CAPS3 say kCap3MovieFollow;
//   the guest's game, when her own private room is up and her sqn_common_flashback network is registered, sets the flashback's
//   three Global facts in HER world (the EnumFact entry, the cliff bool, the play bool: the game's own FactDatabase calls,
//   byte-checked), and her own network plays the same sequence and movie through the game's own movie event path. A watch logs
//   her movie's begin, its GUID against the host's and its end; a host skip her copy still shows after 1.5 s is skipped here
//   through the cutscene pause (scene::LocalSkip). Only log lines ("[cut] flashback follow: ..."); no UI.
// Never called: PlayMovie 0x143634F70, the movie menu page, GameMovie Play / Stop, the movie player. Never written: the host's
// world, GameMovie, any real save, the game server.
// dev_flashback (dev tools, sandboxed saves only): the same fact sets on demand in this game's own private room (the solo proof),
// or the room's exit path (v2 1), and the status (-1 / 0).
// A vanilla flashback plays as Sam LEAVES his room (the change-clothes exit network), and the room's own exit tail lifts him out
// after it (scratchpad r8 flashback.md): the guest who follows the host's flashback is lifted out with him by her own room's
// exit (both games' lift cut-ins sqCs50S00911 within a second, run 20261208-104318). No flashback is ever set while her Sam is
// bound to a sequence or her own room exit runs (the crash at ds.exe+0x282D327, run 20261208-111900), nor within 45 s of the
// last room movie's end.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "movie_follow_rules.hpp"

namespace st::moviefollow {

// Bootstrap thread: the keys.
void Install(const Config& cfg) noexcept;
// Game thread, every tick: the host's detection and MOVIE; the guest's decision, her fact sets and the watch.
void Tick(double now_ms) noexcept;
// scene_sync.cpp (game thread, the guest): the host's MOVIE.
void OnMovie(const MovieMsg& m, double now_ms) noexcept;
// scene_sync.cpp (game thread): a new link session. The guest forgets the host's flashback and the serial she handled (his
// serials are per process: a restarted host starts at 1 again).
void OnNewLink() noexcept;
// This game takes part (cut_movie_follow=1, host_save=1, a host or a guest, the byte checks not failed): its CAPS3 say
// kCap3MovieFollow.
bool Takes() noexcept;
// Debug action "Dev flashback" (game thread): v0 -1 / 0 the status to the log (read only but for a StreamingRef to the room's
// fact core); v0 1..25 the table row (movie_follow_rules.hpp kFlashbacks, 1-based) played here as the guest's follow does it,
// v1 the cliff bool (0 / 1). Dev tools on a sandboxed save, this game in its own private room.
// v2 1 (dev_flashback <row> <cliff> 1): the room's EXIT path instead, the host's REAL leaving flashback: the EnumFact entry,
// ldfn_is_enabled_specified_flashback 1 and ldf_common_play_exit_privateroom 1, so the change-clothes network changes the suit
// and the room graph plays the flashback, then lifts this game out of its room (the vanilla exit). Every set refuses while Sam
// is bound to a sequence or the room's exit runs (SetBlock: the crash of run 20261208-111900).
bool DevCommand(const double (&v)[3], char* msg, std::size_t cap) noexcept;

}  // namespace st::moviefollow
