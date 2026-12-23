// st_testenv_supervisor: runs Death Stranding (or the probe / a fake game) on a
// private, never-displayed Windows desktop and drives it through the mod's
// automation channel. docs/hidden-testing.md.
//
//   st_testenv_supervisor --probe <st_testenv_probe.exe> --run-dir <dir> [--seconds N]
//   st_testenv_supervisor --game-dir <dir> --mod <winhttp.dll> --scenario <file> --run-dir <dir>
//                         [--timeout-s N (<=1200)] [--saves <dir>] [--seed-saves <dir>] [--no-steam-check] [--keep-audio] [--no-game-stdout]
//                         [--no-mod] [--no-ui-limits] [--steam-env] [--no-isolation] [--guest-seed full|profile-only]
//                         [--places <places.txt>] [--hold]
//   (--places: the named places of the scenario's "goto <name>"; --hold: a held session -- after the scenario the run takes
//    more steps from <run>\inbox\NNNN.txt (Send-TestStep.ps1) until "end", the run's time limit, a game exit or a client
//    heartbeat (<run>\inbox\alive) older than 60 s; the answers go to <run>\outbox\NNNN.json; docs/hidden-testing.md
//    "Held sessions")
//   (bisecting a game that does not start: --no-mod runs the game without the mod's session,
//    overlay and game hooks -- winhttp.dll only redirects the saves -- (scenario with
//    supervisor steps only),
//    --no-ui-limits drops the job's UI restrictions (kill-on-close stays), --steam-env adds
//    the variables Steam sets for a game it launches, --no-isolation keeps the automation
//    channel but not the overlay's automation hooks (virtual pad, foreground, cursor,
//    fullscreen, occlusion))
//   st_testenv_supervisor --restore <run dir>
//
// Safety: CreateDesktopW only (never SwitchDesktop/OpenInputDesktop for writing),
// children get STARTUPINFO.lpDesktop and live in a kill-on-close job with UI
// restrictions (no desktop switching, no display-mode or system-parameter
// changes, no clipboard); the supervisor kills only that job. Every second it
// checks that no window of the job is on the user's input desktop and that the
// input desktop did not change; either ends the run at once. Refuses when
// ds.exe already runs. The game folder is backed up to <run>\backup first and
// restored afterwards (restore.txt). The user's saves are hashed and backed up to
// <run>\saves-backup first; the mod redirects every access to them to a seeded
// scratch copy (confirmed before any scenario step runs, otherwise the game is
// killed); afterwards the real tree is compared by hash and restored from the
// backup if anything differs.
//
// GUI subsystem: never opens a console window; prints to the parent console
// when there is one, and always to <run>\supervisor.log.
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <regex>
#include <string>
#include <vector>

#include "automation.hpp"
#include "sandbox.hpp"
#include "steam_stats_rules.hpp"
#include "testenv_core.hpp"

namespace te = st::testenv;

