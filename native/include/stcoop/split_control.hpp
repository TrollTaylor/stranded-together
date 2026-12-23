// Split screen's control block: 512 bytes of shared memory between the launcher and the games it started on this PC (one game per
// local player). The launcher creates it before the first game starts and writes the commands; each game opens it, takes its own
// command and writes its own report. It is a local channel, not a network message, and it can only pick a controller and set the
// volume. The window does not move while the games run (another layout needs another render size, so it needs a restart).
// No Windows types: used by native/mod (overlay/split_window.cpp) and native/launcher; tests/split_rules_tests.cpp.
//
//   name     Local\StrandedTogether.Split.<split_control>   (session.ini split_control: 8 lower-case hex digits)
//   writer   the launcher: InitBlock once, then WriteCmds for every change (the whole set)
//   reader   the games: ReadCmd, about ten times a second; a command that is not valid is ignored
//   reports  report[player - 1] belongs to that player's game alone. Its fields are single 32-bit words that stand for themselves:
//            a reader may see one field newer than another, never half a field
//   scene    scene[player - 1] belongs to that player's game too: what it knows about the cutscene it is in, one word, written at once
//            when it changes (split_rules.hpp "one screen"). Between the games only: the launcher leaves the words zero and never reads
//            them, so they need no new version. A word counts only while that game's report is fresh
// No block (a hidden run, a launcher that is gone): the session.ini values stay in effect.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace st::split {

inline constexpr std::uint32_t kSplitMagic = 0x43535453;  // "STSC"
inline constexpr std::uint32_t kSplitVersion = 1;
inline constexpr int kSplitSlots = 4;

inline constexpr std::uint32_t kCmdMute = 1u << 0;  // SplitPlayerCmd::flags

struct SplitPlayerCmd {           // 64 bytes, written by the launcher
    std::int32_t reserved_rect[4];  // 0 (the window does not move while the games run)
    std::uint32_t input;          // 0 keyboard and mouse, 1 pad
    std::uint32_t pad_kind;       // 0 none, 1 PlayStation, 3 XInput: ds.exe's own device numbers
    std::uint32_t pad_index;      // 0..3
    std::uint32_t volume;         // 0..100
    std::uint32_t flags;          // kCmdMute
    std::uint32_t reserved[7];    // 0
};

// SplitReport::state
inline constexpr std::uint32_t kRepPlaced = 1u << 0;      // the window is at its rect without a border
inline constexpr std::uint32_t kRepPadHook = 1u << 1;     // the pad detour is on: this game takes its own controller only
inline constexpr std::uint32_t kRepGain = 1u << 2;        // the volume works
inline constexpr std::uint32_t kRepStretch = 1u << 3;     // the picture is scaled to the window (DXGI_SCALING_STRETCH)
inline constexpr std::uint32_t kRepAppActive = 1u << 4;   // the game takes itself for the active program (it reads pads only then)
inline constexpr std::uint32_t kRepPadAnswers = 1u << 5;  // the assigned controller is connected
// SplitReport::errors (more than one can be set)
inline constexpr std::uint32_t kErrPad = 1u << 0;      // the pad code of this ds.exe is not the known one: PlayStation pads are not kept apart
inline constexpr std::uint32_t kErrAudio = 1u << 1;    // no sound hook, or a sound format the volume cannot change
inline constexpr std::uint32_t kErrWindow = 1u << 2;   // the window is not at its rect
inline constexpr std::uint32_t kErrScaling = 1u << 3;  // the picture is not scaled: it can be cut off or have borders

struct SplitReport {              // 48 bytes, written by that player's game only
    std::uint32_t pid;            // 0: no game here
    std::uint32_t hwnd;           // its window (a window handle fits in 32 bits)
    std::uint32_t beat_ms;        // GetTickCount of its last report, about four a second
    std::uint32_t state;          // kRep*
    std::uint32_t xinput_mask;    // connected XInput pads 0..3
    std::uint32_t ps_mask;        // connected PlayStation pads 0..3, in this game's own order (the order the pad index means)
    std::uint32_t ps_active;      // of those: a button is down now (which pad is which)
    std::uint32_t errors;         // kErr*
    std::int32_t rect[4];         // the window as it is now: x, y, w, h
};

