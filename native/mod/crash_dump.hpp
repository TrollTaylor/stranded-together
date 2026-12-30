// Round 49 (M15 G132 + M2 G13): a minidump of the game when it really crashes, for Collect logs.
//
// The game's crash reporter is its FIRST vectored exception handler (0x141A19B30): it reports every access violation and a
// few other codes first chance and ends the game (seh_guard.hpp). The mod never adds a handler of its own that could fight it:
// seh_guard's byte-checked detour on that handler already sees every such fault first. For a fault it does NOT leave to a mod
// __except (no guard of ours covers it), and only for a code the game reports (log_rules.hpp GameReportsCode), it calls
// OnFatal before passing the fault on unchanged: a writer thread made at start (its own stack, so a stack overflow can be
// written too) writes <mod>\crash\crash-<stamp>-<pid>.dmp (MiniDumpNormal + thread info + unloaded modules: the threads'
// stacks, no heap) and crash-<stamp>-<pid>.txt (the code, the address and its module), at most once per process; only the
// newest 3 dumps stay in the folder (logrules::kKeepDumps). In a hidden run the folder is <mod>\automation\out\crash (the
// supervisor collects it; the real mod folder stays as it was).
//
// The dumps hold the game's thread stacks: identifiers (a SteamID, a path with the Windows user name) may be in them. The
// launcher's Collect logs lists them always and packs them only when the player ticks "Include crash dumps" (default off).
//
// The test path (sandbox-only dev op, docs/debug-actions.md "Crash test"): ArmTickFault makes the next per-frame tick fault
// inside dllmain's GuardedTick (a guarded fault: the emergency stop runs, the game goes on, no dump), WriteTestDump writes a
// dump without an exception (crash-...-test.dmp) through the same writer thread.
#pragma once

#include <cstddef>
#include <string>

struct _EXCEPTION_POINTERS;

namespace st::crash {

// Bootstrap thread, once (any role but none): dbghelp from System32, the writer thread. The dumps go to <base_dir>\crash
// (dllmain: the mod folder, or automation::OutDir() in a hidden run). Logs "[crash] minidumps on: ..." or "... OFF: <why>".
void Init(const std::wstring& base_dir) noexcept;
bool On() noexcept;
// Called on the writer thread after a real crash's dump and its log line, with the crash address, while the crashed thread waits
// (gpu_report.hpp). Must not take a lock of the mod or the game.
void SetAfterDump(void (*fn)(const void* address)) noexcept;
// seh_guard's detour, on the faulting thread: a fault the game will report and no mod guard covers. At most once per process;
// waits up to 20 s for the writer. The writer logs "[crash] minidump written: ..." (or why not).
void OnFatal(_EXCEPTION_POINTERS* ep) noexcept;
// The dev op: a dump without an exception (crash-...-test.dmp), at most 3 per process. Waits for the writer (the game thread
// stops for the time the dump takes). msg: the outcome.
bool WriteTestDump(char* msg, std::size_t cap) noexcept;
// The dev op: the next GuardedTick faults (a null write inside its __try; dllmain).
void ArmTickFault() noexcept;
// GuardedTick, every frame: true once after ArmTickFault.
bool TakeTickFault() noexcept;
// A null pointer the compiler cannot see through (another translation unit): the write target of the armed fault.
volatile int* FaultTarget() noexcept;
// The Crash test op (debug_actions "Crash test"; defined in dllmain.cpp, which owns the tick and knows the gate): 0 the status
// line; 1 the next tick faults (ArmTickFault); 2 a test minidump (WriteTestDump). 1 and 2 only in a hidden run or with dev tools
// on a sandboxed save (automation::Enabled() || (dev::Enabled() && dev::RealSaveRefusal() == nullptr)).
bool Command(int op, char* msg, std::size_t cap) noexcept;
// "[crash] status: ..." text: on / off, the folder, dumps written this run, the files in the folder.
std::size_t Status(char* out, std::size_t cap) noexcept;

}  // namespace st::crash