namespace {

// The run's time limits (testenv_core.hpp "run time limits"): the steps limit is min(--timeout-s, the scenario's
// "timeout", default 360 s); the game's lifetime cap (final screenshot, quit and kill included) is
// te::RunLifetimeSeconds(limit): 360 s, or a longer scenario's own limit up to 1200 s.
using te::kMaxRunSeconds;

// ------------------------------------------------------------------ output
HANDLE g_log = INVALID_HANDLE_VALUE;
HANDLE g_stdout = nullptr;  // inherited pipe/file (ctest, redirected shells) or the parent's console
ULONGLONG g_t0 = GetTickCount64();

void Out(const char* fmt, ...) {
    char msg[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    char line[2300];
    const int n = std::snprintf(line, sizeof(line), "[%8.3f] %s\n", static_cast<double>(GetTickCount64() - g_t0) / 1000.0, msg);
    if (n <= 0) return;
    DWORD w = 0;
    if (g_log != INVALID_HANDLE_VALUE) WriteFile(g_log, line, static_cast<DWORD>(n), &w, nullptr);
    if (g_stdout) WriteFile(g_stdout, line, static_cast<DWORD>(n), &w, nullptr);
}

void OpenLog(const std::wstring& run_dir) {
    te::EnsureDir(run_dir);
    g_log = CreateFileW((run_dir + L"\\supervisor.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
}

// ------------------------------------------------------------------ desktop
std::string ObjectName(HANDLE h) {
    wchar_t name[256] = {};
    DWORD need = 0;
    if (!h || !GetUserObjectInformationW(h, UOI_NAME, name, sizeof(name) - sizeof(wchar_t), &need)) return "?";
    return te::Narrow(name);
}

std::string InputDesktopName() {
    HDESK d = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!d) return "unavailable(" + std::to_string(GetLastError()) + ")";
    const std::string n = ObjectName(d);
    CloseDesktop(d);
    return n;
}

struct Owned {
    HDESK desktop = nullptr;
    std::string desktop_name;
    HANDLE job = nullptr;
    HANDLE process = nullptr;
    DWORD pid = 0;
    std::string initial_input;
    bool violation = false;
    std::string violation_text;
    unsigned private_windows = 0;
    std::string private_titles;
};

bool CreatePrivateDesktop(Owned& o) {
    o.initial_input = InputDesktopName();
    char name[96];
    std::snprintf(name, sizeof(name), "StTestEnv_%lu_%llu", GetCurrentProcessId(), static_cast<unsigned long long>(GetTickCount64()));
    o.desktop_name = name;
    // Never SwitchDesktop: this desktop is never shown. Nothing here changes the user's.
    o.desktop = CreateDesktopW(te::Widen(name).c_str(), nullptr, nullptr, 0,
                               DESKTOP_CREATEWINDOW | DESKTOP_CREATEMENU | DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS |
                                   DESKTOP_ENUMERATE | DESKTOP_HOOKCONTROL | GENERIC_READ,
                               nullptr);
    if (!o.desktop) {
        Out("REFUSED: CreateDesktopW failed (error %lu)", GetLastError());
        return false;
    }
    Out("private desktop WinSta0\\%s created (input desktop: %s)", name, o.initial_input.c_str());
    return true;
}

bool CreateJob(Owned& o, bool ui_limits = true) {
    o.job = CreateJobObjectW(nullptr, nullptr);
    if (!o.job) return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    JOBOBJECT_BASIC_UI_RESTRICTIONS ui{};
    ui.UIRestrictionsClass = JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS | JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS |
                             JOB_OBJECT_UILIMIT_EXITWINDOWS | JOB_OBJECT_UILIMIT_READCLIPBOARD | JOB_OBJECT_UILIMIT_WRITECLIPBOARD;
    if (!ui_limits) Out("job WITHOUT UI restrictions (--no-ui-limits): kill-on-close only");
    return SetInformationJobObject(o.job, JobObjectExtendedLimitInformation, &lim, sizeof(lim)) &&
           (!ui_limits || SetInformationJobObject(o.job, JobObjectBasicUIRestrictions, &ui, sizeof(ui)));
}

std::vector<DWORD> JobPids(const Owned& o) {
    std::vector<DWORD> out;
    if (!o.job) return out;
    struct {
        JOBOBJECT_BASIC_PROCESS_ID_LIST h;
        ULONG_PTR more[255];
    } list{};
    if (QueryInformationJobObject(o.job, JobObjectBasicProcessIdList, &list, sizeof(list), nullptr))
        for (DWORD i = 0; i < list.h.NumberOfProcessIdsInList && i < 256; ++i)
            out.push_back(static_cast<DWORD>(i == 0 ? list.h.ProcessIdList[0] : list.more[i - 1]));
    if (o.pid && std::find(out.begin(), out.end(), o.pid) == out.end()) out.push_back(o.pid);
    return out;
}

// The safety check: no window of ours on the user's desktop, input desktop unchanged.
bool SafetyCheck(Owned& o) {
    struct Ctx {
        std::vector<DWORD> pids;
        HWND hit = nullptr;
        DWORD hit_pid = 0;
    } ctx{JobPids(o)};
    // This thread's desktop is the one the supervisor was started on (the user's).
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (std::find(c->pids.begin(), c->pids.end(), pid) != c->pids.end()) {
            c->hit = w;
            c->hit_pid = pid;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    if (ctx.hit) {
        wchar_t title[128] = {}, cls[128] = {};
        GetWindowTextW(ctx.hit, title, 128);
        GetClassNameW(ctx.hit, cls, 128);
        o.violation = true;
        o.violation_text = "window " + te::Narrow(cls) + " '" + te::Narrow(title) + "' of pid " + std::to_string(ctx.hit_pid) +
                           " is on the user's desktop" + (IsWindowVisible(ctx.hit) ? " (VISIBLE)" : " (hidden)");
        return false;
    }
    // A ds.exe outside our job (a relaunch through Steam would start one on the user's
    // desktop). Not ours to kill: stop our run and report it.
    for (DWORD pid : te::FindProcesses(L"ds.exe")) {
        if (std::find(ctx.pids.begin(), ctx.pids.end(), pid) == ctx.pids.end()) {
            o.violation = true;
            o.violation_text = "a ds.exe outside the run's job appeared (pid " + std::to_string(pid) + "; Steam relaunch?)";
            return false;
        }
    }
    const std::string input = InputDesktopName();
    if (input != o.initial_input && input.rfind("unavailable", 0) != 0) {
        o.violation = true;
        o.violation_text = "the input desktop changed from '" + o.initial_input + "' to '" + input + "'";
        return false;
    }
    // Inventory of the private desktop (for the report).
    struct Inv {
        unsigned n = 0;
        std::string titles;
    } inv;
    EnumDesktopWindows(o.desktop, [](HWND w, LPARAM lp) -> BOOL {
        auto* i = reinterpret_cast<Inv*>(lp);
        if (!IsWindowVisible(w)) return TRUE;
        ++i->n;
        wchar_t title[96] = {};
        GetWindowTextW(w, title, 96);
        RECT rc{};
        GetWindowRect(w, &rc);
        char where[64];
        std::snprintf(where, sizeof(where), " [%ld,%ld %ldx%ld]", rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top);
        if (i->titles.size() < 400) i->titles += (i->titles.empty() ? "" : " | ") + te::Narrow(title) + where;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&inv));
    if (inv.n >= o.private_windows && inv.n > 0) {  // the most seen at once (the game may have exited by the end)
        o.private_windows = inv.n;
        o.private_titles = inv.titles;
    }
    return true;
}

std::wstring SteamPath() {
    wchar_t buf[MAX_PATH] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return {};
    return buf;
}

bool g_full_steam_env = false;  // --steam-env

std::wstring ChildEnvironment(bool steam_app_id, const std::vector<std::wstring>& extra = {}) {
    std::vector<std::wstring> vars;
    if (wchar_t* env = GetEnvironmentStringsW()) {
        for (const wchar_t* p = env; *p; p += wcslen(p) + 1) {
            const std::wstring v = p;
            if (steam_app_id && (_wcsnicmp(v.c_str(), L"SteamAppId=", 11) == 0 || _wcsnicmp(v.c_str(), L"SteamGameId=", 12) == 0)) continue;
            if (v.rfind(std::wstring(st::automation::saves::kSupervisedEnv) + L"=", 0) == 0) continue;
            if (_wcsnicmp(v.c_str(), L"ST_INSTANCE_DIR=", 16) == 0) continue;  // only what this run sets
            vars.push_back(v);
        }
        FreeEnvironmentStringsW(env);
    }
    for (const std::wstring& v : extra) vars.push_back(v);
    // The mod refuses automation=1 in a ds.exe that does not carry this (automation.hpp).
    vars.push_back(std::wstring(st::automation::saves::kSupervisedEnv) + L"=" + std::to_wstring(GetCurrentProcessId()));
    if (steam_app_id) {
        // ds.exe calls SteamAPI_RestartAppIfNecessary(1850570) (0x141A1F670, from
        // 0x1418EA074) and exits when it returns true. steam_api64.dll returns false
        // when GetEnvironmentVariableA("SteamAppId") holds a non-zero number (checked
        // before steam_appid.txt), so the game neither relaunches through Steam (which
        // would open it on the user's desktop) nor needs steam_appid.txt.
        vars.push_back(L"SteamAppId=1850570");
        vars.push_back(L"SteamGameId=1850570");
        if (g_full_steam_env) {  // what Steam itself sets for a game it launches
            for (const wchar_t* v : {L"SteamClientLaunch=1", L"SteamEnv=1", L"SteamOverlayGameId=1850570", L"ENABLE_VK_LAYER_VALVE_steam_overlay_1=1"}) {
                bool have = false;
                for (const std::wstring& e : vars) have = have || _wcsnicmp(e.c_str(), v, wcschr(v, L'=') - v + 1) == 0;
                if (!have) vars.push_back(v);
            }
            const std::wstring sp = SteamPath();
            if (!sp.empty()) vars.push_back(L"SteamPath=" + sp);
        }
    }
    std::sort(vars.begin(), vars.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    std::wstring block;
    for (const std::wstring& v : vars) block += v, block += L'\0';
    block += L'\0';
    return block;
}

// stdout_file: ds.exe prints its own log (FUN_141A11EC0: fwrite to stdout, then
// OutputDebugStringA) -- given a file as stdout, the run keeps it (game-stdout.txt).
// Only that one handle is inherited (PROC_THREAD_ATTRIBUTE_HANDLE_LIST).
bool Launch(Owned& o, const std::wstring& exe, const std::wstring& args, const std::wstring& cwd, bool steam_env,
            const std::wstring& stdout_file = {}, const std::vector<std::wstring>& extra_env = {}, HANDLE* process_out = nullptr,
            DWORD* pid_out = nullptr, bool tool = false) {  // tool: a console program: no window, and its output goes behind the file's end
    std::wstring desk = L"WinSta0\\" + te::Widen(o.desktop_name);
    STARTUPINFOEXW six{};
    STARTUPINFOW& si = six.StartupInfo;
    si.cb = sizeof(six);
    si.lpDesktop = desk.data();
    si.dwFlags = STARTF_FORCEOFFFEEDBACK;  // no busy cursor on the user's desktop
    PROCESS_INFORMATION pi{};
    std::wstring cmd = L"\"" + exe + L"\"" + (args.empty() ? L"" : L" " + args);
    std::wstring env = ChildEnvironment(steam_env, extra_env);
    HANDLE out = INVALID_HANDLE_VALUE;
    std::vector<unsigned char> attr_buf;
    DWORD flags = CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | CREATE_NEW_PROCESS_GROUP | (tool ? CREATE_NO_WINDOW : 0ul);
    if (!stdout_file.empty()) {
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        out = CreateFileW(stdout_file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, tool ? OPEN_ALWAYS : CREATE_ALWAYS,
                          FILE_ATTRIBUTE_NORMAL, nullptr);
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        attr_buf.resize(size);
        six.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
        if (out != INVALID_HANDLE_VALUE && InitializeProcThreadAttributeList(six.lpAttributeList, 1, 0, &size) &&
            UpdateProcThreadAttribute(six.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &out, sizeof(out), nullptr, nullptr)) {
            si.dwFlags |= STARTF_USESTDHANDLES;
            si.hStdInput = nullptr;
            si.hStdOutput = out;
            si.hStdError = out;
            flags |= EXTENDED_STARTUPINFO_PRESENT;
        } else {
            Out("game stdout not captured (error %lu)", GetLastError());
            six.lpAttributeList = nullptr;
        }
    }
    const bool inherit = (flags & EXTENDED_STARTUPINFO_PRESENT) != 0;
    si.cb = inherit ? sizeof(six) : sizeof(STARTUPINFOW);
    const BOOL created = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, inherit ? TRUE : FALSE, flags, env.data(), cwd.c_str(),
                                        &si, &pi);
    const DWORD create_error = GetLastError();
    if (six.lpAttributeList) DeleteProcThreadAttributeList(six.lpAttributeList);
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);  // the child has its own copy
    if (!created) {
        Out("CreateProcess(%s) failed (error %lu)", te::Narrow(exe).c_str(), create_error);
        return false;
    }
    if (!AssignProcessToJobObject(o.job, pi.hProcess)) {
        Out("AssignProcessToJobObject failed (error %lu): killing the suspended child", GetLastError());
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return false;
    }
    if (process_out) {
        *process_out = pi.hProcess;
        if (pid_out) *pid_out = pi.dwProcessId;
    } else {
        o.process = pi.hProcess;
        o.pid = pi.dwProcessId;
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    Out("started %s pid %lu on WinSta0\\%s (job: kill on close, UI restricted)%s", te::Narrow(exe).c_str(), pi.dwProcessId,
        o.desktop_name.c_str(), extra_env.empty() ? "" : (" env " + te::Narrow(extra_env[0])).c_str());
    return true;
}

bool Alive(const Owned& o) { return o.process && WaitForSingleObject(o.process, 0) == WAIT_TIMEOUT; }

void KillOwned(Owned& o, const char* why) {
    if (!o.job) return;
    const std::vector<DWORD> pids = JobPids(o);
    Out("terminating the job (%zu process(es), %s)", pids.size(), why);
    TerminateJobObject(o.job, 1);
    if (o.process) WaitForSingleObject(o.process, 10000);
    // Wait for every job process to be gone (file handles released).
    for (int i = 0; i < 100; ++i) {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION acc{};
        if (!QueryInformationJobObject(o.job, JobObjectBasicAccountingInformation, &acc, sizeof(acc), nullptr) || acc.ActiveProcesses == 0)
            break;
        Sleep(100);
    }
}

void CloseOwned(Owned& o) {
    if (o.process) CloseHandle(o.process), o.process = nullptr;
    if (o.job) CloseHandle(o.job), o.job = nullptr;  // kill on close: nothing of ours survives
    if (o.desktop) CloseDesktop(o.desktop), o.desktop = nullptr;
}

// ------------------------------------------------------------------ args
struct Args {
    std::wstring probe, game_dir, mod, scenario, run_dir, restore, saves, seed, settings_cfg, game_settings;
    bool steam_check = true, mute = true, no_mod = false, ui_limits = true, steam_env = false, isolation = true, game_stdout = true;
    bool sandbox_session = false;   // --sandbox-session: the launcher's test-save session.ini (no automation channel)
    // --guest-seed full|profile-only: a two-game run's guest scratch. full (default): the user's saves (and --seed-saves'
    // slots) as the host; profile-only: no slot at all, only profile\ and the settings (the host-held save's guest,
    // docs/coop-session.md).
    bool guest_profile_only = false;
    // --launcher-ini <dir>: host.ini + guest.ini as the launcher's Local test writes them (StrandedTogether.exe
    // --write-session local-test --out <dir>; Start-TestRun.ps1 -LauncherIni). The scenario must say "launcherini".
    std::wstring launcher_ini;
    std::wstring places;  // --places <file>: the scenario's "goto <name>" places (tools\testenv\places.txt)
    bool hold = false;    // --hold: a held session (inbox / outbox after the scenario)
    unsigned timeout_s = kMaxRunSeconds, probe_seconds = 6;
};

bool ParseArgs(Args& a, std::string* err) {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return *err = "CommandLineToArgvW", false;
    bool ok = true;
    for (int i = 1; i < argc && ok; ++i) {
        const std::wstring k = argv[i];
        const auto val = [&](std::wstring& dst) {
            if (i + 1 >= argc) return ok = false, *err = "missing value for " + te::Narrow(k), void();
            dst = argv[++i];
        };
        if (k == L"--probe") val(a.probe);
        else if (k == L"--game-dir") val(a.game_dir);
        else if (k == L"--mod") val(a.mod);
        else if (k == L"--scenario") val(a.scenario);
        else if (k == L"--run-dir") val(a.run_dir);
        else if (k == L"--restore") val(a.restore);
        else if (k == L"--saves") val(a.saves);
        else if (k == L"--seed-saves") val(a.seed);
        else if (k == L"--settings-cfg") val(a.settings_cfg);
        else if (k == L"--game-settings") val(a.game_settings);
        else if (k == L"--no-steam-check") a.steam_check = false;
        else if (k == L"--no-game-stdout") a.game_stdout = false;
        else if (k == L"--keep-audio") a.mute = false;
        else if (k == L"--no-mod") a.no_mod = true;
        else if (k == L"--sandbox-session") a.sandbox_session = true;
        else if (k == L"--launcher-ini") val(a.launcher_ini);
        else if (k == L"--places") val(a.places);
        else if (k == L"--hold") a.hold = true;
        else if (k == L"--guest-seed") {
            std::wstring v;
            val(v);
            if (v == L"profile-only") a.guest_profile_only = true;
            else if (v != L"full") ok = false, *err = "--guest-seed must be full or profile-only";
        }
        else if (k == L"--no-ui-limits") a.ui_limits = false;
        else if (k == L"--steam-env") a.steam_env = true;
        else if (k == L"--no-isolation") a.isolation = false;
        else if (k == L"--timeout-s" || k == L"--seconds") {
            std::wstring v;
            val(v);
            const unsigned n = static_cast<unsigned>(_wtoi(v.c_str()));
            if (k == L"--seconds") a.probe_seconds = std::clamp(n, 2u, 60u);
            else a.timeout_s = std::clamp(n, 30u, kMaxRunSeconds);
        } else {
            ok = false;
            *err = "unknown argument " + te::Narrow(k);
        }
    }
    LocalFree(argv);
    return ok;
}

// ------------------------------------------------------------------ probe mode
int RunProbe(const Args& a) {
    const std::wstring run = te::FullPath(a.run_dir);
    Owned o;
    if (!CreatePrivateDesktop(o) || !CreateJob(o)) {
        Out("REFUSED: desktop/job setup failed");
        CloseOwned(o);
        return 2;
    }
    const std::wstring exe = te::FullPath(a.probe);
    const std::wstring args = L"--out \"" + run + L"\" --seconds " + std::to_wstring(a.probe_seconds);
    int rc = 1;
    if (Launch(o, exe, args, run, false)) {
        const ULONGLONG end = GetTickCount64() + (a.probe_seconds + 60ull) * 1000;
        bool safe = true;
        while (Alive(o) && GetTickCount64() < end) {
            if (!SafetyCheck(o)) {
                Out("SAFETY VIOLATION: %s", o.violation_text.c_str());
                KillOwned(o, "safety violation");
                safe = false;
                break;
            }
            WaitForSingleObject(o.process, 250);
        }
        if (Alive(o)) KillOwned(o, "probe timeout");
        DWORD code = 1;
        GetExitCodeProcess(o.process, &code);
        Out("probe exited with %lu; windows seen on the private desktop: %u (%s)", code, o.private_windows, o.private_titles.c_str());
        std::string json;
        if (te::ReadFileBytes(run + L"\\probe.json", &json)) Out("probe.json: %s", json.c_str());
        rc = !safe ? 3 : (code == 0 ? 0 : 1);
    }
    const std::string summary = std::string("{\"mode\":\"probe\",\"result\":\"") + (rc == 0 ? "pass" : "fail") +
                                "\",\"violation\":" + (o.violation ? "true" : "false") + ",\"violation_text\":\"" +
                                te::JsonEscape(o.violation_text) + "\",\"desktop\":\"" + o.desktop_name + "\",\"input_desktop\":\"" +
                                te::JsonEscape(o.initial_input) + "\",\"input_desktop_after\":\"" + te::JsonEscape(InputDesktopName()) +
                                "\"}\n";
    te::WriteFileAtomic(run + L"\\summary.json", summary);
    CloseOwned(o);
    Out("probe run %s", rc == 0 ? "PASSED" : "FAILED");
    return rc;
}

// ------------------------------------------------------------------ game mode
// The second game of a two-game run (scenario "role host"): same job, same private desktop,
// its own mod folder <mod>\automation\guest (ST_INSTANCE_DIR), automation channel and scratch saves.
struct Guest {
    bool on = false;
    std::wstring dir, auto_in, auto_out, log_path, scratch;
    HANDLE process = nullptr;
    DWORD pid = 0;
    unsigned seq = 0;
    bool quit_sent = false;
    bool redirected = false;
    std::string evidence;
    double lifetime_s = 0, cpu_s = 0;
    unsigned long exit_code = 0;
    // "guest unredirected": the guest must be refused in DllMain (exit 0x53540006 + sandbox-refused.txt).
    bool expect_refused = false, refused_ok = false;
    std::string ini_text;  // round 50 (r14): its session.ini as deployed (the mod takes it once; "@guest relaunch" writes it again)
};

// One st_fakepeer process with `count` of the scenario's fake guests (numbers first .. first + count - 1).
struct FakePeer {
    HANDLE process = nullptr;
    DWORD pid = 0;
    unsigned first = 1, count = 0;
    std::wstring control;   // the file it takes its actions from
    bool quit_sent = false, ended = false;
    std::string name() const { return "fakes" + std::to_string(first); }
};

// Resource use of the game processes (two-game runs: what two low-settings games cost).
struct ResourceSample {
    double t = 0;
    double ws_mb = 0, private_mb = 0, cpu_pct = 0, gpu_dedicated_mb = 0, gpu_shared_mb = 0;
};
struct ResourceTrack {
    DWORD pid = 0;
    std::string name;
    ULONGLONG last_cpu = 0, last_tick = 0;
    double peak_ws = 0, peak_private = 0, peak_gpu = 0, peak_gpu_shared = 0, peak_cpu = 0;
    double sum_cpu = 0, sum_ws = 0, sum_gpu = 0;
    unsigned n = 0;
};

struct Run {
    Args args;
    std::wstring run, game, mod_dir, auto_in, auto_out, log_path;
    Owned o;
    Guest g;
    Guest g2;  // more than two players, stage 0 ("players 3"): the third game, guest2
    std::vector<FakePeer> fakes;   // "fakes <n>": the processes started so far
    std::wstring fakes_log;        // what they all print: <run>\fakes.log
    te::Scenario scenario;
    ULONGLONG deadline = 0;
    unsigned seq = 0;
    bool quit_sent = false;
    // resources (sampled every 2 s while the games run)
    ULONGLONG next_sample = 0;
    std::vector<ResourceTrack> tracks;
    std::string resources_csv;
    double peak_total_ws = 0, peak_total_gpu = 0, peak_total_cpu = 0, peak_total_private = 0;
    double sys_ram_total_mb = 0, sys_ram_min_free_mb = 0;
    void* pdh_query = nullptr;
    void* pdh_gpu_dedicated = nullptr;
    void* pdh_gpu_shared = nullptr;
    std::vector<std::string> results;  // per step, JSON objects
    int failures = 0;
    std::vector<te::Place> places;     // --places
    // waitnew: each game's log size when the previous step started and when this one started
    unsigned long long log_prev[4] = {}, log_cur[4] = {};  // [2]: guest2, [3]: the fakes
    std::size_t step_index = 0, step_total = 0;  // progress.jsonl
    std::string end_reason;
    std::string error_before;  // sha256 of <game>\error.txt before the run ("" = none)
    double lifetime_s = 0, cpu_s = 0;
    unsigned long exit_code = 0;
};

bool Expired(const Run& r) { return GetTickCount64() >= r.deadline; }
unsigned long long FileSize(const std::wstring& path);

// "graphics low" / --game-settings: `"Key" "Value"` lines merged into every account's
// profile\game_settings.cfg of a SCRATCH copy (the graphics menu's options live there).
// Never called for anything but a scratch folder below <mod>\automation. Returns the count.
int ApplyGameSettings(const std::wstring& scratch, const std::string& overrides) {
    int n = 0;
    const std::wstring dc = scratch + L"\\DeathStrandingDC";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dc + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
        const std::wstring profile = dc + L"\\" + fd.cFileName + L"\\profile";
        if (!te::DirExists(profile)) continue;
        std::string text;
        te::ReadFileBytes(profile + L"\\game_settings.cfg", &text);
        if (te::WriteFileAtomic(profile + L"\\game_settings.cfg", st::sandbox::MergeGameSettings(text, overrides))) ++n;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

// ---- resources: working set / private bytes / CPU (process times) and GPU memory + 3D engine
// use from the "GPU Process Memory" / "GPU Engine" performance counters (per pid instance).
void* g_pdh_util = nullptr;

void OpenPdh(Run& r) {
    PDH_HQUERY q = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &q) != ERROR_SUCCESS) return;
    PDH_HCOUNTER c1 = nullptr, c2 = nullptr, c3 = nullptr;
    PdhAddEnglishCounterW(q, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &c1);
    PdhAddEnglishCounterW(q, L"\\GPU Process Memory(*)\\Shared Usage", 0, &c2);
    PdhAddEnglishCounterW(q, L"\\GPU Engine(*)\\Utilization Percentage", 0, &c3);
    PdhCollectQueryData(q);
    r.pdh_query = q;
    r.pdh_gpu_dedicated = c1;
    r.pdh_gpu_shared = c2;
    g_pdh_util = c3;
}

// Sum of a wildcard counter's instances named "pid_<pid>_..." (engine: only engtype_3D).
double PdhSumForPid(void* counter, DWORD pid, bool engine_3d) {
    if (!counter) return 0;
    DWORD bytes = 0, count = 0;
    if (PdhGetFormattedCounterArrayW(static_cast<PDH_HCOUNTER>(counter), PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, nullptr) !=
        static_cast<PDH_STATUS>(PDH_MORE_DATA))
        return 0;
    std::vector<unsigned char> buf(bytes);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
    if (PdhGetFormattedCounterArrayW(static_cast<PDH_HCOUNTER>(counter), PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, items) !=
        ERROR_SUCCESS)
        return 0;
    const std::wstring prefix = L"pid_" + std::to_wstring(pid) + L"_";
    double sum = 0;
    for (DWORD i = 0; i < count; ++i) {
        const std::wstring name = items[i].szName ? items[i].szName : L"";
        if (name.rfind(prefix, 0) != 0) continue;
        if (engine_3d && name.find(L"engtype_3D") == std::wstring::npos) continue;
        if (items[i].FmtValue.CStatus == ERROR_SUCCESS || items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA) sum += items[i].FmtValue.doubleValue;
    }
    return sum;
}

void SampleResources(Run& r, bool force = false) {
    const ULONGLONG now = GetTickCount64();
    if (!force && now < r.next_sample) return;
    r.next_sample = now + 2000;
    if (!r.pdh_query) OpenPdh(r);
    if (r.pdh_query) PdhCollectQueryData(static_cast<PDH_HQUERY>(r.pdh_query));
    MEMORYSTATUSEX ms{sizeof(ms)};
    if (GlobalMemoryStatusEx(&ms)) {
        r.sys_ram_total_mb = static_cast<double>(ms.ullTotalPhys) / 1048576.0;
        const double free_mb = static_cast<double>(ms.ullAvailPhys) / 1048576.0;
        if (r.sys_ram_min_free_mb == 0 || free_mb < r.sys_ram_min_free_mb) r.sys_ram_min_free_mb = free_mb;
    }
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const double cores = si.dwNumberOfProcessors ? si.dwNumberOfProcessors : 1;
    struct P {
        HANDLE h;
        DWORD pid;
        const char* name;
    };
    std::vector<P> procs;
    if (r.o.process && Alive(r.o)) procs.push_back({r.o.process, r.o.pid, "host"});
    if (r.g.on && r.g.process && WaitForSingleObject(r.g.process, 0) == WAIT_TIMEOUT) procs.push_back({r.g.process, r.g.pid, "guest"});
    if (r.g2.on && r.g2.process && WaitForSingleObject(r.g2.process, 0) == WAIT_TIMEOUT) procs.push_back({r.g2.process, r.g2.pid, "guest2"});
    for (const FakePeer& f : r.fakes)
        if (f.process && WaitForSingleObject(f.process, 0) == WAIT_TIMEOUT) procs.push_back({f.process, f.pid, "fakes"});
    if (procs.empty()) return;
    double tot_ws = 0, tot_gpu = 0, tot_cpu = 0, tot_priv = 0;
    for (const P& p : procs) {
        ResourceTrack* t = nullptr;
        for (ResourceTrack& x : r.tracks)
            if (x.pid == p.pid) t = &x;
        if (!t) {
            r.tracks.push_back(ResourceTrack{});
            t = &r.tracks.back();
            t->pid = p.pid;
            t->name = r.scenario.role == "host" ? p.name : "game";
        }
        ResourceSample s;
        s.t = static_cast<double>(now - g_t0) / 1000.0;
        PROCESS_MEMORY_COUNTERS_EX pm{};
        pm.cb = sizeof(pm);
        if (GetProcessMemoryInfo(p.h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof(pm))) {
            s.ws_mb = static_cast<double>(pm.WorkingSetSize) / 1048576.0;
            s.private_mb = static_cast<double>(pm.PrivateUsage) / 1048576.0;
        }
        FILETIME c{}, e{}, k{}, u{};
        if (GetProcessTimes(p.h, &c, &e, &k, &u)) {
            const auto ft = [](const FILETIME& f) { return (static_cast<ULONGLONG>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
            const ULONGLONG cpu = ft(k) + ft(u);
            if (t->last_tick && now > t->last_tick)
                s.cpu_pct = static_cast<double>(cpu - t->last_cpu) / 1e4 / static_cast<double>(now - t->last_tick) * 100.0 / cores;
            t->last_cpu = cpu;
            t->last_tick = now;
        }
        s.gpu_dedicated_mb = PdhSumForPid(r.pdh_gpu_dedicated, p.pid, false) / 1048576.0;
        s.gpu_shared_mb = PdhSumForPid(r.pdh_gpu_shared, p.pid, false) / 1048576.0;
        const double gpu_util = PdhSumForPid(g_pdh_util, p.pid, true);
        char line[256];
        std::snprintf(line, sizeof(line), "%.1f,%s,%lu,%.0f,%.0f,%.1f,%.0f,%.0f,%.1f\n", s.t, t->name.c_str(), p.pid, s.ws_mb, s.private_mb, s.cpu_pct,
                      s.gpu_dedicated_mb, s.gpu_shared_mb, gpu_util);
        r.resources_csv += line;
        t->peak_ws = std::max(t->peak_ws, s.ws_mb);
        t->peak_private = std::max(t->peak_private, s.private_mb);
        t->peak_gpu = std::max(t->peak_gpu, s.gpu_dedicated_mb);
        t->peak_gpu_shared = std::max(t->peak_gpu_shared, s.gpu_shared_mb);
        t->peak_cpu = std::max(t->peak_cpu, s.cpu_pct);
        t->sum_cpu += s.cpu_pct;
        t->sum_ws += s.ws_mb;
        t->sum_gpu += s.gpu_dedicated_mb;
        ++t->n;
        tot_ws += s.ws_mb, tot_gpu += s.gpu_dedicated_mb, tot_cpu += s.cpu_pct, tot_priv += s.private_mb;
    }
    r.peak_total_ws = std::max(r.peak_total_ws, tot_ws);
    r.peak_total_gpu = std::max(r.peak_total_gpu, tot_gpu);
    r.peak_total_cpu = std::max(r.peak_total_cpu, tot_cpu);
    r.peak_total_private = std::max(r.peak_total_private, tot_priv);
}

std::string ResourcesJson(const Run& r) {
    std::string j = "{\"processes\":[";
    for (std::size_t i = 0; i < r.tracks.size(); ++i) {
        const ResourceTrack& t = r.tracks[i];
        const double n = t.n ? t.n : 1;
        char b[512];
        std::snprintf(b, sizeof(b),
                      "%s{\"name\":\"%s\",\"pid\":%lu,\"samples\":%u,\"peak_working_set_mb\":%.0f,\"avg_working_set_mb\":%.0f,"
                      "\"peak_private_mb\":%.0f,\"peak_gpu_dedicated_mb\":%.0f,\"avg_gpu_dedicated_mb\":%.0f,\"peak_gpu_shared_mb\":%.0f,"
                      "\"peak_cpu_pct\":%.1f,\"avg_cpu_pct\":%.1f}",
                      i ? "," : "", t.name.c_str(), t.pid, t.n, t.peak_ws, t.sum_ws / n, t.peak_private, t.peak_gpu, t.sum_gpu / n,
                      t.peak_gpu_shared, t.peak_cpu, t.sum_cpu / n);
        j += b;
    }
    char b[320];
    std::snprintf(b, sizeof(b),
                  "],\"peak_total_working_set_mb\":%.0f,\"peak_total_private_mb\":%.0f,\"peak_total_gpu_dedicated_mb\":%.0f,"
                  "\"peak_total_cpu_pct\":%.1f,\"system_ram_mb\":%.0f,\"system_ram_min_free_mb\":%.0f,\"cpu_pct_note\":\"of all logical CPUs\"}",
                  r.peak_total_ws, r.peak_total_private, r.peak_total_gpu, r.peak_total_cpu, r.sys_ram_total_mb, r.sys_ram_min_free_mb);
    return j + b;
}

bool OneGuestAlive(const Guest& g) { return !g.on || !g.process || WaitForSingleObject(g.process, 0) == WAIT_TIMEOUT; }
bool GuestAlive(const Run& r) { return OneGuestAlive(r.g) && OneGuestAlive(r.g2); }
// A step's guest game: target 1 the guest, 3 guest2 (players 3); nullptr: the first game.
Guest* GuestFor(Run& r, int target) { return target == 1 && r.g.on ? &r.g : target == 3 && r.g2.on ? &r.g2 : nullptr; }
const char* TargetPrefix(int target) { return target == 1 ? "@guest " : target == 2 ? "@both " : target == 3 ? "@guest2 " : target == 4 ? "@fakes " : ""; }
int LogIndex(int target) { return target == 1 ? 1 : target == 3 ? 2 : target == 4 ? 3 : 0; }

// A fakes process that ends on its own is a failed run, but the games go on (what the host does then is worth seeing).
void CheckFakes(Run& r) {
    for (FakePeer& f : r.fakes)
        if (!f.ended && f.process && WaitForSingleObject(f.process, 0) != WAIT_TIMEOUT) {
            f.ended = true;
            DWORD code = 0;
            GetExitCodeProcess(f.process, &code);
            if (f.quit_sent) continue;
            ++r.failures;
            Out("FAIL: the fake guests %u to %u ended by themselves (exit %lu): see fakes.log", f.first, f.first + f.count - 1, code);
        }
}


// Waits `ms` while watching the process and the safety rules. False = stop the run.
bool Watch(Run& r, DWORD ms) {
    const ULONGLONG end = GetTickCount64() + ms;
    for (;;) {
        if (!SafetyCheck(r.o)) {
            Out("SAFETY VIOLATION: %s", r.o.violation_text.c_str());
            KillOwned(r.o, "safety violation");
            r.end_reason = "safety violation";
            return false;
        }
        if (!Alive(r.o)) {
            if (r.end_reason.empty()) r.end_reason = "the game exited";
            return false;
        }
        if (!OneGuestAlive(r.g) && !r.g.quit_sent) {  // after "@guest quit" its exit is expected
            if (r.end_reason.empty()) r.end_reason = "the guest game exited";
            return false;
        }
        if (!OneGuestAlive(r.g2) && !r.g2.quit_sent) {
            if (r.end_reason.empty()) r.end_reason = "the guest2 game exited";
            return false;
        }
        CheckFakes(r);
        SampleResources(r);
        if (Expired(r)) {
            r.end_reason = "run timeout";
            return false;
        }
        const ULONGLONG now = GetTickCount64();
        if (now >= end) return true;
        WaitForSingleObject(r.o.process, static_cast<DWORD>(std::min<ULONGLONG>(250, end - now)));
    }
}

// Sends one mod command and waits for its .done. Returns ok; detail = the mod's line.
// target 0: the (first) game; 1: the guest game of a two-game run.
bool ModCommand(Run& r, const std::string& cmd, std::string* detail, int target = 0) {
    Guest* gp = GuestFor(r, target);
    const bool guest = gp != nullptr;
    const std::wstring& in = guest ? gp->auto_in : r.auto_in;
    const std::wstring& out = guest ? gp->auto_out : r.auto_out;
    char name[32];
    std::snprintf(name, sizeof(name), "%04u", guest ? ++gp->seq : ++r.seq);
    const std::wstring base = te::Widen(name);
    const std::wstring done = out + L"\\" + base + L".done";
    if (!te::WriteFileAtomic(in + L"\\" + base + L".tmp", cmd + "\n") ||
        !MoveFileExW((in + L"\\" + base + L".tmp").c_str(), (in + L"\\" + base + L".cmd").c_str(), MOVEFILE_REPLACE_EXISTING)) {
        *detail = "could not write the command file";
        return false;
    }
    if (cmd.rfind("quit", 0) == 0) (guest ? gp->quit_sent : r.quit_sent) = true;
    const ULONGLONG end = GetTickCount64() + te::AckTimeoutSeconds(cmd) * 1000ull;
    bool last_look = false;
    while (GetTickCount64() < end || last_look) {
        std::string text;
        if (te::ReadFileBytes(done, &text)) {
            std::vector<std::string> lines;
            std::size_t at = 0;
            while (at < text.size()) {
                std::size_t nl = text.find('\n', at);
                if (nl == std::string::npos) nl = text.size();
                lines.push_back(text.substr(at, nl - at));
                at = nl + 1;
            }
            *detail = lines.size() >= 3 ? lines[2] : text;
            return !lines.empty() && lines[0] == "ok";
        }
        if (last_look) break;
        if (!Watch(r, 100)) {
            // The ack may have been written just before the process ended (quit).
            if (r.end_reason == "the game exited") {
                last_look = true;
                continue;
            }
            *detail = "no answer: " + r.end_reason;
            return false;
        }
    }
    if (last_look) {
        *detail = "no answer: " + r.end_reason;
        return false;
    }
    *detail = "no answer within " + std::to_string(te::AckTimeoutSeconds(cmd)) + " s";
    return false;
}

bool LogMatches(Run& r, const std::regex& re, std::string* line_out, int target = 0, unsigned long long from = 0) {
    std::string text;
    const Guest* gp = GuestFor(r, target);
    if (!te::ReadFileBytes(target == 4 ? r.fakes_log : gp ? gp->log_path : r.log_path, &text)) return false;
    std::size_t at = from <= text.size() ? static_cast<std::size_t>(from) : 0;  // a shorter log (rotated): all of it
    if (at > 0 && text[at - 1] != '\n') {  // the offset fell inside a line: from the next one
        const std::size_t nl = text.find('\n', at);
        at = nl == std::string::npos ? text.size() : nl + 1;
    }
    while (at < text.size()) {
        std::size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (std::regex_search(line, re)) {
            *line_out = line;
            return true;
        }
    }
    return false;
}

// <run>\progress.jsonl: one JSON object a line, appended (never replaced: a reader may hold the file open). Events: "plan" (the
// step count), "step" (each step's result, with its index), "hold" (a held session's steps), "end" (the verdict). For a task UI
// (tools/devdash); supervisor.log stays the full record.
void Progress(const Run& r, const std::string& json) {
    HANDLE f = CreateFileW((r.run + L"\\progress.jsonl").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    char t[64];
    std::snprintf(t, sizeof(t), "{\"t\":%.3f,", static_cast<double>(GetTickCount64() - g_t0) / 1000.0);
    const std::string line = t + json.substr(1) + "\n";
    DWORD w = 0;
    WriteFile(f, line.data(), static_cast<DWORD>(line.size()), &w, nullptr);
    CloseHandle(f);
}

std::string LastLines(const std::string& text, std::size_t n);

// A failed step: <run>\fail-context.txt gets the step, the last 30 lines of each game's log and the mod's status.txt (appended).
void FailContext(const Run& r, const te::Step& s, const char* what, const std::string& detail) {
    std::string c = "==== step line " + std::to_string(s.line) + (s.optional ? " (optional)" : "") + ": " + what + "\n" + detail + "\n";
    for (int g = 0; g < (r.g.on ? 2 : 1); ++g) {
        std::string log, status;
        te::ReadFileBytes(g ? r.g.log_path : r.log_path, &log);
        te::ReadFileBytes((g ? r.g.auto_out : r.auto_out) + L"\\status.txt", &status);
        c += std::string("---- ") + (g ? "guest" : "game") + " log, last 30 lines\n" + LastLines(log, 30);
        c += std::string("---- ") + (g ? "guest" : "game") + " status.txt\n" + status + "\n";
    }
    HANDLE f = CreateFileW((r.run + L"\\fail-context.txt").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(f, c.data(), static_cast<DWORD>(c.size()), &w, nullptr);
    CloseHandle(f);
}

void Record(Run& r, const te::Step& s, const char* what, bool ok, const std::string& detail, ULONGLONG t0) {
    const double secs = static_cast<double>(GetTickCount64() - t0) / 1000.0;
    Out("step line %d %s%s -> %s (%.1f s): %s", s.line, s.optional ? "?" : "", what, ok ? "ok" : "FAIL", secs, detail.c_str());
    char head[160];
    std::snprintf(head, sizeof(head), "{\"line\":%d,\"optional\":%s,\"ok\":%s,\"seconds\":%.1f,", s.line, s.optional ? "true" : "false",
                  ok ? "true" : "false", secs);
    r.results.push_back(std::string(head) + "\"step\":\"" + te::JsonEscape(what) + "\",\"detail\":\"" + te::JsonEscape(detail) + "\"}");
    if (!ok) ++r.failures;
    char idx[96];
    std::snprintf(idx, sizeof(idx), "{\"event\":\"step\",\"index\":%zu,\"total\":%zu,", ++r.step_index, r.step_total);
    Progress(r, std::string(idx) + r.results.back().substr(1));
    if (!ok) FailContext(r, s, what, detail);
}

// "textures ..." (docs/hidden-testing.md "Fragile's textures"): the run's own textures folder <run>\textures. "extract":
// the launcher's own extractor (StrandedTogether.exe --extract-textures, next to this supervisor) reads the game's archives
// read-only into it; "pattern <name> <folder>": st_textool paints a bold generated pattern (no game data) over that folder's
// editable pictures; "copy <folder>\<picture> from <file>": st_textool copies a picture file (read only) under that name.
// All hidden (no window), their output in <run>\textures-<n>.log. The folder is the run's only.
// "extract-start" leaves the extraction running in the background (the launcher's automatic one while a game runs);
// "extract-wait" waits for it and reports it like "extract". The run's end waits for one still running before the
// folder is deleted.
HANDLE g_tex_bg = nullptr;
std::wstring g_tex_bg_log;

std::string LastLineOf(const std::wstring& log) {
    std::string text;
    te::ReadFileBytes(log, &text);
    std::string last;
    for (std::size_t p = 0; p < text.size();) {
        const std::size_t e = text.find('\n', p);
        std::string l = text.substr(p, e == std::string::npos ? std::string::npos : e - p);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty()) last = l;
        if (e == std::string::npos) break;
        p = e + 1;
    }
    return last;
}

bool WaitBackgroundExtract(DWORD ms, std::string* detail) {
    if (!g_tex_bg) {
        if (detail) *detail = "no background extraction";
        return false;
    }
    const DWORD w = WaitForSingleObject(g_tex_bg, ms);
    DWORD code = 1;
    if (w == WAIT_OBJECT_0) GetExitCodeProcess(g_tex_bg, &code);
    else TerminateProcess(g_tex_bg, 1);
    CloseHandle(g_tex_bg);
    g_tex_bg = nullptr;
    if (detail) *detail = "extract-wait: exit " + std::to_string(code) + (w == WAIT_OBJECT_0 ? "" : " (TIMEOUT)") + "; " + LastLineOf(g_tex_bg_log);
    return w == WAIT_OBJECT_0 && code == 0;
}

bool TexturesCommand(Run& r, const std::string& cmd, std::string* detail) {
    if (cmd == "extract-wait") return WaitBackgroundExtract(240000, detail);
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring dir = self;
    dir = dir.substr(0, dir.find_last_of(L'\\'));
    const std::wstring tex = r.run + L"\\textures";
    const std::wstring runs = r.run.substr(0, r.run.find_last_of(L'\\'));
    std::wstring exe, args;
    if (cmd == "extract" || cmd == "extract-start") {
        if (g_tex_bg) {
            *detail = "an extraction already runs in the background";
            return false;
        }
        exe = dir + L"\\StrandedTogether.exe";
        args = L"\"" + exe + L"\" --extract-textures --no-previews --out \"" + tex + L"\" --game-dir \"" + r.game + L"\" --allow-out-under \"" + runs + L"\"";
    } else if (cmd.rfind("pattern ", 0) == 0) {
        const std::string rest = cmd.substr(8);
        const std::size_t sp = rest.find(' ');
        exe = dir + L"\\st_textool.exe";
        args = L"\"" + exe + L"\" pattern --dir \"" + tex + L"\" --name " + te::Widen(rest.substr(0, sp)) + L" --folder \"" + te::Widen(rest.substr(sp + 1)) +
               L"\"";
    } else if (cmd == "v024") {
        // round 8: the folder as v0.24's extractor left it (copies of her Original in every colour folder, extract 1)
        exe = dir + L"\\st_textool.exe";
        args = L"\"" + exe + L"\" v024 --dir \"" + tex + L"\"";
    } else if (cmd == "gen1") {
        // round 9: 15 Silver / 16 Gold as round 8's extractor left them (generator 1's satin metal, extract 2)
        exe = dir + L"\\st_textool.exe";
        args = L"\"" + exe + L"\" gen1 --dir \"" + tex + L"\"";
    } else if (cmd.rfind("reset ", 0) == 0) {
        // round 8: a colour folder's three Suit pictures deleted (checked by ParseScenario: a colour folder name)
        exe = dir + L"\\st_textool.exe";
        args = L"\"" + exe + L"\" reset --dir \"" + tex + L"\" --folder \"" + te::Widen(cmd.substr(6)) + L"\"";
    } else if (cmd.rfind("copy ", 0) == 0) {
        // "copy <NN folder>\<picture>.png from <file>" (checked by ParseScenario): st_textool copies the file's bytes there
        const std::string rest = cmd.substr(5);
        const std::size_t at = rest.find(".png from ");
        if (at == std::string::npos) {
            *detail = "bad textures copy command";
            return false;
        }
        exe = dir + L"\\st_textool.exe";
        args = L"\"" + exe + L"\" copy --dir \"" + tex + L"\" --to \"" + te::Widen(rest.substr(0, at + 4)) + L"\" --from \"" + te::Widen(rest.substr(at + 10)) +
               L"\"";
    } else {
        *detail = "unknown textures command";
        return false;
    }
    static int n = 0;
    const std::wstring log = r.run + L"\\textures-" + std::to_wstring(++n) + L".log";
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    const HANDLE out = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = out;
    si.hStdError = out;
    PROCESS_INFORMATION pi{};
    std::wstring cmdline = args;
    const BOOL ok = CreateProcessW(exe.c_str(), cmdline.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi);
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    if (!ok) {
        *detail = "could not start " + te::Narrow(exe) + " (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (cmd == "extract-start") {
        CloseHandle(pi.hThread);
        g_tex_bg = pi.hProcess;
        g_tex_bg_log = log;
        *detail = "extract-start: pid " + std::to_string(pi.dwProcessId) + " runs in the background";
        return true;
    }
    const DWORD w = WaitForSingleObject(pi.hProcess, 240000);
    DWORD code = 1;
    if (w == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::string text;
    te::ReadFileBytes(log, &text);
    std::string last;
    for (std::size_t p = 0; p < text.size();) {
        const std::size_t e = text.find('\n', p);
        std::string l = text.substr(p, e == std::string::npos ? std::string::npos : e - p);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty()) last = l;
        if (e == std::string::npos) break;
        p = e + 1;
    }
    *detail = cmd + ": exit " + std::to_string(code) + (w == WAIT_OBJECT_0 ? "" : " (TIMEOUT)") + "; " + last;
    return w == WAIT_OBJECT_0 && code == 0;
}

bool WaitSavesEvidence(Run& r, std::string* detail, int target = 0);

// ---- the fake guests ("fakes <n>"): st_fakepeer from this program's own folder, in the run's job like the games. They learn the
// host's port and secret from the session.ini he was deployed with (its copy in the run folder), never from a command line.
bool StartFakes(Run& r, unsigned want, std::string* detail) {
    unsigned have = 0;
    for (const FakePeer& f : r.fakes) have += f.count;
    if (have >= r.scenario.fakes) return *detail = "all " + std::to_string(have) + " fakes have been started", false;
    FakePeer f;
    f.first = have + 1;
    f.count = want ? want : r.scenario.fakes - have;
    if (have + f.count > r.scenario.fakes) return *detail = "only " + std::to_string(r.scenario.fakes - have) + " fakes are left", false;
    // Places are given in the order they come: the real guests first.
    const ULONGLONG t0 = GetTickCount64();
    std::string line;
    for (int g = 1; g <= 2; ++g) {
        if (!(g == 1 ? r.g.on : r.g2.on)) continue;
        const std::regex re(g == 1 ? "\\[link\\] CONNECTED" : "\\[link\\] guest 2 CONNECTED");
        while (!LogMatches(r, re, &line))
            if (GetTickCount64() - t0 > 120000 || !Watch(r, 250)) return *detail = "guest " + std::to_string(g) + "'s game is not linked to the host's", false;
    }
    std::wstring self(1024, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    const std::wstring dir = self.substr(0, self.find_last_of(L'\\'));
    f.control = r.run + L"\\fakes-" + std::to_wstring(r.fakes.size() + 1) + L"-control.txt";
    if (!te::WriteFileAtomic(f.control, "")) return *detail = "no control file", false;
    std::wstring args = L"--host-ini \"" + r.run + L"\\session-host-deployed.ini\" --control \"" + f.control + L"\" --count " + std::to_wstring(f.count) + L" --first " +
                        std::to_wstring(f.first) + L" --of " + std::to_wstring(r.scenario.fakes) + L" --report";
    for (const std::string& a : r.scenario.fakes_args) args += L" \"" + te::Widen(a) + L"\"";
    if (!Launch(r.o, dir + L"\\st_fakepeer.exe", args, r.run, false, r.fakes_log, {}, &f.process, &f.pid, true)) return *detail = "st_fakepeer.exe could not be started", false;
    r.fakes.push_back(f);
    *detail = "fake guests " + std::to_string(f.first) + " to " + std::to_string(f.first + f.count - 1) + " of " + std::to_string(r.scenario.fakes) + " started (pid " +
              std::to_string(f.pid) + ", output fakes.log)";
    return true;
}

void TellFakes(const FakePeer& f, const std::string& line) {
    // Behind what is there: the tool reads on from where it was.
    const HANDLE h = CreateFileW(f.control.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD n = 0;
    WriteFile(h, line.data(), static_cast<DWORD>(line.size()), &n, nullptr);
    WriteFile(h, "\n", 1, &n, nullptr);
    CloseHandle(h);
}

// They say goodbye and end; one that does not within 5 s is ended (this run's own process, by its handle).
void StopFakes(Run& r, std::string* detail) {
    unsigned n = 0, forced = 0;
    for (FakePeer& f : r.fakes)
        if (f.process && !f.ended && !f.quit_sent) f.quit_sent = true, TellFakes(f, "quit"), ++n;
    for (FakePeer& f : r.fakes) {
        if (!f.process || f.ended) continue;
        if (WaitForSingleObject(f.process, 5000) == WAIT_TIMEOUT) TerminateProcess(f.process, 1), WaitForSingleObject(f.process, 2000), ++forced;
        f.ended = true;
    }
    *detail = std::to_string(n) + " fakes process(es) ended" + (forced ? ", " + std::to_string(forced) + " by force" : "");
}

// An action for one fake (who) or all of them: done when each has said so.
bool FakesDo(Run& r, const te::Step& s, std::string* detail) {
    unsigned want = 0;
    const unsigned long long from = FileSize(r.fakes_log);
    for (FakePeer& f : r.fakes) {
        if (f.ended || f.quit_sent || (s.count && (s.count < f.first || s.count >= f.first + f.count))) continue;
        want += s.count ? 1 : f.count;
        TellFakes(f, s.text);
    }
    if (!want) return *detail = "no such fake is running", false;
    const ULONGLONG end = GetTickCount64() + 5000;
    for (;;) {
        std::string text;
        te::ReadFileBytes(r.fakes_log, &text);
        unsigned done = 0, not_done = 0;
        for (std::size_t at = from < text.size() ? static_cast<std::size_t>(from) : text.size(); (at = text.find("] " + s.text + " -> ", at)) != std::string::npos;) {
            at += s.text.size() + 6;
            const std::string l = text.substr(at, text.find_first_of("\r\n", at) - at);
            (l.rfind("done", 0) == 0 ? done : not_done) += 1;
            if (detail->size() < 400) *detail += (detail->empty() ? "" : " | ") + l;
        }
        if (done + not_done >= want) return not_done == 0;
        detail->clear();
        if (GetTickCount64() >= end || !Watch(r, 100)) return *detail = std::to_string(done + not_done) + " of " + std::to_string(want) + " fakes answered", false;
    }
}
// Round 50 (r14, "@guest relaunch"): the guest's cold start. After her own quit ("@guest quit"): her exit (90 s at most, else
// her process alone is ended), then her game again with the same folder, environment and automation channel (a new process:
// nothing of the first one's memory), and its save redirect confirmed as at the run's start (else it is ended and the step fails).
bool RelaunchGuest(Run& r, std::string* detail) {
    if (!r.g.on || !r.g.process) return *detail = "no guest game in this run", false;
    if (!r.g.quit_sent) return *detail = "send '@guest quit' first (a relaunch follows her own quit)", false;
    const ULONGLONG t0 = GetTickCount64();
    while (OneGuestAlive(r.g) && GetTickCount64() - t0 < 90000)
        if (!Watch(r, 200)) return *detail = "the run ended while her game quit: " + r.end_reason, false;
    bool ended = false;
    if (OneGuestAlive(r.g)) {
        TerminateProcess(r.g.process, 0x53540099u);
        WaitForSingleObject(r.g.process, 10000);
        ended = true;
    }
    DWORD code = 0;
    GetExitCodeProcess(r.g.process, &code);
    const double quit_s = static_cast<double>(GetTickCount64() - t0) / 1000.0;
    CloseHandle(r.g.process);
    r.g.process = nullptr;
    r.g.pid = 0;
    // the first process's markers: the new one writes its own
    DeleteFileW((r.g.dir + L"\\automation\\saves-redirect.txt").c_str());
    DeleteFileW((r.g.auto_out + L"\\ready.txt").c_str());
    if (!Watch(r, 2000)) return *detail = "the run ended before her game started again: " + r.end_reason, false;
    // her session.ini again (the mod takes it at its start: one_shot), as the run deployed it
    if (r.g.ini_text.empty() || !te::WriteFileAtomic(r.g.dir + L"\\session.ini", r.g.ini_text))
        return *detail = "her session.ini could not be written again", false;
    if (!Launch(r.o, r.game + L"\\ds.exe", L"", r.game, true, r.args.game_stdout ? r.run + L"\\guest-stdout-2.txt" : std::wstring(),
                {L"ST_INSTANCE_DIR=automation\\guest"}, &r.g.process, &r.g.pid)) {
        r.g.quit_sent = true;  // no guest any more: the rest of the run fails on its own steps
        return *detail = "her game could not be started again", false;
    }
    r.g.quit_sent = false;
    std::string ev;
    if (!WaitSavesEvidence(r, &ev, 1)) {
        r.g.quit_sent = true;
        TerminateProcess(r.g.process, 0x53540098u);
        return *detail = "her new game's saves redirect NOT confirmed (ended): " + ev, false;
    }
    r.log_cur[1] = 0;  // her log started over (the first one is stranded_together.prev.log)
    char head[200];
    std::snprintf(head, sizeof(head), "her game %s (exit 0x%08lX after %.1f s) and started again (pid %lu): saves redirect CONFIRMED -- ",
                  ended ? "did not quit in 90 s and was ended" : "quit", static_cast<unsigned long>(code), quit_s, static_cast<unsigned long>(r.g.pid));
    *detail = head + ev;
    Out("guest relaunch: %s", detail->c_str());
    return !ended;
}

// Runs one step (recorded). Returns its ok.
bool RunStep(Run& r, const te::Step& s) {
        // waitnew: the logs' sizes when the previous step started
        r.log_prev[0] = r.log_cur[0], r.log_prev[1] = r.log_cur[1], r.log_prev[2] = r.log_cur[2];
        r.log_cur[0] = FileSize(r.log_path);
        r.log_cur[1] = r.g.on ? FileSize(r.g.log_path) : 0;
        r.log_cur[2] = r.g2.on ? FileSize(r.g2.log_path) : 0;
        r.log_prev[3] = r.log_cur[3], r.log_cur[3] = FileSize(r.fakes_log);
        const ULONGLONG t0 = GetTickCount64();
        bool ok = false;
        std::string detail, what;
        switch (s.kind) {
            case te::StepKind::textures:
                what = "textures " + s.text;
                ok = TexturesCommand(r, s.text, &detail);
                break;
            case te::StepKind::relaunch:
                what = "@guest relaunch";
                ok = RelaunchGuest(r, &detail);
                break;
            case te::StepKind::fakes_start:
                what = "fakes start" + (s.count ? " " + std::to_string(s.count) : std::string());
                ok = StartFakes(r, s.count, &detail);
                break;
            case te::StepKind::fakes_stop:
                what = "fakes stop";
                StopFakes(r, &detail);
                ok = true;
                break;
            case te::StepKind::fakes_do:
                what = "@fakes " + s.text;
                ok = FakesDo(r, s, &detail);
                break;
            case te::StepKind::note:
                what = "note " + s.text;
                ok = true;
                detail = s.text;
                break;
            case te::StepKind::sleep:
                what = "sleep " + std::to_string(s.ms);
                ok = Watch(r, s.ms);
                detail = ok ? "slept" : r.end_reason;
                break;
            case te::StepKind::waitready: {
                what = std::string(TargetPrefix(s.target)) + "waitready " + std::to_string(s.seconds);
                const ULONGLONG end = t0 + s.seconds * 1000ull;
                const auto ready_now = [&]() {
                    if (s.target == 3) return !r.g2.on || te::FileExists(r.g2.auto_out + L"\\ready.txt");
                    const bool host = s.target == 1 || te::FileExists(r.auto_out + L"\\ready.txt");
                    const bool guest = s.target == 0 || !r.g.on || te::FileExists(r.g.auto_out + L"\\ready.txt");
                    return host && guest;
                };
                while (!(ok = ready_now()) && GetTickCount64() < end && Watch(r, 200)) {
                }
                std::string ready;
                te::ReadFileBytes((s.target == 1 ? r.g.auto_out : s.target == 3 ? r.g2.auto_out : r.auto_out) + L"\\ready.txt", &ready);
                for (char& c : ready)
                    if (c == '\n') c = ' ';
                detail = ok ? "automation channel up: " + ready : (r.end_reason.empty() ? "no ready.txt" : r.end_reason);
                break;
            }
            case te::StepKind::waitlog: {
                what = std::string(TargetPrefix(s.target)) + "waitlog " + std::to_string(s.seconds) + " " + s.text;
                const std::regex re(s.text);
                const ULONGLONG end = t0 + s.seconds * 1000ull;
                while (!(ok = LogMatches(r, re, &detail, s.target)) && GetTickCount64() < end && Watch(r, 500)) {
                }
                if (!ok) detail = r.end_reason.empty() || Alive(r.o) ? "no matching log line" : r.end_reason;
                break;
            }
            case te::StepKind::waitnew: {
                // Only lines written since the previous step started (an action's own lines count, older matches never do).
                what = std::string(TargetPrefix(s.target)) + "waitnew " + std::to_string(s.seconds) + " " + s.text;
                const std::regex re(s.text);
                const unsigned long long from = r.log_prev[LogIndex(s.target)];
                const ULONGLONG end = t0 + s.seconds * 1000ull;
                while (!(ok = LogMatches(r, re, &detail, s.target, from)) && GetTickCount64() < end && Watch(r, 300)) {
                }
                if (!ok) detail = r.end_reason.empty() || Alive(r.o) ? "no matching NEW log line (since the previous step started)" : r.end_reason;
                break;
            }
            case te::StepKind::nolog: {
                // The whole log so far, once: a line that must never have been written.
                what = std::string(TargetPrefix(s.target)) + "nolog " + s.text;
                std::string line;
                ok = !LogMatches(r, std::regex(s.text), &line, s.target);
                detail = ok ? "no matching log line" : "found: " + line;
                break;
            }
            case te::StepKind::until: {
                what = std::string(TargetPrefix(s.target)) + (s.fresh ? "untilnew " : "until ") + s.text + " => " + s.command;
                const std::regex re(s.text);
                const ULONGLONG end = t0 + s.seconds * 1000ull;
                // untilnew: only lines written since this step started (an older match never ends it)
                const unsigned long long from = s.fresh ? r.log_cur[LogIndex(s.target)] : 0;
                unsigned sent = 0;
                while (!(ok = LogMatches(r, re, &detail, s.target, from)) && GetTickCount64() < end) {
                    std::string d;
                    const bool sent_ok = ModCommand(r, s.command, &d, s.target);
                    ++sent;
                    if (!sent_ok) {
                        // A refused command can itself write the awaited line (round 39: "refused by the guest lock"):
                        // look once more before failing.
                        if ((ok = LogMatches(r, re, &detail, s.target, from)) || !Watch(r, 300) ||
                            (ok = LogMatches(r, re, &detail, s.target, from))) break;
                        detail = "command failed: " + d;
                        break;
                    }
                    if (!Watch(r, s.ms)) break;
                }
                if (ok) detail = "after " + std::to_string(sent) + " x '" + s.command + "': " + detail;
                else if (detail.empty()) detail = "no match after " + std::to_string(sent) + " x '" + s.command + "'" +
                                                  (r.end_reason.empty() ? "" : " (" + r.end_reason + ")");
                break;
            }
            case te::StepKind::mod:
                if (s.target == 2) {
                    what = "@both " + s.text;
                    std::string d1, d2;
                    const bool ok1 = ModCommand(r, s.text, &d1, 0);
                    const bool ok2 = ModCommand(r, s.text, &d2, 1);
                    ok = ok1 && ok2;
                    detail = "host: " + d1 + " | guest: " + d2;
                } else {
                    what = std::string(TargetPrefix(s.target)) + s.text;
                    ok = ModCommand(r, s.text, &detail, s.target);
                }
                break;
        }
        Record(r, s, what.c_str(), ok, detail, t0);
        return ok;
}

// Whether the run goes on after a step. False = stop (a required step failed, a game ended, the time is up).
bool GoOn(Run& r, const te::Step& s, bool ok) {
    if (!ok && (!Alive(r.o) || !GuestAlive(r))) return false;
    if (!ok && !r.end_reason.empty() && r.end_reason != "the game exited") return false;
    if (!ok && !s.optional) return false;
    if (Expired(r)) {
        r.end_reason = "run timeout";
        return false;
    }
    return true;
}

// Runs the scenario. False = a required step failed (or the run ended).
bool RunSteps(Run& r) {
    r.step_total = r.scenario.steps.size();
    Progress(r, "{\"event\":\"plan\",\"total\":" + std::to_string(r.step_total) + ",\"role\":\"" + r.scenario.role + "\",\"quickstart\":\"" +
                    te::JsonEscape(r.scenario.quickstart) + "\"}");
    for (const te::Step& s : r.scenario.steps)
        if (!GoOn(r, s, RunStep(r, s))) return false;
    return true;
}

// ---- held sessions (--hold): after the scenario, step files from <run>\inbox until "end" (docs/hidden-testing.md "Held sessions").
// Every rule of a run holds: the same time limit (the steps' share of the run's lifetime cap), the same safety checks (Watch), the same end
// (final screenshot, quit, restore). The client's heartbeat: <run>\inbox\alive touched at least every 60 s (Send-TestStep.ps1 does).
constexpr ULONGLONG kHoldHeartbeatMs = 60000;

ULONGLONG FileAgeMs(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return ~0ull;
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const auto t = [](const FILETIME& f) { return (static_cast<ULONGLONG>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    const ULONGLONG m = t(a.ftLastWriteTime), n = t(now);
    return n > m ? (n - m) / 10000 : 0;
}

void Hold(Run& r) {
    const std::wstring inbox = r.run + L"\\inbox", outbox = r.run + L"\\outbox";
    te::EnsureDir(inbox);
    te::EnsureDir(outbox);
    const ULONGLONG since = GetTickCount64();
    te::WriteFileAtomic(r.run + L"\\session-ready.txt", "ready\n" + te::IsoNow() + "\n");
    Out("held session: taking steps from %s (\"end\" ends it; time left %.0f s; heartbeat inbox\\alive, %llu s)", te::Narrow(inbox).c_str(),
        static_cast<double>(r.deadline - GetTickCount64()) / 1000.0, kHoldHeartbeatMs / 1000);
    Progress(r, "{\"event\":\"hold\",\"state\":\"ready\"}");
    for (;;) {
        if (!Watch(r, 250)) {
            Out("held session: ends (%s)", r.end_reason.c_str());
            return;
        }
        const ULONGLONG alive_age = FileAgeMs(inbox + L"\\alive");
        if ((alive_age == ~0ull ? GetTickCount64() - since : alive_age) > kHoldHeartbeatMs) {
            r.end_reason = "held session: no client heartbeat (inbox\\alive) for 60 s";
            Out("%s", r.end_reason.c_str());
            return;
        }
        std::vector<std::wstring> files;
        for (const std::wstring& n : te::ListFiles(inbox, false))
            if (n.size() > 4 && n.substr(n.size() - 4) == L".txt") files.push_back(n);
        for (const std::wstring& n : files) {
            std::string text;
            const std::wstring path = inbox + L"\\" + n;
            if (!te::ReadFileBytes(path, &text)) continue;
            DeleteFileW(path.c_str());
            const std::wstring base = n.substr(0, n.size() - 4);
            std::string trimmed = text;
            while (!trimmed.empty() && (trimmed.back() == '\n' || trimmed.back() == '\r' || trimmed.back() == ' ')) trimmed.pop_back();
            if (trimmed == "end") {
                te::WriteFileAtomic(outbox + L"\\" + base + L".json", "{\"ok\":true,\"end\":true}\n");
                Out("held session: \"end\" from the client");
                Progress(r, "{\"event\":\"hold\",\"state\":\"end\"}");
                return;
            }
            // The steps parse as a scenario of the run's role; nothing that changes the run's set-up.
            te::Scenario sc;
            std::string err;
            const bool parsed = te::ParseScenario(text, &sc, &err, &r.places, &r.scenario);
            if (parsed && (!sc.quickstart.empty() || !sc.ini.empty() || !sc.host_ini.empty() || !sc.guest_ini.empty() || !sc.launcher_ini.empty() ||
                           sc.low_graphics || sc.guest_unredirected || sc.players_line || sc.fakes_line || sc.timeout_s != te::kDefaultRunSeconds))
                err = "a held session's steps cannot set start / ini / graphics / timeout / launcherini / guest / players / fakes <n> (the run is set up already)";
            if (!parsed || !err.empty()) {
                Out("held session %s: REFUSED: %s", te::Narrow(base).c_str(), err.c_str());
                te::WriteFileAtomic(outbox + L"\\" + base + L".json", "{\"ok\":false,\"error\":\"" + te::JsonEscape(err) + "\",\"steps\":[]}\n");
                continue;
            }
            const std::size_t first = r.results.size();
            r.step_total += sc.steps.size();
            bool all = true;
            for (const te::Step& s : sc.steps) {
                const bool ok = RunStep(r, s);
                all = all && (ok || s.optional);
                const bool go = GoOn(r, s, ok);
                if (!go && (Expired(r) || !Alive(r.o) || !GuestAlive(r))) break;
                if (!ok && !s.optional) break;  // the rest of this file is skipped; the session goes on
            }
            std::string j = std::string("{\"ok\":") + (all ? "true" : "false") + ",\"steps\":[";
            for (std::size_t i = first; i < r.results.size(); ++i) j += (i > first ? "," : "") + r.results[i];
            j += "]}\n";
            te::WriteFileAtomic(outbox + L"\\" + base + L".json", j);
            if (Expired(r) || !Alive(r.o) || !GuestAlive(r)) {
                if (r.end_reason.empty()) r.end_reason = Expired(r) ? "run timeout" : "a game exited";
                Out("held session: ends (%s)", r.end_reason.c_str());
                return;
            }
        }
    }
}

std::string PreflightGame(Run& r) {
    if (!te::FileExists(r.game + L"\\ds.exe")) return "no ds.exe in " + te::Narrow(r.game);
    // --no-mod deploys the DLL too: it is what redirects the saves
    if (!te::FileExists(r.args.mod)) return "mod DLL not found: " + te::Narrow(r.args.mod);
    if (r.args.no_mod || r.args.sandbox_session)
        for (const te::Step& s : r.scenario.steps)
            if (s.kind == te::StepKind::mod || s.kind == te::StepKind::waitready || s.kind == te::StepKind::until)
                return "--no-mod has no automation channel: the scenario may only use sleep, note, waitlog and nolog (line " + std::to_string(s.line) + ")";
    const auto running = te::FindProcesses(L"ds.exe");
    if (!running.empty()) return "ds.exe is already running (pid " + std::to_string(running[0]) + "): close it first";
    if (r.args.steam_check && te::FindProcesses(L"steam.exe").empty())
        return "Steam is not running: the game's SteamAPI_Init would fail (start Steam, log in)";
    if (te::FileExists(r.game + L"\\steam_appid.txt")) return "steam_appid.txt exists in the game folder (not ours): refusing";
    // A hidden run that was never restored leaves its automation channel folder (only a hidden run's mod creates it) or its
    // session.ini (automation=1): a backup now would record that run's DLL and files as the user's own.
    const char* const restore_hint = ": an interrupted hidden run was never restored (tools\\testenv\\Restore-TestRun.ps1 -RunDir <that run>, then try again)";
    if (te::DirExists(r.mod_dir + L"\\automation")) return te::Narrow(r.mod_dir) + "\\automation exists" + restore_hint;
    std::string ini;
    if (te::ReadFileBytes(r.mod_dir + L"\\session.ini", &ini, 1 << 20)) {
        std::size_t at = 0;
        while ((at = ini.find("automation=1", at)) != std::string::npos) {
            if (at == 0 || ini[at - 1] == '\n') return te::Narrow(r.mod_dir) + "\\session.ini has automation=1" + restore_hint;
            ++at;
        }
    }
    return {};
}

std::wstring EnvW(const wchar_t* name) {
    wchar_t buf[4096] = {};
    const DWORD n = GetEnvironmentVariableW(name, buf, 4096);
    return n > 0 && n < 4096 ? std::wstring(buf, n) : std::wstring();
}

// The save tree ds.exe uses (docs/hidden-testing.md "Saves"): its "user:" device is
// getenv("USERPROFILE") + "AppData\Local\KojimaProductions\DeathStrandingDC\<id>\"; Steam's
// AutoCloud root is %LOCALAPPDATA%\KojimaProductions. Both must be the same folder.
std::wstring DefaultSaveRoot(std::string* why) {
    const std::wstring local = EnvW(L"LOCALAPPDATA"), profile = EnvW(L"USERPROFILE");
    if (local.empty() || profile.empty()) {
        *why = "LOCALAPPDATA or USERPROFILE is not set: cannot locate the saves";
        return {};
    }
    const std::wstring a = te::FullPath(local + L"\\KojimaProductions"), b = te::FullPath(profile + L"\\AppData\\Local\\KojimaProductions");
    if (_wcsicmp(a.c_str(), b.c_str()) != 0) {
        *why = "%LOCALAPPDATA%\\KojimaProductions and %USERPROFILE%\\AppData\\Local\\KojimaProductions differ (" + te::Narrow(a) + " / " +
               te::Narrow(b) + "): refusing";
        return {};
    }
    return a;
}

std::wstring CloudLogPath() {
    const std::wstring steam = SteamPath();
    return steam.empty() ? std::wstring() : te::FullPath(steam + L"\\logs\\cloud_log.txt");
}

unsigned long long FileSize(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return 0;
    return (static_cast<unsigned long long>(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
}

std::string TailFrom(const std::wstring& path, unsigned long long offset) {
    std::string all;
    if (!te::ReadFileBytes(path, &all, 256ull << 20)) return {};
    return offset <= all.size() ? all.substr(static_cast<std::size_t>(offset)) : all;  // rotated: all of it
}

std::string LastLines(const std::string& text, std::size_t n) {
    std::vector<std::string> lines;
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string l = text.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty()) lines.push_back(l);
        at = nl + 1;
    }
    std::string out;
    for (std::size_t i = lines.size() > n ? lines.size() - n : 0; i < lines.size(); ++i) out += lines[i] + "\n";
    return out;
}

std::string JsonList(const std::vector<std::string>& v) {
    std::string j = "[";
    for (std::size_t i = 0; i < v.size(); ++i) j += (i ? ",\"" : "\"") + te::JsonEscape(v[i]) + "\"";
    return j + "]";
}

// The mod's DllMain marker (automation\saves-redirect.txt, written before ds.exe's own
// code runs) within 10 s, then its "[auto] saves=redirected" log line within 30 s.
// Anything else ends the run before a scenario step can make the game load a save.
bool WaitSavesEvidence(Run& r, std::string* detail, int target) {
    const std::wstring& dir = target == 1 ? r.g.dir : target == 3 ? r.g2.dir : r.mod_dir;
    const bool sb = r.args.sandbox_session;
    const std::wstring active = sb ? dir + L"\\sandbox-active.txt" : dir + L"\\automation\\saves-redirect.txt";
    const std::wstring refused = sb ? dir + L"\\sandbox-refused.txt" : dir + L"\\automation\\saves-redirect-failed.txt";
    const ULONGLONG t0 = GetTickCount64();
    const auto refused_text = [&]() {
        std::string t;
        te::ReadFileBytes(refused, &t);
        for (char& c : t)
            if (c == '\n' || c == '\r') c = ' ';
        return t;
    };
    while (!te::FileExists(active)) {
        if (te::FileExists(refused)) return *detail = "the mod REFUSED: " + refused_text(), false;
        if (GetTickCount64() - t0 > 10000) return *detail = "no automation\\saves-redirect.txt within 10 s (mod not loaded?)", false;
        if (!Watch(r, 50)) {
            if (te::FileExists(refused)) return *detail = "the mod REFUSED: " + refused_text(), false;
            return *detail = "the game ended before the save redirect was confirmed (" + r.end_reason + ")", false;
        }
    }
    const double marker_s = static_cast<double>(GetTickCount64() - t0) / 1000.0;
    const std::regex re(sb ? "\\[sandbox\\] saves=redirected" : "\\[auto\\] saves=redirected");
    std::string line;
    while (!LogMatches(r, re, &line, target)) {
        if (GetTickCount64() - t0 > 30000) return *detail = "no '[auto] saves=redirected' log line within 30 s", false;
        if (!Watch(r, 100)) {
            if (LogMatches(r, re, &line, target)) break;
            return *detail = "the game ended before the redirect log line (" + r.end_reason + ")", false;
        }
    }
    char head[96];
    std::snprintf(head, sizeof(head), "marker after %.2f s; ", marker_s);
    *detail = head + line;
    return true;
}

int RunGame(Args& a) {
    Run r;
    r.args = a;
    r.run = te::FullPath(a.run_dir);
    r.game = te::FullPath(a.game_dir);
    r.args.mod = te::FullPath(a.mod);
    r.mod_dir = r.game + L"\\stranded_together";
    r.auto_in = r.mod_dir + L"\\automation\\in";
    r.auto_out = r.mod_dir + L"\\automation\\out";
    r.log_path = r.mod_dir + L"\\stranded_together.log";
    const std::wstring scratch = r.mod_dir + L"\\automation\\saves";

    // ---- preflight (nothing changed yet)
    std::string text, err;
    if (!a.places.empty()) {
        std::string ptext, perr;
        if (!te::ReadFileBytes(te::FullPath(a.places), &ptext) || !te::ParsePlaces(ptext, &r.places, &perr)) {
            Out("REFUSED: --places %s: %s", te::Narrow(a.places).c_str(), perr.empty() ? "unreadable" : perr.c_str());
            return 2;
        }
    }
    if (a.hold && (a.no_mod || a.sandbox_session)) {
        Out("REFUSED: --hold needs the automation channel (not with --no-mod / --sandbox-session)");
        return 2;
    }
    if (!te::ReadFileBytes(te::FullPath(a.scenario), &text) || !te::ParseScenario(text, &r.scenario, &err, &r.places)) {
        Out("REFUSED: scenario %s: %s", te::Narrow(a.scenario).c_str(), err.empty() ? "unreadable" : err.c_str());
        return 2;
    }
    te::WriteFileAtomic(r.run + L"\\scenario.txt", text);
    // launcherini: the launcher's own two files (read now; the run refuses before anything changes when they are missing)
    std::string launcher_host_ini, launcher_guest_ini, launcher_guest2_ini;
    if (r.scenario.launcher_ini.empty() != a.launcher_ini.empty()) {
        Out("REFUSED: %s", a.launcher_ini.empty() ? "the scenario says 'launcherini': run it with --launcher-ini <dir> (Start-TestRun.ps1 does this itself)"
                                                  : "--launcher-ini given but the scenario has no 'launcherini' line");
        return 2;
    }
    if (!a.launcher_ini.empty()) {
        const std::wstring d = te::FullPath(a.launcher_ini);
        if (!te::ReadFileBytes(d + L"\\host.ini", &launcher_host_ini) || !te::ReadFileBytes(d + L"\\guest.ini", &launcher_guest_ini)) {
            Out("REFUSED: --launcher-ini %s: host.ini / guest.ini unreadable", te::Narrow(d).c_str());
            return 2;
        }
        if (a.sandbox_session || a.no_mod) {
            Out("REFUSED: --launcher-ini does not go with --sandbox-session / --no-mod");
            return 2;
        }
        if (r.scenario.RealGames() == 3 && !te::ReadFileBytes(d + L"\\guest2.ini", &launcher_guest2_ini)) {
            Out("REFUSED: a third game: --launcher-ini %s has no guest2.ini (StrandedTogether.exe --write-session local-test --second-guest)",
                te::Narrow(d).c_str());
            return 2;
        }
        // The launcher's host-save guest folder has no save slot (SeedSessionGuest): the same for the guest's scratch.
        if (r.scenario.RealGames() >= 2 && launcher_guest_ini.find("\nhost_save=1") != std::string::npos && !a.guest_profile_only) {
            a.guest_profile_only = true;
            Out("--launcher-ini: the guest's file has host_save=1: guest seed profile-only (as the launcher's local-guest folder)");
        }
    }
    const unsigned limit = std::min(a.timeout_s, r.scenario.timeout_s);
    // role host: a second (guest) game in <mod>\automation\guest (ST_INSTANCE_DIR=automation\guest)
    r.g.on = r.scenario.role == "host" && r.scenario.RealGames() >= 2;  // not with fakes only ("players 2" + "fakes 1")
    r.fakes_log = r.run + L"\\fakes.log";
    if (r.g.on) {
        r.g.dir = r.mod_dir + L"\\automation\\guest";
        r.g.auto_in = r.g.dir + L"\\automation\\in";
        r.g.auto_out = r.g.dir + L"\\automation\\out";
        r.g.log_path = r.g.dir + L"\\stranded_together.log";
        r.g.scratch = r.g.dir + L"\\automation\\saves";
        if (a.no_mod) {
            Out("REFUSED: role host (two games) needs the full mod (--no-mod given)");
            return 2;
        }
    }
    // players 3 (more than two players, stage 0): a third game in <mod>\automation\guest2 (ST_INSTANCE_DIR=automation\guest2)
    r.g2.on = r.g.on && r.scenario.RealGames() == 3;
    if (r.g2.on) {
        r.g2.dir = r.mod_dir + L"\\automation\\guest2";
        r.g2.auto_in = r.g2.dir + L"\\automation\\in";
        r.g2.auto_out = r.g2.dir + L"\\automation\\out";
        r.g2.log_path = r.g2.dir + L"\\stranded_together.log";
        r.g2.scratch = r.g2.dir + L"\\automation\\saves";
    }
    std::string why = PreflightGame(r);
    // --saves <dir>: an explicit save root (tests: a scratch "real" root, also handed to the
    // mod as automation_save_root). Otherwise the user's own.
    std::wstring save_root = a.saves.empty() ? std::wstring() : te::FullPath(a.saves);
    if (why.empty() && a.saves == L"none") why = "--saves none is gone: every run redirects and checks the saves";
    if (why.empty() && save_root.empty()) save_root = DefaultSaveRoot(&why);
    if (!why.empty()) {
        Out("REFUSED: %s", why.c_str());
        te::WriteFileAtomic(r.run + L"\\summary.json", "{\"mode\":\"game\",\"result\":\"refused\",\"reason\":\"" + te::JsonEscape(why) + "\"}\n");
        return 2;
    }
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\StrandedTogetherTestEnv");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        Out("REFUSED: another st_testenv_supervisor run is active");
        return 2;
    }
    // <runs>\current.txt: the newest run's folder (a task UI's pointer; a failed write is harmless)
    te::WriteFileAtomic(te::JoinPath(r.run.substr(0, r.run.find_last_of(L'\\')), L"current.txt"),
                        te::Narrow(r.run) + "\n" + te::IsoNow() + "\n" + (a.hold ? "held session\n" : "run\n"));
    Out("game %s, mod %s, scenario %s (%zu steps, role %s, steps limit %u s, game lifetime cap %u s)", te::Narrow(r.game).c_str(),
        te::Narrow(r.args.mod).c_str(), te::Narrow(a.scenario).c_str(), r.scenario.steps.size(), r.scenario.role.c_str(),
        te::StepsSeconds(limit), te::RunLifetimeSeconds(limit));

    // ---- saves: hashed and backed up BEFORE anything else changes
    if (!te::BackupSaves(save_root, r.run, &err)) {
        Out("REFUSED: saves backup: %s", err.c_str());
        if (mutex) ReleaseMutex(mutex), CloseHandle(mutex);
        return 2;
    }
    {
        std::string m;
        te::ReadFileBytes(r.run + L"\\saves-before.txt", &m);
        Out("saves %s: %zu manifest lines hashed, backed up to saves-backup (verified); saves-restore.txt written",
            te::Narrow(save_root).c_str(), static_cast<std::size_t>(std::count(m.begin(), m.end(), '\n')));
    }
    const std::wstring cloud_log = CloudLogPath();
    const unsigned long long cloud_offset = cloud_log.empty() ? 0 : FileSize(cloud_log);

    // ---- back up the game folder, then deploy (the mod, session.ini, the seeded scratch saves)
    r.error_before = te::Sha256File(r.game + L"\\error.txt");
    if (!te::BackupGameFolder(r.game, r.run, &err)) {
        Out("REFUSED: backup: %s", err.c_str());
        if (mutex) ReleaseMutex(mutex), CloseHandle(mutex);
        return 2;
    }
    Out("game folder backed up (restore.txt written before any change)");
    bool deployed = te::EnsureDir(r.mod_dir);
    te::RemoveTree(r.mod_dir + L"\\automation");
    deployed = deployed && te::EnsureDir(r.auto_in) && te::EnsureDir(r.auto_out);
    const std::wstring extra_root = a.saves.empty() ? std::wstring() : save_root;  // the mod knows the user's own root
    // --seed-saves only: another account's saves need ds.exe's save-owner check skipped
    // (automation_foreign_saves=1; the mod does it only in this supervised, redirected run).
    const bool foreign = te::WantForeignSaves(a.seed, a.no_mod);
    // --sandbox-session: the scratch copy is a launcher-style sandbox (<mod>\\sandbox\\testenv-<pid>),
    // removed when the run ends (recorded in restore.txt before it exists).
    const std::string sandbox_name = "testenv-" + std::to_string(GetCurrentProcessId());
    const std::wstring sandbox_root = r.mod_dir + L"\\sandbox\\" + te::Widen(sandbox_name);
    const std::wstring sandbox_scratch = sandbox_root + L"\\saves";
    if (a.sandbox_session) {
        std::string manifest;
        te::ReadFileBytes(r.run + L"\\restore.txt", &manifest);
        if (!te::DirExists(r.mod_dir + L"\\sandbox")) manifest += "tree\t" + te::Narrow(r.mod_dir + L"\\sandbox") + "\n";
        manifest += "tree\t" + te::Narrow(sandbox_root) + "\n";
        te::WriteFileAtomic(r.run + L"\\restore.txt", manifest);
    }
    deployed = deployed && CopyFileW(r.args.mod.c_str(), (r.game + L"\\winhttp.dll").c_str(), FALSE);
    // graphics: "graphics low" (sandbox.hpp's low-quality windowed settings.cfg) or --settings-cfg <file>
    // (an experiment): <game>\settings.cfg is redirected to automation\settings.cfg (appdir_settings=1).
    std::string settings_text;
    const bool appdir = !a.no_mod && (r.scenario.low_graphics || !a.settings_cfg.empty());
    if (appdir) {
        if (!a.settings_cfg.empty()) {
            if (!te::ReadFileBytes(te::FullPath(a.settings_cfg), &settings_text)) {
                Out("setup failed: --settings-cfg %s unreadable", te::Narrow(a.settings_cfg).c_str());
                deployed = false;
            }
        } else {
            // "graphics low <fps>": the game's own frame limit at that rate (a frame-rate test); plain "graphics low" 30;
            // launcherini without a rate: the launcher's own Local test rate (v0.23: its host.ini frame_cap, 60 by default),
            // the same text the launcher merges into each sandbox's settings.cfg (sandbox.hpp LowGraphicsSettingsCfgAt).
            unsigned fps = r.scenario.low_graphics_fps;
            const bool from_launcher = !launcher_host_ini.empty() && !r.scenario.low_graphics_fps_set;
            if (from_launcher) fps = te::LauncherIniGameFps(launcher_host_ini);
            settings_text = st::sandbox::LowGraphicsSettingsCfgAt(fps);
            Out("graphics low: the game's frame limit %u fps (%s)", st::sandbox::ClampGameFps(fps),
                from_launcher ? "the launcher's Local test rate" : r.scenario.low_graphics_fps_set ? "the scenario's" : "the hidden default");
        }
    }
    // "textures ...": the run's own textures folder, prepared before the games start (the mod reads it at the world's start)
    std::vector<std::string> tex_lines;
    if (deployed && r.scenario.textures) {
        te::EnsureDir(r.run + L"\\textures");
        for (const std::string& c : r.scenario.textures_pre) {
            std::string d;
            const bool ok = TexturesCommand(r, c, &d);
            Out("textures %s", d.c_str());
            if (!ok) {
                Out("setup failed: textures %s", c.c_str());
                deployed = false;
                break;
            }
        }
        tex_lines.push_back("textures_dir=" + te::Narrow(r.run + L"\\textures"));
        tex_lines.push_back("automation_run_dir=" + te::Narrow(r.run));
    }
    te::SessionOptions so;
    so.role = r.scenario.role;
    so.mute = a.mute;
    so.isolate = a.isolation;
    so.save_root = extra_root;
    so.foreign_saves = foreign;
    so.appdir_settings = appdir;
    if (r.scenario.low_graphics) so.frame_cap = 30;  // two games on one GPU: neither renders uncapped
    if (r.g.on) so.local_window = "left";              // the two windows side by side (as the launcher's local test)
    so.quickstart = r.scenario.quickstart;             // scenario "start": automation_quickstart=<spec> (every game)
    so.extra = r.scenario.ini;                         // scenario "ini key=value" lines (allow-listed)
    so.extra.insert(so.extra.end(), r.scenario.host_ini.begin(), r.scenario.host_ini.end());  // "@host ini": this game only
    so.extra.insert(so.extra.end(), tex_lines.begin(), tex_lines.end());                      // "textures": the run's folder
    if (r.scenario.fakes) so.extra.push_back("max_players=" + std::to_string(r.scenario.players));  // the launcher's file says 2 or 3
    // launcherini: each game's file is the launcher's, with only the save location swapped for this run's redirect
    std::string host_text = a.no_mod ? te::RedirectOnlyIniText(extra_root) : a.sandbox_session ? te::SandboxSessionIniText(sandbox_name, foreign) : te::SessionIniText(so);
    if (!launcher_host_ini.empty()) {
        std::vector<std::string> swapped;
        std::string lerr;
        if (!te::HiddenIniFromLauncher(launcher_host_ini, so, &host_text, &swapped, &lerr)) {
            Out("setup failed: --launcher-ini host.ini: %s", lerr.c_str());
            deployed = false;
        } else {
            std::string list;
            for (const std::string& l : swapped) list += (list.empty() ? "" : ", ") + l;
            Out("launcherini: the host game runs the launcher's own host.ini (%s replaced by the run's automation redirect)", list.c_str());
        }
    }
    deployed = deployed && te::WriteFileAtomic(r.mod_dir + L"\\session.ini", host_text);
    if (deployed && !launcher_host_ini.empty()) te::WriteFileAtomic(r.run + L"\\session-host-deployed.ini", host_text);
    if (deployed && a.sandbox_session) {
        if (!te::SeedScratch(r.run, sandbox_scratch, &err)) {
            Out("setup failed (sandbox): %s", err.c_str());
            deployed = false;
        } else {
            int n = 0;
            if (!a.seed.empty() && !te::ApplySeedSaves(sandbox_scratch, te::FullPath(a.seed), &n, &err)) deployed = false;
            Out("--sandbox-session: session.ini sandbox_saves=%s%s (no automation=1), sandbox seeded at %s", sandbox_name.c_str(),
                foreign ? " sandbox_foreign_saves=1" : "", te::Narrow(sandbox_scratch).c_str());
        }
    }
    if (deployed && appdir) deployed = te::WriteFileAtomic(r.mod_dir + L"\\automation\\settings.cfg", settings_text);
    if (deployed && !te::SeedScratch(r.run, scratch, &err)) {
        Out("setup failed: %s", err.c_str());
        deployed = false;
    }
    // Two-game run (role host): the guest game's own folder <mod>\automation\guest (removed with
    // the automation tree when the run ends), its session.ini, scratch saves and settings.
    if (deployed && r.g.on) {
        te::SessionOptions go = so;
        go.role = "guest";
        go.port_local = so.port_peer;
        go.port_peer = so.port_local;
        go.second_instance = true;
        go.local_window = "right";
        // The shared ini lines, then "@guest ini" (not the host's own lines; the mod keeps a key's last value).
        go.extra = r.scenario.ini;
        go.extra.insert(go.extra.end(), r.scenario.guest_ini.begin(), r.scenario.guest_ini.end());
        go.extra.insert(go.extra.end(), tex_lines.begin(), tex_lines.end());
        r.g.expect_refused = r.scenario.guest_unredirected;
        std::string guest_text = r.g.expect_refused ? te::UnredirectedGuestIniText(static_cast<unsigned>(go.port_local), static_cast<unsigned>(go.port_peer))
                                                    : te::SessionIniText(go);
        bool guest_ok = true;
        if (!launcher_guest_ini.empty()) {
            std::vector<std::string> swapped;
            std::string lerr;
            guest_ok = te::HiddenIniFromLauncher(launcher_guest_ini, go, &guest_text, &swapped, &lerr);
            if (!guest_ok) Out("setup failed: --launcher-ini guest.ini: %s", lerr.c_str());
            else {
                std::string list;
                for (const std::string& l : swapped) list += (list.empty() ? "" : ", ") + l;
                Out("launcherini: the guest game runs the launcher's own guest.ini (%s replaced by the run's automation redirect)", list.c_str());
                te::WriteFileAtomic(r.run + L"\\session-guest-deployed.ini", guest_text);
            }
        }
        deployed = guest_ok && te::EnsureDir(r.g.auto_in) && te::EnsureDir(r.g.auto_out) && te::WriteFileAtomic(r.g.dir + L"\\session.ini", guest_text);
        r.g.ini_text = guest_text;
        if (deployed && r.g.expect_refused)
            Out("guest unredirected: the guest's session.ini is role=guest host_save=1 with NO save redirect; its mod must end it in DllMain");
        if (deployed && appdir) deployed = te::WriteFileAtomic(r.g.dir + L"\\automation\\settings.cfg", settings_text);
        if (deployed && !te::SeedScratch(r.run, r.g.scratch, &err)) {
            Out("setup failed (guest): %s", err.c_str());
            deployed = false;
        }
        if (deployed) Out("guest game deployed: %s (session.ini role=guest second_instance=1, own scratch saves)", te::Narrow(r.g.dir).c_str());
        if (deployed && r.g2.on) {
            // The third game: the launcher's guest2.ini (its own port, instance_number=3), the run's redirect swapped in.
            te::SessionOptions g2o = go;
            g2o.port_local = so.port_local + 2;
            std::vector<std::string> swapped;
            std::string lerr, g2_text;
            bool g2_ok = te::HiddenIniFromLauncher(launcher_guest2_ini, g2o, &g2_text, &swapped, &lerr);
            if (!g2_ok) Out("setup failed: --launcher-ini guest2.ini: %s", lerr.c_str());
            else {
                std::string list;
                for (const std::string& l : swapped) list += (list.empty() ? "" : ", ") + l;
                Out("launcherini: the guest2 game runs the launcher's own guest2.ini (%s replaced by the run's automation redirect)", list.c_str());
                te::WriteFileAtomic(r.run + L"\\session-guest2-deployed.ini", g2_text);
            }
            deployed = g2_ok && te::EnsureDir(r.g2.auto_in) && te::EnsureDir(r.g2.auto_out) && te::WriteFileAtomic(r.g2.dir + L"\\session.ini", g2_text);
            if (deployed && appdir) deployed = te::WriteFileAtomic(r.g2.dir + L"\\automation\\settings.cfg", settings_text);
            if (deployed && !te::SeedScratch(r.run, r.g2.scratch, &err)) {
                Out("setup failed (guest2): %s", err.c_str());
                deployed = false;
            }
            if (deployed) Out("guest2 game deployed: %s (the launcher's guest2.ini, own scratch saves)", te::Narrow(r.g2.dir).c_str());
        }
    }
    if (deployed && appdir) Out("graphics: settings.cfg redirected (appdir_settings=1), %zu bytes from %s", settings_text.size(),
                                a.settings_cfg.empty() ? "sandbox.hpp LowGraphicsSettingsCfg" : te::Narrow(a.settings_cfg).c_str());
    // the graphics menu's options: the scratch profiles' game_settings.cfg (never the real one)
    std::string game_settings;
    if (deployed && !a.no_mod && (r.scenario.low_graphics || !a.game_settings.empty())) {
        if (!a.game_settings.empty() && !te::ReadFileBytes(te::FullPath(a.game_settings), &game_settings)) {
            Out("setup failed: --game-settings %s unreadable", te::Narrow(a.game_settings).c_str());
            deployed = false;
        } else {
            if (game_settings.empty()) game_settings = st::sandbox::LowGraphicsGameSettings();
            const int hn = ApplyGameSettings(scratch, game_settings);
            const int gn = (r.g.on ? ApplyGameSettings(r.g.scratch, game_settings) : 0) + (r.g2.on ? ApplyGameSettings(r.g2.scratch, game_settings) : 0);
            Out("graphics: game_settings.cfg overrides merged into %d scratch profile(s)%s", hn + gn, r.g2.on ? " (all three games)" : r.g.on ? " (both games)" : "");
        }
    }
    // --seed-saves: the game loads another save (e.g. a 100% completion one) from the scratch
    // copy; the user's real saves are still backed up, redirected away from and verified.
    if (deployed && !a.seed.empty()) {
        int accounts = 0;
        int guest_accounts = 0;
        if (!te::ApplySeedSaves(scratch, te::FullPath(a.seed), &accounts, &err) ||
            (r.g.on && !a.guest_profile_only && !te::ApplySeedSaves(r.g.scratch, te::FullPath(a.seed), &guest_accounts, &err))) {
            Out("setup failed: %s", err.c_str());
            deployed = false;
        } else {
            Out("scratch saves: slots replaced from %s in %d account folder(s); the real saves are untouched",
                te::Narrow(te::FullPath(a.seed)).c_str(), accounts);
        }
    }
    // --guest-seed profile-only: the guest's scratch without any slot (its own profile and settings only).
    if (deployed && r.g.on && a.guest_profile_only) {
        int slots = 0;
        if (!te::StripScratchSlots(r.g.scratch, &slots, &err)) {
            Out("setup failed (guest seed): %s", err.c_str());
            deployed = false;
        } else {
            Out("guest seed: profile-only (%d slot folder(s) removed from the guest's scratch; profile and settings kept)", slots);
        }
    } else if (a.guest_profile_only && !r.g.on) {
        Out("--guest-seed profile-only ignored: not a two-game run (scenario role host)");
    }
    // guest2 is always profile-only: a host-held save guest without a save of its own (stage 0 gets no save yet)
    if (deployed && r.g2.on) {
        int slots2 = 0;
        if (!te::StripScratchSlots(r.g2.scratch, &slots2, &err)) {
            Out("setup failed (guest2 seed): %s", err.c_str());
            deployed = false;
        } else {
            Out("guest2 seed: profile-only (%d slot folder(s) removed from its scratch)", slots2);
        }
    }
    if (deployed) te::WriteFileAtomic(r.run + L"\\saves-scratch-before.txt", te::ManifestWithoutProbe(scratch));
    // The guest's own "before" (a profile-only guest's scratch differs from the host's: its slots were stripped).
    if (deployed && r.g.on) te::WriteFileAtomic(r.run + L"\\saves-guest-scratch-before.txt", te::ManifestWithoutProbe(r.g.scratch));
    if (deployed && r.g2.on) te::WriteFileAtomic(r.run + L"\\saves-guest2-scratch-before.txt", te::ManifestWithoutProbe(r.g2.scratch));
    DeleteFileW((r.mod_dir + L"\\session.last.ini").c_str());
    if (a.no_mod) Out("--no-mod: winhttp.dll only redirects the saves (no session, no overlay, no game hooks)");
    else
        Out("deployed: winhttp.dll %s, session.ini role=%s automation=1 one_shot=1%s%s", te::Sha256File(r.game + L"\\winhttp.dll").substr(0, 16).c_str(),
            r.scenario.role.c_str(), a.isolation ? "" : " automation_isolate=0", foreign ? " automation_foreign_saves=1" : "");
    if (!a.seed.empty() && a.no_mod) Out("--no-mod with --seed-saves: no foreign-saves bypass (another account's saves show as corrupted)");
    Out("scratch saves seeded: %s (the mod redirects %s there)", te::Narrow(scratch).c_str(), te::Narrow(save_root).c_str());
    g_full_steam_env = a.steam_env;
    if (a.steam_env) Out("--steam-env: the child gets Steam's launch variables too");

    int rc = 1;
    bool started = false, redirected = false;
    std::string evidence, foreign_note;
    ULONGLONG hard_end = 0;
    if (deployed && CreatePrivateDesktop(r.o) && CreateJob(r.o, a.ui_limits)) {
        const ULONGLONG launch = GetTickCount64();
        hard_end = launch + te::RunLifetimeSeconds(limit) * 1000ull;
        r.deadline = launch + te::StepsSeconds(limit) * 1000ull;
        started = Launch(r.o, r.game + L"\\ds.exe", L"", r.game, true, a.game_stdout ? r.run + L"\\game-stdout.txt" : std::wstring());
    } else {
        Out("setup failed (deploy/seed/desktop/job): restoring");
        rc = 2;
    }
    bool steps_ok = false;
    if (started) {
        redirected = WaitSavesEvidence(r, &evidence);
        Out("saves redirect: %s -- %s", redirected ? "CONFIRMED" : "NOT CONFIRMED", evidence.c_str());
        if (redirected && foreign) {
            // logged by the mod right after "saves=redirected" (Init): where it bypassed, or why not
            const std::regex fre(a.sandbox_session ? "\\[sandbox\\] foreign saves: " : "\\[auto\\] foreign saves: ");
            std::string line;
            for (int i = 0; i < 50 && !LogMatches(r, fre, &line); ++i)
                if (!Watch(r, 100)) break;
            foreign_note = line.empty() ? "no 'foreign saves:' log line" : line;
            Out("foreign saves: %s", foreign_note.c_str());
        }
        if (redirected && r.g.on) {
            // The second game, once the first one's redirect is proven (like DDT's lab: one at a time).
            if (!Watch(r, 3000)) {
                Out("the first game is gone before the guest started: %s", r.end_reason.c_str());
            } else if (!Launch(r.o, r.game + L"\\ds.exe", L"", r.game, true, a.game_stdout ? r.run + L"\\guest-stdout.txt" : std::wstring(),
                               {L"ST_INSTANCE_DIR=automation\\guest"}, &r.g.process, &r.g.pid)) {
                r.end_reason = "the guest game could not be started";
                redirected = false;
            } else if (r.g.expect_refused) {
                // The refusal is the test: the guest's mod ends ds.exe in DllMain, before ds.exe's own code runs. Its exit is
                // expected (quit_sent); anything else ends the whole run at once (the title only reads, docs/hidden-testing.md).
                r.g.quit_sent = true;
                const ULONGLONG t0 = GetTickCount64();
                bool exited = false;
                while (GetTickCount64() - t0 < 15000) {
                    if (!GuestAlive(r)) {
                        exited = true;
                        break;
                    }
                    if (!Watch(r, 50)) break;
                }
                DWORD gcode = 0;
                if (exited) GetExitCodeProcess(r.g.process, &gcode);
                std::string rtext;
                const bool file = te::ReadFileBytes(r.g.dir + L"\\sandbox-refused.txt", &rtext);
                for (char& c : rtext)
                    if (c == '\n' || c == '\r') c = ' ';
                r.g.refused_ok = exited && gcode == 0x53540006ul && file && rtext.find("host_save") != std::string::npos;
                char head[160];
                std::snprintf(head, sizeof(head), "exit %s0x%08lX after %.2f s, sandbox-refused.txt %s: ", exited ? "" : "(still running) ",
                              static_cast<unsigned long>(gcode), static_cast<double>(GetTickCount64() - t0) / 1000.0, file ? "present" : "MISSING");
                r.g.evidence = head + rtext;
                Out("guest refusal (expected): %s -- %s", r.g.refused_ok ? "CONFIRMED" : "NOT CONFIRMED", r.g.evidence.c_str());
                if (!r.g.refused_ok) {
                    redirected = false;
                    evidence += " | guest: NOT refused: " + r.g.evidence;
                    r.end_reason = "the unredirected guest was not refused: " + r.g.evidence;
                }
            } else {
                r.g.redirected = WaitSavesEvidence(r, &r.g.evidence, 1);
                Out("guest saves redirect: %s -- %s", r.g.redirected ? "CONFIRMED" : "NOT CONFIRMED", r.g.evidence.c_str());
                if (!r.g.redirected) {
                    redirected = false;
                    evidence += " | guest: " + r.g.evidence;
                    if (r.end_reason.empty() || r.end_reason == "the guest game exited") r.end_reason = "guest saves not redirected: " + r.g.evidence;
                }
            }
        }
        if (redirected && r.g2.on) {
            // The third game once the guest's redirect is proven (one at a time; it is the host's second guest slot).
            if (!Watch(r, 3000)) {
                Out("a game is gone before guest2 started: %s", r.end_reason.c_str());
            } else if (!Launch(r.o, r.game + L"\\ds.exe", L"", r.game, true, a.game_stdout ? r.run + L"\\guest2-stdout.txt" : std::wstring(),
                               {L"ST_INSTANCE_DIR=automation\\guest2"}, &r.g2.process, &r.g2.pid)) {
                r.end_reason = "the guest2 game could not be started";
                redirected = false;
            } else {
                r.g2.redirected = WaitSavesEvidence(r, &r.g2.evidence, 3);
                Out("guest2 saves redirect: %s -- %s", r.g2.redirected ? "CONFIRMED" : "NOT CONFIRMED", r.g2.evidence.c_str());
                if (!r.g2.redirected) {
                    redirected = false;
                    evidence += " | guest2: " + r.g2.evidence;
                    if (r.end_reason.empty() || r.end_reason == "the guest2 game exited") r.end_reason = "guest2 saves not redirected: " + r.g2.evidence;
                }
            }
        }
        if (!redirected) {
            if (Alive(r.o) || ((r.g.on || r.g2.on) && GuestAlive(r))) KillOwned(r.o, "the save redirect was not confirmed");
            if (r.end_reason.empty() || r.end_reason == "the game exited") r.end_reason = "saves not redirected: " + evidence;
        } else if (!Watch(r, 1000)) {
            Out("the game is gone right after start: %s", r.end_reason.c_str());
        } else {
            steps_ok = RunSteps(r);
            if (a.hold && Alive(r.o) && GuestAlive(r) && !Expired(r)) {
                Hold(r);
                steps_ok = steps_ok && r.failures == 0;
                if (r.end_reason.rfind("held session: no client", 0) == 0) steps_ok = false;
            }
        }
        Out("scenario %s%s%s", steps_ok ? "completed" : "stopped", r.end_reason.empty() ? "" : ": ", r.end_reason.c_str());
        // The end of the run (final screenshot, quit, exit) stays inside the hard cap.
        r.deadline = hard_end - 5000;
        SampleResources(r, true);
        const bool guest_alive = r.g.on && r.g.process && OneGuestAlive(r.g);
        const bool guest2_alive = r.g2.on && r.g2.process && OneGuestAlive(r.g2);
        if (!r.o.violation && (Alive(r.o) || guest_alive || guest2_alive) && redirected) {
            if (!steps_ok && !a.no_mod) {
                std::string d;
                if (Alive(r.o)) ModCommand(r, "screenshot zz-final", &d);
                Out("final screenshot: %s", d.c_str());
                if (guest_alive) {
                    ModCommand(r, "screenshot zz-final-guest", &d, 1);
                    Out("final guest screenshot: %s", d.c_str());
                }
                if (guest2_alive) {
                    ModCommand(r, "screenshot zz-final-guest2", &d, 3);
                    Out("final guest2 screenshot: %s", d.c_str());
                }
            }
            if (guest2_alive && !r.g2.quit_sent && !a.no_mod) {  // the guests first
                te::WriteFileAtomic(r.g2.auto_in + L"\\9999.tmp", "quit\n");
                MoveFileExW((r.g2.auto_in + L"\\9999.tmp").c_str(), (r.g2.auto_in + L"\\9999.cmd").c_str(), MOVEFILE_REPLACE_EXISTING);
                r.g2.quit_sent = true;
            }
            if (guest_alive && !r.g.quit_sent && !a.no_mod) {
                // the guest first: the host's quit ends its link, which the guest would only log
                const std::wstring cmd = r.g.auto_in + L"\\9999.cmd";
                te::WriteFileAtomic(r.g.auto_in + L"\\9999.tmp", "quit\n");
                MoveFileExW((r.g.auto_in + L"\\9999.tmp").c_str(), cmd.c_str(), MOVEFILE_REPLACE_EXISTING);
                r.g.quit_sent = true;
            }
            if (Alive(r.o) && !r.quit_sent && !a.no_mod) {
                std::string d;
                ModCommand(r, "quit", &d);
            }
            // --no-mod has no quit command
            const ULONGLONG end = std::min<ULONGLONG>(GetTickCount64() + (a.no_mod || a.sandbox_session ? 0 : 30000), hard_end);
            const auto any_guest = [&]() { return (r.g.on && r.g.process && OneGuestAlive(r.g)) || (r.g2.on && r.g2.process && OneGuestAlive(r.g2)); };
            while ((Alive(r.o) || any_guest()) && GetTickCount64() < end) Sleep(250);
            if (Alive(r.o) || any_guest()) KillOwned(r.o, "did not exit after quit");
        }
        if (!r.fakes.empty()) {
            std::string d;
            StopFakes(r, &d);
            Out("fakes: %s", d.c_str());
            for (FakePeer& f : r.fakes) CloseHandle(f.process), f.process = nullptr;
        }
        KillOwned(r.o, "end of run (no-op when everything exited)");
        if (r.g.on && r.g.process) {
            DWORD gcode = 0;
            GetExitCodeProcess(r.g.process, &gcode);
            r.g.exit_code = gcode;
            FILETIME c{}, e{}, k{}, u{};
            if (GetProcessTimes(r.g.process, &c, &e, &k, &u)) {
                const auto t = [](const FILETIME& f) { return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
                r.g.lifetime_s = static_cast<double>(t(e) - t(c)) / 1e7;
                r.g.cpu_s = static_cast<double>(t(k) + t(u)) / 1e7;
            }
            Out("guest ds.exe exit code %lu (0x%08lX) after %.2f s alive, %.2f s CPU", gcode, gcode, r.g.lifetime_s, r.g.cpu_s);
            CloseHandle(r.g.process);
            r.g.process = nullptr;
        }
        if (r.g2.on && r.g2.process) {
            DWORD gcode = 0;
            GetExitCodeProcess(r.g2.process, &gcode);
            r.g2.exit_code = gcode;
            FILETIME c{}, e{}, k{}, u{};
            if (GetProcessTimes(r.g2.process, &c, &e, &k, &u)) {
                const auto t = [](const FILETIME& f) { return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
                r.g2.lifetime_s = static_cast<double>(t(e) - t(c)) / 1e7;
                r.g2.cpu_s = static_cast<double>(t(k) + t(u)) / 1e7;
            }
            Out("guest2 ds.exe exit code %lu (0x%08lX) after %.2f s alive, %.2f s CPU", gcode, gcode, r.g2.lifetime_s, r.g2.cpu_s);
            CloseHandle(r.g2.process);
            r.g2.process = nullptr;
        }
        DWORD code = 0;
        GetExitCodeProcess(r.o.process, &code);
        FILETIME c{}, e{}, k{}, u{};
        if (GetProcessTimes(r.o.process, &c, &e, &k, &u)) {
            const auto t = [](const FILETIME& f) { return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
            r.lifetime_s = static_cast<double>(t(e) - t(c)) / 1e7;
            r.cpu_s = static_cast<double>(t(k) + t(u)) / 1e7;
        }
        r.exit_code = code;
        Out("ds.exe exit code %lu (0x%08lX) after %.2f s alive, %.2f s CPU", code, code, r.lifetime_s, r.cpu_s);
        rc = r.o.violation ? 3 : (steps_ok && r.failures == 0 && redirected && (!r.g.expect_refused || r.g.refused_ok) ? 0 : 1);
    }
    CloseOwned(r.o);

    // ---- collect
    const std::wstring got = r.run + L"\\game";
    te::EnsureDir(got);
    for (const wchar_t* n : {L"stranded_together.log", L"stranded_together.prev.log", L"session.last.ini", L"link-status.json"})
        CopyFileW((r.mod_dir + L"\\" + n).c_str(), (got + L"\\" + n).c_str(), FALSE);
    for (const wchar_t* n : {L"saves-redirect.txt", L"saves-redirect-failed.txt", L"exit-trace.txt", L"settings.cfg"})
        CopyFileW((r.mod_dir + L"\\automation\\" + n).c_str(), (got + L"\\" + n).c_str(), FALSE);
    if (te::DirExists(r.auto_out)) te::CopyTree(r.auto_out, r.run + L"\\automation");
    std::vector<std::string> guest_scratch_changes, guest2_scratch_changes, sandbox_changes;
    if (a.sandbox_session) {
        for (const wchar_t* n : {L"sandbox-active.txt", L"sandbox-refused.txt"})
            CopyFileW((r.mod_dir + L"\\" + n).c_str(), (got + L"\\" + n).c_str(), FALSE);
        if (te::DirExists(sandbox_scratch)) {
            std::string before;
            te::ReadFileBytes(r.run + L"\\saves-before.txt", &before);
            DeleteFileW((sandbox_scratch + L"\\.st-redirect-probe").c_str());
            const std::string after = te::HashManifest(sandbox_scratch);
            te::WriteFileAtomic(r.run + L"\\saves-sandbox-after.txt", after);
            sandbox_changes = te::DiffManifests(before, after);
            Out("sandbox: %zu change(s) by the game in the sandbox copy", sandbox_changes.size());
        }
    }
    if (r.g.on) {
        const std::wstring gg = r.run + L"\\guest";
        te::EnsureDir(gg + L"\\game");
        for (const wchar_t* n : {L"stranded_together.log", L"stranded_together.prev.log", L"session.last.ini", L"session.ini", L"link-status.json", L"sandbox-refused.txt"})
            CopyFileW((r.g.dir + L"\\" + n).c_str(), (gg + L"\\game\\" + n).c_str(), FALSE);
        for (const wchar_t* n : {L"saves-redirect.txt", L"saves-redirect-failed.txt", L"exit-trace.txt"})
            CopyFileW((r.g.dir + L"\\automation\\" + n).c_str(), (gg + L"\\game\\" + n).c_str(), FALSE);
        if (te::DirExists(r.g.auto_out)) te::CopyTree(r.g.auto_out, gg + L"\\automation");
        if (te::DirExists(r.g.scratch)) {
            std::string before;
            if (!te::ReadFileBytes(r.run + L"\\saves-guest-scratch-before.txt", &before))
                te::ReadFileBytes(r.run + L"\\saves-scratch-before.txt", &before);
            DeleteFileW((r.g.scratch + L"\\.st-redirect-probe").c_str());
            const std::string after = te::HashManifest(r.g.scratch);
            te::WriteFileAtomic(gg + L"\\saves-scratch-after.txt", after);
            guest_scratch_changes = te::DiffManifests(before, after);
            Out("guest scratch saves: %zu change(s) by the guest game (absorbed by its redirect)", guest_scratch_changes.size());
        }
    }
    if (r.g2.on) {
        const std::wstring gg = r.run + L"\\guest2";
        te::EnsureDir(gg + L"\\game");
        for (const wchar_t* n : {L"stranded_together.log", L"stranded_together.prev.log", L"session.last.ini", L"session.ini", L"link-status.json", L"sandbox-refused.txt"})
            CopyFileW((r.g2.dir + L"\\" + n).c_str(), (gg + L"\\game\\" + n).c_str(), FALSE);
        for (const wchar_t* n : {L"saves-redirect.txt", L"saves-redirect-failed.txt", L"exit-trace.txt"})
            CopyFileW((r.g2.dir + L"\\automation\\" + n).c_str(), (gg + L"\\game\\" + n).c_str(), FALSE);
        if (te::DirExists(r.g2.auto_out)) te::CopyTree(r.g2.auto_out, gg + L"\\automation");
        if (te::DirExists(r.g2.scratch)) {
            std::string before;
            te::ReadFileBytes(r.run + L"\\saves-guest2-scratch-before.txt", &before);
            DeleteFileW((r.g2.scratch + L"\\.st-redirect-probe").c_str());
            const std::string after = te::HashManifest(r.g2.scratch);
            te::WriteFileAtomic(gg + L"\\saves-scratch-after.txt", after);
            guest2_scratch_changes = te::DiffManifests(before, after);
            Out("guest2 scratch saves: %zu change(s) by the guest2 game (absorbed by its redirect)", guest2_scratch_changes.size());
        }
    }
    if (!r.resources_csv.empty())
        te::WriteFileAtomic(r.run + L"\\resources.csv", "t_s,game,pid,working_set_mb,private_mb,cpu_pct_of_all_cpus,gpu_dedicated_mb,gpu_shared_mb,gpu_3d_util_pct\n" +
                                                             r.resources_csv);
    const std::string resources = ResourcesJson(r);
    Out("resources: %s", resources.c_str());
    std::vector<std::string> scratch_changes;
    if (te::DirExists(scratch)) {
        std::string before;
        if (!te::ReadFileBytes(r.run + L"\\saves-scratch-before.txt", &before))
            te::ReadFileBytes(r.run + L"\\saves-before.txt", &before);
        DeleteFileW((scratch + L"\\.st-redirect-probe").c_str());
        const std::string after = te::HashManifest(scratch);
        te::WriteFileAtomic(r.run + L"\\saves-scratch-after.txt", after);
        scratch_changes = te::DiffManifests(before, after);
        for (const std::string& c : scratch_changes) {  // what the game wrote (into the copy): kept for inspection
            const std::wstring rel = te::Widen(c.substr(c.find(' ') + 1));
            if (!rel.empty() && rel.back() != L'\\' && c.rfind("removed ", 0) != 0) {
                const std::wstring dst = r.run + L"\\saves-scratch-changed\\" + rel;
                te::EnsureDir(dst.substr(0, dst.find_last_of(L'\\')));
                CopyFileW((scratch + L"\\" + rel).c_str(), dst.c_str(), FALSE);
            }
        }
        Out("scratch saves: %zu change(s) by the game (absorbed by the redirect)", scratch_changes.size());
        for (const std::string& c : scratch_changes) Out("  scratch %s", c.c_str());
    }
    std::string error_note = "none";
    {
        const std::string now_sha = te::Sha256File(r.game + L"\\error.txt");
        if (!now_sha.empty() && now_sha != r.error_before) {
            CopyFileW((r.game + L"\\error.txt").c_str(), (got + L"\\error.txt").c_str(), FALSE);
            error_note = "NEW error.txt from this run (copied to game\\error.txt)";
            Out("the game wrote a NEW error.txt (crash report): copied to the run folder");
            if (rc == 0) rc = 1;
        }
    }
    std::string exit_trace, refused_reason, game_stdout;
    te::ReadFileBytes(got + L"\\exit-trace.txt", &exit_trace);
    te::ReadFileBytes(got + L"\\saves-redirect-failed.txt", &refused_reason);
    if (te::ReadFileBytes(r.run + L"\\game-stdout.txt", &game_stdout)) Out("game stdout: %zu bytes (game-stdout.txt)", game_stdout.size());
    if (!exit_trace.empty()) Out("exit trace: %s", exit_trace.c_str());

    // ---- restore: the game folder, then the saves (compared by hash, restored if anything differs)
    const te::GuardResult restored = te::RestoreGameFolder(r.run);
    for (const std::string& n : restored.notes) Out("restore: %s", n.c_str());
    Out("game folder restore %s", restored.ok ? "complete" : "INCOMPLETE (see notes)");
    // ---- Steam Cloud: what AutoCloud did with the real folder when the game exited (waited for
    // BEFORE the saves are compared, so the comparison also covers what Steam did after the exit)
    std::vector<std::string> cloud_lines, cloud_uploads;
    bool autocloud_seen = false;
    if (!cloud_log.empty() && started) {
        for (int i = 0; i < 40 && !autocloud_seen; ++i) {  // AutoCloud runs right after the exit
            cloud_lines = te::CloudLogLines(TailFrom(cloud_log, cloud_offset), "1850570");
            for (const std::string& l : cloud_lines)
                autocloud_seen = autocloud_seen || l.find("AutoCloud complete") != std::string::npos ||
                                 l.find("Upload complete") != std::string::npos;
            if (!autocloud_seen) Sleep(500);
        }
        cloud_uploads = te::CloudUploads(cloud_lines);
        std::string all;
        for (const std::string& l : cloud_lines) all += l + "\n";
        te::WriteFileAtomic(r.run + L"\\steam-cloud.txt", all);
        Out("Steam cloud_log: %zu line(s) for app 1850570 since the start (%s), %zu upload line(s)%s", cloud_lines.size(),
            autocloud_seen ? "AutoCloud ran" : "no AutoCloud pass logged", cloud_uploads.size(), cloud_uploads.empty() ? "" : " -- SEE steam-cloud.txt");
        if (!cloud_uploads.empty() && rc == 0) rc = 1;
    }

    // ---- the game server (docs/world-sync.md "The online gate"): no write request may be built by either game; what the gate dropped
    std::vector<std::string> server_writes;
    std::vector<std::string> writes_blocked;  // round 36 (M1): the writes the gate failed locally (not a failure)
    std::vector<std::string> stat_writes;     // round 36 (M1 G03): the games' SetAchievement calls (any passed to Steam fails)
    std::vector<std::string> stats_states;    // round 36 (M1 G03): each modded game's Steam stats guard must be ON
    bool stats_missing = false;
    std::vector<std::string> gate_states;  // round 5: the gate must be in (else no OTGC logger: the writes check means nothing)
    bool gate_missing = false;
    unsigned online_blocked = 0;
    {
        // --no-mod / --sandbox-session games run without the automation channel (no hidden-run gate): not required there
        const bool need_gate = !a.no_mod && !a.sandbox_session;
        std::string log;
        const bool host_log = te::ReadFileBytes(got + L"\\stranded_together.log", &log);
        if (host_log) {
            for (const std::string& w : te::GameServerWrites(log)) server_writes.push_back("host: " + w);
            for (const std::string& w : te::GameServerWritesUnresolved(log)) server_writes.push_back("host: " + w);
            for (const std::string& w : te::GameServerWritesBlocked(log)) writes_blocked.push_back("host: " + w);
            for (const std::string& w : te::SteamStatWrites(log)) stat_writes.push_back("host: " + w);
            online_blocked += te::OnlineBlocked(log);
        }
        if (need_gate) {
            const std::string gs = host_log ? te::GateState(log) : std::string();
            gate_states.push_back("host: " + (gs.empty() ? std::string("no gate line") : gs));
            if (gs != "on" && gs.rfind("inactive", 0) != 0) gate_missing = true;
            const std::string ss = host_log ? te::StatsGuardState(log) : std::string();
            stats_states.push_back("host: " + (ss.empty() ? std::string("no guard ON line") : ss));
            if (ss != "on" && ss.rfind("inactive", 0) != 0) stats_missing = true;
        }
        log.clear();
        const bool guest_log = r.g.on && te::ReadFileBytes(r.run + L"\\guest\\game\\stranded_together.log", &log);
        if (guest_log) {
            for (const std::string& w : te::GameServerWrites(log)) server_writes.push_back("guest: " + w);
            for (const std::string& w : te::GameServerWritesUnresolved(log)) server_writes.push_back("guest: " + w);
            for (const std::string& w : te::GameServerWritesBlocked(log)) writes_blocked.push_back("guest: " + w);
            for (const std::string& w : te::SteamStatWrites(log)) stat_writes.push_back("guest: " + w);
            online_blocked += te::OnlineBlocked(log);
        }
        // round 17 (R3): a guest refused in DllMain as the scenario expects ("guest unredirected", the refusal confirmed) never ran
        // the game, so it cannot write to the server: its gate and stats guard lines are not required
        const bool guest_refused_ok = r.g.expect_refused && r.g.refused_ok;
        if (guest_refused_ok) Out("online gate: guest refused in DllMain as expected (no game ran): its gate and stats guard lines are not required");
        if (need_gate && r.g.on && !guest_refused_ok) {
            const std::string gs = guest_log ? te::GateState(log) : std::string();
            gate_states.push_back("guest: " + (gs.empty() ? std::string("no gate line") : gs));
            if (gs != "on" && gs.rfind("inactive", 0) != 0) gate_missing = true;
            const std::string ss = guest_log ? te::StatsGuardState(log) : std::string();
            stats_states.push_back("guest: " + (ss.empty() ? std::string("no guard ON line") : ss));
            if (ss != "on" && ss.rfind("inactive", 0) != 0) stats_missing = true;
        }
        log.clear();
        const bool guest2_log = r.g2.on && te::ReadFileBytes(r.run + L"\\guest2\\game\\stranded_together.log", &log);
        if (guest2_log) {
            for (const std::string& w : te::GameServerWrites(log)) server_writes.push_back("guest2: " + w);
            for (const std::string& w : te::GameServerWritesUnresolved(log)) server_writes.push_back("guest2: " + w);
            for (const std::string& w : te::GameServerWritesBlocked(log)) writes_blocked.push_back("guest2: " + w);
            for (const std::string& w : te::SteamStatWrites(log)) stat_writes.push_back("guest2: " + w);
            online_blocked += te::OnlineBlocked(log);
        }
        if (need_gate && r.g2.on) {
            const std::string gs = guest2_log ? te::GateState(log) : std::string();
            gate_states.push_back("guest2: " + (gs.empty() ? std::string("no gate line") : gs));
            if (gs != "on" && gs.rfind("inactive", 0) != 0) gate_missing = true;
            const std::string ss = guest2_log ? te::StatsGuardState(log) : std::string();
            stats_states.push_back("guest2: " + (ss.empty() ? std::string("no guard ON line") : ss));
            if (ss != "on" && ss.rfind("inactive", 0) != 0) stats_missing = true;
        }
        for (const std::string& g : gate_states) Out("online gate: %s", g.c_str());
        if (gate_missing) {
            Out("online gate: NOT IN for a modded game -- FAIL (game_server_writes cannot be trusted without its OTGC logger)");
            if (rc == 0) rc = 1;
        }
        Out("game server: %zu write request(s) built (game_server_writes)%s; online calls dropped by the gate: %u", server_writes.size(),
            server_writes.empty() ? "" : " -- FAIL", online_blocked);
        for (const std::string& w : server_writes) Out("  game server write: %s", w.c_str());
        Out("game server: %zu write kind(s) failed locally by the gate (game_server_writes_blocked)", writes_blocked.size());
        for (const std::string& w : writes_blocked) Out("  blocked write: %s", w.c_str());
        if (!server_writes.empty() && rc == 0) rc = 1;
        const unsigned stat_passed = st::steamstats::PassedCount(stat_writes);
        Out("Steam stats: %zu SetAchievement call(s) (game_steam_stat_writes), %u passed to Steam%s", stat_writes.size(), stat_passed,
            stat_passed ? " -- FAIL (a hidden run must never touch the test account)" : "");
        for (const std::string& w : stat_writes) Out("  steam SetAchievement: %s", w.c_str());
        if (stat_passed && rc == 0) rc = 1;
        for (const std::string& s : stats_states) Out("Steam stats guard: %s", s.c_str());
        if (stats_missing) {
            Out("Steam stats guard: NOT IN for a modded game -- FAIL (game_steam_stat_writes cannot be trusted without its hooks)");
            if (rc == 0) rc = 1;
        }
    }

    // ---- the real saves, compared by hash (restored from saves-backup if anything differs)
    const te::SavesCheck saves = te::CheckAndRestoreSaves(r.run);
    if (saves.unchanged) Out("saves: UNCHANGED (hash manifest identical to the one before the run)");
    else {
        Out("saves: %zu CHANGE(S) in the real save tree -- restored from saves-backup: %s", saves.changes.size(), saves.ok ? "verified" : "INCOMPLETE");
        for (const std::string& c : saves.changes) Out("  real save %s", c.c_str());
        for (const std::string& n : saves.notes) Out("  %s", n.c_str());
        if (rc == 0) rc = 1;
    }

    // ---- "textures": the run's extracted pictures (game data) are deleted with the run's end; the logs stay
    if (g_tex_bg) {   // a background extraction the scenario never waited for: finished (or ended) first
        std::string d;
        WaitBackgroundExtract(120000, &d);
        Out("textures: the background extraction at the run's end: %s", d.c_str());
    }
    if (r.scenario.textures) {
        std::error_code ec;
        const auto n = std::filesystem::remove_all(std::filesystem::path(r.run + L"\\textures"), ec);
        Out("textures: the run's textures folder deleted (%llu entries)%s", static_cast<unsigned long long>(n), ec ? " (NOT completely)" : "");
        std::error_code ec2;  // the mod's built textures of the run (textures_dir + "-cache")
        const auto n2 = std::filesystem::remove_all(std::filesystem::path(r.run + L"\\textures-cache"), ec2);
        if (n2 || ec2) Out("textures: the run's built-textures cache deleted (%llu entries)%s", static_cast<unsigned long long>(n2), ec2 ? " (NOT completely)" : "");
    }
    // round 8: the games' partner caches (blobs received from, or made here for, the other game: game-derived pictures)
    // go with the run too, whatever the scenario's textures lines
    for (const wchar_t* sub : {L"\\automation\\cache\\partner-textures", L"\\guest\\automation\\cache\\partner-textures",
                               L"\\guest2\\automation\\cache\\partner-textures"}) {
        std::error_code ec3;
        const std::filesystem::path p(r.run + sub);
        if (!std::filesystem::exists(p, ec3)) continue;
        const auto n3 = std::filesystem::remove_all(p, ec3);
        Out("textures: the run's partner-textures cache %s deleted (%llu entries)%s", te::Narrow(sub).c_str(), static_cast<unsigned long long>(n3),
            ec3 ? " (NOT completely)" : "");
    }

    // ---- summary
    std::string j = "{\"mode\":\"game\",\"result\":\"" + std::string(rc == 0 ? "pass" : rc == 3 ? "violation" : "fail") + "\"";
    j += ",\"end_reason\":\"" + te::JsonEscape(r.end_reason) + "\",\"violation\":" + (r.o.violation ? "true" : "false");
    char life[200];
    std::snprintf(life, sizeof(life), ",\"game_exit_code\":%lu,\"game_alive_s\":%.2f,\"game_cpu_s\":%.2f,\"no_mod\":%s,\"ui_limits\":%s,\"steam_env\":%s,\"isolation\":%s",
                  r.exit_code, r.lifetime_s, r.cpu_s, a.no_mod ? "true" : "false", a.ui_limits ? "true" : "false", a.steam_env ? "true" : "false",
                  a.isolation ? "true" : "false");
    j += life;
    j += ",\"violation_text\":\"" + te::JsonEscape(r.o.violation_text) + "\",\"desktop\":\"" + r.o.desktop_name + "\"";
    j += ",\"input_desktop\":\"" + te::JsonEscape(r.o.initial_input) + "\",\"input_desktop_after\":\"" + te::JsonEscape(InputDesktopName()) + "\"";
    j += ",\"private_desktop_windows\":" + std::to_string(r.o.private_windows) + ",\"private_desktop_titles\":\"" + te::JsonEscape(r.o.private_titles) + "\"";
    j += ",\"failures\":" + std::to_string(r.failures) + ",\"error_txt\":\"" + te::JsonEscape(error_note) + "\"";
    j += ",\"restored\":" + std::string(restored.ok ? "true" : "false") + ",\"restore_notes\":" + JsonList(restored.notes);
    j += ",\"saves_root\":\"" + te::JsonEscape(te::Narrow(save_root)) + "\",\"saves_redirected\":" + (redirected ? "true" : "false");
    j += ",\"saves_evidence\":\"" + te::JsonEscape(evidence) + "\",\"saves_refused\":\"" + te::JsonEscape(refused_reason) + "\"";
    j += ",\"saves_unchanged\":" + std::string(saves.unchanged ? "true" : "false") + ",\"saves_ok\":" + (saves.ok ? "true" : "false");
    j += ",\"save_changes\":" + JsonList(saves.changes) + ",\"saves_restore_notes\":" + JsonList(saves.notes);
    j += ",\"scratch_changes\":" + JsonList(scratch_changes);
    j += ",\"seed_saves\":\"" + te::JsonEscape(te::Narrow(a.seed)) + "\",\"foreign_saves\":" + (foreign ? "true" : "false");
    j += ",\"foreign_saves_evidence\":\"" + te::JsonEscape(foreign_note) + "\"";
    j += ",\"cloud_autocloud_seen\":" + std::string(autocloud_seen ? "true" : "false") + ",\"cloud_lines\":" + std::to_string(cloud_lines.size());
    j += ",\"cloud_uploads\":" + JsonList(cloud_uploads);
    j += ",\"game_server_writes\":" + JsonList(server_writes) + ",\"online_blocked\":" + std::to_string(online_blocked);
    j += ",\"game_server_writes_blocked\":" + JsonList(writes_blocked);
    j += ",\"game_steam_stat_writes\":" + JsonList(stat_writes);
    j += ",\"steam_stats_guard\":" + JsonList(stats_states) + ",\"steam_stats_guard_ok\":" + (stats_missing ? "false" : "true");
    j += ",\"online_gate\":" + JsonList(gate_states) + ",\"online_gate_ok\":" + (gate_missing ? "false" : "true");
    j += ",\"exit_trace\":\"" + te::JsonEscape(exit_trace) + "\",\"game_stdout_tail\":\"" + te::JsonEscape(LastLines(game_stdout, 25)) + "\"";
    j += ",\"two_games\":" + std::string(r.g.on ? "true" : "false");
    j += ",\"guest_seed\":\"" + std::string(a.guest_profile_only ? "profile-only" : "full") + "\"";
    j += ",\"launcher_ini\":" + std::string(a.launcher_ini.empty() ? "false" : "true");
    j += ",\"quickstart\":\"" + te::JsonEscape(r.scenario.quickstart) + "\",\"held_session\":" + (a.hold ? "true" : "false");
    j += ",\"sandbox_session\":" + std::string(a.sandbox_session ? "true" : "false") + ",\"sandbox_changes\":" + JsonList(sandbox_changes);
    if (r.g.on) {
        char gl[200];
        std::snprintf(gl, sizeof(gl), ",\"guest_exit_code\":%lu,\"guest_alive_s\":%.2f,\"guest_cpu_s\":%.2f,\"guest_saves_redirected\":%s", r.g.exit_code,
                      r.g.lifetime_s, r.g.cpu_s, r.g.redirected ? "true" : "false");
        j += gl;
        j += ",\"guest_saves_evidence\":\"" + te::JsonEscape(r.g.evidence) + "\",\"guest_scratch_changes\":" + JsonList(guest_scratch_changes);
        if (r.g.expect_refused) j += ",\"guest_refused_as_expected\":" + std::string(r.g.refused_ok ? "true" : "false");
    }
    j += ",\"three_games\":" + std::string(r.g2.on ? "true" : "false");
    if (r.g2.on) {
        char gl[200];
        std::snprintf(gl, sizeof(gl), ",\"guest2_exit_code\":%lu,\"guest2_alive_s\":%.2f,\"guest2_cpu_s\":%.2f,\"guest2_saves_redirected\":%s", r.g2.exit_code,
                      r.g2.lifetime_s, r.g2.cpu_s, r.g2.redirected ? "true" : "false");
        j += gl;
        j += ",\"guest2_saves_evidence\":\"" + te::JsonEscape(r.g2.evidence) + "\",\"guest2_scratch_changes\":" + JsonList(guest2_scratch_changes);
    }
    j += ",\"players\":" + std::to_string(r.scenario.role == "host" ? r.scenario.players : 1u) + ",\"fakes\":" + std::to_string(r.scenario.fakes);
    j += ",\"graphics_settings_cfg\":\"" + te::JsonEscape(appdir ? (a.settings_cfg.empty() ? std::string("low") : te::Narrow(a.settings_cfg)) : std::string()) + "\"";
    j += ",\"resources\":" + resources;
    j += ",\"steps\":[";
    for (std::size_t i = 0; i < r.results.size(); ++i) j += (i ? ",\n  " : "\n  ") + r.results[i];
    j += "]}\n";
    te::WriteFileAtomic(r.run + L"\\summary.json", j);
    if (!restored.ok && rc == 0) rc = 1;
    Progress(r, std::string("{\"event\":\"end\",\"result\":\"") + (rc == 0 ? "pass" : rc == 3 ? "violation" : "fail") + "\",\"exit\":" + std::to_string(rc) +
                    ",\"failures\":" + std::to_string(r.failures) + ",\"restored\":" + (restored.ok ? "true" : "false") + ",\"saves_unchanged\":" +
                    (saves.unchanged ? "true" : "false") + "}");
    Out("run %s (exit %d). Run folder: %s", rc == 0 ? "PASSED" : rc == 3 ? "STOPPED: SAFETY VIOLATION" : "FAILED", rc, te::Narrow(r.run).c_str());
    if (mutex) ReleaseMutex(mutex), CloseHandle(mutex);
    return rc;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    // Never a console window of our own: write to an inherited stdout (pipe or
    // file), else to the caller's console if it has one.
    HANDLE inherited = GetStdHandle(STD_OUTPUT_HANDLE);
    if (inherited && inherited != INVALID_HANDLE_VALUE && GetFileType(inherited) != FILE_TYPE_UNKNOWN) {
        g_stdout = inherited;
    } else if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        g_stdout = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (g_stdout == INVALID_HANDLE_VALUE) g_stdout = nullptr;
    }
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    Args a;
    std::string err;
    if (!ParseArgs(a, &err)) {
        Out("usage error: %s", err.c_str());
        return 2;
    }
    if (!a.restore.empty()) {
        OpenLog(te::FullPath(a.restore));
        Out("restore requested for %s", te::Narrow(a.restore).c_str());
        if (!te::FindProcesses(L"ds.exe").empty()) {
            Out("REFUSED: ds.exe is running; restore after it exits");
            return 2;
        }
        const te::GuardResult g = te::RestoreGameFolder(te::FullPath(a.restore));
        for (const std::string& n : g.notes) Out("restore: %s", n.c_str());
        const te::SavesCheck s = te::CheckAndRestoreSaves(te::FullPath(a.restore));
        if (s.ran) Out("saves: %s", s.unchanged ? "unchanged" : s.ok ? "CHANGED, restored and verified" : "CHANGED, restore INCOMPLETE");
        for (const std::string& n : s.notes) Out("saves: %s", n.c_str());
        return g.ok && s.ok ? 0 : 1;
    }
    if (a.run_dir.empty()) {
        Out("usage: --probe <exe> --run-dir <dir> | --game-dir <dir> --mod <dll> --scenario <file> --run-dir <dir> | --restore <run dir>");
        return 2;
    }
    OpenLog(te::FullPath(a.run_dir));
    Out("st_testenv_supervisor (pid %lu) started %s", GetCurrentProcessId(), te::IsoNow().c_str());
    if (!a.probe.empty()) return RunProbe(a);
    if (a.game_dir.empty() || a.mod.empty() || a.scenario.empty()) {
        Out("usage error: --game-dir, --mod and --scenario are required");
        return 2;
    }
    return RunGame(a);
}
