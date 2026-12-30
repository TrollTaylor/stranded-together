// A sequence animation without its clip no longer ends the game (docs/open-work.md "The null clip in a private room scene").
//
// The game's StartAnimation (0x142447320) accepts a clip that is not loaded (null), and the sequence animation's per-frame
// update (0x1424488D0, a worker thread) then reads through it: an access violation at ds.exe+0x1D8A0B1 (sample) or +0x1D91435
// (set the time). Seen in private room scenes that ran out of the game's own order. Detours on the four track functions the
// update calls: a track WITH a clip goes to the original unchanged; one without shows the reference pose until its event ends.
// All four byte checks and hooks must succeed, or none stays in.
#pragma once

namespace st::seqnull {

// dllmain's bootstrap, after MH_Initialize (any role). session.ini seq_null_guard=0: no hook. Logs "[seqnull] ...".
void Install(bool on) noexcept;
// Game thread, once a frame: logs when a track without a clip was met (at most once in 5 s).
void LogIfChanged() noexcept;

}  // namespace st::seqnull