// SplitBlock::scene: what one game says about its own player's moment
inline constexpr std::uint32_t kSceneKnown = 1u << 0;        // this game reads its state (0: nothing below means anything)
inline constexpr std::uint32_t kSceneLink = 1u << 1;         // it is connected to the other game
inline constexpr std::uint32_t kSceneIn = 1u << 2;           // a cutscene or a full-screen movie plays here
inline constexpr std::uint32_t kSceneStory = 1u << 3;        // ... one of the story's
inline constexpr std::uint32_t kSceneOwn = 1u << 4;          // ... a moment of this player alone (a terminal or delivery cut-in, BB)
inline constexpr std::uint32_t kSceneDeath = 1u << 5;        // ... this player's death, the Seam, Game Over
inline constexpr std::uint32_t kSceneRoom = 1u << 6;         // ... of the private room, Knot Space or a nightmare: one player's, unless linked
inline constexpr std::uint32_t kSceneShared = 1u << 7;       // both games play it, or were told to: linked, the host's plan sent, the plan followed
inline constexpr std::uint32_t kSceneComing = 1u << 8;       // this player is on the way into the other one's
inline constexpr std::uint32_t kSceneHeld = 1u << 9;         // this player's input is held behind the other one's cutscene
inline constexpr std::uint32_t kSceneLoading = 1u << 10;     // a load, a set-up or an area change
inline constexpr std::uint32_t kSceneBlack = 1u << 11;       // the game's own black fade
inline constexpr std::uint32_t kScenePlaying = 1u << 12;     // this player has control
inline constexpr std::uint32_t kScenePartnerDown = 1u << 13;  // the other player is dead, in the Seam or faints
inline constexpr std::uint32_t kSceneOne = 1u << 31;         // player 1's word only: one screen now. His game alone decides

struct SplitBlock {
    std::uint32_t magic, version, size;
    std::atomic<std::uint32_t> seq;  // odd while the launcher writes cmd[]
    std::uint32_t launcher_pid, players;
    std::int32_t monitor[4];         // the monitor of player 1's window: x, y, w, h (information only)
    SplitPlayerCmd cmd[kSplitSlots];
    SplitReport report[kSplitSlots];
    std::uint32_t scene[kSplitSlots];  // kScene*, each written by that player's game only
    std::uint8_t reserved[8];
};
static_assert(sizeof(SplitPlayerCmd) == 64 && sizeof(SplitReport) == 48 && sizeof(SplitBlock) == 512, "the block's layout is shared by two programs");
static_assert(offsetof(SplitBlock, seq) == 12 && offsetof(SplitBlock, cmd) == 40 && offsetof(SplitBlock, report) == 296 && offsetof(SplitBlock, scene) == 488 &&
                  offsetof(SplitBlock, reserved) == 504,
              "the block's layout is shared by two programs");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free, "the block is used from several processes");

// The block's name for a split_control value; empty for one that is not 8 lower-case hex digits.
inline std::string ControlName(std::string_view control) {
    if (control.size() != 8) return {};
    for (char c : control)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return {};
    return "Local\\StrandedTogether.Split." + std::string(control);
}

inline bool CmdOk(const SplitPlayerCmd& c) noexcept {
    if (c.input > 1 || c.pad_index > 3 || c.volume > 100) return false;
    if (c.pad_kind != 0 && c.pad_kind != 1 && c.pad_kind != 3) return false;
    return c.input == 1 || c.pad_kind == 0;  // the keyboard player has no pad
}
// Two players on one device: the launcher never writes that, and a game that reads it takes nothing.
inline bool CmdsOk(const SplitPlayerCmd* cmd, std::uint32_t players) noexcept {
    if (players < 2 || players > static_cast<std::uint32_t>(kSplitSlots)) return false;
    for (std::uint32_t i = 0; i < players; ++i) {
        if (!CmdOk(cmd[i])) return false;
        for (std::uint32_t j = 0; j < i; ++j) {
            if (cmd[i].input == 0 && cmd[j].input == 0) return false;
            if (cmd[i].pad_kind != 0 && cmd[i].pad_kind == cmd[j].pad_kind && cmd[i].pad_index == cmd[j].pad_index) return false;
        }
    }
    return true;
}

// Word by word through volatile: the other side is another process, so no copy may be dropped, merged or moved by the compiler.
inline void CopyWords(volatile std::uint32_t* to, const volatile std::uint32_t* from, std::size_t bytes) noexcept {
    for (std::size_t i = 0; i < bytes / 4; ++i) to[i] = from[i];
}

