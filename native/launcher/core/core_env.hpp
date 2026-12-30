// Stranded Together launcher core: the seams to the outside world
// (registry, processes, clock, Steam/shell launch, clipboard, special folders).
// The real implementation is Win32; the unit tests pass a fake. The file
// system is used directly (tests run in temp folders).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core_util.hpp"
#include "split_view.hpp"   // SplitAudioDevice

namespace st::core {

struct ProcessRow {
    std::uint32_t pid = 0;
    std::wstring path;      // full executable path; "" when it cannot be read
    bool unknown = false;   // the path could not be read (counts as "maybe this folder")
};

// This PC as split screen sees it (core_split_win.cpp fills them; physical pixels of the virtual desktop).
struct MonitorRow {
    std::string id;   // "\\\\.\\DISPLAY1"
    int x = 0, y = 0, w = 0, h = 0;
    bool primary = false;
};
struct PadRow {
    std::string id;   // "xinput:0", "ps:1"
    bool active = false;   // a button is held (XInput only: a PlayStation controller is only counted, never opened)
};
struct MemoryRow {
    std::uint64_t ram_total = 0, ram_free = 0;   // bytes; 0 = unknown
    std::uint64_t vram = 0;                      // the largest graphics card's own memory; 0 = unknown
};

class Env {
public:
    virtual ~Env() = default;

    // Clock: UTC milliseconds since 1970; a monotonic sleep.
    virtual std::int64_t NowMs() = 0;
    virtual void SleepMs(std::uint32_t ms) = 0;
    virtual Civil LocalTime(std::int64_t utc_ms) = 0;

    // Registry, read-only. hklm = HKEY_LOCAL_MACHINE (else HKEY_CURRENT_USER).
    virtual bool RegDword(bool hklm, const std::wstring& key, const std::wstring& name, std::uint32_t& out) = 0;
    virtual bool RegString(bool hklm, const std::wstring& key, const std::wstring& name, std::wstring& out) = 0;

    // Processes. GameProcesses lists every ds.exe.
    virtual std::vector<ProcessRow> GameProcesses() = 0;
    // The start time of a running process (UTC ms); false when it is gone or
    // cannot be opened.
    virtual bool ProcessStartMs(std::uint32_t pid, std::int64_t& start_ms) = 0;
    virtual bool ProcessAlive(std::uint32_t pid) = 0;
    // A process with this executable file name (e.g. L"steam.exe", case-insensitive) runs. Default: unknown (test fakes).
    virtual bool ProcessNameRunning(const std::wstring& exe_name) {
        (void)exe_name;
        return false;
    }
    // Linux: the version Wine / Proton names itself with (ntdll's wine_get_version); "" on Windows. Default: Windows (test fakes).
    virtual std::string WineVersion() { return {}; }
    // An environment variable of this process; "" when not set. Default: none set (test fakes).
    virtual std::wstring EnvVar(const std::wstring& name) {
        (void)name;
        return {};
    }
    virtual std::uint32_t CurrentPid() = 0;
    virtual std::int64_t CurrentStartMs() = 0;

    // Opens a URL with the shell (steam://rungameid/1850570).
    virtual bool OpenUrl(const std::wstring& url) = 0;
    // Starts "<this exe> --watch <session_id>" hidden and detached, working
    // folder `game_dir`. pid_out = the new process.
    virtual bool StartWatchdog(const std::wstring& game_dir, const std::string& session_id, std::uint32_t& pid_out) = 0;

    // Clipboard (UTF-8 text).
    virtual bool SetClipboardText(const std::string& text) = 0;
    virtual bool GetClipboardText(std::string& text) = 0;
    virtual bool ClearClipboard() = 0;

    // Special folders.
    virtual std::wstring DesktopDir() = 0;
    // Round 49 (M15 G132): Collect logs' fallback when there is no Desktop folder. Default: none (test fakes).
    virtual std::wstring DocumentsDir() { return {}; }
    virtual std::wstring TempDir() = 0;
    virtual std::string OsVersion() = 0;

    // The local two-instance test: starts `exe` directly (not through Steam) in `cwd` with this
    // process's environment plus `env_add` ("NAME=value"; these replace inherited ones), a
    // normal visible window. pid_out = the new process. Default: unavailable (test fakes).
    virtual bool StartProcess(const std::wstring& exe, const std::wstring& cwd, const std::vector<std::wstring>& env_add,
                              std::uint32_t& pid_out) {
        (void)exe, (void)cwd, (void)env_add;
        pid_out = 0;
        return false;
    }

    // Split screen (core_split.hpp). Defaults: nothing there (test fakes).
    virtual std::vector<MonitorRow> Monitors() { return {}; }
    virtual std::vector<SplitAudioDevice> AudioOutputs() { return {}; }   // the active output devices
    virtual std::vector<PadRow> Pads() { return {}; }   // the connected controllers
    virtual MemoryRow Memory() { return {}; }
    virtual bool UdpPortFree(int port) {   // on 127.0.0.1
        (void)port;
        return true;
    }
    // The shared control block "<name>" (stcoop/split_control.hpp), `size` bytes, zeroed when created. nullptr: not there.
    virtual void* MapBlock(const std::string& name, std::size_t size, bool create) {
        (void)name, (void)size, (void)create;
        return nullptr;
    }
    virtual void UnmapBlock(void* block) { (void)block; }
    // The black window behind the two pictures, one rect per screen; an empty list takes it away. UI thread.
    virtual void SplitBackdrop(const std::vector<MonitorRow>& screens) { (void)screens; }
    // The two games' windows and the backdrop above the taskbar while one of them is in front, below other programs otherwise.
    // `release`: back to normal for good (the end of the session, the launcher closing).
    virtual void SplitZOrder(const std::vector<std::uint32_t>& pids, bool release) { (void)pids, (void)release; }
    // Asks the program's window to close, as its X does. False: it has no window (yet).
    virtual bool PostCloseTo(std::uint32_t pid) {
        (void)pid;
        return false;
    }
    // Ends the process with this pid AND this start time. Only ever for player 2's game, which has nothing to save.
    virtual bool EndProcess(std::uint32_t pid, std::int64_t start_ms) {
        (void)pid, (void)start_ms;
        return false;
    }
    virtual void MinimiseSelf() {}   // the launcher's own window, without taking the focus from a game
};

std::shared_ptr<Env> MakeWin32Env();

// Helpers built on Env.
// The game processes whose executable lives directly in `game_dir` (unknown
// paths included, flagged).
std::vector<ProcessRow> GameProcessesIn(Env& env, const std::wstring& game_dir);
bool AnyGameRunningIn(Env& env, const std::wstring& game_dir);   // unknown counts as running
// Alive and (start_ms != 0) started within 1 s of start_ms.
bool ProcessAliveSince(Env& env, std::uint32_t pid, std::int64_t start_ms);
std::string StampNow(Env& env);   // local yyyyMMdd-HHmmss

}  // namespace st::core