// The launcher: a fresh block (zeroed memory), before any game starts. The magic goes in last: a game that opens the mapping
// earlier than that sees no block.
inline void InitBlock(SplitBlock* b, std::uint32_t launcher_pid, std::uint32_t players, const std::int32_t monitor[4], const SplitPlayerCmd* cmd) noexcept {
    b->version = kSplitVersion;
    b->size = sizeof(SplitBlock);
    b->launcher_pid = launcher_pid;
    b->players = players;
    for (int i = 0; i < 4; ++i) b->monitor[i] = monitor ? monitor[i] : 0;
    for (std::uint32_t i = 0; i < players && i < static_cast<std::uint32_t>(kSplitSlots); ++i) b->cmd[i] = cmd[i];
    b->seq.store(2, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    *const_cast<volatile std::uint32_t*>(&b->magic) = kSplitMagic;
}
// Is this memory a block of this version? A launcher that comes back asks this before it takes an old block over.
inline bool BlockOk(const SplitBlock* b) noexcept {
    return b && *const_cast<const volatile std::uint32_t*>(&b->magic) == kSplitMagic && b->version == kSplitVersion && b->size == sizeof(SplitBlock) && b->players >= 2 &&
           b->players <= static_cast<std::uint32_t>(kSplitSlots);
}
// A launcher that takes a running block over: the games watch the launcher that is there now.
inline void TakeBlock(SplitBlock* b, std::uint32_t launcher_pid) noexcept {
    if (BlockOk(b)) *const_cast<volatile std::uint32_t*>(&b->launcher_pid) = launcher_pid;
}
// The launcher (one writer): all players' commands at once, so a swap is never seen by half. False: not written (CmdsOk).
// A block left with an odd seq by a launcher that died in the middle of a write is right again after this.
inline bool WriteCmds(SplitBlock* b, const SplitPlayerCmd* cmd) noexcept {
    if (!BlockOk(b) || !CmdsOk(cmd, b->players)) return false;
    const std::uint32_t odd = b->seq.load(std::memory_order_relaxed) | 1u;
    b->seq.store(odd, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    CopyWords(reinterpret_cast<volatile std::uint32_t*>(b->cmd), reinterpret_cast<const volatile std::uint32_t*>(cmd), sizeof(SplitPlayerCmd) * b->players);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    b->seq.store(odd + 1, std::memory_order_release);
    return true;
}
enum class ReadCmds : std::uint8_t {
    ok,       // out[] holds every player's command
    busy,     // the launcher is writing: ask again next time
    invalid,  // no block of this version, or commands nobody should follow
};
// A game: every player's command (the others' too: whether one of them has the keyboard decides how a click on our window works).
inline ReadCmds ReadAllCmds(const SplitBlock* b, SplitPlayerCmd out[kSplitSlots], std::uint32_t* players, std::uint32_t* seq = nullptr) noexcept {
    if (!BlockOk(b)) return ReadCmds::invalid;
    const std::uint32_t before = b->seq.load(std::memory_order_acquire);
    if (before & 1u) return ReadCmds::busy;
    SplitPlayerCmd c[kSplitSlots] = {};
    CopyWords(reinterpret_cast<volatile std::uint32_t*>(c), reinterpret_cast<const volatile std::uint32_t*>(b->cmd), sizeof(c));
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (b->seq.load(std::memory_order_relaxed) != before) return ReadCmds::busy;
    const std::uint32_t n = b->players;
    if (seq) *seq = before;
    if (!CmdsOk(c, n)) return ReadCmds::invalid;
    for (int i = 0; i < kSplitSlots; ++i) out[i] = c[i];
    *players = n;
    return ReadCmds::ok;
}
// A game: its own report. The launcher: any player's.
inline void WriteReport(SplitBlock* b, int player, const SplitReport& r) noexcept {
    if (!BlockOk(b) || player < 1 || player > kSplitSlots) return;
    CopyWords(reinterpret_cast<volatile std::uint32_t*>(&b->report[player - 1]), reinterpret_cast<const volatile std::uint32_t*>(&r), sizeof(r));
}
inline bool ReadReport(const SplitBlock* b, int player, SplitReport* out) noexcept {
    if (!BlockOk(b) || player < 1 || player > kSplitSlots) return false;
    CopyWords(reinterpret_cast<volatile std::uint32_t*>(out), reinterpret_cast<const volatile std::uint32_t*>(&b->report[player - 1]), sizeof(*out));
    return out->pid != 0;
}
inline void WriteScene(SplitBlock* b, int player, std::uint32_t word) noexcept {
    if (!BlockOk(b) || player < 1 || player > kSplitSlots) return;
    const_cast<volatile std::uint32_t*>(b->scene)[player - 1] = word;
}
inline std::uint32_t ReadScene(const SplitBlock* b, int player) noexcept {
    return BlockOk(b) && player >= 1 && player <= kSplitSlots ? const_cast<const volatile std::uint32_t*>(b->scene)[player - 1] : 0u;
}

}  // namespace st::split
