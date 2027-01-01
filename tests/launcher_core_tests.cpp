// Stranded Together launcher: pure-logic tests (no window, no game, no Steam).
// Join-code round trip, session.ini text, link-status parsing and its view,
// Steam library parsing and game-folder discovery, package.json and the
// winhttp.dll check (ours / foreign / disabled), the Debug page's options,
// redaction and the UI logic, plus a session activation/cleanup round trip
// and the real model in temporary fake game folders.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>

#include "core/core_install.hpp"
#include "core/core_model.hpp"
#include "core/core_paths.hpp"
#include "core/core_sandbox.hpp"
#include "core/core_session.hpp"
#include "core/core_split.hpp"
#include "core/core_text.hpp"
#include "core/core_textures.hpp"
#include "extract_plan.hpp"
#include "tex_hash.hpp"
#include "tex_manifest.hpp"
#include "tex_slots.hpp"
#include "launcher_join_code.hpp"
#include "launcher_model_mock.hpp"
#include "launcher_ui_logic.hpp"
#include "zip.hpp"
#include "mod/split_block_map.hpp"   // how a game opens the split screen control block
#include "mod/sandbox.hpp"   // the mod's side of the coop-guest folder name
#include "mod/fun_table.hpp"   // the Fun modes the launcher offers
#include "mod/body_table.hpp"   // the character list's source (compiled into the launcher)

using namespace st;
using namespace st::core;

namespace {
int g_checks = 0, g_failures = 0;

void Check(bool ok, const char* what, int line) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL (line %d): %s\n", line, what);
    }
}
#define CHECK(x) Check((x), #x, __LINE__)

// A directory junction at `link` (created) to `target` (FSCTL_SET_REPARSE_POINT; no admin rights needed). Removed with
// RemoveDirectoryW(link), which never touches the target.
bool MakeJunction(const std::wstring& link, const std::wstring& target) {
    wchar_t full[MAX_PATH * 2] = {};
    if (!GetFullPathNameW(target.c_str(), MAX_PATH * 2, full, nullptr)) return false;
    const std::wstring sub = std::wstring(L"\\??\\") + full;
    if (!CreateDirectoryW(link.c_str(), nullptr)) return false;
    HANDLE h = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        RemoveDirectoryW(link.c_str());
        return false;
    }
    // REPARSE_DATA_BUFFER, MountPointReparseBuffer: tag, data length, reserved, then four USHORT offsets / lengths and
    // the substitute name and an empty print name, each NUL terminated.
    const USHORT sub_bytes = static_cast<USHORT>(sub.size() * sizeof(wchar_t));
    const USHORT data_len = static_cast<USHORT>(8 + sub_bytes + sizeof(wchar_t) + sizeof(wchar_t));
    std::string buf(8 + data_len, '\0');
    unsigned char* p = reinterpret_cast<unsigned char*>(&buf[0]);
    const ULONG tag = IO_REPARSE_TAG_MOUNT_POINT;
    const USHORT fields[4] = {0, sub_bytes, static_cast<USHORT>(sub_bytes + sizeof(wchar_t)), 0};
    std::memcpy(p, &tag, 4);
    std::memcpy(p + 4, &data_len, 2);
    std::memcpy(p + 8, fields, sizeof(fields));
    std::memcpy(p + 16, sub.c_str(), sub_bytes);
    DWORD got = 0;
    const BOOL ok = DeviceIoControl(h, 0x000900A4 /* FSCTL_SET_REPARSE_POINT */, p, static_cast<DWORD>(buf.size()), nullptr, 0, &got, nullptr);
    CloseHandle(h);
    if (!ok) RemoveDirectoryW(link.c_str());
    return ok != 0;
}

// A fake Env: no processes, no registry, fixed clock.
class FakeEnv final : public Env {
public:
    std::int64_t now = 1763208000000;   // 2025-11-15T12:00:00Z
    std::int64_t NowMs() override { return now; }
    void SleepMs(std::uint32_t ms) override { now += ms; }
    Civil LocalTime(std::int64_t utc_ms) override { return CivilFromMs(utc_ms); }
    bool RegDword(bool hklm, const std::wstring& key, const std::wstring& name, std::uint32_t& out) override {
        if (!steam || hklm || key != L"Software\\Valve\\Steam\\ActiveProcess") return false;
        if (name == L"pid") out = steam_pid;
        else if (name == L"ActiveUser") out = active_user;
        else return false;
        return true;
    }
    bool RegString(bool hklm, const std::wstring& key, const std::wstring& name, std::wstring& out) override {
        if (steam_root.empty() || hklm || key != L"Software\\Valve\\Steam" || name != L"SteamPath") return false;
        out = steam_root;
        return true;
    }
    std::vector<ProcessRow> GameProcesses() override { return game_running ? std::vector<ProcessRow>{game} : std::vector<ProcessRow>{}; }
    bool ProcessStartMs(std::uint32_t pid, std::int64_t& start) override {
        const auto at = start_times.find(pid);
        if (at == start_times.end() || !ProcessAlive(pid)) return false;
        start = at->second;
        return true;
    }
    std::map<std::uint32_t, std::int64_t> start_times;
    bool ProcessAlive(std::uint32_t pid) override {
        return (pid == 777 && owner_alive) || (pid == 555 && steam && steam_pid_alive) || (pid == 9 && game_running) || alive.count(pid) != 0;
    }
    // The local two-instance test starts ds.exe directly: recorded, pid 31, 32, ...
    bool StartProcess(const std::wstring& exe, const std::wstring& cwd, const std::vector<std::wstring>& env_add,
                      std::uint32_t& pid_out) override {
        if (start_fails) return false;
        started.push_back(env_add);
        started_exe = exe;
        (void)cwd;
        pid_out = 30 + static_cast<std::uint32_t>(started.size());
        alive.insert(pid_out);
        return true;
    }
    std::vector<std::vector<std::wstring>> started;
    std::wstring started_exe;
    std::set<std::uint32_t> alive;
    bool start_fails = false;

    // Split screen
    std::vector<MonitorRow> Monitors() override { return monitors; }
    std::vector<PadRow> Pads() override { return pads; }
    std::vector<st::SplitAudioDevice> AudioOutputs() override {
        ++audio_listed;
        return audio;
    }
    std::vector<st::SplitAudioDevice> audio;
    int audio_listed = 0;
    MemoryRow Memory() override { return memory; }
    bool UdpPortFree(int port) override { return port != busy_port; }
    void* MapBlock(const std::string& name, std::size_t size, bool create) override {
        if (no_mapping || (create && blocks.count(name)) || (!create && !blocks.count(name))) return nullptr;
        if (create) blocks[name].assign(size / 8 + 1, 0);
        ++mapped;
        return blocks[name].data();
    }
    void UnmapBlock(void*) override { --mapped; }
    std::vector<std::uint64_t>& last_block() { return blocks.rbegin()->second; }   // (the tests forget the old one before a new start)
    st::split::SplitBlock* block() { return blocks.empty() ? nullptr : reinterpret_cast<st::split::SplitBlock*>(last_block().data()); }
    void SplitBackdrop(const std::vector<MonitorRow>& screens) override { backdrop = screens; }
    void SplitZOrder(const std::vector<std::uint32_t>& pids, bool release) override {
        zorder = pids;
        zorder_released = release;
    }
    bool PostCloseTo(std::uint32_t pid) override {
        if (no_window.count(pid)) return false;
        asked_to_close.push_back(pid);
        return true;
    }
    bool EndProcess(std::uint32_t pid, std::int64_t start) override {
        ended.push_back({pid, start});
        alive.erase(pid);
        return true;
    }
    void MinimiseSelf() override { ++minimised; }
    std::vector<MonitorRow> monitors, backdrop;
    std::vector<PadRow> pads;
    MemoryRow memory;
    int busy_port = 0, mapped = 0, minimised = 0;
    bool no_mapping = false, zorder_released = false;
    std::map<std::string, std::vector<std::uint64_t>> blocks;
    std::vector<std::uint32_t> zorder, asked_to_close;
    std::set<std::uint32_t> no_window;
    std::vector<std::pair<std::uint32_t, std::int64_t>> ended;
    bool ProcessNameRunning(const std::wstring& exe) override { return steam_exe && exe == L"steam.exe"; }
    std::string wine;                                  // "" = Windows
    std::map<std::wstring, std::wstring> env_vars;
    std::string WineVersion() override { return wine; }
    std::wstring EnvVar(const std::wstring& name) override { return env_vars.count(name) ? env_vars[name] : std::wstring(); }
    std::uint32_t CurrentPid() override { return 4242; }
    std::int64_t CurrentStartMs() override { return 0; }
    bool OpenUrl(const std::wstring& url) override {
        last_url = url;
        return true;
    }
    bool StartWatchdog(const std::wstring&, const std::string&, std::uint32_t& pid) override {
        pid = 0;
        return false;
    }
    bool SetClipboardText(const std::string&) override { return true; }
    bool GetClipboardText(std::string&) override { return false; }
    bool ClearClipboard() override { return true; }
    std::wstring DesktopDir() override { return {}; }
    std::wstring TempDir() override { return {}; }
    std::string OsVersion() override { return "test"; }

    bool game_running = false;
    bool owner_alive = false;
    bool steam = false;
    std::uint32_t steam_pid = 555;          // ActiveProcess\pid
    bool steam_pid_alive = true;            // false: Steam left a stale pid (it restarted itself)
    bool steam_exe = false;                 // a steam.exe process by name
    std::uint32_t active_user = 104729;     // ActiveProcess\ActiveUser
    std::wstring steam_root;   // HKCU\Software\Valve\Steam\SteamPath
    std::wstring last_url;
    ProcessRow game;
};

std::wstring NewTempDir(const wchar_t* prefix) {
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    const std::wstring dir = std::wstring(temp) + prefix + Wide(RandomHex(6));
    CreateDirectories(dir);
    return dir;
}

// Bytes that pass LooksLikeOurDll: a PE header, runtime proxy marker or legacy forwarder,
// and the mod folder's name in UTF-16 (what the real build carries).
std::string FakeDllWithMarker(const std::string& marker, const std::string& salt = "") {
    std::string b = "MZ";
    b.append(62, '\0');
    b += marker;
    b.append(8, '\0');
    for (char c : std::string("stranded_together")) {
        b.push_back(c);
        b.push_back('\0');
    }
    b += salt;
    return b;
}

std::string FakeOurDll(const std::string& salt = "") {
    return FakeDllWithMarker("DllCanUnloadNow=\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll.DllCanUnloadNow", salt);
}

std::string FakeRuntimeProxyDll(const std::string& salt = "") {
    return FakeDllWithMarker("StrandedTogether.WinHttpProxy.v1", salt);
}

std::string PackageJsonFor(const std::string& dll, const std::string& build_id, const std::string& exe = "") {
    std::string t = "{\"product\":\"stranded-together-package\",\"v\":1,\"version\":\"0.1.0\",\"build_id\":\"" + build_id +
                    "\",\"source_commit\":null,\"files\":[{\"path\":\"winhttp.dll\",\"sha256\":\"" + Sha256Hex(dll) + "\",\"size\":" +
                    std::to_string(dll.size()) + "}";
    if (!exe.empty()) t += ",{\"path\":\"StrandedTogether.exe\",\"sha256\":\"" + Sha256Hex(exe) + "\"}";
    return t + "]}";
}

void JoinCodes() {
    const std::string secret = "K7RD3WQ9MP2XVB6TZHN4";
    const std::uint64_t host = kSteamIdBase + 104729ull;
    const std::string code = FormatJoinCode(secret, host);
    CHECK(code.size() == 49);
    CHECK(code.rfind("DST1-", 0) == 0);
    CHECK(code.find("@" + Decimal(host)) != std::string::npos);
    std::string s;
    std::uint64_t h = 0;
    CHECK(ParseJoinCode(code, s, h) && s == secret && h == host);
    // Tolerant input: lower case, blanks, the invite prefix, O for 0.
    std::string loose = code;
    for (char& c : loose)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    CHECK(ParseJoinCode("  " + loose + "\r\n", s, h) && s == secret);
    CHECK(ParseJoinCode("+stranded_join " + code, s, h) && h == host);
    CHECK(CheckJoinCode(code, 0).ok);
    CHECK(!CheckJoinCode(code, host).ok);   // own code
    CHECK(CheckJoinCode("", 0).message.empty());
    CHECK(!CheckJoinCode("MGS2-AAAAA-AAAAA-AAAAA-AAAAA-AA@76561197960265729", 0).ok);
    std::string typo = code;
    typo[7] = typo[7] == 'Q' ? 'R' : 'Q';
    CHECK(!CheckJoinCode(typo, 0).ok);
    CHECK(!CheckJoinCode(code.substr(0, code.find('@')), 0).ok);
    CHECK(FormatJoinCode("short", host).empty());
    {
        // Round 49 (M2 G11): the version suffix. Old codes still check; a code of another version is refused with both.
        CHECK(JoinCodeVersion("0.52.0+git-abc123") == "0.52.0" && JoinCodeVersion("1.0.0") == "1.0.0" && JoinCodeVersion("dev").empty());
        const std::string vcode = FormatJoinCode(secret, host, "0.52.0");
        CHECK(vcode == code + "#0.52.0" && FormatJoinCode(secret, host, "") == code && FormatJoinCode(secret, host, "x.y").empty());
        CHECK(ParseJoinCode(vcode, s, h) && s == secret && h == host);
        CHECK(CheckJoinCode(vcode, 0, "0.52.0").ok && CheckJoinCode(code, 0).ok && CheckJoinCode(vcode, 0).ok);
        // Round 49 (M15 G130): a code without a version comes from an older Stranded Together: refused before launch.
        const CodeCheck older = CheckJoinCode(code, 0, "0.52.0");
        CHECK(!older.ok && older.message.find("older") != std::string::npos && older.message.find("0.52.0") != std::string::npos);
        CHECK(!CheckJoinCode("+stranded_join " + code, 0, "1.0.0").ok && CheckJoinCode("+stranded_join " + vcode, 0, "0.52.0").ok);
        const CodeCheck other = CheckJoinCode(vcode, 0, "0.53.0");
        CHECK(!other.ok && other.message.find("0.52.0") != std::string::npos && other.message.find("0.53.0") != std::string::npos);
        CHECK(!CheckJoinCode(code + "#abc", 0).ok && CheckJoinCode(code + "#abc", 0).message.find("version") != std::string::npos);
        CHECK(ParseJoinCode("+stranded_join " + vcode, s, h) && h == host);
    }
    CHECK(IsCanonicalSecret(NewSecret()));
}

void SessionIniText() {
    SessionIni host;
    host.role = "host";
    host.secret = "K7RD3WQ9MP2XVB6TZHN4";
    std::string text, error;
    CHECK(MakeSessionIniText(host, text, error));
    CHECK(IsGeneratedIniText(text));
    CHECK(text.find("role=host\n") != std::string::npos);
    CHECK(text.find("shots_") == std::string::npos);  // shots (docs/enemy-sync.md 7.5): on by default, only shots_sync=0 is ever written
    CHECK(text.find("enemy_") == std::string::npos);  // enemy sync (docs/enemy-sync.md 8): no enemy_* key while the mod's defaults hold
    CHECK(text.find("mule_theft") == std::string::npos);  // round 43 (M9 G73 review fix): opt-in only (default 0); the launcher never writes it
    CHECK(text.find("transport=steam\n") != std::string::npos);
    CHECK(text.find("secret=K7RD3WQ9MP2XVB6TZHN4\n") != std::string::npos);
    CHECK(text.find("send_hz=30\n") != std::string::npos);
    CHECK(text.find("interp_delay_ms=100\n") != std::string::npos);
    CHECK(text.find("echo_delay_s=2\n") != std::string::npos);
    CHECK(text.find("echo_offset_m=1.5\n") != std::string::npos);
    CHECK(text.find("verbose=0\n") != std::string::npos);
    CHECK(text.find("partner_activate=1\n") != std::string::npos);
    CHECK(text.find("debug_menu=1\n") != std::string::npos);
    CHECK(text.find("debug_menu_key=F9\n") != std::string::npos);
    CHECK(text.find("one_shot=1\n") != std::string::npos);   // every launch is consumed by the mod
    CHECK(text.find("session.last.ini") != std::string::npos);
    CHECK(text.find("udp_") == std::string::npos);
    CHECK(text.find("peer_steamid") == std::string::npos);
    CHECK(text.find('\r') == std::string::npos);

    SessionIni guest = host;
    guest.role = "guest";
    CHECK(!MakeSessionIniText(guest, text, error));   // Steam guest needs the host's id
    guest.peer_steamid = "76561197960370457";
    guest.name = "Sam Porter";
    CHECK(MakeSessionIniText(guest, text, error));
    // shots (docs/enemy-sync.md 7.5): with the Debug page's gunfire ticked (the default) no shots_* key (the mod's defaults hold)
    CHECK(text.find("shots_") == std::string::npos);
    CHECK(text.find("enemy_") == std::string::npos);  // enemy sync (docs/enemy-sync.md 8): no enemy_* key while the mod's defaults hold
    SessionIni back;
    CHECK(ParseSessionIniText(text, back, error));
    CHECK(back.role == "guest" && back.peer_steamid == guest.peer_steamid && back.secret == guest.secret && back.name == "Sam Porter");
    CHECK(back.echo_delay_s == 2.0 && back.echo_offset_m == 1.5 && back.send_hz == 30);
    CHECK(back.one_shot && back.debug_menu && back.debug_menu_key == 9 && back.partner_activate);

    // The Debug page's keys round-trip.
    SessionIni dbg = guest;
    dbg.debug_menu = false;
    dbg.debug_menu_key = 12;
    dbg.partner_activate = false;
    dbg.verbose = true;
    dbg.send_hz = 60;
    dbg.interp_delay_ms = 250;
    dbg.echo_delay_s = 3.5;
    dbg.echo_offset_m = 0.25;
    CHECK(MakeSessionIniText(dbg, text, error));
    CHECK(text.find("debug_menu=0\ndebug_menu_key=F12\n") != std::string::npos && text.find("partner_activate=0\n") != std::string::npos);
    CHECK(text.find("echo_delay_s=3.5\n") != std::string::npos && text.find("echo_offset_m=0.25\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.debug_menu && back.debug_menu_key == 12 && !back.partner_activate && back.verbose &&
          back.send_hz == 60 && back.interp_delay_ms == 250 && back.echo_delay_s == 3.5);
    dbg.debug_menu_key = 13;
    CHECK(!MakeSessionIniText(dbg, text, error));
    dbg.debug_menu_key = 9;
    dbg.echo_delay_s = 10.5;   // the mod's range is 0..10
    CHECK(!MakeSessionIniText(dbg, text, error));
    dbg.echo_delay_s = 2.0;
    dbg.one_shot = false;
    CHECK(MakeSessionIniText(dbg, text, error) && text.find("one_shot=0\n") != std::string::npos);
    CHECK(ParseFunctionKey("F9") == 9 && ParseFunctionKey("f12") == 12 && ParseFunctionKey("F13") == 0 && ParseFunctionKey("F0") == 0 &&
          ParseFunctionKey("F09") == 0 && ParseFunctionKey("0x78") == 0 && FunctionKeyName(1) == "F1" && FunctionKeyName(0).empty());

    // Debug tools only: role=solo, no secret.
    SessionIni solo;
    solo.role = "solo";
    solo.transport = "udp";
    solo.udp_peer = "127.0.0.1";
    solo.udp_port_local = 27555;
    solo.udp_port_peer = 27556;
    CHECK(MakeSessionIniText(solo, text, error) && text.find("role=solo\n") != std::string::npos && text.find("secret") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.role == "solo");
    solo.secret = "K7RD3WQ9MP2XVB6TZHN4";
    CHECK(!MakeSessionIniText(solo, text, error));

    SessionIni udp = guest;
    udp.transport = "udp";
    udp.udp_peer = "10.0.0.7";
    udp.udp_port_local = 27555;
    udp.udp_port_peer = 27556;
    CHECK(MakeSessionIniText(udp, text, error));
    CHECK(text.find("udp_peer=10.0.0.7\nudp_port_local=27555\nudp_port_peer=27556\n") != std::string::npos);
    udp.udp_peer = "10.0.0";
    CHECK(!MakeSessionIniText(udp, text, error));
    udp.udp_peer = "10.0.0.7";
    udp.udp_port_peer = 70000;
    CHECK(!MakeSessionIniText(udp, text, error));

    SessionIni echo;
    echo.role = "echo";
    echo.transport = "udp";
    echo.udp_peer = "127.0.0.1";
    echo.udp_port_local = 27555;
    echo.udp_port_peer = 27556;
    CHECK(MakeSessionIniText(echo, text, error));
    CHECK(text.find("secret=") == std::string::npos);

    SessionIni bad = host;
    bad.role = "spectator";
    CHECK(!MakeSessionIniText(bad, text, error));
    bad = host;
    bad.name = "a=b";
    CHECK(!MakeSessionIniText(bad, text, error));
    bad = host;
    bad.secret = "k7rd3wq9mp2xvb6tzhn4";   // not canonical
    CHECK(!MakeSessionIniText(bad, text, error));

    // A hand-written file (CRLF, BOM, comments) parses.
    CHECK(ParseSessionIniText("\xEF\xBB\xBF# test\r\nrole = echo\r\n; c\r\nverbose=1\r\n", back, error) && back.role == "echo" && back.verbose &&
          !back.one_shot);
    CHECK(!ParseSessionIniText("role=solo\ndebug_menu_key=F13\n", back, error));
    CHECK(!ParseSessionIniText("role=host\nsend_hz=0\n", back, error));
    CHECK(!IsGeneratedIniText("role=host\n"));
}

// The character choice (native/mod/body_table.cpp's offered bodies) and the partner body in session.ini.
void Characters() {
    // The list is the table's offered bodies, in id order, Sam first (ids 1-16 and 64 of ids 17-86 are proven in game:
    // docs/real-partner-body.md section 48).
    const std::vector<CharacterChoice> list = OfferedCharacters();
    CHECK(list.size() == 80);
    CHECK(IsOfferedCharacter("cliff_fbk") && IsOfferedCharacter("soldier_afghan") && !IsOfferedCharacter("amelie_gold") &&
          !IsOfferedCharacter("security_v02b"));
    if (list.size() >= 16) {
        CHECK(list[0].key == "sam" && list[1].key == "porter" && list[2].key == "fragile" && list[3].key == "diehardman" &&
              list[4].key == "cliff" && list[6].key == "deadman" && list[15].key == "fragile_suit");
        CHECK(list[0].label == "Sam (porter suit)" && list[2].label == "Fragile" && list[4].label == "Cliff Unger" &&
              list[7].label == "Heartman");
    }
    CHECK(IsOfferedCharacter("fragile") && IsOfferedCharacter("deadman") && !IsOfferedCharacter("Fragile") &&
          !IsOfferedCharacter("gandalf") && !IsOfferedCharacter(""));
    CHECK(CharacterKeyOrSam("Fragile") == "fragile" && CharacterKeyOrSam("cliff") == "cliff" && CharacterKeyOrSam("Higgs") == "higgs");
    CHECK(CharacterKeyOrSam("gandalf") == "sam");   // not in the table
    CHECK(CharacterKeyOrSam("nobody") == "sam" && CharacterKeyOrSam("") == "sam");
    CHECK(CharacterLabel("diehardman") == "Die-Hardman" && CharacterLabel("nobody") == "Sam (porter suit)");
    // Either player (host or guest) plays any offered character (2026-12-08: no Debug gate). The defaults: the host Sam,
    // the guest Fragile (porter suit).
    CHECK(std::string(kGuestCharacter) == "fragile_suit" && IsOfferedCharacter(kGuestCharacter) &&
          CharacterLabel(kGuestCharacter) == "Fragile (porter suit)");
    CHECK(std::string(kHostCharacter) == "sam" && IsOfferedCharacter(kHostCharacter) && CharacterLabel(kHostCharacter) == "Sam (porter suit)");
    CHECK(IsBasicCharacter("sam") && IsBasicCharacter("fragile_suit") && !IsBasicCharacter("fragile") && !IsBasicCharacter("Sam") &&
          !IsBasicCharacter("cliff") && !IsBasicCharacter(""));
    CHECK(IsRecommendedCharacter("sam") && IsRecommendedCharacter("fragile_suit") && IsRecommendedCharacter("porter") &&
          !IsRecommendedCharacter("fragile") && !IsRecommendedCharacter("cliff") && !IsRecommendedCharacter("Porter") && !IsRecommendedCharacter(""));
    CHECK(CharacterLabel("porter") == "Porter");
    CHECK(CharacterPickOrDefault("Cliff", kGuestCharacter) == "cliff" && CharacterPickOrDefault("sam", kGuestCharacter) == "sam" &&
          CharacterPickOrDefault("gandalf", kGuestCharacter) == "fragile_suit" && CharacterPickOrDefault("", kGuestCharacter) == "fragile_suit");
    CHECK(CharacterPickOrDefault("Fragile_Suit", kHostCharacter) == "fragile_suit" && CharacterPickOrDefault("", kHostCharacter) == "sam" &&
          CharacterPickOrDefault("gandalf", kHostCharacter) == "sam");
    // any offered body for either default; anything else falls back to the default
    CHECK(PickCharacter("sam", kGuestCharacter) == "sam" && PickCharacter("fragile_suit", kGuestCharacter) == "fragile_suit" &&
          PickCharacter("cliff", kGuestCharacter) == "cliff" && PickCharacter("gandalf", kGuestCharacter) == "fragile_suit");
    CHECK(PickCharacter("fragile_suit", kHostCharacter) == "fragile_suit" && PickCharacter("sam", kHostCharacter) == "sam" &&
          PickCharacter("cliff", kHostCharacter) == "cliff" && PickCharacter("", kHostCharacter) == "sam" &&
          PickCharacter("Fragile_suit", kHostCharacter) == "fragile_suit" && PickCharacter("gandalf", kHostCharacter) == "sam");
    {
        // the list: Recommended (Sam, Fragile (porter suit), Porter) on top, then every other offered body sorted by label
        const std::vector<CharacterChoice> all = CharacterChoices();
        CHECK(all.size() == bodies::OfferedCount());
        CHECK(all.size() >= 3 && all[0].key == "sam" && all[0].recommended && all[0].label == "Sam (porter suit)" && all[1].key == "fragile_suit" &&
              all[1].recommended && all[1].label == "Fragile (porter suit)" && all[2].key == "porter" && all[2].recommended && all[2].label == "Porter");
        for (std::size_t i = 3; i < all.size(); ++i) {
            CHECK(!all[i].recommended && IsOfferedCharacter(all[i].key));
            if (i > 3) CHECK(all[i - 1].label <= all[i].label);
        }
        for (std::size_t i = 0; i < all.size(); ++i)
            for (std::size_t j = i + 1; j < all.size(); ++j) CHECK(all[i].key != all[j].key);
    }
    {
        // Saved choices from before (no "character_defaults"): the old default "sam" (or nothing) becomes
        // Fragile (porter suit), a real pick is kept; with the marker, "sam" is a pick like any other.
        json::Value old = json::Value::Object();
        CHECK(GuestPickFromSettings(old, "sam") == "fragile_suit" && GuestPickFromSettings(old, "") == "fragile_suit" &&
              GuestPickFromSettings(old, "cliff") == "cliff" && GuestPickFromSettings(old, "fragile") == "fragile" &&
              GuestPickFromSettings(old, "gandalf") == "fragile_suit" && GuestPickFromSettings(old, "Sam") == "fragile_suit" &&
              GuestPickFromSettings(old, "Cliff") == "cliff");
        old["character_defaults"] = kCharacterDefaults;
        CHECK(GuestPickFromSettings(old, "sam") == "sam" && GuestPickFromSettings(old, "") == "fragile_suit");
    }

    std::string text, error;
    SessionIni back;
    // The host's key: written for every host, sam when nothing was asked for, else his pick as chosen.
    SessionIni host;
    host.role = "host";
    host.secret = "K7RD3WQ9MP2XVB6TZHN4";
    CHECK(MakeSessionIniText(host, text, error) && text.find("my_character=sam\n") != std::string::npos);
    CHECK(text.find("partner_body") == std::string::npos);   // not set: the mod's default
    host.my_character = "fragile_suit";   // a Fragile host
    host.partner_body = "real";
    CHECK(MakeSessionIniText(host, text, error) && text.find("my_character=fragile_suit\n") != std::string::npos &&
          text.find("my_character=sam") == std::string::npos && text.find("partner_body=real\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.my_character == "fragile_suit" && back.partner_body == "real");
    // The host's key is checked like any other: only offered keys, exact spelling.
    host.my_character = "gandalf";
    CHECK(!MakeSessionIniText(host, text, error) && error.find("my_character") != std::string::npos);
    host.my_character = "Fragile_suit";
    CHECK(!MakeSessionIniText(host, text, error));
    host.my_character = "fragile";
    // The guest's key goes out as chosen.
    SessionIni guest = host;
    guest.role = "guest";
    guest.peer_steamid = "76561197960370457";
    guest.partner_body = "holo";
    CHECK(MakeSessionIniText(guest, text, error) && text.find("my_character=fragile\n") != std::string::npos &&
          text.find("partner_body=holo\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.my_character == "fragile" && back.partner_body == "holo");
    guest.my_character.clear();   // not chosen: not written (the mod sends sam)
    CHECK(MakeSessionIniText(guest, text, error) && text.find("my_character") == std::string::npos);
    // Only offered keys (exact spelling); partner_body only real or holo.
    guest.my_character = "gandalf";
    CHECK(!MakeSessionIniText(guest, text, error) && error.find("fragile") != std::string::npos);
    guest.my_character = "Fragile";
    CHECK(!MakeSessionIniText(guest, text, error));
    guest.my_character = "cliff";
    guest.partner_body = "marker";
    CHECK(!MakeSessionIniText(guest, text, error));
    guest.partner_body = "real";
    CHECK(MakeSessionIniText(guest, text, error) && text.find("my_character=cliff\n") != std::string::npos);
    // Echo and solo carry the choice too (harmless without a partner).
    SessionIni echo;
    echo.role = "echo";
    echo.transport = "udp";
    echo.udp_peer = "127.0.0.1";
    echo.udp_port_local = 27555;
    echo.udp_port_peer = 27556;
    echo.my_character = "porter";
    CHECK(MakeSessionIniText(echo, text, error) && text.find("my_character=porter\n") != std::string::npos);
    // Self view: written for any role whose character is set and not sam; parsed back.
    CHECK(text.find("self_character") == std::string::npos);   // off unless asked
    echo.self_character = true;
    CHECK(MakeSessionIniText(echo, text, error) && text.find("self_character=1\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.self_character && back.my_character == "porter");
    guest.self_character = true;
    guest.my_character = "fragile";
    CHECK(MakeSessionIniText(guest, text, error) && text.find("self_character=1\n") != std::string::npos);
    guest.my_character = "sam";   // Sam needs no self view
    CHECK(MakeSessionIniText(guest, text, error) && text.find("self_character") == std::string::npos);
    guest.my_character.clear();
    CHECK(MakeSessionIniText(guest, text, error) && text.find("self_character") == std::string::npos);
    // The host alike: a Fragile host gets the self view, a Sam host (picked or by default) none.
    host.self_character = true;
    host.my_character = "fragile_suit";
    CHECK(MakeSessionIniText(host, text, error) && text.find("my_character=fragile_suit\n") != std::string::npos &&
          text.find("self_character=1\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.self_character && back.my_character == "fragile_suit");
    host.self_character = false;   // the Debug option off (or Hologram): no self view, the pick still goes out
    CHECK(MakeSessionIniText(host, text, error) && text.find("my_character=fragile_suit\n") != std::string::npos &&
          text.find("self_character") == std::string::npos);
    host.self_character = true;
    host.my_character = "sam";   // a Sam host needs no self view
    CHECK(MakeSessionIniText(host, text, error) && text.find("my_character=sam\n") != std::string::npos &&
          text.find("self_character") == std::string::npos);
    host.my_character.clear();   // nothing picked: sam
    CHECK(MakeSessionIniText(host, text, error) && text.find("my_character=sam\n") != std::string::npos &&
          text.find("self_character") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.self_character && back.my_character == "sam");
    // A Sam guest: the pick goes out, no self view (the guest's default is Fragile, but Sam is always allowed).
    guest.my_character = "sam";
    guest.self_character = true;
    CHECK(MakeSessionIniText(guest, text, error) && text.find("my_character=sam\n") != std::string::npos &&
          text.find("self_character") == std::string::npos);
    // Both the same: two Fragile players, each with the self view.
    host.my_character = guest.my_character = "fragile_suit";
    std::string host_text, guest_text;
    CHECK(MakeSessionIniText(host, host_text, error) && MakeSessionIniText(guest, guest_text, error));
    CHECK(host_text.find("my_character=fragile_suit\n") != std::string::npos && host_text.find("self_character=1\n") != std::string::npos &&
          guest_text.find("my_character=fragile_suit\n") != std::string::npos && guest_text.find("self_character=1\n") != std::string::npos);
    // ... or two Sams, neither with it.
    host.my_character = guest.my_character = "sam";
    CHECK(MakeSessionIniText(host, host_text, error) && MakeSessionIniText(guest, guest_text, error));
    CHECK(host_text.find("my_character=sam\n") != std::string::npos && host_text.find("self_character") == std::string::npos &&
          guest_text.find("my_character=sam\n") != std::string::npos && guest_text.find("self_character") == std::string::npos);
    host.my_character.clear();
    host.self_character = false;
    CHECK(MakeSessionIniText(host, text, error) && ParseSessionIniText(text, back, error) && !back.self_character);
    // Name tags: the mod's default is on, so only name_tags=0 is written; parsed back either way.
    CHECK(text.find("name_tags") == std::string::npos && back.name_tags);
    host.name_tags = false;
    CHECK(MakeSessionIniText(host, text, error) && text.find("name_tags=0\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.name_tags);
    CHECK(ParseSessionIniText(text + "name_tags=1\n", back, error) && back.name_tags);
    // Player collision: the same pattern (default on, only partner_collision=0 written).
    CHECK(text.find("partner_collision") == std::string::npos && back.partner_collision);
    host.partner_collision = false;
    CHECK(MakeSessionIniText(host, text, error) && text.find("partner_collision=0\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.partner_collision);
    CHECK(ParseSessionIniText(text + "partner_collision=1\n", back, error) && back.partner_collision);
    // Vehicle hits: the same pattern (default on, only partner_vehicle_damage=0 written).
    CHECK(text.find("partner_vehicle_damage") == std::string::npos && back.partner_vehicle_damage);
    host.partner_vehicle_damage = false;
    CHECK(MakeSessionIniText(host, text, error) && text.find("partner_vehicle_damage=0\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.partner_vehicle_damage);
    CHECK(ParseSessionIniText(text + "partner_vehicle_damage=1\n", back, error) && back.partner_vehicle_damage);
    host.partner_vehicle_damage = true;
    // Gunfire: the same pattern (default on, only shots_sync=0 written; no other shots_* key ever).
    CHECK(MakeSessionIniText(host, text, error) && text.find("shots_") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.shots_sync);
    host.shots_sync = false;
    CHECK(MakeSessionIniText(host, text, error) && text.find("shots_sync=0\n") != std::string::npos);
    CHECK(text.find("shots_muzzle") == std::string::npos && text.find("shots_sound") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.shots_sync);
    CHECK(ParseSessionIniText(text + "shots_sync=1\n", back, error) && back.shots_sync);
    host.shots_sync = true;
    // Dev tools (the Debug page's checkbox): off by default and then not written; dev_tools=1 when set, parsed back; the
    // Debug options reach every session through ApplyDebugOptions (the Local test's two games too).
    CHECK(text.find("dev_tools") == std::string::npos && !back.dev_tools);
    host.dev_tools = true;
    CHECK(MakeSessionIniText(host, text, error) && text.find("dev_tools=1\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.dev_tools);
    host.dev_tools = false;
    {
        DebugOptions dbg;
        CHECK(!dbg.dev_tools);
        dbg.dev_tools = true;
        SessionIni applied;
        ApplyDebugOptions(dbg, applied);
        CHECK(applied.dev_tools);
    }
    // Self voice (docs/audio-research.md Phase 1): auto by default, written for every role, parsed back; only
    // auto / sam / mute; a file without it parses back as "" (the mod keeps Sam's voice).
    CHECK(SessionIni{}.self_voice == "auto");
    CHECK(MakeSessionIniText(host, text, error) && text.find("self_voice=auto\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.self_voice == "auto");
    guest.my_character = "fragile_suit";
    guest.self_voice = "sam";
    CHECK(MakeSessionIniText(guest, text, error) && text.find("self_voice=sam\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.self_voice == "sam");
    guest.self_voice = "mute";
    CHECK(MakeSessionIniText(guest, text, error) && text.find("self_voice=mute\n") != std::string::npos);
    guest.self_voice = "Mute";
    CHECK(!MakeSessionIniText(guest, text, error) && error.find("self_voice") != std::string::npos);
    guest.self_voice = "fragile";
    CHECK(!MakeSessionIniText(guest, text, error));
    guest.self_voice.clear();
    CHECK(MakeSessionIniText(guest, text, error) && text.find("self_voice") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.self_voice.empty());
    CHECK(!ParseSessionIniText(text + "self_voice=loud\n", back, error) && error.find("self_voice") != std::string::npos);
    // Partner voice (docs/audio-research.md Phase 2): voice_sync=1 written only when set, parsed back; absent = off.
    CHECK(!SessionIni{}.voice_sync);
    CHECK(MakeSessionIniText(guest, text, error) && text.find("voice_sync") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.voice_sync);
    guest.voice_sync = true;
    CHECK(MakeSessionIniText(guest, text, error) && text.find("voice_sync=1\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.voice_sync);
    host.voice_sync = true;
    CHECK(MakeSessionIniText(host, text, error) && text.find("voice_sync=1\n") != std::string::npos);
    host.voice_sync = false;
    // Round 48 (M14 G124): voice_subtitles=1 written only when set, parsed back; absent = off.
    CHECK(!SessionIni{}.voice_subtitles);
    CHECK(MakeSessionIniText(guest, text, error) && text.find("voice_subtitles") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.voice_subtitles);
    guest.voice_subtitles = true;
    CHECK(MakeSessionIniText(guest, text, error) && text.find("voice_subtitles=1\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.voice_subtitles);
    guest.voice_subtitles = false;
    // Partner sounds (docs/audio-research.md Phase 3): sound_sync=1 written only when set, parsed back; absent = off.
    CHECK(!SessionIni{}.sound_sync);
    CHECK(MakeSessionIniText(guest, text, error) && text.find("sound_sync") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.sound_sync);
    guest.sound_sync = true;
    CHECK(MakeSessionIniText(guest, text, error) && text.find("sound_sync=1\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.sound_sync);
    guest.sound_sync = false;
    host.sound_sync = true;
    CHECK(MakeSessionIniText(host, text, error) && text.find("sound_sync=1\n") != std::string::npos);
    host.sound_sync = false;
    // Partner sound volume (Phase 4): written only with sound_sync and below 100, parsed back; refused outside 0..100.
    CHECK(SessionIni{}.partner_volume == 100);
    guest.sound_sync = true;
    CHECK(MakeSessionIniText(guest, text, error) && text.find("partner_volume") == std::string::npos);
    guest.partner_volume = 40;
    CHECK(MakeSessionIniText(guest, text, error) && text.find("partner_volume=40\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.partner_volume == 40);
    guest.partner_volume = 0;
    CHECK(MakeSessionIniText(guest, text, error) && text.find("partner_volume=0\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.partner_volume == 0);
    guest.sound_sync = false;
    CHECK(MakeSessionIniText(guest, text, error) && text.find("partner_volume") == std::string::npos);  // no partner sounds: not written
    guest.sound_sync = true;
    guest.partner_volume = 101;
    CHECK(!MakeSessionIniText(guest, text, error));
    guest.partner_volume = -1;
    CHECK(!MakeSessionIniText(guest, text, error));
    CHECK(!ParseSessionIniText("partner_volume=150\n", back, error) && !ParseSessionIniText("partner_volume=x\n", back, error));
    guest.partner_volume = 100;
    guest.sound_sync = false;
}

void StatusParse() {
    const std::string text =
        "{\"v\":1,\"pid\":1234,\"state\":\"connected\",\"transport\":\"udp\",\"route\":\"direct\",\"peer\":\"Fragile\",\"rtt_ms\":31,"
        "\"remote\":\"spawning\",\"reason\":\"\",\"code\":\"\",\"time_utc\":\"2025-11-15T12:00:00Z\"}";
    const json::Value s = ParseStatusText(text, 0);
    CHECK(s.is_object());
    CHECK(ParseStatusText(text, 1234).is_object());
    CHECK(ParseStatusText(text, 99).is_null());
    CHECK(ParseStatusText("{\"v\":1}", 0).is_null());
    CHECK(ParseStatusText("not json", 0).is_null());
    std::int64_t t = 0;
    ParseUtc("2025-11-15T12:00:14Z", t);
    CHECK(StatusTimeFresh(s, t));
    ParseUtc("2025-11-15T12:00:16Z", t);
    CHECK(!StatusTimeFresh(s, t));

    StatusView v = StatusViewOf(s, true, "guest");
    CHECK(v.connected && v.rtt_ms == 31 && v.tone == StatusView::Tone::good);
    CHECK(v.headline == "Connected to Fragile");
    CHECK(v.detail.find("appearing") != std::string::npos);
    v = StatusViewOf(s, false, "guest");
    CHECK(!v.connected && v.rtt_ms == 0 && v.headline == "The game is not responding");
    v = StatusViewOf(json::Value(), false, "host");
    CHECK(v.headline == "Waiting for the mod");
    CHECK(StatusViewOf(s, true, "guest").features_off.empty());   // an older mod / everything on: no key
    {
        json::Value off = s;
        off["features_off"] = "host_save=0 (the launcher's Debug > Host holds the save is off)";
        CHECK(StatusViewOf(off, true, "host").features_off.find("host_save=0") == 0);
    }

    for (const char* state : {"idle", "listening", "waiting", "connecting", "handshake", "reconnecting", "lost", "rejected", "error"}) {
        json::Value x = s;
        x["state"] = state;
        const StatusView sv = StatusViewOf(x, true, "host");
        CHECK(!sv.connected && !sv.headline.empty() && !sv.detail.empty());
    }
    json::Value lost = s;
    lost["state"] = "lost";
    lost["reason"] = "peer timed out";
    CHECK(StatusViewOf(lost, true, "host").detail.find("peer timed out") != std::string::npos);
    json::Value echo = s;
    echo["state"] = "idle";
    echo["remote"] = "visible";
    CHECK(StatusViewOf(echo, true, "echo").connected);
    // What the mod really writes: echo's own state, "off" before the link starts, steam:<id64> peers.
    echo["state"] = "echo";
    CHECK(StatusViewOf(echo, true, "echo").headline == "Solo test running");
    json::Value off = s;
    off["state"] = "off";
    off["reason"] = "";
    CHECK(StatusViewOf(off, true, "guest").headline == "Co-op is starting");
    off["reason"] = "no host SteamID in session.ini";
    const StatusView offv = StatusViewOf(off, true, "guest");
    CHECK(offv.tone == StatusView::Tone::bad && offv.detail.find("no host SteamID") != std::string::npos);
    CHECK(PeerDisplay("steam:76561197960370457") == "Steam player ...0457");
    CHECK(PeerDisplay("192.168.1.20:27555") == "192.168.1.20:27555");
    CHECK(PeerDisplay("") == "");
    json::Value steam_peer = s;
    steam_peer["peer"] = "steam:76561197960370457";
    const StatusView sp = StatusViewOf(steam_peer, true, "host");
    CHECK(sp.headline == "Connected to Steam player ...0457" && sp.headline.find("7656119") == std::string::npos);
    // Round 49 (M2 G10 / G11 / G15): the mod's "net" object, the Steam restart state, the host's reason, a slow connect.
    {
        json::Value n = s;
        json::Value net;
        net["loss_permille"] = 12;
        net["jitter_ms"] = 4;
        net["tx_kbs"] = 12.5;
        net["rx_kbs"] = 2.0;
        net["connecting_s"] = 0;
        net["reject"] = "";
        n["net"] = net;
        n["state"] = "connected";
        CHECK(StatusViewOf(n, true, "guest").quality == "Loss 1.2 %, jitter 4 ms, up 12.5 KB/s, down 2.0 KB/s");
        CHECK(StatusViewOf(s, true, "guest").quality.empty());   // an older mod: no net object
        n["state"] = "connecting";
        n["transport"] = "steam";
        CHECK(StatusViewOf(n, true, "guest").detail.find("few seconds") != std::string::npos);
        n["net"]["connecting_s"] = 75;
        const StatusView slow = StatusViewOf(n, true, "guest");
        CHECK(slow.headline.find("Still connecting") == 0 && slow.tone == StatusView::Tone::warn &&
              slow.detail.find("same Stranded Together version") != std::string::npos && slow.detail.find("Steam is online") != std::string::npos);
        n["state"] = "retrying";
        n["net"]["connecting_s"] = 0;
        const StatusView retry = StatusViewOf(n, true, "guest");
        CHECK(retry.headline == "Waiting for Steam" && retry.tone == StatusView::Tone::warn);
        n["state"] = "rejected";
        n["net"]["reject"] = "build_mismatch";
        const StatusView rej = StatusViewOf(n, true, "guest");
        CHECK(rej.tone == StatusView::Tone::bad && rej.detail.find("different Stranded Together versions") != std::string::npos);
    }
}

void Discovery() {
    const std::string vdf =
        "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Program Files (x86)\\\\Steam\"\n\t}\n"
        "\t\"1\"\n\t{\n\t\t\"path\"\t\t\"D:\\\\SteamLibrary\"\n\t}\n}\n";
    const auto libs = SteamLibraryPathsFromVdf(vdf);
    CHECK(libs.size() == 2 && libs[1] == L"D:\\SteamLibrary");
    CHECK(InstallDirFromManifest("\"AppState\"\n{\n\t\"appid\"\t\t\"1850570\"\n\t\"installdir\"\t\t\"DS DC\"\n}\n") == "DS DC");
    CHECK(InstallDirFromManifest("") == "DEATH STRANDING DIRECTORS CUT");
    const InstancePaths p = GetInstancePaths(L"C:\\Games\\DS");
    CHECK(p.exe == L"C:\\Games\\DS\\ds.exe");
    CHECK(p.mod_dll == L"C:\\Games\\DS\\winhttp.dll");
    CHECK(p.session_ini == L"C:\\Games\\DS\\stranded_together\\session.ini");
    CHECK(p.link_status == L"C:\\Games\\DS\\stranded_together\\link-status.json");
    CHECK(p.mod_log == L"C:\\Games\\DS\\stranded_together\\stranded_together.log");
    CHECK(p.package_json == L"C:\\Games\\DS\\stranded_together\\package.json");
    CHECK(p.session_last_ini == L"C:\\Games\\DS\\stranded_together\\session.last.ini");
    CHECK(p.mod_dll_disabled == L"C:\\Games\\DS\\winhttp.dll.disabled");
    CHECK(p.crash_report == L"C:\\Games\\DS\\error.txt");
    CHECK(p.launcher_exe == L"C:\\Games\\DS\\StrandedTogether.exe");
    CHECK(PlayMutexName(L"C:\\Games\\DS") == PlayMutexName(L"c:\\games\\ds\\"));
    CHECK(!GamePathProblem(L"C:\\").empty());

    // Steam's game folder from HKCU SteamPath -> libraryfolders.vdf -> appmanifest installdir.
    const std::wstring root = NewTempDir(L"st-launcher-steam-");
    const std::wstring steam = JoinPath2(root, L"Steam");
    const std::wstring lib = JoinPath2(root, L"Library2");
    const std::wstring game = JoinPath2(lib, L"steamapps\\common\\DS DC");
    std::string error;
    CHECK(CreateDirectories(JoinPath2(steam, L"steamapps")) && CreateDirectories(game));
    std::string escaped;
    for (char c : Utf8(lib)) {
        escaped.push_back(c);
        if (c == '\\') escaped.push_back('\\');
    }
    CHECK(WriteAtomic(JoinPath2(steam, L"steamapps\\libraryfolders.vdf"),
                      "\"libraryfolders\"\n{\n\t\"1\"\n\t{\n\t\t\"path\"\t\t\"" + escaped + "\"\n\t}\n}\n", true, error));
    CHECK(WriteAtomic(JoinPath2(lib, L"steamapps\\appmanifest_1850570.acf"), std::string("\"AppState\"\n{\n\t\"installdir\"\t\t\"DS DC\"\n}\n"),
                      true, error));
    FakeEnv env;
    CHECK(FindGameFolders(env).empty());
    env.steam_root = steam;
    CHECK(FindGameFolders(env).empty());   // no ds.exe yet
    CHECK(WriteAtomic(JoinPath2(game, L"ds.exe"), std::string(), true, error));
    const auto found = FindGameFolders(env);
    CHECK(found.size() == 1 && IEquals(found[0], game));
    {
        // The launcher started from a download folder: the wrong-folder page offers Steam's copy.
        const std::wstring downloads = JoinPath2(root, L"Downloads");
        CHECK(CreateDirectories(downloads));
        auto m = MakeRealModelWithEnv(downloads, std::make_shared<FakeEnv>(env));
        CHECK(m->phase() == Phase::not_in_game_folder && IEquals(Wide(m->discovered_game_dir()), game));
    }
    RemoveTree(root);
}

// package.json and what winhttp.dll is.
void PackageAndMod() {
    const std::string dll = FakeOurDll("build-a");
    PackageInfo pkg = ParsePackageText(PackageJsonFor(dll, "0.1.0+abc1234"));
    CHECK(pkg.present && pkg.ok && pkg.version == "0.1.0" && pkg.build_id == "0.1.0+abc1234" && pkg.dll_sha256 == Sha256Hex(dll) &&
          pkg.source_commit.empty());
    CHECK(!ParsePackageText("{}").ok && !ParsePackageText("not json").ok);
    CHECK(!ParsePackageText("{\"product\":\"stranded-together-package\",\"v\":1,\"version\":\"0.1.0\",\"files\":[]}").ok);
    CHECK(!ParsePackageText("{\"product\":\"other\",\"v\":1,\"version\":\"0.1.0\",\"files\":[{\"path\":\"winhttp.dll\",\"sha256\":\"" +
                            Sha256Hex(dll) + "\"}]}").ok);
    CHECK(LooksLikeOurDllBytes(dll));
    CHECK(LooksLikeOurDllBytes(FakeRuntimeProxyDll("rt-a")));
    CHECK(LooksLikeOurDllBytes("MZ" + std::string(62, '\0') + "C:\\windows\\system32\\winhttp.dll.WinHttpOpen" + "stranded_together"));
    CHECK(!LooksLikeOurDllBytes(std::string()) && !LooksLikeOurDllBytes("MZ" + std::string(100, 'x')));
    CHECK(!LooksLikeOurDllBytes("MZ" + std::string(62, '\0') + "\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll.X"));
    CHECK(!LooksLikeOurDllBytes("MZ" + std::string(62, '\0') + "StrandedTogether.WinHttpProxy.v1"));

    const std::wstring dir = NewTempDir(L"st-launcher-pkg-");
    std::string error;
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    const InstancePaths paths = GetInstancePaths(dir);
    FakeEnv env;
    PackageInfo none = ReadPackage(paths);
    CHECK(!none.present && !none.ok);
    CHECK(CheckMod(paths, none, "0.1.0").state == ModState::missing);

    // Somebody else's winhttp.dll: foreign, never moved.
    CHECK(WriteAtomic(paths.mod_dll, std::string("MZ another loader"), true, error));
    ModCheck m = CheckMod(paths, none, "0.1.0");
    CHECK(m.state == ModState::foreign && !m.note.empty());
    CHECK(!SetModEnabled(env, paths, none, false, error) && IsFile(paths.mod_dll) && !IsFile(paths.mod_dll_disabled));
    DeleteFileChecked(paths.mod_dll);

    // Ours without package.json: a development build.
    CHECK(WriteAtomic(paths.mod_dll, dll, true, error));
    CHECK(CheckMod(paths, none, "0.1.0").state == ModState::dev_build);

    // With the package: ok; another build id, another dll or another exe: mismatch.
    CHECK(CreateDirectories(paths.mod));
    CHECK(WriteAtomic(paths.package_json, PackageJsonFor(dll, "0.1.0+abc1234", "exe-a"), true, error));
    pkg = ReadPackage(paths);
    CHECK(pkg.ok);
    CHECK(CheckMod(paths, pkg, "0.1.0+abc1234").state == ModState::ok);
    CHECK(CheckMod(paths, pkg, "0.1.0+fff0000").state == ModState::mismatch);
    CHECK(WriteAtomic(paths.launcher_exe, std::string("exe-b"), true, error));
    CHECK(CheckMod(paths, pkg, "0.1.0+abc1234").state == ModState::mismatch);
    CHECK(WriteAtomic(paths.launcher_exe, std::string("exe-a"), true, error));
    CHECK(CheckMod(paths, pkg, "0.1.0+abc1234").state == ModState::ok);
    CHECK(WriteAtomic(paths.mod_dll, FakeOurDll("build-b"), true, error));
    m = CheckMod(paths, pkg, "0.1.0+abc1234");
    CHECK(m.state == ModState::mismatch && m.note.find("0.1.0") != std::string::npos);
    CHECK(WriteAtomic(paths.package_json, std::string("{broken"), true, error));
    pkg = ReadPackage(paths);
    CHECK(pkg.present && !pkg.ok && CheckMod(paths, pkg, "0.1.0").state == ModState::mismatch);
    CHECK(WriteAtomic(paths.package_json, PackageJsonFor(dll, "0.1.0+abc1234"), true, error));
    pkg = ReadPackage(paths);
    CHECK(WriteAtomic(paths.mod_dll, dll, true, error));

    // Disable / enable: only ours, never over another file, never while the game runs.
    env.game_running = true;
    env.game.pid = 9;
    env.game.path = paths.exe;
    CHECK(!SetModEnabled(env, paths, pkg, false, error) && IsFile(paths.mod_dll));
    env.game_running = false;
    CHECK(SetModEnabled(env, paths, pkg, false, error) && !IsFile(paths.mod_dll) && IsFile(paths.mod_dll_disabled));
    CHECK(CheckMod(paths, pkg, "0.1.0+abc1234").state == ModState::disabled);
    CHECK(!SetModEnabled(env, paths, pkg, false, error));   // nothing to switch off
    CHECK(WriteAtomic(paths.mod_dll, std::string("MZ another loader"), true, error));
    CHECK(!SetModEnabled(env, paths, pkg, true, error) && IsFile(paths.mod_dll_disabled));   // never overwrites
    DeleteFileChecked(paths.mod_dll);
    CHECK(SetModEnabled(env, paths, pkg, true, error) && IsFile(paths.mod_dll) && !IsFile(paths.mod_dll_disabled));
    CHECK(CheckMod(paths, pkg, "0.1.0+abc1234").state == ModState::ok);
    RemoveTree(dir);
}

void DebugOptionsPersist() {
    DebugOptions o;
    o.echo_delay_s = 99.0;   // out of range -> default
    o.send_hz = 0;
    o.debug_menu_key = 13;
    o.echo_offset_m = 3.333;
    const DebugOptions c = ClampDebugOptions(o);
    CHECK(c.echo_delay_s == 2.0 && c.send_hz == 30 && c.debug_menu_key == 9 && c.echo_offset_m == 3.33);
    DebugOptions d;
    d.echo_delay_s = 4.5;
    d.send_hz = 60;
    d.interp_delay_ms = 200;
    d.partner_activate = false;
    d.verbose = true;
    d.debug_menu = false;
    d.debug_menu_key = 5;
    json::Value settings = json::Value::Object();
    DebugOptionsToSettings(d, settings);
    CHECK(settings.Find("debug") && settings.Find("debug")->Str("debug_menu_key") == "F5");
    json::Value back;
    CHECK(json::Parse(json::Dump(settings), back));
    const DebugOptions r = DebugOptionsFromSettings(back);
    CHECK(r.echo_delay_s == 4.5 && r.send_hz == 60 && r.interp_delay_ms == 200 && !r.partner_activate && r.verbose && !r.debug_menu &&
          r.debug_menu_key == 5);
    // The host-held save: on by default (also for settings from before it); off is remembered.
    CHECK(DebugOptions{}.host_save && DebugOptions{}.backup_host_saves && DebugOptionsFromSettings(json::Value::Object()).host_save &&
          DebugOptionsFromSettings(json::Value::Object()).backup_host_saves && r.host_save && r.backup_host_saves);
    {
        DebugOptions off;
        off.host_save = false;
        off.backup_host_saves = false;
        json::Value s = json::Value::Object(), sb;
        DebugOptionsToSettings(off, s);
        CHECK(json::Parse(json::Dump(s), sb) && !DebugOptionsFromSettings(sb).host_save && !DebugOptionsFromSettings(sb).backup_host_saves);
    }
    SessionIni ini;
    ApplyDebugOptions(r, ini);
    CHECK(ini.one_shot && ini.echo_delay_s == 4.5 && ini.debug_menu_key == 5 && !ini.debug_menu && ini.verbose);
    CHECK(DebugOptionsFromSettings(json::Value::Object()).debug_menu_key == 9);
    // Partner body: real by default (also for older settings files without the key), holo when chosen.
    CHECK(DebugOptions{}.real_partner_body && DebugOptionsFromSettings(json::Value::Object()).real_partner_body);
    CHECK(r.real_partner_body && settings.Find("debug")->Str("partner_body") == "real" && ini.partner_body == "real");
    d.real_partner_body = false;
    DebugOptionsToSettings(d, settings);
    CHECK(settings.Find("debug")->Str("partner_body") == "holo");
    CHECK(json::Parse(json::Dump(settings), back));
    const DebugOptions h = DebugOptionsFromSettings(back);
    CHECK(!h.real_partner_body);
    ApplyDebugOptions(h, ini);
    CHECK(ini.partner_body == "holo");
    // Other characters for the guest: off by default (older settings files too), saved, never in session.ini.
    CHECK(!DebugOptions{}.allow_other_characters && !DebugOptionsFromSettings(json::Value::Object()).allow_other_characters);
    {
        DebugOptions a;
        a.allow_other_characters = true;
        json::Value s = json::Value::Object(), sb;
        DebugOptionsToSettings(a, s);
        CHECK(json::Parse(json::Dump(s), sb) && DebugOptionsFromSettings(sb).allow_other_characters);
    }
    // Self view: on by default (older settings files too), saved, and only with the real body.
    CHECK(DebugOptions{}.self_character && DebugOptionsFromSettings(json::Value::Object()).self_character);
    CHECK(h.self_character && !ini.self_character);   // Hologram: no pose hook, no self view
    ApplyDebugOptions(r, ini);
    CHECK(ini.self_character && ini.partner_body == "real");
    d.real_partner_body = true;
    d.self_character = false;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    const DebugOptions so = DebugOptionsFromSettings(back);
    CHECK(!so.self_character && so.real_partner_body);
    ApplyDebugOptions(so, ini);
    CHECK(!ini.self_character);
    // Name tags: on by default (older settings files too), saved, copied into the session.ini.
    CHECK(DebugOptions{}.name_tags && DebugOptionsFromSettings(json::Value::Object()).name_tags && ini.name_tags);
    d.name_tags = false;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    const DebugOptions nt = DebugOptionsFromSettings(back);
    CHECK(!nt.name_tags);
    ApplyDebugOptions(nt, ini);
    CHECK(!ini.name_tags);
    // Player collision: on by default (older settings files too), saved, copied into the session.ini.
    CHECK(DebugOptions{}.partner_collision && DebugOptionsFromSettings(json::Value::Object()).partner_collision && ini.partner_collision);
    d.partner_collision = false;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    const DebugOptions pc = DebugOptionsFromSettings(back);
    CHECK(!pc.partner_collision);
    ApplyDebugOptions(pc, ini);
    CHECK(!ini.partner_collision);
    // Vehicle hits: on by default (older settings files too), saved, copied into the session.ini.
    CHECK(DebugOptions{}.partner_vehicle_damage && DebugOptionsFromSettings(json::Value::Object()).partner_vehicle_damage && ini.partner_vehicle_damage);
    d.partner_vehicle_damage = false;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    const DebugOptions vd = DebugOptionsFromSettings(back);
    CHECK(!vd.partner_vehicle_damage);
    ApplyDebugOptions(vd, ini);
    CHECK(!ini.partner_vehicle_damage);
    d.partner_vehicle_damage = true;
    // Gunfire: on by default (older settings files too), saved, copied into the session.ini as shots_sync.
    CHECK(DebugOptions{}.partner_gunfire && DebugOptionsFromSettings(json::Value::Object()).partner_gunfire && ini.shots_sync);
    d.partner_gunfire = false;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    const DebugOptions gf = DebugOptionsFromSettings(back);
    CHECK(!gf.partner_gunfire);
    ApplyDebugOptions(gf, ini);
    CHECK(!ini.shots_sync);
    d.partner_gunfire = true;
    ApplyDebugOptions(vd, ini);  // the state the next checks start from
    CHECK(ini.shots_sync);
    // Self voice: muting on by default (older settings files too: self_voice=auto), saved as auto / sam, copied in.
    CHECK(DebugOptions{}.mute_sam_voice && DebugOptionsFromSettings(json::Value::Object()).mute_sam_voice && ini.self_voice == "auto");
    d.mute_sam_voice = false;
    DebugOptionsToSettings(d, settings);
    CHECK(settings.Find("debug")->Str("self_voice") == "sam");
    CHECK(json::Parse(json::Dump(settings), back));
    const DebugOptions sv = DebugOptionsFromSettings(back);
    CHECK(!sv.mute_sam_voice);
    ApplyDebugOptions(sv, ini);
    CHECK(ini.self_voice == "sam");
    d.mute_sam_voice = true;
    DebugOptionsToSettings(d, settings);
    CHECK(settings.Find("debug")->Str("self_voice") == "auto" && json::Parse(json::Dump(settings), back));
    ApplyDebugOptions(DebugOptionsFromSettings(back), ini);
    CHECK(ini.self_voice == "auto");
    // Partner voice: on by default (older settings files too), saved as a bool, copied in.
    CHECK(DebugOptions{}.partner_voice_sync && DebugOptionsFromSettings(json::Value::Object()).partner_voice_sync && ini.voice_sync);
    d.partner_voice_sync = false;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    const DebugOptions vs = DebugOptionsFromSettings(back);
    CHECK(!vs.partner_voice_sync);
    ApplyDebugOptions(vs, ini);
    CHECK(!ini.voice_sync);
    d.partner_voice_sync = true;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    ApplyDebugOptions(DebugOptionsFromSettings(back), ini);
    CHECK(ini.voice_sync);
    // Round 48 (M14 G124): the partner's subtitles with the name: on by default (older settings files too), only with the voice
    CHECK(DebugOptions{}.partner_subtitles && DebugOptionsFromSettings(json::Value::Object()).partner_subtitles && ini.voice_subtitles);
    d.partner_subtitles = false;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back) && !DebugOptionsFromSettings(back).partner_subtitles);
    ApplyDebugOptions(DebugOptionsFromSettings(back), ini);
    CHECK(!ini.voice_subtitles && ini.voice_sync);
    d.partner_subtitles = true;
    d.partner_voice_sync = false;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    ApplyDebugOptions(DebugOptionsFromSettings(back), ini);
    CHECK(!ini.voice_subtitles && !ini.voice_sync);  // no voice, no subtitles
    d.partner_voice_sync = true;
    DebugOptionsToSettings(d, settings);
    // Partner sounds: on by default (older settings files too), saved as a bool, copied in.
    CHECK(DebugOptions{}.partner_sound_sync && DebugOptionsFromSettings(json::Value::Object()).partner_sound_sync && ini.sound_sync);
    d.partner_sound_sync = false;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    const DebugOptions ss = DebugOptionsFromSettings(back);
    CHECK(!ss.partner_sound_sync);
    ApplyDebugOptions(ss, ini);
    CHECK(!ini.sound_sync);
    d.partner_sound_sync = true;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    ApplyDebugOptions(DebugOptionsFromSettings(back), ini);
    CHECK(ini.sound_sync);
    // Partner sound volume: 100 by default (older settings files too), saved, copied in; out-of-range falls back.
    CHECK(DebugOptions{}.partner_volume == 100 && DebugOptionsFromSettings(json::Value::Object()).partner_volume == 100 && ini.partner_volume == 100);
    d.partner_volume = 35;
    DebugOptionsToSettings(d, settings);
    CHECK(json::Parse(json::Dump(settings), back));
    ApplyDebugOptions(DebugOptionsFromSettings(back), ini);
    CHECK(ini.partner_volume == 35);
    d.partner_volume = 100;
    json::Value vol;
    CHECK(json::Parse("{\"debug\":{\"partner_volume\":1e300}}", vol) && DebugOptionsFromSettings(vol).partner_volume == 100);
    CHECK(json::Parse("{\"debug\":{\"partner_volume\":-5}}", vol) && DebugOptionsFromSettings(vol).partner_volume == 100);
    json::Value odd;
    CHECK(json::Parse("{\"debug\":{\"partner_body\":\"marker\"}}", odd) && DebugOptionsFromSettings(odd).real_partner_body);
    // Hand-edited numbers far outside int range fall back instead of an undefined cast.
    json::Value wild;
    CHECK(json::Parse("{\"debug\":{\"send_hz\":1e300,\"interp_delay_ms\":-1e300,\"echo_delay_s\":\"x\"}}", wild));
    const DebugOptions w = DebugOptionsFromSettings(wild);
    CHECK(w.send_hz == 30 && w.interp_delay_ms == 100 && w.echo_delay_s == 2.0);
}

void Redaction() {
    const std::string code = FormatJoinCode("K7RD3WQ9MP2XVB6TZHN4", kSteamIdBase + 104729ull);
    const std::string r = Redact("join " + code + " secret=K7RD3WQ9MP2XVB6TZHN4 udp_peer=81.2.3.4 +stranded_join " + code);
    CHECK(r.find("K7RD3") == std::string::npos);
    CHECK(r.find("DST1-<redacted>") != std::string::npos);
    CHECK(r.find("81.2.x.x") != std::string::npos);
    CHECK(Redact("udp_peer=192.168.1.20").find("192.168.1.20") != std::string::npos);   // private addresses stay
    CHECK(RedactForLog("C:\\Users\\sam\\x.log").find("sam") == std::string::npos);
    // Round 49 (M2 G09): the kept host secret in launcher-settings.json, and a versioned code.
    const std::string settings = Redact("{\n  \"host_secret\": \"K7RD3WQ9MP2XVB6TZHN4\",\n  \"name\": \"Sam\"\n}");
    CHECK(settings.find("K7RD3") == std::string::npos && settings.find("\"host_secret\": \"<redacted>\"") != std::string::npos &&
          settings.find("\"Sam\"") != std::string::npos);
    const std::string vr = Redact("code " + FormatJoinCode("K7RD3WQ9MP2XVB6TZHN4", kSteamIdBase + 104729ull, "0.52.0") + " end");
    CHECK(vr.find("K7RD3") == std::string::npos && vr.find("104729") == std::string::npos && vr.find(" end") != std::string::npos);
}

// Round 49 (M15 G132): what leaves the PC in Collect logs: the game's breakpad line, every public address, e-mail addresses
// and the Windows user name.
void RedactionCollect() {
    const std::string breakpad = "Steam_SetMinidumpSteamID:  Caching Steam ID:  76561198012345678 [API loaded no]";
    const std::string r = Redact(breakpad);
    CHECK(r.find("76561198012345678") == std::string::npos && r.find("7656119XXXXXX5678") != std::string::npos);
    CHECK(Redact("id 76561202255233023 end").find("76561202255233023") == std::string::npos);   // an individual SteamID64 above 7656119...
    CHECK(Redact("connect to 81.2.3.4:27015 now").find("81.2.x.x") != std::string::npos);     // anywhere, not only after peer=
    CHECK(Redact("connect to 81.2.3.4:27015 now").find("3.4") == std::string::npos);
    CHECK(Redact("lan 192.168.1.20 and 127.0.0.1").find("192.168.1.20") != std::string::npos);
    CHECK(Redact("mail robinson.x+st@example.co.uk, thanks.") == "mail <email>, thanks.");
    CHECK(Redact("no mail here: a@b and x@y.z1 and DST1-AAAA@81.2.3.4").find("<email>") == std::string::npos);
    CHECK(RedactEmails("a me@example.com b you@test.org.") == "a <email> b <email>.");
    CHECK(RedactWords("C:\\Games\\robin\\x Robin said ROBIN, not robinson", {"robin"}) == "C:\\Games\\<user>\\x <user> said <user>, not robinson");
    CHECK(RedactWords("ab abc", {"ab"}) == "ab abc");   // under 3 characters: left alone
    CHECK(Redact("C:\\Users\\Some One\\AppData").find("Some") == std::string::npos);
    // review M15: the 32-bit Steam account number (the SteamID3) in the save folder and the mod log's lines
    CHECK(Redact("sandbox/x/DeathStrandingDC/12345678/manualsave0") == "sandbox/x/DeathStrandingDC/<account>/manualsave0");
    CHECK(Redact("D:\\Saves\\DeathStrandingDC\\\\12345678\\a").find("12345678") == std::string::npos);
    CHECK(Redact("[coop] the game runs as Steam account 12345678: its save folder") ==
          "[coop] the game runs as Steam account <account>: its save folder");
    CHECK(Redact("manualsave2 (account 12345678): disk").find("12345678") == std::string::npos);
    CHECK(Redact("userdata\\12345678\\1850570").find("12345678") == std::string::npos);
    CHECK(Redact("DeathStrandingDC\\profile and 12345678 elsewhere").find("12345678") != std::string::npos);   // other numbers stay
}

// Round 49 (M15 G132 + M2 G13): Collect logs on a fake game folder: every listed file in the zip, every text redacted, the
// minidumps listed but packed only when asked, the role in the name, the crash evidence and the model's once-per-crash notice.
std::string ZipText(const ZipReader& z, const std::string& name) {
    const ZipEntry* e = z.Find(name);
    if (!e) return std::string();
    std::vector<std::uint8_t> out;
    std::string err;
    if (!z.Extract(*e, out, err)) return std::string();
    return std::string(out.begin(), out.end());
}

void CollectLogsZip() {
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    const std::wstring root = std::wstring(temp) + L"st-collect-" + Wide(RandomHex(6));
    const std::wstring dir = root + L"\\game", out = root + L"\\out";
    CHECK(CreateDirectories(dir) && CreateDirectories(out));
    const InstancePaths paths = GetInstancePaths(dir);
    std::string error;
    const std::string sid = "76561198012345678";
    const std::string code = FormatJoinCode("K7RD3WQ9MP2XVB6TZHN4", kSteamIdBase + 104729ull);
    CHECK(WriteAtomic(paths.exe, std::string("exe"), true, error));
    CHECK(WriteAtomic(paths.mod_dll, FakeOurDll(), true, error));
    CHECK(CreateDirectories(paths.mod));
    CHECK(WriteAtomic(paths.mod_log, "[mod] start\n[link] peer=81.2.3.4:27015 steam " + sid + " code " + code +
                                         "\n[session] peer: mod build 1.0.0+abc (ours 1.0.0+abc: the same), link protocol 2\n"
                                         "path C:\\Users\\Robin\\Documents mail robin@example.com user RobinQ\n",
                      true, error));
    CHECK(WriteAtomic(JoinPath2(paths.mod, L"stranded_together.prev.log"), std::string("the run before " + sid + "\n"), true, error));
    CHECK(WriteAtomic(JoinPath2(paths.mod, L"stranded_together.prev2.log"), std::string("two runs ago\n"), true, error));
    CHECK(WriteAtomic(paths.session_last_ini, "role=host\nsecret=K7RD3WQ9MP2XVB6TZHN4\npeer_steam_id=" + sid + "\none_shot=1\n", true, error));
    CHECK(WriteAtomic(paths.launcher_log, "launcher line " + code + "\n", true, error));
    CHECK(WriteAtomic(JoinPath2(paths.mod, L"join-request.txt"), "+stranded_join " + code + "\r\nutc_ms=1\r\n", true, error));
    CHECK(WriteAtomic(paths.crash_report, "Steam_SetMinidumpSteamID:  Caching Steam ID:  " + sid + " [API loaded no]\nAn Access Violation\n", true, error));
    CHECK(WriteAtomic(JoinPath2(dir, L"settings.cfg"), std::string("{ \"Resolution\": 1 }\n"), true, error));
    const std::wstring crash = JoinPath2(paths.mod, L"crash");
    CHECK(CreateDirectories(crash));
    CHECK(WriteAtomic(JoinPath2(crash, L"crash-20261206-090507-1234.dmp"), std::string("MDMP binary ") + sid, true, error));
    CHECK(WriteAtomic(JoinPath2(crash, L"crash-20261206-090507-1234.txt"), std::string("code 0xC0000005 at ds.exe+0x10\n"), true, error));
    const std::wstring guest = JoinPath2(paths.mod, L"instances\\guest");
    CHECK(CreateDirectories(guest));
    CHECK(WriteAtomic(JoinPath2(guest, L"stranded_together.log"), std::string("guest log\n"), true, error));
    const std::wstring saves = JoinPath2(paths.mod, L"sandbox\\coop-guest\\saves\\" + Wide(sid));
    CHECK(CreateDirectories(saves));
    CHECK(WriteAtomic(JoinPath2(saves, L"checkpoint.dat"), std::string(1234, 'x'), true, error));

    FakeEnv env;
    CollectOptions o;
    o.out_dir = out;
    o.summary = "launcher test\n";
    o.private_words = {"Robin"};
    CollectResult res;
    CHECK(CollectLogs(env, paths, o, res, error));
    CHECK(LogsRole(paths) == "host");
    CHECK(res.path.find("stranded-together-logs-host-") != std::string::npos && EndsWith(res.path, ".zip"));
    CHECK(res.dumps.size() == 1 && !res.dumps_packed);
    ZipReader z;
    ZipLimits limits;
    CHECK(z.OpenFile(Wide(res.path), limits, error));
    const std::string folder = res.path.substr(res.path.find("stranded-together-logs-"), res.path.size() - 4 - res.path.find("stranded-together-logs-"));
    for (const char* n : {"mod/stranded_together.log", "mod/stranded_together.prev.log", "mod/stranded_together.prev2.log", "mod/session.last.ini",
                          "mod/launcher.log", "mod/join-request.txt", "mod/crash/crash-20261206-090507-1234.txt", "instances/guest/stranded_together.log",
                          "game/error.txt", "game/settings.cfg", "manifest.txt", "saves.txt", "summary.txt"})
        CHECK(z.Find(folder + "/" + n) != nullptr);
    CHECK(z.Find(folder + "/mod/crash/crash-20261206-090507-1234.dmp") == nullptr);   // listed, not packed
    std::string all;
    for (const ZipEntry& e : z.entries()) all += ZipText(z, e.name);
    CHECK(all.find(sid) == std::string::npos);
    CHECK(all.find("K7RD3") == std::string::npos);
    CHECK(all.find("81.2.3.4") == std::string::npos && all.find("81.2.x.x") != std::string::npos);
    CHECK(all.find("robin@example.com") == std::string::npos && all.find("<email>") != std::string::npos);
    CHECK(all.find("\\Robin\\") == std::string::npos && all.find(" Robin ") == std::string::npos);
    CHECK(all.find("RobinQ") != std::string::npos);   // another word: whole words only
    CHECK(all.find("7656119XXXXXX5678") != std::string::npos);
    const std::string summary = ZipText(z, folder + "/summary.txt");
    CHECK(summary.find("launcher test") != std::string::npos && summary.find("[session] peer: mod build 1.0.0+abc") != std::string::npos);
    CHECK(summary.find("minidumps found: 1") != std::string::npos && summary.find("missing (") != std::string::npos);
    CHECK(summary.find("newest crash evidence:") != std::string::npos);
    const std::string manifest = ZipText(z, folder + "/manifest.txt");
    CHECK(manifest.find("winhttp.dll: ") != std::string::npos && manifest.find("ds.exe: 3 bytes") != std::string::npos);
    CHECK(manifest.find("DIFFERS") != std::string::npos);   // ds.exe is not the tested build
    CHECK(ZipText(z, folder + "/saves.txt").find("checkpoint.dat  1234") != std::string::npos);
    CHECK(ZipText(z, folder + "/mod/session.last.ini").find("secret=<redacted>") != std::string::npos);
    // with the tick: the dump itself, as it is
    o.include_dumps = true;
    CollectResult res2;
    CHECK(CollectLogs(env, paths, o, res2, error) && res2.dumps_packed && res2.path != res.path);
    ZipReader z2;
    CHECK(z2.OpenFile(Wide(res2.path), limits, error));
    bool dump = false;
    for (const ZipEntry& e : z2.entries()) dump = dump || EndsWith(e.name, "/mod/crash/crash-20261206-090507-1234.dmp");
    CHECK(dump);
    // a newer Local test instance: the role is local
    env.SleepMs(2000);
    Sleep(1100);
    CHECK(WriteAtomic(JoinPath2(guest, L"session.last.ini"), std::string("role=guest\n"), true, error));
    CHECK(LogsRole(paths) == "local");
    // the crash evidence: the mod's dump (not a test dump), or error.txt, whichever is newer
    const CrashEvidence ev = FindCrashEvidence(paths);
    CHECK(ev.newest_ms != 0 && !ev.what.empty());
    // the model: the notice once, gone after Dismiss and not shown again for the same crash
    {
        auto envp = std::make_shared<FakeEnv>();
        auto m = MakeRealModelWithEnv(dir, envp);
        CHECK(!m->crash_notice().empty());
        m->dismiss_crash_notice();
        CHECK(m->crash_notice().empty());
    }
    {
        auto m = MakeRealModelWithEnv(dir, std::make_shared<FakeEnv>());
        CHECK(m->crash_notice().empty());   // seen (launcher-settings.json crash_seen_ms)
    }
    // a test dump is no crash
    {
        Sleep(1100);
        CHECK(WriteAtomic(JoinPath2(crash, L"crash-20261207-000000-9-test.dmp"), std::string("MDMP"), true, error));
        auto m = MakeRealModelWithEnv(dir, std::make_shared<FakeEnv>());
        CHECK(m->crash_notice().empty());
        // an empty dump (a writer the process end cut off; the round 49 hidden run found one at the game's exit) is no crash
        Sleep(1100);
        CHECK(WriteAtomic(JoinPath2(crash, L"crash-20261207-000000-8.dmp"), std::string(), true, error));
        auto m0 = MakeRealModelWithEnv(dir, std::make_shared<FakeEnv>());
        CHECK(m0->crash_notice().empty());
        Sleep(1100);
        CHECK(WriteAtomic(JoinPath2(crash, L"crash-20261207-000001-9.dmp"), std::string("MDMP"), true, error));
        auto m2 = MakeRealModelWithEnv(dir, std::make_shared<FakeEnv>());
        CHECK(m2->crash_notice().find("crash-20261207-000001-9.dmp") != std::string::npos);
    }
    RemoveTree(root);
}

// Round 48 (M14 G25): the mod's join-request.txt (native/mod/steam_invite_rules.hpp FormatJoinRequest writes it).
void JoinRequestFile() {
    const std::int64_t now = 1763208000000;
    std::string invite;
    CHECK(ParseJoinRequestFile("+stranded_join DST1-AAAAA\r\nutc_ms=1763207990000\r\n", now, invite) == JoinRequestStatus::ok &&
          invite == "+stranded_join DST1-AAAAA");
    CHECK(ParseJoinRequestFile("+stranded_join DST1-AAAAA\nutc_ms=1763207990000", now, invite) == JoinRequestStatus::ok);   // LF, no last newline
    CHECK(ParseJoinRequestFile("", now, invite) == JoinRequestStatus::empty && invite.empty());
    CHECK(ParseJoinRequestFile("DST1-AAAAA\r\nutc_ms=1763207990000\r\n", now, invite) == JoinRequestStatus::bad_format);
    CHECK(ParseJoinRequestFile("+stranded_join DST1-AAAAA\r\n", now, invite) == JoinRequestStatus::bad_format);
    CHECK(ParseJoinRequestFile("+stranded_join DST1-AAAAA\r\nutc_ms=12x4\r\n", now, invite) == JoinRequestStatus::bad_format);
    CHECK(ParseJoinRequestFile("+stranded_join \r\nutc_ms=1763207990000\r\n", now, invite) == JoinRequestStatus::bad_format);
    CHECK(ParseJoinRequestFile("+stranded_join DST1-AAAAA\r\nutc_ms=1763207600000\r\n", now, invite) == JoinRequestStatus::stale && invite.empty());   // 400 s old
    CHECK(ParseJoinRequestFile("+stranded_join DST1-AAAAA\r\nutc_ms=1763208120000\r\n", now, invite) == JoinRequestStatus::stale);   // 2 min ahead
    CHECK(ParseJoinRequestFile(std::string(600, 'x'), now, invite) == JoinRequestStatus::bad_format);
    CHECK(std::string(JoinRequestStatusName(JoinRequestStatus::stale)) == "stale");
}

void UiLogic() {
    CHECK(ui::PageAfterPhaseChange(Phase::ready, Phase::launching, ui::Page::play) == ui::Page::in_game);
    CHECK(ui::PageAfterPhaseChange(Phase::in_game, Phase::ready, ui::Page::in_game) == ui::Page::play);
    CHECK(ui::PageAfterPhaseChange(Phase::ready, Phase::launching, ui::Page::tools) == ui::Page::tools);
    CHECK(!ui::PageEnabled(Phase::ready, ui::Page::in_game));
    InstallChecks c;
    c.steam_running = false;
    CHECK(!ui::CanHost(Phase::ready, c));
    c.steam_running = true;
    CHECK(ui::CanHost(Phase::ready, c));
    CHECK(!ui::CanHost(Phase::in_game, c));
    CHECK(ui::EvaluateJoinField("  ", CodeCheck{}, false).can_join == false);
    CHECK(ui::EvaluateJoinField("x", CodeCheck{true, "ok"}, false).can_join);
    CHECK(!ui::EvaluateJoinField("x", CodeCheck{true, "ok"}, true).can_join);
    const ui::CodeDisplay d = ui::SplitJoinCode("DST1-A@7656");
    CHECK(d.main == "DST1-A" && d.account == "@7656");
    int port = 0;
    CHECK(ui::ParsePort("27555", port) && port == 27555);
    CHECK(!ui::ParsePort("0", port) && !ui::ParsePort("65536", port) && !ui::ParsePort("12a", port));
    LanSettings lan;
    CHECK(!ui::LanProblem(lan).empty());
    lan.peer_ip = "192.168.1.20";
    CHECK(ui::LanProblem(lan).empty());
    lan.peer_ip = "192.168.1.256";
    CHECK(!ui::LanProblem(lan).empty());
    CHECK(ui::RouteText("udp", "") == "LAN (direct)" && ui::RouteText("steam", "relay") == "Steam relay");
    const ui::Options o = ui::ParseCommandLine({L"--write-session", L"join", L"--code", L"DST1-X", L"--transport", L"udp", L"--udp-port-local", L"27555"});
    CHECK(o.error.empty() && o.mode == ui::Options::Mode::write_session && o.write_port_local == 27555);
    CHECK(!ui::ParseCommandLine({L"--write-session", L"join"}).error.empty());
    CHECK(!ui::ParseCommandLine({L"--code", L"x"}).error.empty());
    CHECK(!ui::ParseCommandLine({L"--selftest", L"--watch", L"abc"}).error.empty());
    CHECK(ui::PageEnabled(Phase::ready, ui::Page::debug) && ui::PageEnabled(Phase::error, ui::Page::debug) &&
          ui::PageEnabled(Phase::in_game, ui::Page::debug) && !ui::PageEnabled(Phase::not_in_game_folder, ui::Page::debug));
    CHECK(ui::PageAfterPhaseChange(Phase::ready, Phase::launching, ui::Page::debug) == ui::Page::debug);
    CHECK(ui::TabForRole(Role::solo) == ui::PlayTab::solo);
    CHECK(std::string(ui::PageLabel(ui::Page::debug)) == "Debug");
    InstallChecks mc;
    mc.mod_state = ModState::ok;
    mc.package_version = "0.1.0";
    CHECK(ui::ModChipText(mc) == "Mod 0.1.0" && ui::ModTone(ModState::ok) == ui::Tone::good);
    mc.mod_state = ModState::dev_build;
    CHECK(ui::ModChipText(mc) == "Mod: development build");
    mc.mod_state = ModState::foreign;
    CHECK(ui::ModTone(ModState::foreign) == ui::Tone::bad && ui::ModChipText(mc).find("not ours") != std::string::npos);
    CHECK(ui::ModTone(ModState::mismatch) == ui::Tone::warn && ui::ModTone(ModState::disabled) == ui::Tone::warn);
    CHECK(ui::LastLines("a\nb\nc\n", 2) == "b\nc" && ui::LastLines("a\r\nb", 5) == "a\nb" && ui::LastLines("", 3).empty() &&
          ui::LastLines("x", 0).empty());
    {
        const char* items = ui::FunctionKeyItems();
        int n = 0;
        for (const char* q = items; *q; q += std::strlen(q) + 1) ++n;
        CHECK(n == 12);
    }
    const ui::Options so = ui::ParseCommandLine({L"--write-session", L"solo"});
    CHECK(so.error.empty() && so.write_role == L"solo");
    // The local test's two files for the testenv (-LauncherIni): only into --out, never the game folder.
    const ui::Options lo = ui::ParseCommandLine({L"--write-session", L"local-test", L"--out", L"C:\\x\\launcher-ini", L"--game-dir", L"C:\\g"});
    CHECK(lo.error.empty() && lo.write_role == L"local-test" && lo.write_out == L"C:\\x\\launcher-ini");
    CHECK(!ui::ParseCommandLine({L"--write-session", L"local-test"}).error.empty());
    CHECK(!ui::ParseCommandLine({L"--write-session", L"host", L"--out", L"C:\\x"}).error.empty());
    CHECK(!ui::ParseCommandLine({L"--out", L"C:\\x"}).error.empty());
    // --second-guest: the third game's guest2.ini too (local-test only)
    {
        const ui::Options l3 = ui::ParseCommandLine({L"--write-session", L"local-test", L"--out", L"C:\\x", L"--second-guest"});
        CHECK(l3.error.empty() && l3.write_second_guest);
        CHECK(!lo.write_second_guest);
        CHECK(!ui::ParseCommandLine({L"--write-session", L"host", L"--second-guest"}).error.empty());
        CHECK(!ui::ParseCommandLine({L"--second-guest"}).error.empty());
    }
    CHECK(ui::SceneCount() == static_cast<int>(ui::Scene::count) && ui::SceneCount() == 64);
    CHECK(std::string(ui::SceneName(ui::Scene::play_host_fragile)) == "47-play-host-fragile");
    CHECK(std::string(ui::SceneName(ui::Scene::play_split)) == "48-play-split" && std::string(ui::SceneName(ui::Scene::fun)) == "57-fun" &&
          std::string(ui::SceneName(ui::Scene::play_host_players_many)) == "62-play-host-players-many");
    // --window-size: the screenshots in another window, never smaller than the real one can be
    {
        const ui::Options w = ui::ParseCommandLine({L"--screenshot-all", L"C:\\x", L"--window-size", L"1280x800"});
        CHECK(w.error.empty() && w.window_w == 1280 && w.window_h == 800);
        for (const wchar_t* bad : {L"1280", L"819x580", L"820x579", L"4001x800", L"x", L"axb", L"1280x800x2"})
            CHECK(!ui::ParseCommandLine({L"--screenshot-all", L"C:\\x", L"--window-size", bad}).error.empty());
        CHECK(!ui::ParseCommandLine({L"--screenshot-all", L"C:\\x", L"--window-size"}).error.empty());
        CHECK(!ui::ParseCommandLine({L"--window-size", L"1280x800"}).error.empty());
    }
    CHECK(std::string(ui::SceneName(ui::Scene::debug_options_coop)) == "41-debug-options-coop" &&
          std::string(ui::SceneName(ui::Scene::debug_local_test_off)) == "42-debug-local-test-off");
    CHECK(std::string(ui::SceneName(ui::Scene::debug_test_saves)) == "36-debug-test-saves" &&
          std::string(ui::SceneName(ui::Scene::debug_local_test)) == "37-debug-local-test" &&
          std::string(ui::SceneName(ui::Scene::play_join_characters)) == "38-play-join-characters" &&
          std::string(ui::SceneName(ui::Scene::play_join_hologram)) == "39-play-join-hologram" &&
          std::string(ui::SceneName(ui::Scene::debug_options_characters)) == "40-debug-options-characters");
    CHECK(std::string(ui::DebugTabLabel(ui::DebugTab::saves)) == "Test saves" && ui::kDebugTabCount == 3);
    for (int i = 0; i < ui::SceneCount(); ++i) CHECK(*ui::SceneName(static_cast<ui::Scene>(i)) != '\0');
}

// Play > Split screen and the Fun page: what the pages say, and where they can be reached.
void SplitAndFunPages() {
    CHECK(ui::kPageCount == 6 && ui::kPlayTabCount == 4);
    CHECK(std::string(ui::PageLabel(ui::Page::fun)) == "Fun" && std::string(ui::PlayTabLabel(ui::PlayTab::split)) == "Split screen");
    CHECK(ui::PageEnabled(Phase::ready, ui::Page::fun) && ui::PageEnabled(Phase::in_game, ui::Page::fun) &&
          !ui::PageEnabled(Phase::not_in_game_folder, ui::Page::fun));
    CHECK(ui::PageAfterPhaseChange(Phase::ready, Phase::launching, ui::Page::fun) == ui::Page::fun);
    CHECK(ui::PageAfterPhaseChange(Phase::in_game, Phase::ready, ui::Page::fun) == ui::Page::fun);

    // The line under a player's controller
    const std::vector<SplitDevice> pads = {{"kbm", "Keyboard and mouse", true, false},
                                           {"xinput:0", "Xbox controller 1", true, false},
                                           {"xinput:1", "Xbox controller 2", true, true},
                                           {"xinput:2", "Xbox controller 3 (not connected)", false, false},
                                           {"ps:1", "PlayStation controller 1", true, false}};
    CHECK(ui::SplitDeviceView(pads, "kbm", false).text == "Only one of you can use it");
    CHECK(ui::SplitDeviceView(pads, "xinput:0", false).tone == ui::Tone::neutral);
    CHECK(ui::SplitDeviceView(pads, "xinput:1", true).tone == ui::Tone::good);
    const ui::DeviceView gone = ui::SplitDeviceView(pads, "xinput:2", false);
    CHECK(gone.tone == ui::Tone::warn && gone.label == "Xbox controller 3" && gone.text == "Not connected");
    CHECK(ui::SplitDeviceView(pads, "xinput:9", false).tone == ui::Tone::warn);
    // A PlayStation controller cannot be read before a game runs: the page must not ask for a button then.
    CHECK(ui::SplitDeviceView(pads, "ps:1", false).text == "Connected" && ui::SplitDeviceView(pads, "ps:1", true).text != "Connected");

    // The texts under the drawing
    SplitView v;
    CHECK(ui::SplitSizeText(v).empty() && ui::SplitRenderText(v).empty() && ui::SplitBandsText(v).empty());
    v.areas = {{0, 0, 2560, 1440}};
    v.panes = {{0, 360, 1280, 720, 1280, 720}, {1280, 360, 1280, 720, 1280, 720}};
    CHECK(ui::SplitSizeText(v) == "1280 x 720 each" && ui::SplitRenderText(v).empty());
    CHECK(ui::SplitBandsText(v).find("above and below") != std::string::npos);
    v.panes = {{440, 0, 1680, 720, 1680, 720}, {440, 720, 1680, 720, 1680, 720}};
    CHECK(ui::SplitBandsText(v).find("left and right") != std::string::npos);
    v.areas = {{0, 0, 2560, 1440}, {2560, 0, 1920, 1080}};
    v.panes = {{0, 0, 2560, 1440, 1280, 720}, {2560, 0, 1920, 1080, 1280, 720}};
    CHECK(ui::SplitSizeText(v) == "2560 x 1440 and 1920 x 1080" && ui::SplitRenderText(v) == "drawn at 1280 x 720" && ui::SplitBandsText(v).empty());

    for (SplitLayoutKind k : {SplitLayoutKind::side, SplitLayoutKind::two_monitors})
        CHECK(ui::SplitCutsceneText(k) == ui::SplitCutsceneText(k, false) && ui::SplitCutsceneText(k, true) != ui::SplitCutsceneText(k) &&
              ui::SplitCutsceneText(k, true).find("own sound output") != std::string::npos);
    CHECK(ui::SplitCutsceneText(SplitLayoutKind::two_monitors).find("only player 1") != std::string::npos);

    // Every state the page draws comes with a sentence, and a start with an unmet check stays shut.
    MockModel m(MockOptions{});
    m.use_manual_clock(0.0);
    CHECK(m.split().can_start && !m.split_running());
    m.set_scenario(MockScenario::steam_offline);
    CHECK(!m.split().can_start && !m.split().checks.empty());
    m.set_scenario(MockScenario::ready);
    for (SplitView::State s : {SplitView::State::starting_guest, SplitView::State::playing, SplitView::State::guest_lost}) {
        m.set_split_state(s);
        CHECK(m.split_running() && m.split().state == s && !m.split().headline.empty() && !m.split().detail.empty());
    }
    CHECK(m.split().can_restart_guest);
    m.set_split_state(SplitView::State::playing);
    m.set_split_pressed("xinput:0");
    CHECK(ui::SplitDeviceView(m.split().devices, "xinput:0", true).tone == ui::Tone::good);
    m.set_split_state(SplitView::State::ended);
    CHECK(!m.split_running() && !m.split().headline.empty());

    // The Fun page is built from the table: exactly one large card, and every option can be drawn.
    std::size_t count = 0;
    const fun::Mode* modes = fun::Modes(&count);
    int top = 0;
    for (std::size_t i = 0; i < count; ++i) {
        top += modes[i].top ? 1 : 0;
        CHECK(*modes[i].title && *modes[i].line);
        for (int k = 0; k < modes[i].option_count; ++k) {
            const fun::Option& o = modes[i].options[k];
            CHECK(*o.label && o.min < o.max && o.def >= o.min && o.def <= o.max && fun::ClampOption(o, o.def) == o.def);
            if (o.type == fun::OptType::choice) CHECK(o.min == 0 && o.choices && o.choices[o.max]);
        }
    }
    CHECK(top == 1);
}

void MockFlow() {
    MockModel m(MockOptions{});
    m.use_manual_clock(0.0);
    // The defaults: the host Sam, the guest Fragile (porter suit), in both games of the local test too.
    CHECK(m.my_character() == "fragile_suit" && m.local_test().guest_character == "fragile_suit");
    CHECK(m.host_character() == "sam" && m.local_test().host_character == "sam");
    m.set_my_character("Fragile");   // 2026-12-08: every offered character, no Debug option
    m.set_host_character("cliff");
    CHECK(m.my_character() == "fragile" && m.host_character() == "cliff");
    m.set_my_character("gandalf");   // not a character: the pick stays
    CHECK(m.my_character() == "fragile");
    // Sam and Fragile (porter suit) for either player without the option, the same one for both if they like.
    m.set_my_character("sam");
    m.set_host_character("fragile_suit");
    m.set_local_test_host_character("Fragile_Suit");
    m.set_local_test_guest_character("fragile_suit");
    CHECK(m.my_character() == "sam" && m.host_character() == "fragile_suit" && m.local_test().host_character == "fragile_suit" &&
          m.local_test().guest_character == "fragile_suit");
    m.set_my_character(kGuestCharacter);
    m.set_host_character(kHostCharacter);
    m.set_local_test_host_character(kHostCharacter);
    {
        DebugOptions a;
        a.allow_other_characters = true;
        m.set_debug_options(a);
    }
    m.set_my_character("Fragile");
    m.set_host_character("cliff");
    m.set_local_test_guest_character("gandalf");   // not a character
    CHECK(m.my_character() == "fragile" && m.host_character() == "cliff" && m.local_test().guest_character == "fragile_suit");
    m.set_debug_options(DebugOptions{});   // the retired option changes nothing
    CHECK(m.my_character() == "fragile" && m.host_character() == "cliff");
    m.set_my_character(kGuestCharacter);
    m.set_host_character(kHostCharacter);
    std::string code, error;
    CHECK(m.host(code, error));
    m.advance(15.0);
    m.tick();
    CHECK(m.phase() == Phase::in_game && m.link().connected && m.link().remote == "visible");
    m.advance(200.0);
    m.tick();
    CHECK(m.phase() == Phase::ready);
    CHECK(m.debug_solo(error) && m.session_role() == Role::solo && m.session_transport() == Transport::udp);
    m.advance(15.0);
    m.tick();
    CHECK(m.link().connected && m.link().headline == "Debug tools running");
    m.advance(200.0);
    m.tick();
    CHECK(m.set_mod_enabled(false, error) && m.phase() == Phase::error && m.checks().mod_state == ModState::disabled);
    m.recheck();
    CHECK(m.phase() == Phase::error);
    CHECK(m.set_mod_enabled(true, error) && m.phase() == Phase::ready && m.checks().mod_state == ModState::ok);
    CHECK(!m.mod_log_tail(4096).empty() && !m.has_crash_report());
}

// Activation and cleanup in a temporary fake game folder (a zero-byte ds.exe).
void SessionRoundTrip() {
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    const std::wstring dir = std::wstring(temp) + L"st-launcher-test-" + Wide(RandomHex(6));
    CHECK(CreateDirectories(dir));
    std::string error;
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    const InstancePaths paths = GetInstancePaths(dir);
    FakeEnv env;
    SessionIni ini;
    ini.role = "host";
    ini.secret = "K7RD3WQ9MP2XVB6TZHN4";
    std::string id;
    CHECK(ActivateSession(env, paths, ini, id, error));
    CHECK(id.size() == 32);
    std::string text;
    CHECK(ReadTextShared(paths.session_ini, text) && text.find("role=host") != std::string::npos);
    json::Value record;
    CHECK(ReadSessionRecord(paths, record) && RecordIsActive(record) && record.Str("ini_sha256") == Sha256Hex(text));

    // The game runs: no cleanup, no second session.
    env.game_running = true;
    env.game.pid = 9;
    env.game.path = paths.exe;
    CHECK(!CleanupSession(env, paths).ran);
    CHECK(IsFile(paths.session_ini));
    CHECK(!ActivateSession(env, paths, ini, id, error));

    // The game exited: the session is stale (its window, pid 4242, is this process: never counted).
    env.game_running = false;
    CHECK(StaleSessionPending(env, paths));
    const CleanupResult c = CleanupSession(env, paths);
    CHECK(c.ran && c.ini_removed && !IsFile(paths.session_ini));
    CHECK(ReadSessionRecord(paths, record) && !RecordIsActive(record));

    // A session.ini that is not ours is never deleted.
    CHECK(WriteAtomic(paths.session_ini, std::string("role=echo\n"), true, error));
    const CleanupResult foreign = CleanupSession(env, paths);
    CHECK(foreign.ran && foreign.ini_kept && IsFile(paths.session_ini));
    CHECK(!ActivateSession(env, paths, ini, id, error));
    DeleteFileChecked(paths.session_ini);

    // Settings and the gate on the fake folder.
    json::Value settings;
    ReadSettings(paths, settings);
    const GateResult gate = CheckGate(env, paths, settings);
    CHECK(gate.game_found && gate.exe_hashed && !gate.exe_known && !gate.mod_present);
    CHECK(!UntestedVersionText(gate).empty());
    CHECK(settings.Find("exe_cache") != nullptr);
    CHECK(SaveSettings(paths, settings, error));
    RemoveTree(dir);
}

// The real model on a temporary fake game folder (zero-byte ds.exe and winhttp.dll) with a fake Env.
void RealModelFlow() {
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    const std::wstring dir = std::wstring(temp) + L"st-launcher-model-" + Wide(RandomHex(6));
    CHECK(CreateDirectories(dir));
    std::string error;
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    const InstancePaths paths = GetInstancePaths(dir);
    auto env = std::make_shared<FakeEnv>();
    {
        auto m = MakeRealModelWithEnv(dir, env);
        CHECK(m->phase() == Phase::error && !m->checks().mod_present && !m->last_error().empty());
    }
    CHECK(WriteAtomic(paths.mod_dll, std::string("MZ another loader"), true, error));
    {
        auto foreign = MakeRealModelWithEnv(dir, env);
        CHECK(foreign->phase() == Phase::error && foreign->checks().mod_state == ModState::foreign && !foreign->checks().mod_present);
        CHECK(!foreign->set_mod_enabled(false, error) && IsFile(paths.mod_dll));   // never touched
    }
    CHECK(WriteAtomic(paths.mod_dll, FakeOurDll(), true, error));
    auto m = MakeRealModelWithEnv(dir, env);
    CHECK(m->phase() == Phase::ready);
    // Round 48 (M14 G25): Steam's Join Game handed over by the mod (join-request.txt): taken once into the Join tab; a
    // stale one is deleted, not taken.
    {
        CHECK(CreateDirectories(paths.mod));
        const std::string partner = FormatJoinCode("7QK2MX9RT4PB8WZ3HCNA", kSteamIdBase + 7919ull, JoinCodeVersion(m->version()));
        const std::wstring jr = JoinPath2(paths.mod, L"join-request.txt");
        CHECK(WriteAtomic(jr, "+stranded_join " + partner + "\r\n" + "utc_ms=" + std::to_string(env->now - 2000) + "\r\n", true, error));
        m->tick();
        const std::string got = m->take_join_request();
        CHECK(got == "+stranded_join " + partner && !IsFile(jr));
        CHECK(m->take_join_request().empty());   // once
        CHECK(m->check_code(got).ok);
        // round 49 (M15 G130): a Steam Join Game code of an older host (no version) is taken, then refused with a reason
        const CodeCheck older = m->check_code("+stranded_join " + FormatJoinCode("7QK2MX9RT4PB8WZ3HCNA", kSteamIdBase + 7919ull));
        CHECK(!older.ok && older.message.find("older Stranded Together") != std::string::npos);
        CHECK(WriteAtomic(jr, "+stranded_join " + partner + "\r\n" + "utc_ms=" + std::to_string(env->now - 6 * 60 * 1000) + "\r\n", true, error));
        env->now += 1000;
        m->tick();
        CHECK(m->take_join_request().empty() && !IsFile(jr));
        CHECK(WriteAtomic(jr, "+stranded_join DST1-NOT-A-CODE" "\r\n" + std::string("utc_ms=") + std::to_string(env->now) + "\r\n", true, error));
        env->now += 1000;
        m->tick();
        CHECK(m->take_join_request().empty() && !IsFile(jr));
        env->now += 60000;   // the flow below expects its next tick to run the start-up checks again
    }
    CHECK(m->checks().mod_present && m->checks().mod_state == ModState::dev_build && !m->checks().version_tested && !m->checks().steam_running);
    std::string code;
    CHECK(!m->host(code, error) && error.find("Steam") != std::string::npos);
    env->steam = true;
    m->tick();
    CHECK(m->checks().steam_running);
    CHECK(m->host(code, error));
    CHECK(m->phase() == Phase::launching && env->last_url == L"steam://rungameid/1850570");
    CHECK(m->join_code() == code && code.find("@" + Decimal(kSteamIdBase + 104729ull)) != std::string::npos);
    std::string text;
    SessionIni ini;
    CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error));
    CHECK(ini.role == "host" && ini.transport == "steam" && code.rfind(FormatJoinCode(ini.secret, kSteamIdBase + 104729ull), 0) == 0);
    // Round 49 (M2 G09 / G11): the code carries this build's version, and the host's secret is kept for the next Host.
    CHECK(code.find('#') != std::string::npos && m->has_saved_code());
    {
        std::string settings_text;
        CHECK(ReadTextShared(paths.settings, settings_text) && settings_text.find("\"host_secret\"") != std::string::npos &&
              settings_text.find(ini.secret) != std::string::npos);
        CHECK(Redact(settings_text).find(ini.secret) == std::string::npos);   // Collect logs never carries it
    }
    CHECK(!m->new_code(error) && error.find("End the session") != std::string::npos);   // not while the game starts
    CHECK(ini.one_shot && ini.debug_menu && ini.debug_menu_key == 9);
    // The host's default pick is Sam (no self view); the Join pick is separate.
    CHECK(ini.my_character == "sam" && ini.partner_body == "real" && m->my_character() == "fragile_suit" && m->host_character() == "sam");
    CHECK(text.find("my_character=sam\n") != std::string::npos && text.find("self_character") == std::string::npos);
    CHECK(!m->check_code(code).ok);   // own code

    // The game starts; the mod consumes the one-shot session.ini (renames it) and reports in.
    env->game_running = true;
    env->game.pid = 9;
    env->game.path = paths.exe;
    m->tick();
    CHECK(m->phase() == Phase::in_game);
    CHECK(MoveFileExW(paths.session_ini.c_str(), paths.session_last_ini.c_str(), MOVEFILE_REPLACE_EXISTING));
    {
        // A window opened while the game runs finds the host's code in session.last.ini.
        auto reopened = MakeRealModelWithEnv(dir, env);
        CHECK(reopened->phase() == Phase::in_game && reopened->session_role() == Role::host && reopened->join_code() == code);
    }
    const std::string status = "{\"v\":1,\"pid\":9,\"state\":\"connected\",\"transport\":\"steam\",\"route\":\"relay\",\"peer\":\"Fragile\","
                               "\"rtt_ms\":40,\"remote\":\"visible\",\"reason\":\"\",\"code\":\"\",\"time_utc\":\"" +
                               FormatUtcSeconds(env->now) + "\"}";
    CHECK(WriteAtomic(paths.link_status, status, true, error));
    env->now += 600;
    m->tick();
    CHECK(m->link().connected && m->link().ping_ms == 40 && m->link().peer == "Fragile");
    env->now += 20000;   // the status goes stale
    m->tick();
    CHECK(!m->link().connected && m->link().headline == "The game is not responding");
    CHECK(!m->end_session(error));   // not while the game runs

    // The game exits: session.ini goes, the launcher is ready again.
    env->game_running = false;
    m->tick();
    env->now += 5000;
    m->tick();
    CHECK(m->phase() == Phase::after_game && !IsFile(paths.session_ini) && !IsFile(paths.link_status) && IsFile(paths.session_last_ini));
    env->now += 5000;
    m->tick();
    CHECK(m->phase() == Phase::ready);

    // Join, cancel; solo test; LAN mode.
    CHECK(!m->join("DST1-nonsense", error));
    const std::string partner = FormatJoinCode("7QK2MX9RT4PB8WZ3HCNA", kSteamIdBase + 7919ull, JoinCodeVersion(m->version()));
    m->set_my_character("diehardman");   // 2026-12-08: taken without any Debug option
    CHECK(m->my_character() == "diehardman");
    {
        DebugOptions a;
        a.allow_other_characters = true;
        m->set_debug_options(a);
    }
    m->set_my_character("diehardman");
    CHECK(m->my_character() == "diehardman");
    CHECK(m->join("+stranded_join " + partner, error) && m->session_role() == Role::join);
    CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error) && ini.role == "guest" &&
          ini.peer_steamid == Decimal(kSteamIdBase + 7919ull) && ini.secret == "7QK2MX9RT4PB8WZ3HCNA");
    CHECK(ini.fun_expected == kOnlineGuestFun && ini.fun.empty());   // ready for whatever the host turns on
    CHECK(ini.my_character == "diehardman" && ini.partner_body == "real");
    CHECK(ini.self_character && text.find("self_character=1\n") != std::string::npos);   // the default: see yourself as your character
    CHECK(ini.self_voice == "auto" && text.find("self_voice=auto\n") != std::string::npos);  // the default: Sam's voice muted for a non-Sam
    CHECK(ini.voice_sync && text.find("voice_sync=1\n") != std::string::npos);  // the default: each hears the other's voice
    CHECK(ini.voice_subtitles && text.find("voice_subtitles=1\n") != std::string::npos);  // round 48: with the name in the subtitles
    CHECK(ini.sound_sync && text.find("sound_sync=1\n") != std::string::npos);  // the default: each hears the other's sounds
    CHECK(ini.partner_volume == 100 && text.find("partner_volume") == std::string::npos);  // the default: full volume, no key

    CHECK(m->cancel_launch(error) && m->phase() == Phase::ready && !IsFile(paths.session_ini));
    m->set_my_character("gandalf");   // not in the mod's table: not taken (the pick stays)
    CHECK(m->my_character() == "diehardman");
    m->set_my_character("fragile");
    CHECK(m->solo_test(error) && m->session_role() == Role::echo);
    CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error) && ini.role == "echo" &&
          ini.transport == "udp" && ini.udp_peer == "127.0.0.1" && ini.secret.empty());
    CHECK(m->cancel_launch(error));
    {
        // A Fragile host: the Host tab's pick goes into his session.ini with the self view; it is saved
        // (launcher-settings.json "host_character") and comes back in a new window.
        m->set_debug_options(DebugOptions{});   // Sam and Fragile (porter suit) need no Debug option
        m->set_host_character("fragile_suit");
        CHECK(m->host_character() == "fragile_suit");
        std::string fragile_code;
        CHECK(m->host(fragile_code, error));
        CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error) && ini.role == "host");
        CHECK(ini.my_character == "fragile_suit" && ini.self_character && text.find("my_character=fragile_suit\n") != std::string::npos &&
              text.find("self_character=1\n") != std::string::npos);
        CHECK(m->cancel_launch(error) && m->phase() == Phase::ready);
        std::string settings_text;
        json::Value saved;
        CHECK(ReadTextShared(paths.settings, settings_text) && json::Parse(settings_text, saved) &&
              saved.Str("host_character") == "fragile_suit");
        auto reopened = MakeRealModelWithEnv(dir, env);
        CHECK(reopened->host_character() == "fragile_suit" && reopened->my_character() == "fragile");   // the Join pick apart
        // Another body for the host: taken without any Debug option (2026-12-08).
        m->set_host_character("cliff");
        CHECK(m->host_character() == "cliff");
        {
            DebugOptions a;
            a.allow_other_characters = true;
            m->set_debug_options(a);
        }
        m->set_host_character("cliff");
        CHECK(m->host_character() == "cliff");
        m->set_debug_options(DebugOptions{});   // the retired option changes nothing
        CHECK(m->host_character() == "cliff");
        m->set_host_character(kHostCharacter);
    }

    // The Debug page: options go into session.ini; debug tools only = role solo.
    DebugOptions dbg;
    dbg.echo_delay_s = 3.5;
    dbg.echo_offset_m = 4.0;
    dbg.send_hz = 60;
    dbg.interp_delay_ms = 150;
    dbg.partner_activate = false;
    dbg.verbose = true;
    dbg.debug_menu_key = 6;
    dbg.debug_menu = false;   // debug tools only switches the menu on anyway
    dbg.real_partner_body = false;
    m->set_debug_options(dbg);
    CHECK(m->debug_solo(error) && m->session_role() == Role::solo && m->phase() == Phase::launching);
    CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error) && ini.role == "solo" && ini.transport == "udp" &&
          ini.udp_peer == "127.0.0.1" && ini.secret.empty() && ini.one_shot && ini.echo_delay_s == 3.5 && ini.echo_offset_m == 4.0 &&
          ini.send_hz == 60 && ini.interp_delay_ms == 150 && !ini.partner_activate && ini.verbose && ini.debug_menu_key == 6 &&
          ini.debug_menu);
    CHECK(text.find("debug_menu_key=F6\n") != std::string::npos && text.find("partner_body=holo\n") != std::string::npos);
    CHECK(!m->set_mod_enabled(false, error));   // not during a session
    CHECK(m->clear_session(error) && m->phase() == Phase::ready && !IsFile(paths.session_ini));
    CHECK(m->solo_test(error));
    CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error) && ini.role == "echo" && ini.echo_delay_s == 3.5);
    CHECK(m->cancel_launch(error));

    // Clear session also removes a hand-written session.ini (End session leaves it).
    CHECK(WriteAtomic(paths.session_ini, std::string("role=echo\n"), true, error));
    m->tick();
    CHECK(!m->end_session(error) && IsFile(paths.session_ini));
    CHECK(m->clear_session(error) && !IsFile(paths.session_ini));

    // The live log and the crash report.
    CHECK(m->mod_log_tail(4096).empty() && !m->has_crash_report());
    CHECK(WriteAtomic(paths.mod_log, std::string("line 1\nline 2\n"), true, error));
    CHECK(m->mod_log_tail(4096).find("line 2") != std::string::npos);
    CHECK(WriteAtomic(paths.crash_report, std::string("crash"), true, error));
    env->now += 3000;
    m->tick();
    CHECK(m->has_crash_report() && m->crash_report(text) && text == "crash");

    // Disable / enable the mod from the Debug page.
    CHECK(m->set_mod_enabled(false, error) && m->phase() == Phase::error && m->checks().mod_state == ModState::disabled);
    CHECK(!m->debug_solo(error));
    CHECK(m->set_mod_enabled(true, error) && m->phase() == Phase::ready && m->checks().mod_state == ModState::dev_build);

    // A release install: package.json names this winhttp.dll and this launcher build.
    CHECK(WriteAtomic(paths.package_json, PackageJsonFor(FakeOurDll(), m->version()), true, error));
    env->now += 3000;
    m->tick();
    CHECK(m->checks().mod_state == ModState::ok && m->checks().package_version == "0.1.0");
    CHECK(WriteAtomic(paths.mod_dll, FakeOurDll("other"), true, error));
    env->now += 3000;
    m->tick();
    CHECK(m->phase() == Phase::ready && m->checks().mod_state == ModState::mismatch && !m->checks().mod_note.empty());
    CHECK(WriteAtomic(paths.mod_dll, std::string("MZ another loader"), true, error));
    env->now += 3000;
    m->tick();
    CHECK(m->phase() == Phase::error && m->checks().mod_state == ModState::foreign);
    CHECK(WriteAtomic(paths.mod_dll, FakeOurDll(), true, error));
    env->now += 3000;
    m->tick();
    CHECK(m->phase() == Phase::ready && m->checks().mod_state == ModState::ok);
    m->set_debug_options(DebugOptions{});
    m->set_transport(Transport::udp);
    CHECK(!m->join(partner, error) && error.find("LAN") != std::string::npos);
    LanSettings lan;
    lan.peer_ip = "192.168.1.20";
    lan.port_local = 27555;
    lan.port_peer = 27556;
    m->set_lan(lan);
    m->set_player_name("Sam");
    CHECK(m->join(partner, error) && m->session_transport() == Transport::udp);
    CHECK(ReadTextShared(paths.session_ini, text) && text.find("udp_peer=192.168.1.20\n") != std::string::npos &&
          text.find("name=Sam\n") != std::string::npos);
    CHECK(m->cancel_launch(error));

    // Choices persist; a leftover session.ini is cleaned on the next start.
    {
        auto again = MakeRealModelWithEnv(dir, env);
        CHECK(again->transport() == Transport::udp && again->lan().peer_ip == "192.168.1.20" && again->player_name() == "Sam");
        CHECK(again->debug_options().debug_menu_key == 9 && again->debug_options().send_hz == 30 && again->debug_options().real_partner_body);
        CHECK(again->my_character() == "fragile");   // the saved pick (no Debug option needed)
        DebugOptions a;
        a.allow_other_characters = true;
        again->set_debug_options(a);
        CHECK(again->my_character() == "fragile");   // the stored pick comes back
        again->set_debug_options(DebugOptions{});
    }
    {
        // Settings from before Fragile (porter suit) was the guest's character: the old default "sam" is
        // migrated, a real pick is kept (and counts only with "Allow other characters").
        std::string saved;
        CHECK(ReadTextShared(paths.settings, saved));
        CHECK(WriteAtomic(paths.settings,
                          std::string("{\"product\":\"stranded-together-launcher-settings\",\"v\":1,\"my_character\":\"sam\",\"test_save\":{\"guest_character\":\"cliff\"},"
                                      "\"debug\":{\"allow_other_characters\":true}}"),
                          true, error));
        auto old = MakeRealModelWithEnv(dir, env);
        CHECK(old->my_character() == "fragile_suit" && old->local_test().guest_character == "cliff");
        old->set_player_name("Sam");   // any save writes the marker
        std::string now_text;
        json::Value now;
        CHECK(ReadTextShared(paths.settings, now_text) && json::Parse(now_text, now) && now.Int("character_defaults", 0) == kCharacterDefaults &&
              now.Str("my_character") == "fragile_suit");
        old.reset();
        auto reread = MakeRealModelWithEnv(dir, env);   // migrated once: still Fragile (porter suit), "sam" does not come back
        CHECK(reread->my_character() == "fragile_suit" && reread->local_test().guest_character == "cliff");
        CHECK(WriteAtomic(paths.settings, saved, true, error));
    }
    SessionIni host;
    host.role = "host";
    host.secret = "K7RD3WQ9MP2XVB6TZHN4";
    std::string id;
    CHECK(ActivateSession(*env, paths, host, id, error) && IsFile(paths.session_ini));
    {
        auto again = MakeRealModelWithEnv(dir, env);   // the record's window is this process: never counted as live
        CHECK(again->phase() == Phase::ready && !IsFile(paths.session_ini));
    }
    RemoveTree(dir);
}

void WriteFile(const std::wstring& path, const std::string& text) {
    std::string error;
    CreateDirectories(ParentOf(path));
    WriteAtomic(path, text, true, error);
}

// Test saves: the seed-folder check, seeding a sandbox (the real save tree is only read), the
// session.ini keys, the real model's Play with test save and the local two-instance test.
void TestSaves() {
    const std::wstring local = NewTempDir(L"st-launcher-local-");
    wchar_t old_local[1024]{};
    const DWORD had = GetEnvironmentVariableW(L"LOCALAPPDATA", old_local, 1024);
    SetEnvironmentVariableW(L"LOCALAPPDATA", local.c_str());   // RealSaveRoot() -> this fake tree
    const std::wstring real = JoinPath2(local, L"KojimaProductions");
    CHECK(IEquals(RealSaveRoot(), real));
    const std::wstring acct = JoinPath2(JoinPath2(real, L"DeathStrandingDC"), L"104729");
    WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "own profile");
    WriteFile(JoinPath2(acct, L"profile\\game_settings.cfg"), "\"GameDifficulty\" \"4\"\r\n");
    WriteFile(JoinPath2(acct, L"autosave0\\checkpoint.dat"), "own slot");
    WriteFile(JoinPath2(acct, L"steam_autocloud.vdf"), "steam");
    CreateDirectories(JoinPath2(real, L"DeathStranding\\104729\\transfer"));
    const std::string real_before = SaveTreeManifest(real);
    CHECK(real_before.find("profile\\profile.dat") != std::string::npos);

    const std::wstring downloads = NewTempDir(L"st-launcher-dl-");
    const std::wstring save100 = JoinPath2(downloads, L"complete-100");
    WriteFile(JoinPath2(save100, L"DeathStrandingDC\\autosave3\\checkpoint.dat"), "100 percent");
    WriteFile(JoinPath2(save100, L"DeathStrandingDC\\manualsave1\\checkpoint.dat"), "100 percent manual");
    WriteFile(JoinPath2(save100, L"DeathStrandingDC\\notaslot\\checkpoint.dat"), "x");
    SeedCheck c = CheckSeedFolder(save100);
    CHECK(c.ok && c.slots == 2 && c.note.find("2 save slots") != std::string::npos);
    CHECK(CheckSeedFolder(JoinPath2(save100, L"DeathStrandingDC")).ok);
    CHECK(!CheckSeedFolder(downloads).ok && !CheckSeedFolder(downloads).note.empty());
    CHECK(!CheckSeedFolder(L"").ok && !CheckSeedFolder(JoinPath2(downloads, L"missing")).ok);
    const SeedCheck own = CheckSeedFolder(real);   // <root>\DeathStrandingDC\<account>\<slots>
    CHECK(own.ok && own.slots == 1);

    // A fake game folder.
    const std::wstring dir = NewTempDir(L"st-launcher-sandbox-");
    std::string error;
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    CHECK(WriteAtomic(JoinPath2(dir, L"winhttp.dll"), FakeOurDll(), true, error));
    const InstancePaths paths = GetInstancePaths(dir);
    const SandboxPaths sp = GetSandboxPaths(paths, kTestSaveSandbox);
    CHECK(PathInside(sp.root, JoinPath2(paths.mod, L"sandbox")) && !SandboxSeeded(sp));
    CHECK(SeedSandbox(paths, sp, &c, real, 104729, "complete-100", error));
    CHECK(SandboxSeeded(sp));
    const std::wstring sacct = JoinPath2(sp.saves, L"DeathStrandingDC\\104729");
    std::string text;
    CHECK(ReadTextShared(JoinPath2(sacct, L"profile\\profile.dat"), text) && text == "own profile");   // your profile
    CHECK(ReadTextShared(JoinPath2(sacct, L"autosave3\\checkpoint.dat"), text) && text == "100 percent");   // the test save's slots
    CHECK(IsFile(JoinPath2(sacct, L"manualsave1\\checkpoint.dat")) && !IsDir(JoinPath2(sacct, L"autosave0")) && !IsDir(JoinPath2(sacct, L"notaslot")));
    CHECK(!IsFile(JoinPath2(sacct, L"steam_autocloud.vdf")) && IsDir(JoinPath2(sp.saves, L"DeathStranding\\104729\\transfer")));
    // Without a seed: a full copy of your own saves.
    const SandboxPaths full = GetSandboxPaths(paths, kLocalHostSandbox);
    CHECK(SeedSandbox(paths, full, nullptr, real, 0, "own", error) && IsFile(JoinPath2(full.saves, L"DeathStrandingDC\\104729\\autosave0\\checkpoint.dat")));
    // Never outside stranded_together\sandbox, never overlapping the real tree.
    SandboxPaths bad = sp;
    bad.root = JoinPath2(dir, L"elsewhere");
    bad.saves = JoinPath2(bad.root, L"saves");
    CHECK(!SeedSandbox(paths, bad, &c, real, 104729, "x", error) && !IsDir(bad.root));
    SandboxPaths inside_real = sp;
    inside_real.root = JoinPath2(paths.mod, L"sandbox\\x");
    CHECK(!SeedSandbox(paths, inside_real, &c, inside_real.root, 104729, "x", error));
    SeedCheck empty;
    CHECK(!SeedSandbox(paths, sp, &empty, real, 104729, "x", error));
    SeedCheck in_sandbox = c;   // a test save picked inside the test copies: refused before anything is emptied
    in_sandbox.slots_dir = JoinPath2(sp.saves, L"DeathStrandingDC\\104729");
    CHECK(!SeedSandbox(paths, sp, &in_sandbox, real, 104729, "x", error) && error.find("outside") != std::string::npos && SandboxSeeded(sp));
    CHECK(SaveTreeManifest(real) == real_before);   // the real tree was only read
    CHECK(ManifestChanges(real_before, real_before).empty());
    CHECK(ManifestChanges("a\t1\tX\nb\t1\tY\n", "a\t1\tZ\nc\t1\tW\n").size() == 3);
    CHECK(ResetSandbox(paths, full, error) && !IsDir(full.root));
    CHECK(!ResetSandbox(paths, bad, error));

    // session.ini: the sandbox keys round trip; invalid combinations are refused.
    SessionIni ini;
    ini.role = "solo";
    ini.transport = "udp";
    ini.udp_peer = "127.0.0.1";
    ini.udp_port_local = 27555;
    ini.udp_port_peer = 27556;
    ini.sandbox_saves = "local-guest";
    ini.sandbox_foreign_saves = true;
    ini.appdir_settings = true;
    ini.second_instance = true;
    ini.local_input = "guest";
    ini.frame_cap = 30;
    CHECK(MakeSessionIniText(ini, text, error));
    CHECK(text.find("sandbox_saves=local-guest\n") != std::string::npos && text.find("second_instance=1\n") != std::string::npos &&
          text.find("local_input=guest\n") != std::string::npos && text.find("frame_cap=30\n") != std::string::npos);
    SessionIni back;
    CHECK(ParseSessionIniText(text, back, error) && back.sandbox_saves == "local-guest" && back.sandbox_foreign_saves && back.appdir_settings &&
          back.second_instance && back.local_input == "guest" && back.frame_cap == 30);
    SessionIni bad_ini = ini;
    bad_ini.sandbox_saves = "..\\x";
    CHECK(!MakeSessionIniText(bad_ini, text, error));
    bad_ini = ini;
    bad_ini.sandbox_saves.clear();   // second_instance without a sandbox
    CHECK(!MakeSessionIniText(bad_ini, text, error));
    bad_ini = ini;
    bad_ini.local_input = "both";
    CHECK(!MakeSessionIniText(bad_ini, text, error));
    bad_ini = ini;
    bad_ini.frame_cap = 5;
    CHECK(!MakeSessionIniText(bad_ini, text, error));
    SessionIni plain;
    plain.role = "solo";
    CHECK(MakeSessionIniText(plain, text, error) && text.find("sandbox") == std::string::npos && text.find("frame_cap") == std::string::npos);

    // The real model: pick the folder, Play with test save.
    CHECK(ResetSandbox(paths, sp, error));
    auto env = std::make_shared<FakeEnv>();
    env->steam = true;
    {
        auto m = MakeRealModelWithEnv(dir, env);
        CHECK(m->phase() == Phase::ready);
        CHECK(!m->test_save().folder_ok && !m->play_test_save(error) && error.find("test save") != std::string::npos);
        CHECK(!m->set_test_save_folder(Utf8(downloads), error) && !error.empty());
        CHECK(m->set_test_save_folder(Utf8(save100), error) && m->test_save().folder_ok);
        CHECK(m->play_test_save(error));
        CHECK(m->phase() == Phase::launching && m->session_role() == Role::solo && SandboxSeeded(sp));
        // One of the launcher's own copies is refused (changing the folder would delete it), copy untouched.
        CHECK(!m->set_test_save_folder(Utf8(sp.saves), error) && error.find("test copies") != std::string::npos);
        CHECK(m->test_save().folder == Utf8(save100) && SandboxSeeded(sp));
        CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error));
        CHECK(ini.role == "solo" && ini.sandbox_saves == "test" && ini.sandbox_foreign_saves && !ini.second_instance && ini.debug_menu);
        // The game runs and exits; the real tree is compared.
        env->game_running = true;
        env->game.pid = 9;
        env->game.path = paths.exe;
        m->tick();
        CHECK(m->phase() == Phase::in_game);
        env->game_running = false;
        m->tick();
        env->now += 5000;
        m->tick();
        CHECK(m->phase() == Phase::after_game && m->test_save().tone == TestSaveView::Tone::good &&
              m->test_save().result.find("not changed") != std::string::npos);
        env->now += 5000;
        m->tick();
        CHECK(m->phase() == Phase::ready);
        // Remembered; "use for all" puts the test save into a Solo test too.
        m->set_use_test_save(true);
    }
    {
        auto m = MakeRealModelWithEnv(dir, env);
        CHECK(m->test_save().folder == Utf8(save100) && m->test_save().use_for_all && m->test_save().seeded);
        CHECK(m->solo_test(error));
        CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error) && ini.role == "echo" && ini.sandbox_saves == "test");
        CHECK(m->end_session(error));
        // A refusal by the mod (no redirect) is shown and ends the session.
        m->set_use_test_save(false);
        CHECK(m->play_test_save(error));
        WriteFile(JoinPath2(paths.mod, L"sandbox-refused.txt"), "sandbox=REFUSED\nreason=self-test failed\n");
        m->tick();
        CHECK(m->phase() == Phase::ready && m->test_save().tone == TestSaveView::Tone::bad &&
              m->test_save().result.find("self-test failed") != std::string::npos);
        DeleteFileChecked(JoinPath2(paths.mod, L"sandbox-refused.txt"));

        // The local two-instance test.
        m->set_local_test_host_pad(true);
        m->set_local_test_guest_character("cliff");   // 2026-12-08: taken without any Debug option
        CHECK(m->local_test().guest_character == "cliff");
        m->set_local_test_guest_character("fragile_suit");
        CHECK(m->local_test().guest_character == "fragile_suit");
        // The host game's character: Sam by default, any offered body.
        CHECK(m->local_test().host_character == "sam");
        m->set_local_test_host_character("deadman");
        CHECK(m->local_test().host_character == "deadman");
        m->set_local_test_host_character("fragile_suit");
        CHECK(m->local_test().host_character == "fragile_suit");
        {
            DebugOptions a = m->debug_options();
            a.allow_other_characters = true;
            m->set_debug_options(a);
        }
        m->set_local_test_guest_character("cliff");
        CHECK(m->local_test().guest_character == "cliff");
        // v0.23: the frame rate choice (60 by default; 30 / 60 / 120 / 0 = the game's maximum, anything else the default)
        CHECK(m->local_test().fps == 60);
        m->set_local_test_fps(7);
        CHECK(m->local_test().fps == 60);
        m->set_local_test_fps(120);
        CHECK(m->local_test().fps == 120);
        CHECK(m->start_local_test(error));
        CHECK(env->started.size() == 1 && IEquals(env->started_exe, paths.exe));
        const auto has = [&](std::size_t i, const std::wstring& v) {
            for (const std::wstring& e : env->started[i]) if (e == v) return true;
            return false;
        };
        CHECK(has(0, L"SteamAppId=1850570") && has(0, L"ST_INSTANCE_DIR=instances\\host"));
        const std::wstring host_ini = JoinPath2(paths.mod, L"instances\\host\\session.ini");
        const std::wstring guest_ini = JoinPath2(paths.mod, L"instances\\guest\\session.ini");
        CHECK(ReadTextShared(host_ini, text) && ParseSessionIniText(text, ini, error));
        CHECK(ini.role == "host" && ini.transport == "udp" && ini.udp_port_local == 27555 && ini.udp_port_peer == 27556 &&
              ini.sandbox_saves == "local-host" && ini.appdir_settings && !ini.second_instance && ini.local_input == "host_pad" &&
              ini.frame_cap == 120 && ini.debug_menu && ini.local_window == "left");
        // The host game plays Fragile (porter suit) with the self view (the default Debug options).
        CHECK(ini.my_character == "fragile_suit" && ini.partner_body == "real" && ini.self_character &&
              text.find("self_character=1\n") != std::string::npos);
        const std::string secret = ini.secret;
        CHECK(ReadTextShared(guest_ini, text) && ParseSessionIniText(text, ini, error));
        CHECK(ini.role == "guest" && ini.udp_port_local == 27556 && ini.udp_port_peer == 27555 && ini.sandbox_saves == "local-guest" &&
              ini.second_instance && ini.local_input == "guest" && ini.secret == secret && ini.local_window == "right");
        CHECK(ini.my_character == "cliff" && ini.partner_body == "real" && ini.self_character);   // the guest sees itself as Cliff
        // v0.19: the local test plays the online session (host_save=1, the Debug default): the guest's waiting screen and
        // the save transfer, and on them the shared vehicles, riding together and vehicle hits. v0.18.0 wrote no host_save,
        // so all four were off in the user's play test and nothing said so.
        CHECK(ini.host_save && ini.sandbox_foreign_saves && text.find("host_save=1\n") != std::string::npos);
        CHECK(ini.mouse_lock && text.find("mouse_lock=1\n") != std::string::npos);   // the mouse lock (Debug default on)
        for (const char* off : {"partner_vehicle_damage=0", "partner_collision=0", "ride_together", "vehicle_sync", "mule_theft"})
            CHECK(text.find(off) == std::string::npos);
        {
            SessionIni hi;
            std::string ht;
            CHECK(ReadTextShared(host_ini, ht) && ParseSessionIniText(ht, hi, error) && hi.host_save && hi.sandbox_saves == "local-host" &&
                  hi.sandbox_foreign_saves && ht.find("host_save=1\n") != std::string::npos);
            CHECK(ht.find("mule_theft") == std::string::npos);   // round 43 (G73 review fix): the MULE theft is opt-in (default 0)
        }
        // The guest's folder is prepared like coop-guest: its own profile, no save slot (the host's save arrives over the
        // link); the host plays its local-host copy of the test save: no backup of the real saves is made.
        {
            const std::wstring gacct = JoinPath2(GetSandboxPaths(paths, kLocalGuestSandbox).saves, L"DeathStrandingDC\\104729");
            CHECK(IsFile(JoinPath2(gacct, L"profile\\profile.dat")) && !IsDir(JoinPath2(gacct, L"autosave3")) && !IsDir(JoinPath2(gacct, L"manualsave1")));
            CHECK(SandboxIsSessionGuest(GetSandboxPaths(paths, kLocalGuestSandbox)));
            CHECK(IsFile(JoinPath2(GetSandboxPaths(paths, kLocalHostSandbox).saves, L"DeathStrandingDC\\104729\\autosave3\\checkpoint.dat")));
            CHECK(!IsDir(HostBackupsDir(paths)));
        }
        CHECK(SandboxSeeded(GetSandboxPaths(paths, kLocalHostSandbox)) && SandboxSeeded(GetSandboxPaths(paths, kLocalGuestSandbox)));
        CHECK(IsFile(GetSandboxPaths(paths, kLocalGuestSandbox).settings));
        for (const char* sb : {kLocalHostSandbox, kLocalGuestSandbox}) {
            std::string cfg;
            CHECK(ReadTextShared(GetSandboxPaths(paths, sb).settings, cfg) && cfg.find("\"fps\" \"120\"") != std::string::npos &&
                  cfg.find("\"limit_fps\" \"120\"") != std::string::npos && cfg.find("\"fps\" \"30\"") == std::string::npos);
        }
        CHECK(m->local_test().running && m->local_test().host_pid == 31 && m->local_test().guest_pid == 0);
        CHECK(!m->start_local_test(error) && !m->reset_test_saves(error));
        CHECK(!m->play_test_save(error) && error.find("local two-player test") != std::string::npos);   // one test at a time
        env->now += 9000;
        m->tick();
        CHECK(env->started.size() == 2 && has(1, L"ST_INSTANCE_DIR=instances\\guest") && m->local_test().guest_pid == 32);
        env->alive.clear();   // both games quit
        m->tick();
        env->now += 4000;
        m->tick();
        CHECK(!m->local_test().running && m->local_test().tone == LinkView::Tone::good && !IsFile(host_ini) && !IsFile(guest_ini));
        {
            auto reopened = MakeRealModelWithEnv(dir, env);   // both games' characters are remembered
            CHECK(reopened->local_test().guest_character == "cliff" && reopened->local_test().host_character == "fragile_suit");
            std::string settings_text;
            json::Value saved;
            CHECK(ReadTextShared(paths.settings, settings_text) && json::Parse(settings_text, saved));
            const json::Value* ts = saved.Find("test_save");
            CHECK(ts && ts->Str("host_character") == "fragile_suit" && ts->Str("guest_character") == "cliff");
        }
        // Debug > Host holds the save off: the old local test (each game on its own copy of the test save); the guest
        // folder the host-save test left without slots gets its copy back. The game window says what that costs.
        {
            DebugOptions a = m->debug_options();
            a.host_save = false;
            m->set_debug_options(a);
            CHECK(m->start_local_test(error));
            // (round 33: the guest's file says host_save=0: the mod takes a guest without the key for a host-held save guest)
            CHECK(ReadTextShared(guest_ini, text) && ParseSessionIniText(text, ini, error) && !ini.host_save && text.find("host_save=0\n") != std::string::npos);
            CHECK(ReadTextShared(host_ini, text) && ParseSessionIniText(text, ini, error) && !ini.host_save);
            const SandboxPaths lg = GetSandboxPaths(paths, kLocalGuestSandbox);
            CHECK(!SandboxIsSessionGuest(lg) && IsFile(JoinPath2(lg.saves, L"DeathStrandingDC\\104729\\autosave3\\checkpoint.dat")));
            env->now += 9000;
            m->tick();
            // what a game reports off reaches the local test's card
            WriteFile(JoinPath2(paths.mod, L"instances\\guest\\link-status.json"),
                      "{\"v\":1,\"pid\":" + std::to_string(m->local_test().guest_pid) +
                          ",\"state\":\"connected\",\"features_off\":\"host_save=0 (test)\",\"time_utc\":\"2026-01-01T00:00:00Z\"}");
            CHECK(m->local_test().guest_pid != 0);
            env->now += 1500;
            m->tick();
            CHECK(m->local_test().features_off.find("Guest game: host_save=0 (test)") != std::string::npos);
            env->alive.clear();
            m->tick();
            env->now += 4000;
            m->tick();
            CHECK(!m->local_test().running && m->local_test().features_off.empty());
            a.host_save = true;
            m->set_debug_options(a);
        }

        // A local game's refusal left behind never speaks for a later "Play with test save" game.
        const std::wstring active = JoinPath2(paths.mod, L"sandbox-active.txt");
        WriteFile(JoinPath2(paths.mod, L"instances\\host\\sandbox-refused.txt"), "sandbox=REFUSED\nreason=old local refusal\n");
        CHECK(m->play_test_save(error));
        env->game_running = true;
        m->tick();
        CHECK(m->phase() == Phase::in_game);
        WriteFile(active, "sandbox=redirected\n");   // the mod's DllMain marker
        env->now += 25000;
        m->tick();
        CHECK(m->test_save().tone != TestSaveView::Tone::bad);
        env->game_running = false;
        m->tick();
        env->now += 5000;
        m->tick();
        CHECK(m->phase() == Phase::after_game && m->test_save().tone == TestSaveView::Tone::good &&
              m->test_save().result.find("old local refusal") == std::string::npos);
        env->now += 5000;
        m->tick();
        CHECK(m->phase() == Phase::ready);
        // A game that never confirms the test save (its session.ini did not reach it): warned while it runs and after.
        CHECK(m->play_test_save(error) && !IsFile(active));   // the old marker is gone before the launch
        env->game_running = true;
        m->tick();
        CHECK(m->phase() == Phase::in_game);
        env->now += 25000;
        m->tick();
        CHECK(m->test_save().tone == TestSaveView::Tone::bad && m->test_save().result.find("WARNING") != std::string::npos);
        env->game_running = false;
        m->tick();
        env->now += 5000;
        m->tick();
        CHECK(m->phase() == Phase::after_game && m->test_save().tone == TestSaveView::Tone::bad &&
              m->test_save().result.find("never confirmed") != std::string::npos);
        env->now += 5000;
        m->tick();
        CHECK(m->reset_test_saves(error) && !SandboxSeeded(sp));
    }
    CHECK(SaveTreeManifest(real) == real_before);   // after everything: the real tree untouched

    SetEnvironmentVariableW(L"LOCALAPPDATA", had ? old_local : nullptr);
    RemoveTree(dir);
    RemoveTree(downloads);
    RemoveTree(local);
}
}  // namespace

// The local test forces windowed, 1280x720 into the settings.cfg the game rewrote (fullscreen):
// without window_mode=1 the host went fullscreen and the guest could not start (v0.5.2).
void LocalTestSettings() {
    const std::string fresh = LocalTestSettingsCfg("");
    CHECK(fresh.find("\"window_mode\" \"1\"") != std::string::npos);
    CHECK(fresh.find("\"rendering_width\" \"1280\"") != std::string::npos);
    const std::string game = "\"rendering_width\" \"1920\"\r\n\"window_mode\" \"0\"\r\n\"nvidia_dlss\" \"0\"\r\n";
    const std::string merged = LocalTestSettingsCfg(game);
    CHECK(merged.find("\"window_mode\" \"1\"") != std::string::npos);
    CHECK(merged.find("\"window_mode\" \"0\"") == std::string::npos);
    CHECK(merged.find("\"rendering_width\" \"1280\"") != std::string::npos);
    CHECK(merged.find("1920") == std::string::npos);
    CHECK(merged.find("\"nvidia_dlss\" \"0\"") != std::string::npos);  // the game's other keys stay
    // v0.23: 60 fps by default (was 30), the game's own rewrite of limit_fps replaced; the maximum is 240, never 0 (the game
    // turns 0 into 15); the hidden env's plain "graphics low" text stays at 30.
    CHECK(fresh.find("\"fps\" \"60\"\r\n") != std::string::npos && fresh.find("\"limit_fps\" \"60\"\r\n") != std::string::npos);
    CHECK(fresh.find("\"fps\" \"30\"") == std::string::npos && fresh.find("\"limit_fps\" \"30\"") == std::string::npos);
    const std::string rewritten = LocalTestSettingsCfg("\"wait_vsync\" \"1\"\r\n\"fps\" \"30\"\r\n\"limit_fps\" \"30\"\r\n", 120);
    CHECK(rewritten.find("\"limit_fps\" \"120\"") != std::string::npos && rewritten.find("\"fps\" \"120\"") != std::string::npos &&
          rewritten.find("\"30\"") == std::string::npos);
    CHECK(LocalTestSettingsCfg("", LocalTestGameFps(0)).find("\"fps\" \"240\"") != std::string::npos);
    CHECK(LocalTestSettingsCfg("", 5).find("\"fps\" \"15\"") != std::string::npos);
    CHECK(std::string(st::sandbox::LowGraphicsSettingsCfg()).find("\"fps\" \"30\"") != std::string::npos);
    CHECK(LocalTestFps(30) == 30 && LocalTestFps(60) == 60 && LocalTestFps(120) == 120 && LocalTestFps(0) == 0 && LocalTestFps(45) == 60);
    CHECK(LocalTestGameFps(0) == 240 && LocalTestGameFps(120) == 120 && LocalTestGameFps(-3) == 60 && LocalTestFrameCap(0) == 0);
    LocalTestChoices c;
    SessionIni h, g;
    MakeLocalTestInis(DebugOptions{}, c, h, g);
    CHECK(h.frame_cap == 60 && g.frame_cap == 60);
    c.fps = 0;
    MakeLocalTestInis(DebugOptions{}, c, h, g);
    CHECK(h.frame_cap == 0 && g.frame_cap == 0);
}

// More than two players, stage 1 (docs/coop-session.md "More than two players"): Play > Host's "Players" (2 or 3), saved in
// launcher-settings.json "debug"."host_players" only when 3; anything else reads as 2; a host ini with 3 says max_players=3, with
// 2 nothing (the two-player file stays as it was); ApplyDebugOptions never gives it to any role (BaseIni sets it for a host).
void HostPlayersSettings() {
    CHECK(DebugOptions{}.host_players == 2 && DebugOptionsFromSettings(json::Value::Object()).host_players == 2);
    json::Value s = json::Value::Object(), sb;
    DebugOptions three;
    three.host_players = 3;
    DebugOptionsToSettings(three, s);
    CHECK(json::Parse(json::Dump(s), sb) && DebugOptionsFromSettings(sb).host_players == 3);
    DebugOptionsToSettings(DebugOptions{}, s);
    CHECK(json::Dump(s).find("host_players") == std::string::npos);
    CHECK(json::Parse(json::Dump(s), sb) && DebugOptionsFromSettings(sb).host_players == 2);
    DebugOptions bad;
    // 2 to the most a host is offered are kept, a stored higher one becomes that; what the link cannot carry falls back to 2
    for (int n = 2; n <= kOfferedSessionPlayers; ++n) {
        bad.host_players = n;
        CHECK(ClampDebugOptions(bad).host_players == n);
        DebugOptionsToSettings(bad, s);
        CHECK(json::Parse(json::Dump(s), sb) && DebugOptionsFromSettings(sb).host_players == n);
    }
    for (int n : {-1, 0, 1, kMaxSessionPlayers + 1, 100}) {
        bad.host_players = n;
        CHECK(ClampDebugOptions(bad).host_players == 2);
    }
    // The notes: nothing for two, what later guests miss from three on, the upload from five on
    const ui::PlayersNote two = ui::PlayersNoteFor(2), four = ui::PlayersNoteFor(4), five = ui::PlayersNoteFor(5);
    CHECK(five.upload.find("Experimental") == 0 && five.upload.find("fast upload") != std::string::npos && five.upload.find("3 Mbit/s for 5 players") != std::string::npos);
    CHECK(ui::PlayersNoteFor(6).upload.find("5 Mbit/s for 6 players") != std::string::npos && ui::PlayersNoteFor(8).upload.find("10 Mbit/s for 8 players") != std::string::npos);
    CHECK(four.everyone.find("near you") == std::string::npos && five.everyone.find("near you") != std::string::npos);
    CHECK(ui::PlayersNoteFor(3).untested != four.untested);   // three games have run together, more have not
    // How many players a Fun mode is for, from its row
    CHECK(ui::ModePlayersText(2, kOfferedSessionPlayers).empty() && ui::ModePlayersText(2, kMaxSessionPlayers).empty());
    CHECK(ui::ModePlayersText(2, 2) == "For 2 players");
    CHECK(kOfferedSessionPlayers <= 3 || ui::ModePlayersText(2, 3) == "For 2 or 3 players");
    CHECK(kOfferedSessionPlayers <= 5 || ui::ModePlayersText(2, 5) == "For 2 to 5 players");
    CHECK(two.everyone.empty() && two.first_only.empty() && two.later.empty() && two.upload.empty() && two.untested.empty());
    CHECK(!four.everyone.empty() && !four.first_only.empty() && !four.later.empty() && !four.untested.empty() && four.upload.empty());
    CHECK(five.upload.find("Mbit/s") != std::string::npos && five.later == four.later);
    CHECK(ui::PlayersLabel(2) == "2 players" && ui::PlayersLabel(4) == "4 players" && ui::PlayersLabel(5).find("experimental") != std::string::npos);
    SessionIni plain;
    ApplyDebugOptions(three, plain);
    CHECK(plain.max_players == 2);
    LocalTestChoices choices;
    choices.secret = "K7RD3WQ9MP2XVB6TZHN4";
    SessionIni ini, guest;
    MakeLocalTestInis(DebugOptions{}, choices, ini, guest);
    ini.max_players = 3;
    std::string text, error;
    SessionIni back;
    CHECK(MakeSessionIniText(ini, text, error) && text.find("max_players=3\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.max_players == 3);
    for (int n = 4; n <= kMaxSessionPlayers; ++n) {
        ini.max_players = n;
        CHECK(MakeSessionIniText(ini, text, error) && text.find("max_players=" + std::to_string(n) + "\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && back.max_players == n);
    }
    ini.max_players = kMaxSessionPlayers + 1;
    CHECK(!MakeSessionIniText(ini, text, error) && error.find("max_players") != std::string::npos);
    CHECK(!ParseSessionIniText("role=host\nmax_players=9\n", back, error));
    ini.max_players = 1;
    CHECK(!MakeSessionIniText(ini, text, error));
    guest.max_players = 4;   // the host's rule: a guest's file never has it
    CHECK(!MakeSessionIniText(guest, text, error));
    ini.max_players = 2;
    CHECK(MakeSessionIniText(ini, text, error) && text.find("max_players") == std::string::npos);
}

// The Fun modes (native/mod/fun_table.hpp): the fun_ lines of a host, fun_expected of a guest, and the stored choices.
void FunIniLines() {
    LocalTestChoices ch;
    ch.secret = "K7RD3WQ9MP2XVB6TZHN4";
    SessionIni h, g, back;
    std::string text, error, off;
    MakeLocalTestInis(DebugOptions{}, ch, h, g);
    CHECK(MakeSessionIniText(h, off, error) && off.find("fun_") == std::string::npos);
    CHECK(MakeSessionIniText(g, text, error) && text.find("fun_") == std::string::npos && text.find("guest_stats") == std::string::npos);
    // Options without their mode are choices for later: no line either.
    ch.fun.values = {{"fun_tether_length", 9}};
    MakeLocalTestInis(DebugOptions{}, ch, h, g);
    CHECK(MakeSessionIniText(h, text, error) && text == off);
    // The rope and moon boots: every option written, in the table's order, after everything else.
    ch.fun.values = {{"fun_moon", 1}, {"fun_tether", 1}, {"fun_tether_length", 9}};
    MakeLocalTestInis(DebugOptions{}, ch, h, g);
    CHECK(MakeSessionIniText(h, text, error));
    CHECK(text == off + "fun_tether=1\nfun_tether_length=9\nfun_tether_strength=1\nfun_tether_stumble=1\nfun_moon=1\nfun_moon_gravity=20\n");
    CHECK(ParseSessionIniText(text, back, error) && back.fun == h.fun);
    const int mask = static_cast<int>(st::fun::Mask(st::fun::kBitTether) | st::fun::Mask(st::fun::kBitMoon));
    CHECK(FunMask(h.fun) == mask && g.fun.empty() && g.fun_expected == mask);
    CHECK(MakeSessionIniText(g, text, error) && text.find("fun_expected=" + std::to_string(mask) + "\n") != std::string::npos && text.find("fun_tether") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.fun_expected == mask);
    // What the writer refuses
    const auto refused = [&](SessionIni ini, const char* why) {
        text = "x";
        return !MakeSessionIniText(ini, text, error) && text.empty() && error.find(why) != std::string::npos;
    };
    SessionIni bad = g;
    bad.fun = {{"fun_moon", 1}};
    CHECK(refused(bad, "for a host only"));
    bad = g;
    bad.fun_expected = static_cast<int>(st::fun::kAllModes) + 1;
    CHECK(refused(bad, "does not exist"));
    bad = h;
    bad.fun_expected = 1;
    CHECK(refused(bad, "for a guest only"));
    // An online guest cannot know what her host turns on: she is made ready for every mode, and nothing is on by it.
    SessionIni online = g;
    online.second_instance = false;
    online.fun_expected = kOnlineGuestFun;
    CHECK(kOnlineGuestFun == static_cast<int>(st::fun::kAllModes) && MakeSessionIniText(online, text, error));
    CHECK(text.find("fun_expected=" + std::to_string(kOnlineGuestFun) + "\n") != std::string::npos && text.find("fun_") == text.rfind("fun_"));
    CHECK(ParseSessionIniText(text, back, error) && back.fun_expected == kOnlineGuestFun && back.fun.empty());
    bad = h;
    bad.fun["fun_warp"] = 1;
    CHECK(refused(bad, "not a fun_ key"));
    bad = h;
    bad.fun["fun_moon"] = 0;
    CHECK(refused(bad, "outside its range"));
    bad = h;
    bad.fun["fun_moon_gravity"] = 43;   // between two steps
    CHECK(refused(bad, "outside its range"));
    bad = h;
    bad.fun.erase("fun_moon");
    CHECK(refused(bad, "needs fun_moon=1"));
    bad = h;
    bad.max_players = st::fun::FindByBit(st::fun::kBitTether)->max_players + 1;   // more than the rope is for
    CHECK(refused(bad, "number of players"));
    // The parser: a value outside the range is malformed, an unknown fun_ key belongs to a newer launcher and is skipped.
    CHECK(!ParseSessionIniText(off + "fun_moon=2\n", back, error) && !ParseSessionIniText(off + "fun_moon=1\nfun_moon_gravity=81\n", back, error));
    CHECK(ParseSessionIniText(off + "fun_warp=7\nfun_moon=0\n", back, error) && back.fun.empty());
    // Every mode alone at every option's smallest and largest value is a file the writer takes and the parser gives back.
    std::size_t count = 0;
    const st::fun::Mode* modes = st::fun::Modes(&count);
    for (std::size_t i = 0; i < count; ++i)
        for (bool high : {false, true}) {
            ch.fun.values = {{modes[i].key, 1}};
            for (int k = 0; k < modes[i].option_count; ++k) ch.fun.values[modes[i].options[k].key] = high ? modes[i].options[k].max : modes[i].options[k].min;
            MakeLocalTestInis(DebugOptions{}, ch, h, g);
            CHECK(MakeSessionIniText(h, text, error) && ParseSessionIniText(text, back, error) && back.fun == ch.fun.values);
        }
}

void FunSettingsStore() {
    json::Value s = json::Value::Object(), sb;
    CHECK(FunFromSettings(s) == FunSettings{});
    FunSettings f;
    f.values = {{"fun_tether", 1}, {"fun_tether_length", 6}, {"fun_speed_pace", 74}, {"fun_nonsense", 3}};
    const FunSettings n = NormalizeFun(f);
    // 6 m is the default (not stored), 74 % goes to its nearest step, a key nobody knows goes
    CHECK(n.values == (std::map<std::string, int>{{"fun_tether", 1}, {"fun_speed_pace", 70}}));
    CHECK(n.on("fun_tether") && !n.on("fun_speed") && n.option("fun_tether_length", 6) == 6 && n.option("fun_speed_pace", 130) == 70);
    FunToSettings(f, s);
    CHECK(json::Parse(json::Dump(s), sb) && FunFromSettings(sb) == n);
    CHECK(json::Dump(s).find("\"tether\"") != std::string::npos);
    FunToSettings(FunSettings{}, s);
    CHECK(json::Dump(s) == json::Dump(json::Value::Object()));   // everything off and untouched: no "fun" at all
    // A file edited by hand
    CHECK(json::Parse("{\"fun\":{\"moon\":{\"on\":true,\"gravity\":1e99},\"pain\":7,\"tether\":{\"on\":\"yes\",\"length\":12}}}", sb));
    CHECK(FunFromSettings(sb).values == (std::map<std::string, int>{{"fun_moon", 1}, {"fun_tether_length", 12}}));
    CHECK(json::Parse("{\"fun\":3}", sb) && FunFromSettings(sb) == FunSettings{});
    // What this many players can have: with one player too many the rope drops out (it stays picked)
    const int many = st::fun::FindByBit(st::fun::kBitTether)->max_players + 1;
    CHECK(FunIni(n, 2).count("fun_tether") == 1 && FunIni(n, many).empty());
    CHECK(FunTitles(n, many, true).empty() && FunTitles(n, many, false).size() == 1 && FunTitles(n, 2, true).size() == 1);
    std::vector<std::string> off_titles;
    CHECK(SwitchFun(n, "fun_moon", true, &off_titles).on("fun_moon") && off_titles.empty());
    CHECK(!SwitchFun(n, "fun_tether", false).on("fun_tether") && SwitchFun(n, "fun_tether_length", true) == n && SwitchFun(n, "nothing", true) == n);
}

// ---- Split screen (core_split.hpp) ------------------------------------------------------------------
std::vector<MonitorRow> OneScreen(int w, int h) { return {{"\\\\.\\DISPLAY1", 0, 0, w, h, true}}; }
// Two output devices as Windows names them.
const std::string kSpeakers = "{0.0.0.00000000}.{11111111-1111-1111-1111-111111111111}";
const std::string kHeadset = "{0.0.0.00000000}.{abcdef01-2345-6789-ABCD-EF0123456789}";

SplitIniParts SplitParts() {
    SplitIniParts p;
    p.options = SplitDefaults({{"xinput:0", false}}, {});
    p.plan = PlanSplit(OneScreen(2560, 1440), SplitLayoutKind::side, "", SplitQuality::low);
    p.name = "Sam Porter";
    p.secret = "K7RD3WQ9MP2XVB6TZHN4";
    p.control = "0123abcd";
    return p;
}

void SplitIniFiles() {
    SessionIni h, g, back;
    std::string ht, gt, text, error;
    MakeSplitInis(SplitParts(), h, g);
    CHECK(MakeSessionIniText(h, ht, error) && MakeSessionIniText(g, gt, error));
    // The last lines byte for byte
    const auto ends = [](const std::string& t, const std::string& e) { return t.size() > e.size() && t.compare(t.size() - e.size(), e.size(), e) == 0; };
    CHECK(ends(ht, "split_player=1\nsplit_rect=0,360,1280,720\nsplit_input=kbm\nsplit_pad=none\nsplit_volume=100\nsplit_control=0123abcd\nsplit_settings=1\n"));
    CHECK(ends(gt, "guest_stats=0\nsplit_player=2\nsplit_rect=1280,360,1280,720\nsplit_input=pad\nsplit_pad=xinput:0\nsplit_volume=60\nsplit_control=0123abcd\n"));
    // Player 1 on the real save: nothing of his is redirected but the settings file. Player 2 like the online Join, on her own folder.
    for (const char* never : {"sandbox", "second_instance", "appdir_settings", "local_input", "local_window", "guest_stats", "max_players", "fun_"})
        CHECK(ht.find(never) == std::string::npos);
    for (const char* has : {"role=host\n", "host_save=1\n", "transport=udp\n", "udp_peer=127.0.0.1\nudp_port_local=27555\nudp_port_peer=27556\n", "name=Sam Porter\n",
                            "my_character=sam\n", "mouse_lock=1\n", "one_shot=1\n"})
        CHECK(ht.find(has) != std::string::npos);
    for (const char* has : {"role=guest\n", "host_save=1\n", "sandbox_saves=split-guest\n", "sandbox_foreign_saves=1\n", "appdir_settings=1\n", "second_instance=1\n",
                            "udp_port_local=27556\nudp_port_peer=27555\n", "name=Player 2\n", "my_character=fragile_suit\n"})
        CHECK(gt.find(has) != std::string::npos);
    CHECK(gt.find("split_settings") == std::string::npos && gt.find("mouse_lock=1") == std::string::npos && h.secret == g.secret);
    // Round trip
    CHECK(ParseSessionIniText(ht, back, error) && back.split_player == 1 && back.split_rect == h.split_rect && back.split_input == "kbm" && back.split_volume == 100 &&
          back.split_control == "0123abcd" && back.split_settings && MakeSessionIniText(back, text, error) && text == ht);
    CHECK(ParseSessionIniText(gt, back, error) && back.split_player == 2 && back.split_pad == "xinput:0" && !back.guest_stats && MakeSessionIniText(back, text, error) && text == gt);
    // The Windows default: neither key. A choice: each file has its own and the other's
    CHECK(ht.find("split_audio") == std::string::npos && gt.find("split_audio") == std::string::npos);
    {
        SplitIniParts a = SplitParts();
        a.options.player[1].audio = kHeadset;
        SessionIni ah, ag;
        std::string aht, agt;
        MakeSplitInis(a, ah, ag);
        CHECK(MakeSessionIniText(ah, aht, error) && MakeSessionIniText(ag, agt, error));
        CHECK(aht.find("split_audio=") == std::string::npos && aht.find("split_audio_peer=" + kHeadset + "\n") != std::string::npos);
        CHECK(agt.find("split_audio=" + kHeadset + "\n") != std::string::npos && agt.find("split_audio_peer") == std::string::npos);
        a.options.player[0].audio = kSpeakers;
        MakeSplitInis(a, ah, ag);
        CHECK(ah.split_audio == kSpeakers && ah.split_audio_peer == kHeadset && ag.split_audio == kHeadset && ag.split_audio_peer == kSpeakers);
        CHECK(MakeSessionIniText(ag, agt, error) && ParseSessionIniText(agt, back, error) && back.split_audio == kHeadset && back.split_audio_peer == kSpeakers &&
              MakeSessionIniText(back, text, error) && text == agt);
    }
    for (const char* line : {"split_audio=speakers\n", "split_audio_peer={0.0.0.00000000}\n", "split_audio=\n"}) CHECK(!ParseSessionIniText(ht + line, back, error));
    // "Host holds the save" is an option of online play: here player 2 always plays the host's save.
    SplitIniParts p = SplitParts();
    p.debug.host_save = false;
    p.debug.friendly_fire = true;
    p.debug.host_players = 4;   // online too
    p.fun.values = {{"fun_tether", 1}};
    MakeSplitInis(p, h, g);
    CHECK(h.host_save && g.host_save && h.max_players == 2 && h.friendly_fire && !g.friendly_fire && h.fun.count("fun_tether") && g.fun_expected == 1);
    CHECK(MakeSessionIniText(h, ht, error) && MakeSessionIniText(g, gt, error));
    // Player 1 on the controller, player 2 on the keyboard: the mouse goes along
    p = SplitParts();
    std::swap(p.options.player[0].device, p.options.player[1].device);
    MakeSplitInis(p, h, g);
    CHECK(h.split_input == "pad" && h.split_pad == "xinput:0" && !h.mouse_lock && g.split_input == "kbm" && g.split_pad == "none" && g.mouse_lock);
    CHECK(MakeSessionIniText(h, ht, error) && MakeSessionIniText(g, gt, error));

    // One refusal for each rule of the writer
    MakeSplitInis(SplitParts(), h, g);
    const auto refused = [&](const SessionIni& from, auto change) {
        SessionIni ini = from;
        change(ini);
        text = "x";
        return !MakeSessionIniText(ini, text, error) && text.empty() && !error.empty();
    };
    CHECK(refused(h, [](SessionIni& i) { i.split_player = 0; }));                  // the other keys without it
    CHECK(refused(h, [](SessionIni& i) { i.split_player = 2; }));                  // the host is player 1
    CHECK(refused(g, [](SessionIni& i) { i.split_player = 1; }));
    CHECK(refused(h, [](SessionIni& i) { i.split_player = 3; }));
    CHECK(refused(h, [](SessionIni& i) { i.split_rect = "0,0,1280"; }));
    CHECK(refused(h, [](SessionIni& i) { i.split_rect.clear(); }));
    CHECK(refused(h, [](SessionIni& i) { i.split_input = "mouse"; }));
    CHECK(refused(h, [](SessionIni& i) { i.split_pad = "xinput:0"; }));            // the keyboard with a pad
    CHECK(refused(g, [](SessionIni& i) { i.split_pad = "xinput:4"; }));
    CHECK(refused(h, [](SessionIni& i) { i.split_volume = 101; }));
    CHECK(refused(h, [](SessionIni& i) { i.split_audio = "speakers"; }));
    CHECK(refused(g, [](SessionIni& i) { i.split_audio_peer = "{0.0.1.00000000}.{11111111-1111-1111-1111-111111111111}"; }));
    CHECK(refused(h, [](SessionIni& i) { i.split_control = "0123ABCD"; }));
    CHECK(refused(h, [](SessionIni& i) { i.split_control.clear(); }));
    CHECK(refused(h, [](SessionIni& i) { i.sandbox_saves = "test"; }));            // split_settings is for the real save only
    CHECK(refused(g, [](SessionIni& i) { i.split_settings = true; }));
    CHECK(refused(h, [](SessionIni& i) { i.udp_peer = "10.0.0.7"; }));
    CHECK(refused(h, [](SessionIni& i) { i.host_save = false; }));
    CHECK(refused(h, [](SessionIni& i) { i.local_window = "left"; }));
    CHECK(refused(g, [](SessionIni& i) { i.second_instance = false; }));
    CHECK(refused(g, [](SessionIni& i) { i.appdir_settings = false; }));
    CHECK(refused(g, [](SessionIni& i) { i.sandbox_saves = "local-host"; }));
    // The parser: malformed values are refused, an unknown split_ key is skipped
    for (const char* line : {"split_player=5\n", "split_rect=1,2,3\n", "split_input=x\n", "split_pad=ps:9\n", "split_volume=-1\n", "split_control=xyz\n", "split_settings=2\n",
                             "guest_stats=2\n"})
        CHECK(!ParseSessionIniText(std::string("role=host\n") + line, back, error));
    CHECK(ParseSessionIniText(ht + "split_future=1\n", back, error));
}

// Without split screen and Fun modes no file has a line of theirs. Join alone has fun_expected: she cannot know what her host picks.
void SplitOffPath() {
    const auto clean = [](const std::string& t) {
        for (const char* key : {"split_", "fun_", "guest_stats", "max_players"})
            if (t.find(key) != std::string::npos) return false;
        return !t.empty();
    };
    std::string text, error, report;
    const std::wstring dir = NewTempDir(L"st-launcher-off-");
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    for (const char* role : {"host", "solo", "echo", "join"}) {
        WriteSessionRequest r;
        r.role = role;
        r.transport = "udp";
        r.udp_peer = "127.0.0.1";
        if (r.role == "join") r.code = FormatJoinCode("K7RD3WQ9MP2XVB6TZHN4", kSteamIdBase + 7919ull);
        report.clear();
        const int rc = RunWriteSession(dir, r, report);
        if (rc == 0) {
            CHECK(ReadTextShared(GetInstancePaths(dir).session_ini, text));
            const std::string expected = "fun_expected=" + std::to_string(kOnlineGuestFun) + "\n";
            const std::size_t at = text.find(expected);
            CHECK((at != std::string::npos) == (r.role == "join"));
            if (at != std::string::npos) text.erase(at, expected.size());
            CHECK(clean(text));
        }
        else CHECK(r.role != "host" && r.role != "solo" && r.role != "echo");
        DeleteFileChecked(GetInstancePaths(dir).session_ini);
    }
    CHECK(RunWriteLocalTestIni(dir, JoinPath2(dir, L"out"), report) == 0);
    CHECK(ReadTextShared(JoinPath2(dir, L"out\\host.ini"), text) && clean(text));
    CHECK(ReadTextShared(JoinPath2(dir, L"out\\guest.ini"), text) && clean(text));
    RemoveTree(dir);
}

// The value of a settings.cfg key, -99999 when it is not there.
int CfgInt(const std::string& cfg, const std::string& key) {
    const std::size_t at = cfg.find("\"" + key + "\" \"");
    return at == std::string::npos ? -99999 : std::atoi(cfg.c_str() + at + key.size() + 4);
}

void SplitLayouts() {
    const auto is = [](const split::Rect& r, int x, int y, int w, int h) { return r == split::Rect{x, y, w, h}; };
    const auto pane = [&](int w, int h, SplitLayoutKind k, int i, SplitQuality q = SplitQuality::low) {
        const SplitPlan p = PlanSplit(OneScreen(w, h), k, "", q);
        return p.ok() ? p.pane[static_cast<std::size_t>(i)] : SplitPane{};
    };
    using L = SplitLayoutKind;
    // 1920 x 1080: each picture is smaller than what the game draws, so the file names a larger window than the pane
    SplitPane p = pane(1920, 1080, L::side, 0);
    CHECK(is(p.rect, 0, 270, 960, 540) && p.render == (split::Size{1280, 720}) && p.window.w == 1280 && p.window.h == 720);
    CHECK(is(pane(1920, 1080, L::side, 1).rect, 960, 270, 960, 540));
    p = pane(1920, 1080, L::stacked, 0);
    CHECK(is(p.rect, 330, 0, 1260, 540) && p.render == (split::Size{1680, 720}));
    CHECK(is(pane(1920, 1080, L::stacked, 1).rect, 330, 540, 1260, 540));
    CHECK(is(pane(2560, 1440, L::side, 0).rect, 0, 360, 1280, 720) && pane(2560, 1440, L::side, 0).render == (split::Size{1280, 720}));
    CHECK(pane(3440, 1440, L::side, 0).rect.w == 1720 && pane(3440, 1440, L::side, 0).render.h == 720);
    CHECK(is(pane(3840, 2160, L::side, 1).rect, 1920, 540, 1920, 1080));
    CHECK(pane(3840, 2160, L::side, 0, SplitQuality::own).render == (split::Size{1920, 1080}));
    CHECK(pane(1920, 1080, L::side, 0, SplitQuality::own).render == (split::Size{1280, 720}));
    // Nothing fits on a screen of the game's smallest picture (its own check refuses a picture as large as the desktop)
    CHECK(!PlanSplit(OneScreen(1280, 720), L::side, "", SplitQuality::low).ok() && !PlanSplit(OneScreen(1280, 720), L::side, "", SplitQuality::low).error.empty());
    CHECK(!PlanSplit({}, L::side, "", SplitQuality::low).ok());
    // Two monitors: player 1 on the chosen one, player 2 on the other; without a second one a reason
    CHECK(PlanSplit(OneScreen(1920, 1080), L::two_monitors, "", SplitQuality::low).error.find("second screen") != std::string::npos);
    const std::vector<MonitorRow> two = {{"A", 0, 0, 2560, 1440, true}, {"B", -1920, 200, 1920, 1080, false}};
    SplitPlan t = PlanSplit(two, L::two_monitors, "", SplitQuality::low);
    CHECK(t.ok() && is(t.pane[0].rect, 0, 0, 2560, 1440) && is(t.pane[1].rect, -1920, 200, 1920, 1080) && t.screens.size() == 2);
    t = PlanSplit(two, L::two_monitors, "B", SplitQuality::low);
    CHECK(t.ok() && is(t.pane[0].rect, -1920, 200, 1920, 1080) && is(t.pane[1].rect, 0, 0, 2560, 1440));
    t = PlanSplit(two, L::side, "B", SplitQuality::low);
    CHECK(t.ok() && is(t.pane[0].rect, -1920, 470, 960, 540) && is(t.pane[1].rect, -960, 470, 960, 540) && t.screens.size() == 1 && t.screens[0].id == "B");
    CHECK(PlanSplit(two, L::side, "gone", SplitQuality::low).screens[0].id == "A");   // that screen is unplugged: the main one

    // Every plan passes the game's whole boot check, lies on its screen, and the two pictures never overlap.
    const std::vector<std::vector<MonitorRow>> desks = {
        OneScreen(1366, 768), OneScreen(1600, 900), OneScreen(1680, 1050), OneScreen(1920, 1080), OneScreen(1920, 1200), OneScreen(1919, 1079), OneScreen(2560, 1080),
        OneScreen(2560, 1440), OneScreen(2560, 1600), OneScreen(3440, 1440), OneScreen(3840, 1600), OneScreen(3840, 2160), OneScreen(5120, 1440), OneScreen(7680, 4320),
        two,
        {{"A", 0, 0, 1920, 1080, true}, {"P", 1920, -400, 1080, 1920, false}},   // a portrait screen beside it
        {{"A", 0, 0, 3840, 2160, true}, {"B", 3840, 0, 1280, 720, false}, {"C", -1280, -1024, 1280, 1024, false}},
        {{"A", 0, 0, 1080, 1920, true}}};
    int planned = 0;
    for (const auto& desk : desks)
        for (L k : {L::side, L::stacked, L::two_monitors})
            for (SplitQuality q : {SplitQuality::low, SplitQuality::own})
                for (const MonitorRow& on : desk) {
                    const SplitPlan plan = PlanSplit(desk, k, on.id, q);
                    if (!plan.ok()) {
                        CHECK(!plan.error.empty());
                        continue;
                    }
                    ++planned;
                    const split::Rect d = VirtualDesktop(desk);
                    CHECK(plan.pane.size() == 2);
                    for (const SplitPane& x : plan.pane) {
                        CHECK(split::BootAccepts(x.render, x.window, {d.w, d.h}));
                        CHECK(split::RectOk(x.rect) && x.window.w == x.render.w && x.window.h == x.render.h);
                        bool inside = false;
                        for (const MonitorRow& m : plan.screens)
                            inside = inside || (x.rect.x >= m.x && x.rect.y >= m.y && x.rect.x + x.rect.w <= m.x + m.w && x.rect.y + x.rect.h <= m.y + m.h);
                        CHECK(inside);
                        // the picture is not bent: its shape is the window's, to one percent
                        CHECK(std::abs(static_cast<double>(x.rect.w) / x.rect.h / (static_cast<double>(x.render.w) / x.render.h) - 1.0) < 0.01);
                        // ... and the file says the same
                        const std::string cfg = SplitSettingsCfg("", x, q, 60);
                        const split::Rect w = {CfgInt(cfg, "window_left"), CfgInt(cfg, "window_top"), CfgInt(cfg, "window_right") - CfgInt(cfg, "window_left"),
                                               CfgInt(cfg, "window_bottom") - CfgInt(cfg, "window_top")};
                        CHECK(split::BootAccepts({CfgInt(cfg, "rendering_width"), CfgInt(cfg, "rendering_height")}, w, {d.w, d.h}) && CfgInt(cfg, "window_mode") == 1);
                    }
                    const split::Rect a = plan.pane[0].rect, b = plan.pane[1].rect;
                    CHECK(a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y);
                    const SplitPlan again = PlanFromRects(desk, a, b, q);   // a launcher that comes back
                    CHECK(again.ok() && again.pane[0].render == plan.pane[0].render && again.pane[1].render == plan.pane[1].render && again.screens.size() == plan.screens.size());
                }
    CHECK(planned > 80);
    for (const auto& desk : desks)
        if (desk[0].w >= 1920 && desk[0].h >= 1080) CHECK(PlanSplit(desk, L::side, "", SplitQuality::low).ok() && PlanSplit(desk, L::stacked, "", SplitQuality::own).ok());
    CHECK(SplitScreens(two).size() == 2 && SplitScreens(two)[0].label == "Screen 1 (2560 x 1440, main)" && SplitScreens(two)[1].label == "Screen 2 (1920 x 1080)");
}

void SplitGraphics() {
    const SplitPane pane = PlanSplit(OneScreen(2560, 1440), SplitLayoutKind::side, "", SplitQuality::low).pane[1];
    const std::string base = st::sandbox::LowGraphicsSettingsCfg();
    std::vector<std::string> keys;
    for (const std::string& l : SplitLines(base)) {
        const std::size_t q = l.find('"'), e = q == std::string::npos ? q : l.find('"', q + 1);
        if (e != std::string::npos) keys.push_back(l.substr(q + 1, e - q - 1));
    }
    CHECK(keys.size() > 20);
    const std::string own = "\"texture_quality\" \"3\"\r\n\"window_mode\" \"2\"\r\n\"rendering_width\" \"3840\"\r\n\"hdr\" \"1\"\r\n\"fps\" \"144\"\r\n";   // half a file
    for (SplitQuality q : {SplitQuality::low, SplitQuality::own})
        for (const std::string& from : {std::string(), own}) {
            const std::string cfg = SplitSettingsCfg(from, pane, q, 30);
            for (const std::string& k : keys) CHECK(CfgInt(cfg, k) != -99999);   // one key missing and the game resets them all, to fullscreen
            CHECK(CfgInt(cfg, "rendering_width") == 1280 && CfgInt(cfg, "rendering_height") == 720 && CfgInt(cfg, "window_mode") == 1 && CfgInt(cfg, "hdr") == 0);
            CHECK(CfgInt(cfg, "fps") == 30 && CfgInt(cfg, "limit_fps") == 30 && CfgInt(cfg, "window_left") == 1280 && CfgInt(cfg, "window_top") == 360 &&
                  CfgInt(cfg, "window_right") == 2560 && CfgInt(cfg, "window_bottom") == 1080);
            if (q == SplitQuality::low) CHECK(CfgInt(cfg, "streaming_memory_mb") == kSplitStreamingMb);
        }
    CHECK(CfgInt(SplitSettingsCfg(own, pane, SplitQuality::own, 60), "texture_quality") == 3);   // My settings: the player's own
}

void SplitChecks() {
    SplitFacts good;
    good.steam = true;
    good.options = SplitDefaults({{"xinput:0", false}}, {});
    good.devices = SplitDevices({{"xinput:0", false}}, good.options);
    good.plan = PlanSplit(OneScreen(2560, 1440), SplitLayoutKind::side, "", SplitQuality::low);
    good.memory = {32ull << 30, 20ull << 30, 16ull << 30};
    good.disk_free = 100ull << 30;
    CHECK(SplitPreflight(good).empty());
    const auto one = [&](const char* id, bool blocking, auto change) {
        SplitFacts f = good;
        change(f);
        const std::vector<SplitCheck> c = SplitPreflight(f);
        return c.size() == 1 && c[0].id == id && c[0].blocking == blocking && !c[0].text.empty() && blocking == (c[0].tone == SplitCheck::Tone::bad);
    };
    CHECK(one("ready", true, [](SplitFacts& f) { f.not_ready = "Not now."; }));
    CHECK(one("game", true, [](SplitFacts& f) { f.game_running = true; f.busy_port = kSplitPortHost; }));   // the game has the port: one sentence, not two
    CHECK(one("steam", true, [](SplitFacts& f) { f.steam = false; }));
    CHECK(one("ports", true, [](SplitFacts& f) { f.busy_port = kSplitPortGuest; }));
    CHECK(one("save", true, [](SplitFacts& f) { f.save_found = false; }));
    CHECK(one("screen", true, [](SplitFacts& f) { f.plan = PlanSplit(OneScreen(1280, 720), SplitLayoutKind::side, "", SplitQuality::low); }));
    CHECK(one("same", true, [](SplitFacts& f) { f.options.player[1].device = "kbm"; }));
    CHECK(one("device", false, [](SplitFacts& f) { f.devices = SplitDevices({}, f.options); }));
    CHECK(one("ram", false, [](SplitFacts& f) { f.memory.ram_free = 6ull << 30; }));
    CHECK(one("ram", false, [](SplitFacts& f) { f.memory.ram_total = 8ull << 30; }));
    CHECK(one("vram", false, [](SplitFacts& f) { f.memory.vram = 8ull << 30; }));
    CHECK(one("vram", false, [](SplitFacts& f) { f.memory.vram = 10ull << 30; }));
    CHECK(one("small", false, [](SplitFacts& f) { f.plan = PlanSplit(OneScreen(1600, 900), SplitLayoutKind::side, "", SplitQuality::low); }));
    CHECK(one("disk", false, [](SplitFacts& f) { f.disk_free = 1ull << 30; }));
    CHECK(one("test_save", false, [](SplitFacts& f) { f.test_save_on = true; }));
    SplitFacts unknown = good;   // what Windows did not say is no reason for a warning
    unknown.memory = {};
    unknown.disk_free = 0;
    CHECK(SplitPreflight(unknown).empty());
}

void SplitSettingsStore() {
    const SplitOptions d = SplitDefaults({{"ps:1", false}, {"xinput:0", false}}, {0, 0, 24ull << 30});
    CHECK(d.player[0].device == "kbm" && d.player[1].device == "ps:1" && d.fps == 60 && d.quality == SplitQuality::low && d.player[0].character == "sam" &&
          d.player[1].character == "fragile_suit");
    CHECK(SplitDefaults({}, {0, 0, 8ull << 30}).fps == 30 && SplitDefaults({}, {}).player[1].device == "xinput:0" && SplitDefaults({}, {}).fps == 60);
    json::Value s = json::Value::Object(), sb;
    CHECK(SplitOptionsFromSettings(s, d) == d);
    SplitOptions o = d;
    o.layout = SplitLayoutKind::stacked;
    o.monitor = "\\\\.\\DISPLAY2";
    o.quality = SplitQuality::own;
    o.fps = 30;
    o.player[0] = {"cliff", "xinput:2", 80, kSpeakers};
    o.player[1] = {"sam", "kbm", 0, kHeadset};
    SplitOptionsToSettings(o, d, s);
    CHECK(json::Parse(json::Dump(s), sb) && SplitOptionsFromSettings(sb, d) == o);
    SplitOptionsToSettings(d, d, s);
    CHECK(json::Dump(s) == json::Dump(json::Value::Object()));   // the defaults: nothing stored
    // Hand-edited: every field on its own
    CHECK(json::Parse("{\"split\":{\"layout\":\"round\",\"fps\":59,\"quality\":4,\"players\":[{\"character\":\"nobody\",\"device\":\"joystick\",\"volume\":1e30},{\"device\":\"kbm\"}]}}", sb));
    o = SplitOptionsFromSettings(sb, d);
    CHECK(o.layout == d.layout && o.fps == 60 && o.quality == d.quality && o.player[0] == d.player[0] && o.player[1].device == "ps:1");   // never one device twice
    // An output device's id that is none is dropped; with the Windows default nothing is stored
    o = d;
    o.player[0].audio = "speakers";
    o.player[1].audio = kHeadset;
    o = ClampSplitOptions(o, d);
    CHECK(o.player[0].audio.empty() && o.player[1].audio == kHeadset);
    SplitOptionsToSettings(o, d, s);
    CHECK(json::Dump(s).find(kHeadset) != std::string::npos && json::Dump(s).find("audio", json::Dump(s).find("audio") + 1) == std::string::npos);
    s = json::Value::Object();
    // Taking the other player's controller gives him mine
    SplitOptions want = d;
    want.player[0].device = "ps:1";
    o = ChangeSplitOptions(d, want);
    CHECK(o.player[0].device == "ps:1" && o.player[1].device == "kbm");
    want = d;
    want.player[1].device = "kbm";
    o = ChangeSplitOptions(d, want);
    CHECK(o.player[0].device == "ps:1" && o.player[1].device == "kbm");
    const std::vector<SplitDevice> list = SplitDevices({{"xinput:1", true}}, d);
    CHECK(list.size() == 3 && list[0].id == "kbm" && list[1].active && list[1].label == "Xbox controller 2" && !list[2].connected &&
          list[2].label == "PlayStation controller 2 (not connected)");
    const split::SplitPlayerCmd cmd[2] = {SplitCmd(d.player[0]), SplitCmd(d.player[1])};
    CHECK(split::CmdsOk(cmd, 2) && cmd[0].input == 0 && cmd[1].input == 1 && cmd[1].pad_kind == 1 && cmd[1].pad_index == 1 && cmd[1].volume == 60);
    // The record
    SplitRecord r;
    r.session_id = "20261222-1";
    r.control = "00ff00ff";
    r.started_ms = 5;
    r.host_pid = 4000000000u;
    r.host_start_ms = 6;
    SplitRecord back;
    CHECK(ParseSplitRecord(SplitRecordText(r), back) && back.session_id == r.session_id && back.control == r.control && back.host_pid == r.host_pid && back.host_start_ms == 6 &&
          back.guest_pid == 0);
    CHECK(!ParseSplitRecord("", back) && !ParseSplitRecord("{}", back) && !ParseSplitRecord("[1]", back));
}

void SplitSteps() {
    using State = SplitView::State;
    SplitRun r;
    SplitNow n;
    std::int64_t t = 1000;
    r.started_ms = t;
    const auto step = [&](std::int64_t dt) { return SplitAdvance(r, n, t += dt); };
    CHECK(step(60000) == SplitAct::none && r.state == State::starting_host);   // Steam takes its time
    n.host_alive = true;
    CHECK(step(100) == SplitAct::none && step(kSplitGuestAfterMs - 1000) == SplitAct::none);
    CHECK(step(1000) == SplitAct::start_guest);
    SplitDid(r, SplitAct::start_guest, true, t);
    n.guest_alive = true;
    CHECK(step(100) == SplitAct::none && r.state == State::starting_guest);
    n.host_placed = n.guest_placed = true;
    CHECK(step(100) == SplitAct::show);
    SplitDid(r, SplitAct::show, true, t);
    CHECK(step(100) == SplitAct::none);   // once
    n.linked = true;
    CHECK(step(100) == SplitAct::none && r.state == State::playing);
    n.linked = false;
    CHECK(step(100) == SplitAct::none && r.state == State::playing);
    // Player 2's game crashes and comes back
    n.guest_alive = false;
    CHECK(step(100) == SplitAct::none && r.state == State::guest_lost && SplitCanRestartGuest(r, n) && !SplitCanEndGuest(r, n, t));
    SplitDid(r, SplitAct::start_guest, true, t);
    n.guest_alive = true;
    CHECK(step(100) == SplitAct::none && r.state == State::starting_guest && !SplitCanRestartGuest(r, n));
    // Player 1 quits: player 2 is asked to close after a while, once; she does not: she can be ended
    n.host_alive = false;
    CHECK(step(100) == SplitAct::none && step(kSplitHostSettleMs) == SplitAct::none && r.state == State::host_lost);
    CHECK(step(kSplitGuestAloneMs) == SplitAct::close_guest);
    SplitDid(r, SplitAct::close_guest, false, t);   // no window yet
    CHECK(step(500) == SplitAct::none && step(600) == SplitAct::close_guest);
    SplitDid(r, SplitAct::close_guest, true, t);
    CHECK(step(100) == SplitAct::none && !SplitCanEndGuest(r, n, t) && step(kSplitStuckMs) == SplitAct::none && SplitCanEndGuest(r, n, t));
    n.guest_alive = false;
    CHECK(step(100) == SplitAct::none && step(kSplitGoneMs) == SplitAct::finish && r.state == State::ended && step(100) == SplitAct::none);

    // Close both games: player 2 first; player 1 is asked too and never ended
    r = SplitRun{};
    r.started_ms = t;
    n = SplitNow{};
    n.host_alive = n.guest_alive = true;
    r.guest_started_ms = t;
    CHECK(step(100) == SplitAct::none);
    r.closing = true;
    CHECK(step(100) == SplitAct::close_guest);
    SplitDid(r, SplitAct::close_guest, true, t);
    CHECK(step(100) == SplitAct::close_host);
    SplitDid(r, SplitAct::close_host, true, t);
    CHECK(step(100) == SplitAct::none && r.state == State::closing);
    n.guest_alive = false;
    CHECK(step(60000) == SplitAct::none && !SplitCanEndGuest(r, n, t));   // player 1 may still save: we wait
    n.host_alive = false;
    SplitAct a = SplitAct::none;
    for (int i = 0; i < 100 && a == SplitAct::none; ++i) a = step(100);
    CHECK(a == SplitAct::finish);

    // Player 2's game hangs without a window: player 1's is asked after a while all the same, and hers can be ended then
    r = SplitRun{};
    n = SplitNow{};
    n.host_alive = n.guest_alive = true;
    r.guest_started_ms = t;
    step(100);
    r.closing = true;
    CHECK(step(100) == SplitAct::close_guest);
    SplitDid(r, SplitAct::close_guest, false, t);
    const std::int64_t first = t;
    int tries = 0, host_at = 0;
    for (int i = 0; i < 400 && !host_at; ++i) {
        const SplitAct did = step(100);
        if (did == SplitAct::close_guest) ++tries, SplitDid(r, did, false, t);
        if (did == SplitAct::close_host) host_at = static_cast<int>(t - first), SplitDid(r, did, true, t);
        if (!host_at && t - first < kSplitStuckMs) CHECK(!SplitCanEndGuest(r, n, t));
    }
    CHECK(tries > 5 && host_at >= kSplitStuckMs && host_at < kSplitStuckMs + 2000 && SplitCanEndGuest(r, n, t));
    step(100);
    CHECK(step(2000) == SplitAct::close_guest);   // hers is still asked: the window may come back
    SplitDid(r, SplitAct::start_guest, true, t);
    CHECK(!SplitCanEndGuest(r, n, t));            // another game of hers starts from zero

    // Steam never started the game: Close both games, or the helper gave up
    for (bool helper : {false, true}) {
        r = SplitRun{};
        r.started_ms = t;
        n = SplitNow{};
        CHECK(step(1000) == SplitAct::none);
        if (helper) n.session_over = true;
        else r.closing = true;
        CHECK(step(100) == SplitAct::finish);
    }
    // Reconnect player 2: close, kill after the timeout, start; Close both games and a lost player 1 take over
    r = SplitRun{};
    n = SplitNow{};
    n.host_alive = n.guest_alive = true;
    r.guest_started_ms = t;
    r.shown = true;
    n.linked = true;
    step(100);
    CHECK(SplitCanReconnectGuest(r, n));
    SplitReconnectGuest(r);
    CHECK(r.state == State::reconnecting && !SplitCanReconnectGuest(r, n) && !SplitCanRestartGuest(r, n));
    CHECK(step(100) == SplitAct::close_guest);
    SplitDid(r, SplitAct::close_guest, true, t);
    CHECK(step(100) == SplitAct::none && step(kSplitStuckMs - 200) == SplitAct::none && step(200) == SplitAct::kill_guest);
    SplitDid(r, SplitAct::kill_guest, false, t);
    CHECK(step(500) == SplitAct::none && step(600) == SplitAct::kill_guest);
    n.guest_alive = false;
    n.guest_port_busy = true;
    CHECK(step(100) == SplitAct::none && step(kSplitPortWaitMs) == SplitAct::start_guest);
    n.guest_port_busy = false;
    CHECK(step(100) == SplitAct::start_guest);
    SplitDid(r, SplitAct::start_guest, true, t);
    CHECK(r.rejoining && !r.reconnect);
    n.guest_alive = true;
    n.linked = false;
    CHECK(step(100) == SplitAct::none && r.state == State::starting_guest && r.rejoining);
    n.linked = true;
    CHECK(step(100) == SplitAct::none && r.state == State::playing && !r.rejoining);
    for (bool closing : {true, false}) {
        SplitReconnectGuest(r);
        r.closing = closing;
        n.host_alive = closing;
        step(100);
        step(kSplitHostSettleMs);
        CHECK(!r.reconnect && r.state == (closing ? State::closing : State::host_lost));
        r.closing = false;
        n.host_alive = true;
        step(100);
    }

    // Player 1's game starts itself again (its process changes): nothing is given up in between
    r = SplitRun{};
    n = SplitNow{};
    n.host_alive = true;
    step(100);
    n.host_alive = false;
    CHECK(step(2000) == SplitAct::none && r.state == State::starting_host);
    n.host_alive = true;
    CHECK(step(100) == SplitAct::none && r.host_gone_ms == 0);
}

// The whole session on a fake PC: start, both games, a crash, a restart, a swap of the controllers, a launcher that is closed and
// opened again, the end. The real save tree and the player's settings.cfg are only read.
void SplitSessionModel() {
    wchar_t root[1024]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", root, 1024);   // (WithFakeSaveRoot)
    const std::wstring real = JoinPath2(root, L"KojimaProductions"), acct = JoinPath2(real, L"DeathStrandingDC\\104729");
    const std::wstring dir = NewTempDir(L"st-launcher-split-");
    std::string error, text;
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    const InstancePaths paths = GetInstancePaths(dir);
    CHECK(WriteAtomic(paths.mod_dll, FakeOurDll(), true, error));
    const std::string own_cfg = "\"texture_quality\" \"3\"\r\n\"window_mode\" \"2\"\r\n";
    WriteFile(JoinPath2(dir, L"settings.cfg"), own_cfg);
    auto env = std::make_shared<FakeEnv>();
    env->steam = true;
    env->monitors = OneScreen(2560, 1440);
    env->pads = {{"xinput:0", false}};
    env->audio = {{kSpeakers, "Speakers"}, {kHeadset, "Headset"}};
    env->memory = {32ull << 30, 20ull << 30, 16ull << 30};
    env->game.pid = 9;
    env->game.path = JoinPath2(dir, L"ds.exe");
    const std::uint32_t kHost = 9;
    const std::wstring record = JoinPath2(paths.mod, L"split\\record.json"), guest_dir = JoinPath2(paths.mod, L"instances\\split-guest");
    const std::wstring guest_ini = JoinPath2(guest_dir, L"session.ini"), guest_last = JoinPath2(guest_dir, L"session.last.ini");
    using State = SplitView::State;

    auto m = MakeRealModelWithEnv(dir, env);
    CHECK(m->phase() == Phase::ready && !m->split_running() && m->split().state == State::idle);
    // No save yet: refused, and nothing is written
    CHECK(!m->split().can_start && !m->start_split(error) && error.find("save") != std::string::npos && !IsFile(paths.session_ini) && env->last_url.empty());
    WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "own profile");
    WriteFile(JoinPath2(acct, L"profile\\game_settings.cfg"), "\"GameDifficulty\" \"4\"\r\n");
    WriteFile(JoinPath2(acct, L"autosave0\\checkpoint.dat"), "own slot 0");
    const std::string real_before = SaveTreeManifest(real);
    env->now += 2000;
    CHECK(m->split().can_start && m->split().panes.size() == 2 && m->split().areas.size() == 1 && m->split().backup);
    for (const SplitCheck& c : m->split().checks) CHECK(c.id == "disk");   // (this PC's own drive may be nearly full)

    FunSettings fun;
    fun.values = {{"fun_moon", 1}};
    m->set_fun_settings(fun);
    {
        SplitOptions pick = m->split_options();
        pick.player[0].audio = kSpeakers;
        pick.player[1].audio = kHeadset;
        m->set_split_options(pick);
        CHECK(m->split().audio.size() == 2 && m->split_options() == pick);
        // The list is asked for every few seconds only
        env->now += 4000;
        m->split();
        const int listed = env->audio_listed;
        env->now += 1100;
        m->split();
        CHECK(env->audio_listed == listed);
        env->now += 2000;
        m->split();
        CHECK(env->audio_listed == listed + 1);
    }
    CHECK(m->start_split(error));
    CHECK(m->split_running() && m->split().state == State::starting_host && env->last_url == L"steam://rungameid/1850570" && env->started.empty() && env->mapped == 1);
    CHECK(m->phase() == Phase::ready);   // the other tabs' session is another thing
    // Player 1's file, his graphics, the backup, the record; player 2's file is ready
    SessionIni h, g;
    CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, h, error) && h.split_player == 1 && h.split_settings && h.host_save && h.sandbox_saves.empty() &&
          h.fun.count("fun_moon"));
    CHECK(ReadTextShared(guest_ini, text) && ParseSessionIniText(text, g, error) && g.split_player == 2 && g.secret == h.secret && g.split_control == h.split_control &&
          g.sandbox_saves == "split-guest" && g.fun_expected == FunMask(h.fun));
    CHECK(ReadTextShared(JoinPath2(paths.mod, L"split\\host-settings.cfg"), text) && CfgInt(text, "window_mode") == 1 && CfgInt(text, "window_right") == 1280);
    CHECK(ReadTextShared(GetSandboxPaths(paths, "split-guest").settings, text) && CfgInt(text, "window_left") == 1280);
    CHECK(IsFile(record) && m->save_backups().size() == 1);
    CHECK(st::split::BlockOk(env->block()) && env->block()->players == 2 && env->block()->cmd[1].pad_kind == 3);
    // Nothing else starts now
    std::string code;
    CHECK(!m->host(code, error) && error.find("Split screen") != std::string::npos && !m->start_split(error) && !m->start_local_test(error) && !m->set_mod_enabled(false, error));

    const auto tick = [&](std::int64_t ms) {
        for (std::int64_t left = ms; left > 0; left -= 100) {
            env->now += 100;
            m->tick();
        }
    };
    const auto report = [&](int player, std::uint32_t pid, std::uint32_t state) {
        st::split::SplitReport r{};
        r.pid = pid;
        r.beat_ms = static_cast<std::uint32_t>(env->now);
        r.state = state;
        r.ps_active = 0;
        st::split::WriteReport(env->block(), player, r);
    };
    const auto linked = [&](const std::wstring& file, std::uint32_t pid) {
        WriteFile(file, "{\"v\":1,\"pid\":" + std::to_string(pid) + ",\"state\":\"connected\",\"connected\":true}");
    };
    tick(5000);
    CHECK(m->split().state == State::starting_host && env->started.empty());
    // Steam starts player 1's game; player 2's follows as soon as his window is at its place
    env->game_running = true;
    env->start_times[kHost] = env->now;
    // (a game reads its session.ini and renames it)
    CHECK(MoveFileExW(paths.session_ini.c_str(), paths.session_last_ini.c_str(), MOVEFILE_REPLACE_EXISTING) != 0);
    tick(1000);
    CHECK(m->split().game[0].pid == kHost && env->started.empty());
    report(1, kHost, st::split::kRepPlaced);
    tick(200);
    CHECK(env->started.size() == 1 && m->split().state == State::starting_guest);
    std::uint32_t guest = 31;
    {
        bool instance = false, app = false;
        for (const std::wstring& e : env->started[0]) {
            instance = instance || (e.rfind(L"ST_INSTANCE_DIR=", 0) == 0 && e.find(L"split-guest") != std::wstring::npos);
            app = app || e == L"SteamAppId=1850570";
        }
        CHECK(instance && app && env->backdrop.empty() && env->minimised == 0);
    }
    CHECK(MoveFileExW(guest_ini.c_str(), guest_last.c_str(), MOVEFILE_REPLACE_EXISTING) != 0);
    report(2, guest, st::split::kRepPlaced);
    tick(200);
    CHECK(env->backdrop.size() == 1 && env->minimised == 1 && env->zorder == (std::vector<std::uint32_t>{kHost, guest}) && !env->zorder_released);
    linked(paths.link_status, kHost);
    linked(JoinPath2(guest_dir, L"link-status.json"), guest);
    tick(1000);
    CHECK(m->split().state == State::playing && m->split().live && m->split().game[1].state == "linked" && env->minimised == 1);

    // The controllers change hands while both play
    SplitOptions o = m->split_options();
    o.player[0].device = "xinput:0";
    o.player[0].volume = 30;
    m->set_split_options(o);
    CHECK(m->split_options().player[1].device == "kbm");
    CHECK(env->block()->cmd[0].input == 1 && env->block()->cmd[0].volume == 30 && env->block()->cmd[1].input == 0 && env->block()->cmd[1].pad_kind == 0);
    // The output devices stay with their players, and do not change while the games run
    o = m->split_options();
    CHECK(o.player[0].audio == kSpeakers && o.player[1].audio == kHeadset);
    o.player[1].audio.clear();
    m->set_split_options(o);
    CHECK(m->split_options().player[1].audio == kHeadset);

    // Player 2's game crashes: player 1 plays on; Restart player 2 keeps the session and what she has in her hands
    env->alive.erase(guest);
    tick(1000);
    CHECK(m->split().state == State::guest_lost && m->split().can_restart_guest && !m->split().can_end_guest && env->asked_to_close.empty());
    WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "player 1 plays on");   // his game writes it now: her copy is not made again
    CHECK(m->restart_split_guest(error) && env->started.size() == 2);
    guest = 32;
    SessionIni again;
    CHECK(ReadTextShared(guest_ini, text) && ParseSessionIniText(text, again, error) && again.secret == h.secret && again.split_control == h.split_control &&
          again.split_input == "kbm" && again.split_pad == "none" && again.split_audio == kHeadset && again.split_audio_peer == kSpeakers);
    CHECK(ReadTextShared(JoinPath2(GetSandboxPaths(paths, "split-guest").saves, L"DeathStrandingDC\\104729\\profile\\profile.dat"), text) ? text == "own profile" : true);
    CHECK(!m->restart_split_guest(error));
    WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "own profile");
    CHECK(MoveFileExW(guest_ini.c_str(), guest_last.c_str(), MOVEFILE_REPLACE_EXISTING) != 0);
    linked(JoinPath2(guest_dir, L"link-status.json"), guest);
    report(2, guest, st::split::kRepPlaced);
    tick(1000);
    CHECK(m->split().state == State::playing);

    // The launcher is closed and opened again: the session goes on, and is no online session
    m.reset();
    CHECK(env->mapped == 0 && env->backdrop.empty() && env->zorder_released && IsFile(record));
    m = MakeRealModelWithEnv(dir, env);
    CHECK(m->split_running() && m->phase() == Phase::ready && m->split().game[0].pid == kHost && m->split().game[1].pid == guest && env->mapped == 1);
    CHECK(env->backdrop.size() == 1 && env->minimised == 1);   // the player has just opened this window: it stays
    CHECK(m->split_options().player[0].audio == kSpeakers && m->split_options().player[1].audio == kHeadset);
    tick(1000);
    CHECK(m->split().state == State::playing && m->split().panes[1].x == 1280);
    env->alive.erase(guest);
    tick(1000);
    CHECK(m->split().can_restart_guest && m->restart_split_guest(error) && env->started.size() == 3);
    guest = 33;
    CHECK(ReadTextShared(guest_ini, text) && ParseSessionIniText(text, again, error) && again.secret == h.secret && again.split_player == 2);
    tick(500);

    // The end: player 1 quits, player 2's window is asked to close and does not
    env->game_running = false;
    tick(kSplitHostSettleMs + 1000);
    CHECK(m->split().state == State::host_lost && env->asked_to_close.empty());
    tick(kSplitGuestAloneMs);
    CHECK(env->asked_to_close == std::vector<std::uint32_t>{guest} && !m->end_split_guest(error) && env->ended.empty());
    tick(kSplitStuckMs);
    CHECK(m->split().can_end_guest && m->end_split_guest(error) && env->ended.size() == 1 && env->ended[0].first == guest);
    tick(kSplitGoneMs + 1000);
    CHECK(!m->split_running() && m->split().state == State::ended && m->split().tone == SplitView::Tone::neutral);
    CHECK(!IsFile(record) && !IsFile(paths.session_ini) && !IsFile(guest_ini) && env->mapped == 0 && env->backdrop.empty() && env->zorder_released);
    CHECK(ReadTextShared(JoinPath2(dir, L"settings.cfg"), text) && text == own_cfg && SaveTreeManifest(real) == real_before);

    // Close both games: both windows are asked, player 2 first; player 1's process is never ended
    env->blocks.clear();
    env->asked_to_close.clear();
    CHECK(m->start_split(error));
    env->game_running = true;
    tick(kSplitGuestAfterMs + 1000);
    CHECK(env->started.size() == 4);
    guest = 34;
    m->close_split();
    tick(300);
    CHECK(env->asked_to_close == (std::vector<std::uint32_t>{guest, kHost}) && m->split().state == State::closing);
    env->alive.erase(guest);
    tick(kSplitStuckMs + 1000);
    CHECK(m->split().headline.find("still closing") != std::string::npos && !m->split().can_end_guest && !m->end_split_guest(error));
    env->game_running = false;
    tick(kSplitHostSettleMs + kSplitGoneMs + 1000);
    CHECK(!m->split_running());

    // The mod refused to start player 1's game: the reason is shown
    env->blocks.clear();
    CHECK(m->start_split(error));
    env->game_running = true;
    tick(1000);
    WriteFile(JoinPath2(paths.mod, L"sandbox-refused.txt"), "reason=the settings file could not be redirected\r\n");
    env->game_running = false;
    tick(kSplitHostSettleMs + kSplitGoneMs + 1000);
    CHECK(!m->split_running() && m->split().tone == SplitView::Tone::bad && m->split().detail.find("could not be redirected") != std::string::npos);

    // Player 2's game cannot be started, and there is no control block: player 1 plays on
    env->blocks.clear();
    env->no_mapping = env->start_fails = true;
    CHECK(m->start_split(error));
    env->game_running = true;
    tick(kSplitGuestAfterMs + 1000);
    CHECK(m->split().state == State::guest_lost && m->split().can_restart_guest && !m->split().live && m->split().detail.find("could not start") != std::string::npos);
    CHECK(!m->restart_split_guest(error) && !error.empty());
    env->start_fails = false;
    CHECK(m->restart_split_guest(error) && m->split_running());
    m->close_split();
    tick(500);
    env->alive.clear();
    env->game_running = false;
    tick(kSplitHostSettleMs + kSplitGoneMs + 1000);
    CHECK(!m->split_running());
    env->no_mapping = false;

    // Closed while Steam was still starting the game: the next window waits on; then it is given up
    env->blocks.clear();
    CHECK(m->start_split(error));
    m.reset();
    m = MakeRealModelWithEnv(dir, env);
    CHECK(m->split_running() == false || m->split().state == State::starting_host);
    if (m->split_running()) {
        m->close_split();
        tick(1000);
    }
    CHECK(!m->split_running() && !IsFile(record));
    // A record of games that are long gone
    SplitRecord stale;
    stale.session_id = "x";
    stale.control = "00000000";
    stale.host_pid = 777777;
    CHECK(WriteAtomic(record, SplitRecordText(stale), true, error));
    m = MakeRealModelWithEnv(dir, env);
    CHECK(!m->split_running() && !IsFile(record));
    for (const auto& e : env->ended) CHECK(e.first != kHost);
    CHECK(SaveTreeManifest(real) == real_before);
    m.reset();
    RemoveTree(dir);
}

// Reconnect player 2: her game is closed while both run, waited for, and started again into player 1's session.
void SplitReconnect() {
    wchar_t root[1024]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", root, 1024);   // (WithFakeSaveRoot)
    const std::wstring real = JoinPath2(root, L"KojimaProductions"), acct = JoinPath2(real, L"DeathStrandingDC\\104729");
    const std::wstring dir = NewTempDir(L"st-launcher-reconnect-");
    std::string error, text;
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    const InstancePaths paths = GetInstancePaths(dir);
    CHECK(WriteAtomic(paths.mod_dll, FakeOurDll(), true, error));
    WriteFile(JoinPath2(dir, L"settings.cfg"), "\"window_mode\" \"2\"\r\n");
    WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "own profile");
    WriteFile(JoinPath2(acct, L"autosave0\\checkpoint.dat"), "own slot 0");
    const std::string real_before = SaveTreeManifest(real);
    auto env = std::make_shared<FakeEnv>();
    env->steam = true;
    env->monitors = OneScreen(2560, 1440);
    env->pads = {{"xinput:0", false}};
    env->game.pid = 9;
    env->game.path = JoinPath2(dir, L"ds.exe");
    const std::uint32_t kHost = 9;
    const std::wstring record = JoinPath2(paths.mod, L"split\\record.json"), guest_dir = JoinPath2(paths.mod, L"instances\\split-guest");
    const std::wstring guest_ini = JoinPath2(guest_dir, L"session.ini");
    using State = SplitView::State;
    auto m = MakeRealModelWithEnv(dir, env);
    const auto tick = [&](std::int64_t ms) {
        for (std::int64_t left = ms; left > 0; left -= 100) {
            env->now += 100;
            m->tick();
        }
    };
    // What a running game does: it renames its session.ini and says it is linked.
    const auto run = [&](const std::wstring& game_dir, const std::wstring& ini, const std::wstring& status, std::uint32_t pid) {
        MoveFileExW(ini.c_str(), JoinPath2(game_dir, L"session.last.ini").c_str(), MOVEFILE_REPLACE_EXISTING);
        WriteFile(status, "{\"v\":1,\"pid\":" + std::to_string(pid) + ",\"state\":\"connected\",\"connected\":true}");
    };
    const auto guest_runs = [&](std::uint32_t pid) { run(guest_dir, guest_ini, JoinPath2(guest_dir, L"link-status.json"), pid); };

    CHECK(!m->reconnect_split_guest(error) && error.find("not running") != std::string::npos);
    CHECK(m->start_split(error));
    CHECK(!m->split().can_reconnect_guest && !m->reconnect_split_guest(error));   // no game yet
    env->game_running = true;
    env->start_times[kHost] = env->now;
    tick(kSplitGuestAfterMs + 1000);
    CHECK(env->started.size() == 1);
    std::uint32_t guest = 31;
    env->start_times[guest] = env->now;
    run(paths.mod, paths.session_ini, paths.link_status, kHost);
    guest_runs(guest);
    tick(1000);
    CHECK(m->split().state == State::playing && m->split().can_reconnect_guest);
    SessionIni before;
    CHECK(ReadTextShared(JoinPath2(guest_dir, L"session.last.ini"), text) && ParseSessionIniText(text, before, error));

    // The happy path: asked to close once, waited for, port free, started again; player 1 and the session are left alone.
    const std::wstring slot = JoinPath2(GetSandboxPaths(paths, "split-guest").saves, L"DeathStrandingDC\\104729\\manualsave5\\checkpoint.dat");
    WriteFile(slot, "a save she received");
    CHECK(m->reconnect_split_guest(error) && m->split().state == State::reconnecting && !m->split().can_reconnect_guest);
    CHECK(!m->reconnect_split_guest(error) && !error.empty());   // a double click
    tick(2000);
    CHECK(env->asked_to_close == std::vector<std::uint32_t>{guest} && env->ended.empty() && env->started.size() == 1);
    CHECK(m->split().headline == "Player 2's game is closing" && m->split().game[1].state == "closing" && !m->split().can_end_guest && !m->split().can_restart_guest);
    env->busy_port = kSplitPortGuest;   // the process is gone, its port not yet
    env->alive.erase(guest);
    tick(1000);
    CHECK(env->started.size() == 1 && m->split().state == State::reconnecting && m->split().headline == "Player 2's game is starting again");
    env->busy_port = 0;
    st::split::WriteScene(env->block(), 2, 5);
    tick(200);
    guest = 32;
    env->start_times[guest] = env->now;
    CHECK(env->started.size() == 2 && m->split().state == State::starting_guest && m->split().headline == "Player 2's game is starting again");
    CHECK(st::split::ReadScene(env->block(), 2) == 0 && !IsFile(slot));
    SessionIni again;
    CHECK(ReadTextShared(guest_ini, text) && ParseSessionIniText(text, again, error) && again.secret == before.secret && again.split_control == before.split_control &&
          again.split_rect == before.split_rect && again.split_pad == before.split_pad);
    CHECK(IsFile(paths.session_last_ini) && IsFile(record) && env->mapped == 1 && !env->backdrop.empty() && env->minimised == 1);
    guest_runs(guest);
    tick(1000);
    CHECK(m->split().state == State::playing && m->split().headline == "Both games are linked" && m->split().can_reconnect_guest);

    // A hung game: asked, not ended before the timeout, then ended by itself; never player 1's.
    env->asked_to_close.clear();
    CHECK(m->reconnect_split_guest(error));
    tick(kSplitStuckMs - 1000);
    CHECK(env->asked_to_close == std::vector<std::uint32_t>{guest} && env->ended.empty() && env->started.size() == 2);
    tick(2000);
    CHECK(env->ended.size() == 1 && env->ended[0].first == guest && env->started.size() == 3);
    guest = 33;
    env->start_times[guest] = env->now;
    guest_runs(guest);
    tick(1000);
    CHECK(m->split().state == State::playing);
    // ... also one without a window
    env->asked_to_close.clear();
    env->no_window.insert(guest);
    CHECK(m->reconnect_split_guest(error));
    tick(kSplitStuckMs + 1000);
    CHECK(env->asked_to_close.empty() && env->ended.size() == 2 && env->ended[1].first == guest && env->started.size() == 4);
    guest = 34;
    env->start_times[guest] = env->now;
    guest_runs(guest);
    tick(1000);

    // The port stays taken: no second game into it; Restart player 2 once it is free.
    CHECK(m->reconnect_split_guest(error));
    tick(300);
    env->busy_port = kSplitPortGuest;
    env->alive.erase(guest);
    tick(kSplitPortWaitMs + 1000);
    CHECK(env->started.size() == 4 && m->split().state == State::guest_lost && m->split().detail.find("still in use") != std::string::npos);
    env->busy_port = 0;
    CHECK(m->split().can_restart_guest && m->restart_split_guest(error) && env->started.size() == 5);
    guest = 35;
    env->start_times[guest] = env->now;
    guest_runs(guest);
    tick(1000);
    CHECK(m->split().state == State::playing);

    // A launcher that was closed and opened again can reconnect too.
    m.reset();
    m = MakeRealModelWithEnv(dir, env);
    CHECK(m->split_running() && m->split().can_reconnect_guest && m->reconnect_split_guest(error));
    tick(300);
    env->alive.erase(guest);
    tick(500);
    CHECK(env->started.size() == 6);
    guest = 36;
    env->start_times[guest] = env->now;
    CHECK(ReadTextShared(guest_ini, text) && ParseSessionIniText(text, again, error) && again.secret == before.secret && again.split_control == before.split_control);
    guest_runs(guest);
    tick(1000);
    CHECK(m->split().state == State::playing);

    // Player 1 closes meanwhile: no new game for player 2, and the usual end.
    CHECK(m->reconnect_split_guest(error));
    tick(300);
    env->game_running = false;
    tick(1000);
    env->alive.erase(guest);
    tick(1000);
    const std::size_t starts = env->started.size();   // (he may only be starting himself again)
    CHECK(starts == 6 && m->split_running());
    tick(kSplitHostSettleMs + kSplitGoneMs + 1000);
    CHECK(!m->split_running() && m->split().state == State::ended && env->started.size() == starts && !IsFile(record) && !IsFile(paths.session_ini));
    for (const auto& e : env->ended) CHECK(e.first != kHost);
    CHECK(SaveTreeManifest(real) == real_before);
    m.reset();
    RemoveTree(dir);
}

// Linux (Wine / Proton, GitHub #41): the pure decisions.
void WineRules() {
    WineSteamFacts f;
    CHECK(!DecideWineSteam(f).running && DecideWineSteam(f).account == 0 && DecideWineSteam(f).account_why == "not found");
    f.exe = true;   // Proton's stub, nobody "signed in"
    CHECK(DecideWineSteam(f).running && DecideWineSteam(f).running_why == "steam.exe" && DecideWineSteam(f).account == 0);
    f.exe = false;
    f.environment = true;
    f.saves = {104729};
    WineSteam s = DecideWineSteam(f);
    CHECK(s.running && s.running_why == "environment" && s.account == 104729 && s.account_why == "save folder");
    f.saves = {104729, 5};
    CHECK(DecideWineSteam(f).account == 0);   // which one is not known
    f.logins = {77, 5};
    s = DecideWineSteam(f);
    CHECK(s.account == 5 && s.account_why == "loginusers.vdf");   // the login that has played
    f.saves.clear();
    CHECK(DecideWineSteam(f).account == 77);
    f.registry_user = 5;
    CHECK(DecideWineSteam(f).account == 5 && DecideWineSteam(f).account_why == "registry");
    f.registry_user = 0x1234;   // a placeholder
    CHECK(DecideWineSteam(f).account == 77);
    f.logins.clear();
    f.saves = {104729};
    CHECK(DecideWineSteam(f).account == 104729);
    CHECK(WineDllOverrides(L"") == L"winhttp=n,b" && WineDllOverrides(L"winhttp=b") == L"winhttp=n,b");
    CHECK(WineDllOverrides(L"d3d11=n;winhttp,dxgi=n,b;mshtml=") == L"d3d11=n;dxgi=n,b;mshtml=;winhttp=n,b");
    CHECK(WineUnixPath(L"/home/deck/.local/share/Steam") == L"Z:\\home\\deck\\.local\\share\\Steam" && WineUnixPath(L"C:\\Steam").empty() &&
          WineUnixPath(L"").empty());
    FakeEnv env;   // Windows: none of the fallbacks, whatever is there
    env.steam_exe = true;
    env.env_vars[L"SteamAppId"] = L"1850570";
    CHECK(!SteamClientRunning(env) && SteamActiveUser(env) == 0 && WineReport(env).empty() && WineSteamNote(env).empty());
}

// The bundle of GitHub #41 as a model: steam.exe there, nobody signed in per the registry. Host and Split screen work, the game is
// started directly with the DLL override; on the same facts Windows stays blocked.
void WineModel() {
    wchar_t root[1024]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", root, 1024);   // (WithFakeSaveRoot)
    const std::wstring acct = JoinPath2(JoinPath2(root, L"KojimaProductions"), L"DeathStrandingDC\\104729");
    for (const bool wine : {false, true}) {
        const std::wstring dir = NewTempDir(L"st-launcher-wine-");
        std::string error, code;
        CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
        const InstancePaths paths = GetInstancePaths(dir);
        CHECK(WriteAtomic(paths.mod_dll, FakeOurDll(), true, error));
        WriteFile(JoinPath2(dir, L"settings.cfg"), "\"window_mode\" \"2\"\r\n");
        WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "own profile");
        WriteFile(JoinPath2(acct, L"autosave0\\checkpoint.dat"), "own slot 0");
        auto env = std::make_shared<FakeEnv>();
        env->steam_exe = true;
        env->wine = wine ? "9.0" : "";
        env->env_vars[L"WINEDLLOVERRIDES"] = L"dxgi=n";
        env->monitors = OneScreen(2560, 1440);
        env->pads = {{"xinput:0", false}};
        env->game.pid = 9;
        env->game.path = JoinPath2(dir, L"ds.exe");
        auto m = MakeRealModelWithEnv(dir, env);
        CHECK(m->phase() == Phase::ready && m->checks().steam_running == wine && m->checks().steam_note.empty() != wine);
        if (!wine) {
            CHECK(!m->host(code, error) && !m->split().can_start && env->started.empty() && env->last_url.empty());
        } else {
            bool warned = false;
            for (const SplitCheck& c : m->split().checks) warned = warned || (c.id == "steam_note" && !c.blocking);
            CHECK(warned && m->split().can_start);
            CHECK(m->host(code, error) && env->last_url.empty() && env->started.size() == 1 && env->started_exe == paths.exe);
            const auto& vars = env->started[0];
            CHECK(std::find(vars.begin(), vars.end(), L"SteamAppId=1850570") != vars.end() &&
                  std::find(vars.begin(), vars.end(), L"WINEDLLOVERRIDES=dxgi=n;winhttp=n,b") != vars.end());
            std::string log;
            CHECK(ReadTextShared(JoinPath2(paths.mod, L"launcher.log"), log) && log.find("wine=9.0 steam=passed (steam.exe) account=save folder") != std::string::npos &&
                  log.find("launch=direct") != std::string::npos && log.find("104729") == std::string::npos);
            env->alive.clear();
            CHECK(m->cancel_launch(error));
            CHECK(m->start_split(error) && env->started.size() == 2 && m->split_running() && env->last_url.empty());
        }
        m.reset();
        RemoveTree(dir);
    }
}

// Split screen on the default choices: the second controller is only plugged in while both games run. What the games were given stays,
// in the tab, for a change of the volume, for a launcher that is opened again and for a restart of player 2.
void SplitGivenDevices() {
    wchar_t root[1024]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", root, 1024);   // (WithFakeSaveRoot)
    const std::wstring acct = JoinPath2(JoinPath2(root, L"KojimaProductions"), L"DeathStrandingDC\\104729");
    const std::wstring dir = NewTempDir(L"st-launcher-given-");
    std::string error, text;
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    const InstancePaths paths = GetInstancePaths(dir);
    CHECK(WriteAtomic(paths.mod_dll, FakeOurDll(), true, error));
    WriteFile(JoinPath2(dir, L"settings.cfg"), "\"window_mode\" \"2\"\r\n");
    WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "own profile");
    auto env = std::make_shared<FakeEnv>();
    env->steam = true;
    env->monitors = OneScreen(2560, 1440);
    env->pads = {{"xinput:1", false}};
    env->memory = {32ull << 30, 20ull << 30, 16ull << 30};
    env->game.pid = 9;
    env->game.path = JoinPath2(dir, L"ds.exe");
    auto m = MakeRealModelWithEnv(dir, env);
    const auto tick = [&](std::int64_t ms) {
        for (std::int64_t left = ms; left > 0; left -= 100) {
            env->now += 100;
            m->tick();
            (void)m->split();   // the page is open
        }
    };

    // The mod ends player 1's game while it loads, before the launcher ever saw it: said at once, not after three minutes of Steam
    CHECK(m->start_split(error));
    tick(2000);
    CHECK(m->split_running());
    WriteFile(JoinPath2(paths.mod, L"sandbox-refused.txt"), "reason=the settings file could not be redirected\r\n");
    tick(200);
    CHECK(!m->split_running() && m->split().tone == SplitView::Tone::bad && m->split().detail.find("could not be redirected") != std::string::npos);

    env->blocks.clear();
    CHECK(m->start_split(error) && m->split_options().player[1].device == "xinput:1");
    env->game_running = true;
    env->start_times[9] = env->now;
    tick(kSplitGuestAfterMs + 1000);
    CHECK(env->started.size() == 1 && env->block()->cmd[1].pad_kind == 3 && env->block()->cmd[1].pad_index == 1);
    env->pads = {{"xinput:0", false}, {"xinput:1", false}};   // now the default would be another one
    tick(2000);
    CHECK(m->split_options().player[1].device == "xinput:1");
    SplitOptions o = m->split_options();
    o.player[0].volume = 30;
    m->set_split_options(o);
    CHECK(env->block()->cmd[0].volume == 30 && env->block()->cmd[1].pad_index == 1 && env->block()->cmd[1].volume == 60);

    // The saved choices are gone (another launcher window, a reset): the block still knows what the games play with
    const std::uint32_t was = env->block()->launcher_pid;
    env->block()->launcher_pid = was + 1;   // the launcher that is closed now
    m.reset();
    o = SplitDefaults(env->pads, env->memory);
    for (const std::wstring& f : {paths.session_ini, JoinPath2(paths.mod, L"instances\\split-guest\\session.ini")})
        if (IsFile(f)) CHECK(MoveFileExW(f.c_str(), (f.substr(0, f.size() - 3) + L"last.ini").c_str(), MOVEFILE_REPLACE_EXISTING) != 0);
    const st::split::SplitPlayerCmd swapped[2] = {SplitCmd({"", "xinput:1", 25}), SplitCmd({"", "kbm", 45})};
    CHECK(st::split::WriteCmds(env->block(), swapped));
    m = MakeRealModelWithEnv(dir, env);
    CHECK(m->split_running() && env->block()->launcher_pid == was);
    CHECK(m->split_options().player[0].device == "xinput:1" && m->split_options().player[0].volume == 25);
    CHECK(m->split_options().player[1].device == "kbm" && m->split_options().player[1].volume == 45);
    // No block any more: the files the games were started with
    m.reset();
    env->blocks.clear();
    m = MakeRealModelWithEnv(dir, env);
    CHECK(m->split_running() && !m->split().live && m->split_options().player[0].device == "kbm" && m->split_options().player[1].device == "xinput:1");
    m->close_split();
    tick(500);
    env->alive.clear();
    env->game_running = false;
    tick(kSplitHostSettleMs + kSplitGoneMs + 1000);
    CHECK(!m->split_running());
    m.reset();
    RemoveTree(dir);

    SplitPlayer p{"sam", "ps:2", 70};
    CHECK(SplitPlayerFollows(p, st::split::FromCmd(SplitCmd({"", "xinput:3", 10}))) && p.device == "xinput:3" && p.volume == 10 && p.character == "sam");
    st::split::Live none;
    none.input = st::split::Input::pad;   // a controller, but none given
    CHECK(!SplitPlayerFollows(p, none) && p.device == "xinput:3" && p.volume == 10);
}

// The Windows side as far as it can be tried without a game, a second screen or a window on the user's desktop.
void SplitWindowsCalls() {
    SplitWin w;
    const std::vector<MonitorRow> screens = w.Monitors();
    int main_screens = 0;
    for (const MonitorRow& m : screens) {
        CHECK(!m.id.empty() && m.w > 0 && m.h > 0);
        main_screens += m.primary ? 1 : 0;
    }
    CHECK(screens.empty() || main_screens == 1);
    for (const PadRow& p : w.Pads()) CHECK(IsSplitDevice(p.id));
    for (const st::SplitAudioDevice& d : w.AudioOutputs()) CHECK(st::split::AudioIdOk(d.id) && !d.label.empty());
    const MemoryRow memory = w.Memory();
    CHECK(memory.ram_total > 0 && memory.ram_free <= memory.ram_total);
    // The control block, as the launcher and a game see it
    const std::string name = st::split::ControlName(RandomHex(4));
    CHECK(!w.MapBlock(name, sizeof(st::split::SplitBlock), false));
    void* a = w.MapBlock(name, sizeof(st::split::SplitBlock), true);
    CHECK(a && !w.MapBlock(name, sizeof(st::split::SplitBlock), true));   // a name that is there belongs to another session
    SplitWin game;
    void* b = game.MapBlock(name, sizeof(st::split::SplitBlock), false);
    CHECK(b && !st::split::BlockOk(static_cast<st::split::SplitBlock*>(b)));
    if (a && b) {
        const SplitOptions o = SplitDefaults({}, {});
        const st::split::SplitPlayerCmd cmd[2] = {SplitCmd(o.player[0]), SplitCmd(o.player[1])};
        st::split::InitBlock(static_cast<st::split::SplitBlock*>(a), 1, 2, nullptr, cmd);
        CHECK(st::split::BlockOk(static_cast<st::split::SplitBlock*>(b)) && static_cast<st::split::SplitBlock*>(b)->cmd[1].volume == 60);
    }
    game.UnmapBlock(b);
    // A game opened it, and the launcher is closed: the next launcher finds the same block, as long as the game runs.
    CHECK(!st::split::OpenBlockByName(st::split::ControlName(RandomHex(4))).block);
    const st::split::BlockMap mod = st::split::OpenBlockByName(name);
    CHECK(mod.block && mod.map && st::split::BlockOk(mod.block));
    w.UnmapBlock(a);
    SplitWin next;
    void* again = next.MapBlock(name, sizeof(st::split::SplitBlock), false);
    CHECK(again && st::split::BlockOk(static_cast<st::split::SplitBlock*>(again)));
    if (again && mod.block) {
        st::split::TakeBlock(static_cast<st::split::SplitBlock*>(again), 77);
        CHECK(mod.block->launcher_pid == 77);
    }
    next.UnmapBlock(again);
    if (mod.block) UnmapViewOfFile(mod.block);
    if (mod.map) CloseHandle(mod.map);
    CHECK(!w.MapBlock(name, sizeof(st::split::SplitBlock), false));
    // Ending a process: only the one that was started then. Our own child, without a window.
    wchar_t line[] = L"ping.exe -n 60 127.0.0.1";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, line, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        auto env = MakeWin32Env();
        std::int64_t start = 0;
        CHECK(env->ProcessStartMs(pi.dwProcessId, start) && start > 0);
        CHECK(!w.PostCloseTo(pi.dwProcessId));   // it has no window
        CHECK(!w.EndProcess(pi.dwProcessId, 0) && !w.EndProcess(pi.dwProcessId, start - 60000) && WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT);
        CHECK(w.EndProcess(pi.dwProcessId, start) && WaitForSingleObject(pi.hProcess, 5000) == WAIT_OBJECT_0);
        if (WaitForSingleObject(pi.hProcess, 0) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CHECK(!w.EndProcess(GetCurrentProcessId(), 1) && !w.PostCloseTo(0));
}

void SplitUi() {
    CHECK(ui::ParseCommandLine({L"--write-session", L"split", L"--out", L"C:\\x"}).error.empty());
    CHECK(!ui::ParseCommandLine({L"--write-session", L"split"}).error.empty());
    CHECK(!ui::ParseCommandLine({L"--write-session", L"split", L"--out", L"C:\\x", L"--second-guest"}).error.empty());
    CHECK(ui::IdleWaitMs(Phase::ready, false, false, false) == 1000 && ui::IdleWaitMs(Phase::ready, true, false, false) == 16 && ui::IdleWaitMs(Phase::ready, true, true, false) == 250);
    for (bool hidden : {false, true}) CHECK(ui::IdleWaitMs(Phase::ready, false, hidden, true) == 100);
    CHECK(ui::IdleWaitMs(Phase::ready, true, false, true) == 16);
    // The mock's session
    MockModel m(MockOptions{});
    m.use_manual_clock(0.0);
    std::string error;
    using State = SplitView::State;
    CHECK(m.split().can_start && !m.split_running() && m.split().panes.size() == 2 && m.start_split(error) && m.split().state == State::starting_host);
    m.advance(12.0);
    CHECK(m.split().state == State::starting_guest && !m.split().headline.empty());
    m.advance(10.0);
    CHECK(m.split().state == State::playing && m.split().live);
    m.close_split();
    m.advance(4.0);
    m.tick();
    CHECK(!m.split_running() && m.split().state == State::ended);
    for (State s : {State::starting_host, State::starting_guest, State::playing, State::guest_lost, State::host_lost, State::closing}) {
        m.set_split_state(s);
        CHECK(m.split_running() && m.split().state == s && !m.split().headline.empty() && !m.split().detail.empty());
    }
    m.set_split_state(State::guest_lost);
    CHECK(m.restart_split_guest(error) && m.split().state != State::guest_lost);
    m.set_split_state(State::idle, true);
    CHECK(m.split().can_start && m.split().checks.size() >= 3);
    FunSettings f;
    f.values = {{"fun_moon", 1}, {"fun_moon_gravity", 999}};
    m.set_fun_settings(f);
    CHECK(m.fun_settings().option("fun_moon_gravity", 40) == 80);
}

// --write-session split: the files Play > Split screen writes, into a folder of their own.
void SplitWriteFiles() {
    const std::wstring dir = NewTempDir(L"st-launcher-wsplit-"), out = JoinPath2(dir, L"out");
    WriteFile(JoinPath2(dir, L"settings.cfg"), "\"window_mode\" \"2\"\r\n");
    std::string report, text, error;
    CHECK(RunWriteSplitIni(dir, L"", report) != 0);
    report.clear();
    const int rc = RunWriteSplitIni(dir, out, report);   // (this PC's own screens)
    if (rc == 0) {
        SessionIni h, g;
        CHECK(ReadTextShared(JoinPath2(out, L"host.ini"), text) && ParseSessionIniText(text, h, error) && h.split_player == 1);
        CHECK(ReadTextShared(JoinPath2(out, L"guest.ini"), text) && ParseSessionIniText(text, g, error) && g.split_player == 2 && g.split_control == h.split_control);
        for (const wchar_t* cfg : {L"host-settings.cfg", L"guest-settings.cfg"}) CHECK(ReadTextShared(JoinPath2(out, cfg), text) && CfgInt(text, "window_mode") == 1);
        CHECK(report.find("result=ok") != std::string::npos);
    } else {
        CHECK(report.find("error=") != std::string::npos);
    }
    CHECK(!IsFile(GetInstancePaths(dir).session_ini) && ReadTextShared(JoinPath2(dir, L"settings.cfg"), text) && text == "\"window_mode\" \"2\"\r\n");
    RemoveTree(dir);
}

// Friendly visits (docs/coop-session.md "Friendly visits"): nothing written while off (the two-player files stay byte for
// byte the same); a host with "Allow friendly visitors" says visits=1 and visit_len_s; a visitor (Play > Join, "Visit someone")
// says visit=1 with no code on the coop-guest redirect, and visit=1 without that redirect is refused; the block list is canonical.
// (review) Play > Join "Visit someone" needs the "Hosts up to" pick first: never "any episode" by default (the spoiler filter).
void VisitEpisodePick() {
    CHECK(!VisitEpisodeProblem(0).empty());   // the default: nothing chosen yet
    CHECK(VisitEpisodeProblem(DebugOptions{}.visit_ep_max) != "");
    CHECK(VisitEpisodeProblem(1).empty() && VisitEpisodeProblem(7).empty() && VisitEpisodeProblem(15).empty());
    CHECK(!VisitEpisodeProblem(-1).empty() && !VisitEpisodeProblem(16).empty());
}

void VisitSettings() {
    CHECK(!DebugOptions{}.allow_visitors && DebugOptions{}.visit_minutes == 20 && DebugOptions{}.visit_ep_max == 0);
    {
        json::Value s = json::Value::Object(), sb;
        DebugOptionsToSettings(DebugOptions{}, s);
        const std::string dump = json::Dump(s);
        CHECK(dump.find("visit") == std::string::npos);  // off: the settings file as before
        DebugOptions on;
        on.allow_visitors = true;
        on.visit_minutes = 30;
        on.visit_ep_max = 4;
        on.visit_blocked = "76561198000000002,76561198000000003";
        DebugOptionsToSettings(on, s);
        CHECK(json::Parse(json::Dump(s), sb));
        const DebugOptions r = DebugOptionsFromSettings(sb);
        CHECK(r.allow_visitors && r.visit_minutes == 30 && r.visit_ep_max == 4 && r.visit_blocked == on.visit_blocked);
        DebugOptions bad;
        bad.visit_minutes = 7;
        bad.visit_ep_max = 99;
        bad.visit_blocked = "123";
        bad = ClampDebugOptions(bad);
        CHECK(bad.visit_minutes == 20 && bad.visit_ep_max == 0 && bad.visit_blocked.empty());
    }
    // the block list as typed
    std::string canon = "x";
    CHECK(NormalizeVisitBlockList(" 76561198000000002 ;76561198000000003,\r\n", canon) && canon == "76561198000000002,76561198000000003");
    CHECK(NormalizeVisitBlockList("", canon) && canon.empty());
    CHECK(!NormalizeVisitBlockList("76561198000000002, 1234", canon) && canon.empty());
    CHECK(VisitBlockListValid("") && VisitBlockListValid("76561198000000002") && !VisitBlockListValid("76561198000000002 ") &&
          !VisitBlockListValid("76561198000000002,,76561198000000003"));
    LocalTestChoices choices;
    choices.secret = "K7RD3WQ9MP2XVB6TZHN4";
    SessionIni host, guest, back;
    std::string text, error;
    MakeLocalTestInis(DebugOptions{}, choices, host, guest);
    // off: no visit key in either Local test file (whatever the Debug options say: the Local test never writes them)
    {
        DebugOptions on;
        on.allow_visitors = true;
        SessionIni h2, g2;
        MakeLocalTestInis(on, choices, h2, g2);
        CHECK(MakeSessionIniText(h2, text, error) && text.find("visit") == std::string::npos);
        CHECK(MakeSessionIniText(g2, text, error) && text.find("visit") == std::string::npos);
    }
    // the host
    host.visits = true;
    host.visit_len_s = 600;
    host.visit_lobby = true;
    host.visit_blocked = "76561198000000002";
    CHECK(MakeSessionIniText(host, text, error));
    CHECK(text.find("visits=1\nvisit_len_s=600\n") != std::string::npos && text.find("visit_lobby=1\n") != std::string::npos &&
          text.find("visit_blocked=76561198000000002\n") != std::string::npos && text.find("visit=1") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.visits && back.visit_len_s == 600 && back.visit_lobby && back.visit_blocked == host.visit_blocked);
    {
        SessionIni h = host;
        h.host_save = false;  // visits need the host-held save
        CHECK(!MakeSessionIniText(h, text, error));
        h = host;
        h.visit_len_s = 10;
        CHECK(!MakeSessionIniText(h, text, error));
        h = host;
        h.visit = true;  // visit=1 is the visitor's
        CHECK(!MakeSessionIniText(h, text, error));
    }
    // the visitor: Steam, no code, the coop-guest redirect
    SessionIni v = guest;
    v.transport = "steam";
    v.udp_peer.clear();
    v.udp_port_local = v.udp_port_peer = 0;
    v.secret.clear();
    v.peer_steamid.clear();
    v.sandbox_saves = kCoopGuestSandbox;
    v.sandbox_foreign_saves = true;
    v.host_save = true;
    v.visit = true;
    v.visit_ep_max = 3;
    v.visit_lobby = true;
    CHECK(MakeSessionIniText(v, text, error));
    CHECK(text.find("visit=1\n") != std::string::npos && text.find("visit_ep_max=3\n") != std::string::npos &&
          text.find("secret=") == std::string::npos && text.find("peer_steamid") == std::string::npos &&
          text.find("sandbox_saves=coop-guest\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.visit && back.visit_ep_max == 3 && back.secret.empty());
    {
        SessionIni w = v;
        w.fun_expected = 1;  // a visit has no Fun modes
        CHECK(!MakeSessionIniText(w, text, error) && error.find("fun_expected") != std::string::npos);
        w = v;
        w.visit = false;  // a Steam guest without visit=1 still needs the code
        w.visit_ep_max = 0;
        CHECK(!MakeSessionIniText(w, text, error));
        w = v;
        w.sandbox_saves.clear();  // no coop-guest redirect: refused
        w.sandbox_foreign_saves = false;
        w.appdir_settings = false;
        w.second_instance = false;
        w.instance_number = 0;
        CHECK(!MakeSessionIniText(w, text, error));
        w = v;
        w.sandbox_saves = "my-saves";  // another folder: refused (only coop-guest / local-guest)
        CHECK(!MakeSessionIniText(w, text, error));
        w = v;
        w.host_save = false;
        CHECK(!MakeSessionIniText(w, text, error));
        w = v;
        w.secret = "not-a-secret";
        CHECK(!MakeSessionIniText(w, text, error));
        w = v;
        w.visit_ep_max = 16;
        CHECK(!MakeSessionIniText(w, text, error));
        w = v;
        w.visit_blocked = "1,2";
        CHECK(!MakeSessionIniText(w, text, error));
        SessionIni bad_parse;
        CHECK(!ParseSessionIniText("role=guest\nvisit=2\n", bad_parse, error));
    }
}

// Friendly fire (docs/coop-session.md "Friendly fire"): the host's session rule, default off. Saved in launcher-settings.json
// "debug"."friendly_fire"; friendly_fire=1 is written only for a host (Host, --write-session host, the Local test's host) and
// only when on; a guest (Join, the Local test's guest) never gets the key (her game follows the host's over the link); parsed
// strictly (0 / 1).
void FriendlyFireSettings() {
    CHECK(!DebugOptions{}.friendly_fire && !DebugOptionsFromSettings(json::Value::Object()).friendly_fire && !SessionIni{}.friendly_fire);
    {
        DebugOptions on;
        on.friendly_fire = true;
        json::Value s = json::Value::Object(), sb;
        DebugOptionsToSettings(on, s);
        CHECK(json::Parse(json::Dump(s), sb) && DebugOptionsFromSettings(sb).friendly_fire);
        DebugOptionsToSettings(DebugOptions{}, s);
        CHECK(json::Parse(json::Dump(s), sb) && !DebugOptionsFromSettings(sb).friendly_fire);
    }
    LocalTestChoices choices;
    choices.secret = "K7RD3WQ9MP2XVB6TZHN4";
    SessionIni host, guest, back;
    std::string text, error;
    // off (the default): neither Local test file has the key
    MakeLocalTestInis(DebugOptions{}, choices, host, guest);
    CHECK(!host.friendly_fire && !guest.friendly_fire);
    CHECK(MakeSessionIniText(host, text, error) && text.find("friendly_fire") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.friendly_fire);
    CHECK(MakeSessionIniText(guest, text, error) && text.find("friendly_fire") == std::string::npos);
    // on: the host file says friendly_fire=1, the guest file never
    DebugOptions on;
    on.friendly_fire = true;
    MakeLocalTestInis(on, choices, host, guest);
    CHECK(host.friendly_fire && !guest.friendly_fire);
    CHECK(MakeSessionIniText(host, text, error) && text.find("friendly_fire=1\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.friendly_fire && back.role == "host");
    CHECK(MakeSessionIniText(guest, text, error) && text.find("friendly_fire") == std::string::npos);
    // a guest ini with the field set (Join: ApplyDebugOptions copies the option into every role): still not written
    SessionIni join;
    join.role = "guest";
    join.peer_steamid = "76561198000000001";
    join.secret = choices.secret;
    ApplyDebugOptions(on, join);
    CHECK(join.friendly_fire && MakeSessionIniText(join, text, error) && text.find("friendly_fire") == std::string::npos);
    // an online host (Host): written when on
    SessionIni online;
    online.role = "host";
    online.secret = choices.secret;
    ApplyDebugOptions(on, online);
    CHECK(MakeSessionIniText(online, text, error) && text.find("friendly_fire=1\n") != std::string::npos);
    ApplyDebugOptions(DebugOptions{}, online);
    CHECK(MakeSessionIniText(online, text, error) && text.find("friendly_fire") == std::string::npos);
    // echo / solo never
    SessionIni solo;
    solo.role = "solo";
    ApplyDebugOptions(on, solo);
    CHECK(MakeSessionIniText(solo, text, error) && text.find("friendly_fire") == std::string::npos);
    // strict parse
    CHECK(ParseSessionIniText(text + "friendly_fire=0\n", back, error) && !back.friendly_fire);
    CHECK(ParseSessionIniText(text + "friendly_fire=1\n", back, error) && back.friendly_fire);
    CHECK(!ParseSessionIniText(text + "friendly_fire=yes\n", back, error));
    CHECK(!ParseSessionIniText(text + "friendly_fire=2\n", back, error));
}

// The mouse lock (play test 2: the cursor walked out of the game window into the other one): a Debug option, on by
// default, written as mouse_lock=1 into BOTH Local test files (MakeLocalTestInis, the files the button and the hidden
// `launcherini local-test` runs use), never by Host / Join (ApplyDebugOptions), parsed strictly.
void MouseLockSettings() {
    CHECK(DebugOptions{}.mouse_lock && DebugOptionsFromSettings(json::Value::Object()).mouse_lock);
    {
        DebugOptions off;
        off.mouse_lock = false;
        json::Value s = json::Value::Object(), sb;
        DebugOptionsToSettings(off, s);
        CHECK(json::Parse(json::Dump(s), sb) && !DebugOptionsFromSettings(sb).mouse_lock);
        DebugOptionsToSettings(DebugOptions{}, s);
        CHECK(json::Parse(json::Dump(s), sb) && DebugOptionsFromSettings(sb).mouse_lock);
    }
    LocalTestChoices choices;
    choices.secret = "K7RD3WQ9MP2XVB6TZHN4";
    SessionIni host, guest, back;
    std::string text, error;
    MakeLocalTestInis(DebugOptions{}, choices, host, guest);
    CHECK(host.mouse_lock && guest.mouse_lock);
    CHECK(MakeSessionIniText(host, text, error) && text.find("mouse_lock=1\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.mouse_lock);
    CHECK(MakeSessionIniText(guest, text, error) && text.find("mouse_lock=1\n") != std::string::npos);
    // world sync (docs/world-sync.md): on in both Local test files (the Debug option, default on), parsed back, strict
    CHECK(host.world_sync && guest.world_sync && text.find("world_sync=1\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && back.world_sync);
    CHECK(!ParseSessionIniText(text + "world_sync=yes\n", back, error));
    CHECK(ParseSessionIniText(text, back, error) && back.mouse_lock && back.local_window == "right");
    DebugOptions off;
    off.mouse_lock = false;
    MakeLocalTestInis(off, choices, host, guest);
    CHECK(!host.mouse_lock && !guest.mouse_lock);
    CHECK(MakeSessionIniText(guest, text, error) && text.find("mouse_lock") == std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.mouse_lock);
    // Host / Join (ApplyDebugOptions): never written, whatever the option says (one game, the game's own cursor handling).
    SessionIni online;
    online.role = "host";
    online.secret = choices.secret;
    ApplyDebugOptions(DebugOptions{}, online);
    CHECK(!online.mouse_lock && MakeSessionIniText(online, text, error) && text.find("mouse_lock") == std::string::npos);
    CHECK(!online.world_sync && text.find("world_sync") == std::string::npos);   // without host_save: not written (the mod: off)
    // W3: "Share structures, ladders and ropes" (default on): the Local test writes it; off -> world_sync=0 with host_save
    // (the mod's own default is on with host_save=1), and it round-trips through the settings.
    {
        DebugOptions so;
        CHECK(so.share_world && so.host_save);
        so.share_world = false;
        MakeLocalTestInis(so, choices, host, guest);
        CHECK(!host.world_sync && !guest.world_sync && host.host_save);
        CHECK(MakeSessionIniText(host, text, error) && text.find("world_sync=0\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && !back.world_sync);
        json::Value sset = json::Value::Object(), sb;
        DebugOptionsToSettings(so, sset);
        CHECK(json::Parse(json::Dump(sset), sb) && !DebugOptionsFromSettings(sb).share_world);
        SessionIni hs;
        hs.role = "host";
        hs.secret = choices.secret;
        hs.host_save = true;
        hs.world_sync = true;
        CHECK(MakeSessionIniText(hs, text, error) && text.find("world_sync=1\n") != std::string::npos);
    }
    // Round 39 (G41): the guest lock, written for every host_save guest (3 on by default, 0 off), never for a host; strict 0..3;
    // the Debug option round-trips through the settings.
    {
        const std::string keep = text;
        DebugOptions lo;
        CHECK(lo.guest_orders_lock && DebugOptionsFromSettings(json::Value::Object()).guest_orders_lock);
        MakeLocalTestInis(lo, choices, host, guest);
        CHECK(guest.story_guest_lock == 3 && guest.host_save);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("story_guest_lock=3\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && back.story_guest_lock == 3);
        CHECK(MakeSessionIniText(host, text, error) && text.find("story_guest_lock") == std::string::npos);
        lo.guest_orders_lock = false;
        MakeLocalTestInis(lo, choices, host, guest);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("story_guest_lock=0\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && back.story_guest_lock == 0);
        CHECK(!ParseSessionIniText(text + "story_guest_lock=4\n", back, error) && error.find("story_guest_lock") != std::string::npos);
        CHECK(!ParseSessionIniText(text + "story_guest_lock=on\n", back, error));
        CHECK(ParseSessionIniText(text + "story_guest_lock=2\n", back, error) && back.story_guest_lock == 2);
        SessionIni bad = guest;
        bad.story_guest_lock = 7;
        CHECK(!MakeSessionIniText(bad, text, error) && error.find("story_guest_lock") != std::string::npos);
        json::Value lset = json::Value::Object(), lb;
        DebugOptionsToSettings(lo, lset);
        CHECK(json::Parse(json::Dump(lset), lb) && !DebugOptionsFromSettings(lb).guest_orders_lock);
        // without host_save the guest's file does not carry it (the mod: no host-held session, no lock)
        DebugOptions nohs;
        nohs.host_save = false;
        MakeLocalTestInis(nohs, choices, host, guest);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("story_guest_lock") == std::string::npos);
        text = keep;
    }
    // Round 40 (G50): her copy of the host's order cargo, written for every host_save guest (1 on by default, 0 off), never for a
    // host; strict 0..2; the Debug option round-trips through the settings.
    {
        const std::string keep = text;
        DebugOptions so;
        CHECK(so.strip_order_cargo && DebugOptionsFromSettings(json::Value::Object()).strip_order_cargo);
        MakeLocalTestInis(so, choices, host, guest);
        CHECK(guest.strip_order_cargo == 1 && guest.host_save);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("strip_order_cargo=1\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && back.strip_order_cargo == 1);
        CHECK(MakeSessionIniText(host, text, error) && text.find("strip_order_cargo") == std::string::npos);
        so.strip_order_cargo = false;
        MakeLocalTestInis(so, choices, host, guest);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("strip_order_cargo=0\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && back.strip_order_cargo == 0);
        CHECK(!ParseSessionIniText(text + "strip_order_cargo=3\n", back, error) && error.find("strip_order_cargo") != std::string::npos);
        CHECK(!ParseSessionIniText(text + "strip_order_cargo=on\n", back, error));
        CHECK(ParseSessionIniText(text + "strip_order_cargo=2\n", back, error) && back.strip_order_cargo == 2);
        SessionIni bad = guest;
        bad.strip_order_cargo = 5;
        CHECK(!MakeSessionIniText(bad, text, error) && error.find("strip_order_cargo") != std::string::npos);
        json::Value sset = json::Value::Object(), sb;
        DebugOptionsToSettings(so, sset);
        CHECK(json::Parse(json::Dump(sset), sb) && !DebugOptionsFromSettings(sb).strip_order_cargo);
        DebugOptions nohs;
        nohs.host_save = false;
        MakeLocalTestInis(nohs, choices, host, guest);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("strip_order_cargo") == std::string::npos);
        text = keep;
    }
    // Round 42 (G62): her own kit across loads, written for every host_save guest (1 on by default, 0 off), never for a host;
    // strict 0..2; the Debug option round-trips through the settings.
    {
        const std::string keep = text;
        DebugOptions ko;
        CHECK(ko.guest_kit && DebugOptionsFromSettings(json::Value::Object()).guest_kit);
        MakeLocalTestInis(ko, choices, host, guest);
        CHECK(guest.guest_kit == 1 && guest.host_save);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("guest_kit=1\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && back.guest_kit == 1);
        CHECK(MakeSessionIniText(host, text, error) && text.find("guest_kit") == std::string::npos);
        ko.guest_kit = false;
        MakeLocalTestInis(ko, choices, host, guest);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("guest_kit=0\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && back.guest_kit == 0);
        CHECK(!ParseSessionIniText(text + "guest_kit=3\n", back, error) && error.find("guest_kit") != std::string::npos);
        CHECK(ParseSessionIniText(text + "guest_kit=2\n", back, error) && back.guest_kit == 2);
        SessionIni bad = guest;
        bad.guest_kit = -1;
        CHECK(!MakeSessionIniText(bad, text, error) && error.find("guest_kit") != std::string::npos);
        json::Value kset = json::Value::Object(), kb;
        DebugOptionsToSettings(ko, kset);
        CHECK(json::Parse(json::Dump(kset), kb) && !DebugOptionsFromSettings(kb).guest_kit);
        // Round 42 (G63): the host pays, written for every host_save host and guest (1 by default, 0 off); strict 0..1.
        DebugOptions lo;
        CHECK(lo.resource_ledger && DebugOptionsFromSettings(json::Value::Object()).resource_ledger);
        MakeLocalTestInis(lo, choices, host, guest);
        CHECK(host.resource_ledger == 1 && guest.resource_ledger == 1);
        CHECK(MakeSessionIniText(host, text, error) && text.find("resource_ledger=1\n") != std::string::npos);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("resource_ledger=1\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && back.resource_ledger == 1);
        CHECK(!ParseSessionIniText(text + "resource_ledger=2\n", back, error) && error.find("resource_ledger") != std::string::npos);
        lo.resource_ledger = false;
        MakeLocalTestInis(lo, choices, host, guest);
        CHECK(MakeSessionIniText(host, text, error) && text.find("resource_ledger=0\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && back.resource_ledger == 0);
        DebugOptions lnohs;
        lnohs.host_save = false;
        MakeLocalTestInis(lnohs, choices, host, guest);
        CHECK(MakeSessionIniText(host, text, error) && text.find("resource_ledger") == std::string::npos);
        json::Value lset = json::Value::Object(), lb;
        DebugOptionsToSettings(lo, lset);
        CHECK(json::Parse(json::Dump(lset), lb) && !DebugOptionsFromSettings(lb).resource_ledger);
        DebugOptions nohs;
        nohs.host_save = false;
        MakeLocalTestInis(nohs, choices, host, guest);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("guest_kit") == std::string::npos);
        text = keep;
    }
    // Round 39 (G42): the host's follow save, written for every host_save host (1 on by default, 0 off), never for a guest;
    // strict 0 / 1; the Debug option round-trips through the settings.
    {
        const std::string keep = text;
        DebugOptions fo;
        CHECK(fo.follow_quicksave && DebugOptionsFromSettings(json::Value::Object()).follow_quicksave);
        MakeLocalTestInis(fo, choices, host, guest);
        CHECK(host.story_follow_quicksave && host.host_save);
        CHECK(MakeSessionIniText(host, text, error) && text.find("story_follow_quicksave=1\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && back.story_follow_quicksave);
        CHECK(MakeSessionIniText(guest, text, error) && text.find("story_follow_quicksave") == std::string::npos);
        fo.follow_quicksave = false;
        MakeLocalTestInis(fo, choices, host, guest);
        CHECK(MakeSessionIniText(host, text, error) && text.find("story_follow_quicksave=0\n") != std::string::npos);
        CHECK(ParseSessionIniText(text, back, error) && !back.story_follow_quicksave);
        CHECK(!ParseSessionIniText(text + "story_follow_quicksave=2\n", back, error) && error.find("story_follow_quicksave") != std::string::npos);
        CHECK(!ParseSessionIniText(text + "story_follow_quicksave=on\n", back, error));
        CHECK(ParseSessionIniText(text + "story_follow_quicksave=1\n", back, error) && back.story_follow_quicksave);
        json::Value fset = json::Value::Object(), fb;
        DebugOptionsToSettings(fo, fset);
        CHECK(json::Parse(json::Dump(fset), fb) && !DebugOptionsFromSettings(fb).follow_quicksave);
        // without host_save the host's file does not carry it (the mod: no host-held session, no story follow)
        DebugOptions nohs;
        nohs.host_save = false;
        MakeLocalTestInis(nohs, choices, host, guest);
        CHECK(MakeSessionIniText(host, text, error) && text.find("story_follow_quicksave") == std::string::npos);
        text = keep;
    }
    // Strict: 0 / 1 only.
    CHECK(ParseSessionIniText(text + "mouse_lock=0\n", back, error) && !back.mouse_lock);
    CHECK(ParseSessionIniText(text + "mouse_lock=1\n", back, error) && back.mouse_lock);
    CHECK(!ParseSessionIniText(text + "mouse_lock=yes\n", back, error) && error.find("mouse_lock") != std::string::npos);
    CHECK(!ParseSessionIniText(text + "mouse_lock=2\n", back, error));
}

// The host-held save (M1): session.ini's refuse rule, the guest's coop-guest folder, the host's backups and the
// non-slot manifest, and the real model's Host / Join with the Debug option on and off. On a fake save root only.
void HostSaveSession() {
    const std::wstring local = NewTempDir(L"st-launcher-hs-local-");
    wchar_t old_local[1024]{};
    const DWORD had = GetEnvironmentVariableW(L"LOCALAPPDATA", old_local, 1024);
    SetEnvironmentVariableW(L"LOCALAPPDATA", local.c_str());
    const std::wstring real = JoinPath2(local, L"KojimaProductions");
    const std::wstring acct = JoinPath2(real, L"DeathStrandingDC\\104729");
    WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "own profile");
    WriteFile(JoinPath2(acct, L"profile\\game_settings.cfg"), "\"GameDifficulty\" \"4\"\r\n");
    WriteFile(JoinPath2(acct, L"bindings.cfg"), "own bindings");
    WriteFile(JoinPath2(acct, L"autosave0\\checkpoint.dat"), "own slot 0");
    WriteFile(JoinPath2(acct, L"manualsave1\\checkpoint.dat"), "own manual 1");
    WriteFile(JoinPath2(acct, L"steam_autocloud.vdf"), "steam");
    WriteFile(JoinPath2(real, L"DeathStrandingDC\\555\\profile\\profile.dat"), "another account's profile");
    const std::string real_before = SaveTreeManifest(real);

    // ---- session.ini: the refuse rule (a host-save guest only with the private folder's keys) ----
    CHECK(std::string(kCoopGuestSandbox) == st::sandbox::kCoopGuestSandbox);
    std::string text, error;
    SessionIni g;
    g.role = "guest";
    g.secret = "K7RD3WQ9MP2XVB6TZHN4";
    g.peer_steamid = "76561197960370457";
    g.host_save = true;
    CHECK(!MakeSessionIniText(g, text, error) && error.find("coop-guest") != std::string::npos && text.empty());   // no sandbox at all
    g.sandbox_saves = kCoopGuestSandbox;
    CHECK(!MakeSessionIniText(g, text, error));   // without sandbox_foreign_saves
    g.sandbox_saves = "test";
    g.sandbox_foreign_saves = true;
    CHECK(!MakeSessionIniText(g, text, error));   // another sandbox name
    g.sandbox_saves = kCoopGuestSandbox;
    CHECK(MakeSessionIniText(g, text, error));
    CHECK(text.find("host_save=1\n") != std::string::npos && text.find("sandbox_saves=coop-guest\n") != std::string::npos &&
          text.find("sandbox_foreign_saves=1\n") != std::string::npos);
    SessionIni back;
    CHECK(ParseSessionIniText(text, back, error) && back.host_save && back.sandbox_saves == "coop-guest" && back.sandbox_foreign_saves);
    g.host_save = false;   // the old mode (a guest on a redirect only): round 33 writes host_save=0 (absent = 1 in the mod)
    CHECK(MakeSessionIniText(g, text, error) && text.find("host_save=0\n") != std::string::npos);
    CHECK(ParseSessionIniText(text, back, error) && !back.host_save);
    SessionIni h;
    h.role = "host";
    h.secret = "K7RD3WQ9MP2XVB6TZHN4";
    h.host_save = true;   // the host plays on its own saves: no sandbox needed
    CHECK(MakeSessionIniText(h, text, error) && text.find("host_save=1\n") != std::string::npos && text.find("sandbox") == std::string::npos);
    {
        SessionIni h0 = h;   // a host without host_save: no host_save line (the mod's host default stays off)
        h0.host_save = false;
        std::string t0;
        CHECK(MakeSessionIniText(h0, t0, error) && t0.find("host_save") == std::string::npos);
    }
    CHECK(ParseSessionIniText(text, back, error) && back.host_save && back.role == "host");
    for (const char* role : {"echo", "solo"}) {
        SessionIni other;
        other.role = role;
        other.host_save = true;
        CHECK(!MakeSessionIniText(other, text, error) && error.find("host_save") != std::string::npos);
    }
    // The local test's guest game runs the host-held save on its own sandbox local-guest (prepared like coop-guest);
    // never on the host's local-host copy, a test-save folder or the real saves.
    CHECK(std::string(kLocalTestGuestSandbox) == kLocalGuestSandbox && IsHostSaveGuestSandbox("local-guest") &&
          IsHostSaveGuestSandbox("coop-guest") && !IsHostSaveGuestSandbox("local-host") && !IsHostSaveGuestSandbox("") &&
          !IsHostSaveGuestSandbox("test"));
    {
        SessionIni lg = g;
        lg.host_save = true;
        lg.transport = "udp";
        lg.udp_peer = "127.0.0.1";
        lg.udp_port_local = 27556;
        lg.udp_port_peer = 27555;
        lg.peer_steamid.clear();
        lg.sandbox_foreign_saves = true;
        lg.second_instance = true;
        lg.sandbox_saves = kLocalGuestSandbox;
        CHECK(MakeSessionIniText(lg, text, error) && text.find("host_save=1\n") != std::string::npos);
        lg.sandbox_saves = kLocalHostSandbox;
        CHECK(!MakeSessionIniText(lg, text, error) && error.find("local-guest") != std::string::npos);
    }

    // ---- MakeLocalTestInis: what the Local test button writes (the launcher's defaults) ----
    {
        SessionIni lh, lgu;
        LocalTestChoices ch;
        ch.guest_character = "";   // the default pick
        MakeLocalTestInis(DebugOptions{}, ch, lh, lgu);
        std::string ht, gt;
        CHECK(MakeSessionIniText(lh, ht, error) && MakeSessionIniText(lgu, gt, error));
        // both games: the host-held save session and, on it, the shared vehicles (vehicle_sync default 5 with host_save),
        // riding together (ride_together default 1) and vehicle hits (partner_vehicle_damage default 1): no key turns
        // one of them off
        for (const std::string* t : {&ht, &gt}) {
            CHECK(t->find("host_save=1\n") != std::string::npos && t->find("transport=udp\n") != std::string::npos &&
                  t->find("sandbox_foreign_saves=1\n") != std::string::npos && t->find("partner_body=real\n") != std::string::npos &&
                  t->find("one_shot=1\n") != std::string::npos && t->find("debug_menu=1\n") != std::string::npos);
            for (const char* off : {"vehicle_sync", "ride_together", "partner_vehicle_damage=0", "partner_collision=0", "automation"})
                CHECK(t->find(off) == std::string::npos);
        }
        CHECK(ht.find("role=host\n") != std::string::npos && ht.find("sandbox_saves=local-host\n") != std::string::npos &&
              ht.find("my_character=sam\n") != std::string::npos && ht.find("local_input=host\n") != std::string::npos &&
              ht.find("local_window=left\n") != std::string::npos && ht.find("second_instance") == std::string::npos);
        CHECK(gt.find("role=guest\n") != std::string::npos && gt.find("sandbox_saves=local-guest\n") != std::string::npos &&
              gt.find("my_character=fragile_suit\n") != std::string::npos && gt.find("self_character=1\n") != std::string::npos &&
              gt.find("second_instance=1\n") != std::string::npos && gt.find("local_input=guest\n") != std::string::npos &&
              gt.find("udp_port_local=27556\n") != std::string::npos && gt.find("udp_port_peer=27555\n") != std::string::npos);
        CHECK(lh.secret == lgu.secret && IsCanonicalSecret(lh.secret));
        DebugOptions old_mode;
        old_mode.host_save = false;
        MakeLocalTestInis(old_mode, ch, lh, lgu);
        CHECK(!lh.host_save && !lgu.host_save && MakeSessionIniText(lgu, gt, error) && gt.find("host_save=0\n") != std::string::npos);
        CHECK(MakeSessionIniText(lh, ht, error) && ht.find("host_save") == std::string::npos);
    }
    {
        // The local test's host character: either game plays Sam or Fragile (porter suit), the same one for both if you
        // like; any other body only with "Allow other characters" (else each game's default).
        SessionIni lh, lgu;
        LocalTestChoices ch;
        ch.host_character = "fragile_suit";
        ch.guest_character = "sam";   // swapped: a Fragile host and a Sam guest
        MakeLocalTestInis(DebugOptions{}, ch, lh, lgu);
        std::string ht, gt;
        CHECK(MakeSessionIniText(lh, ht, error) && MakeSessionIniText(lgu, gt, error));
        CHECK(ht.find("my_character=fragile_suit\n") != std::string::npos && ht.find("self_character=1\n") != std::string::npos);
        CHECK(gt.find("my_character=sam\n") != std::string::npos && gt.find("self_character") == std::string::npos);
        ch.guest_character = "fragile_suit";   // both Fragile
        MakeLocalTestInis(DebugOptions{}, ch, lh, lgu);
        CHECK(lh.my_character == "fragile_suit" && lgu.my_character == "fragile_suit" && lh.self_character && lgu.self_character);
        ch.host_character = ch.guest_character = "cliff";
        MakeLocalTestInis(DebugOptions{}, ch, lh, lgu);
        CHECK(lh.my_character == "cliff" && lgu.my_character == "cliff");   // 2026-12-08: no Debug option needed
        DebugOptions others;
        others.allow_other_characters = true;
        MakeLocalTestInis(others, ch, lh, lgu);
        CHECK(lh.my_character == "cliff" && lgu.my_character == "cliff");
        DebugOptions holo;
        holo.real_partner_body = false;   // Hologram: the pick is written, the self view is not
        ch.host_character = "fragile_suit";
        MakeLocalTestInis(holo, ch, lh, lgu);
        CHECK(MakeSessionIniText(lh, ht, error) && ht.find("my_character=fragile_suit\n") != std::string::npos &&
              ht.find("self_character") == std::string::npos);
    }

    // ---- NonSlotManifest ----
    CHECK(IsSaveSlotName(L"autosave0") && IsSaveSlotName(L"ManualSave12") && !IsSaveSlotName(L"profile") && !IsSaveSlotName(L"autosave"));
    const std::string ns = NonSlotManifest(SaveTreeManifest(real));
    CHECK(ns.find("profile.dat") != std::string::npos && ns.find("bindings.cfg") != std::string::npos);
    CHECK(ns.find("autosave0") == std::string::npos && ns.find("manualsave1") == std::string::npos);
    CHECK(NonSlotManifest("a\\autosave3\\checkpoint.dat\t5\tX\nb\\profile\\p.dat\t1\tY\na\\autosave3\\\t-\t-\nquicksave0x\\f\t1\tZ\n") ==
          "b\\profile\\p.dat\t1\tY\nquicksave0x\\f\t1\tZ\n");

    // ---- SeedSessionGuest ----
    const std::wstring dir = NewTempDir(L"st-launcher-hs-game-");
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    CHECK(WriteAtomic(JoinPath2(dir, L"winhttp.dll"), FakeOurDll(), true, error));
    const InstancePaths paths = GetInstancePaths(dir);
    const SandboxPaths cg = GetSandboxPaths(paths, kCoopGuestSandbox);
    SessionGuestReport rep;
    CHECK(!SeedSessionGuest(paths, real, 0, rep, error) && !SandboxSeeded(cg));   // the account must be known
    CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && SandboxSeeded(cg));
    const std::wstring gacct = JoinPath2(cg.saves, L"DeathStrandingDC\\104729");
    CHECK(ReadTextShared(JoinPath2(gacct, L"profile\\profile.dat"), text) && text == "own profile");
    CHECK(ReadTextShared(JoinPath2(gacct, L"bindings.cfg"), text) && text == "own bindings");
    CHECK(IsFile(JoinPath2(gacct, L"profile\\game_settings.cfg")) && !IsFile(JoinPath2(gacct, L"steam_autocloud.vdf")));
    CHECK(!IsDir(JoinPath2(gacct, L"autosave0")) && !IsDir(JoinPath2(gacct, L"manualsave1")));   // never the guest's own slots
    CHECK(!IsDir(JoinPath2(cg.saves, L"DeathStrandingDC\\555")));   // never another account's profile
    CHECK(rep.copied == 2 && rep.wiped_slots == 0 && !rep.wiped_incoming);
    // Round 33: no <game>\\settings.cfg yet: nothing to copy (never a refusal; the game makes its defaults there).
    CHECK(!rep.settings_cfg_copied && !IsFile(cg.settings));
    WriteFile(JoinPath2(dir, L"settings.cfg"), "\"rendering_width\" \"2560\"\r\n");
    // A session ran: the host's save arrived, the guest's game autosaved, settings changed, another account appeared.
    WriteFile(JoinPath2(gacct, L"manualsave5\\checkpoint.dat"), "host save copy");
    WriteFile(JoinPath2(gacct, L"autosave2\\checkpoint.dat"), "guest autosave of the host's world");
    WriteFile(JoinPath2(cg.saves, L"incoming\\ab.part"), "partial");
    WriteFile(JoinPath2(gacct, L"bindings.cfg"), "bindings changed in co-op");
    WriteFile(JoinPath2(cg.saves, L"DeathStrandingDC\\31337\\profile\\profile.dat"), "stray account");
    CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && SandboxSeeded(cg));
    CHECK(rep.wiped_slots == 2 && rep.wiped_incoming && rep.removed_accounts == 1 && rep.copied == 0);
    // Round 33: the Join guest's graphics settings (appdir_settings=1): your <game>\\settings.cfg copied once, it was missing.
    CHECK(rep.settings_cfg_copied && ReadTextShared(cg.settings, text) && text == "\"rendering_width\" \"2560\"\r\n");
    CHECK(!IsDir(JoinPath2(gacct, L"manualsave5")) && !IsDir(JoinPath2(gacct, L"autosave2")) && !IsDir(JoinPath2(cg.saves, L"incoming")));
    CHECK(!IsDir(JoinPath2(cg.saves, L"DeathStrandingDC\\31337")));
    CHECK(ReadTextShared(JoinPath2(gacct, L"bindings.cfg"), text) && text == "bindings changed in co-op");   // D1-6: kept in coop-guest
    CHECK(ReadTextShared(JoinPath2(acct, L"bindings.cfg"), text) && text == "own bindings");                // never the real tree
    CHECK(SaveTreeManifest(real) == real_before);
    // Round 33: the copy is made once: the guest game's changes stay in it; the game folder's file is only ever read.
    WriteFile(cg.settings, "changed in co-op");
    CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && !rep.settings_cfg_copied);
    CHECK(ReadTextShared(cg.settings, text) && text == "changed in co-op");
    CHECK(ReadTextShared(JoinPath2(dir, L"settings.cfg"), text) && text == "\"rendering_width\" \"2560\"\r\n");
    {
        // Round 18 (B3a): the profile copy follows the real files (DS DC takes its language from profile.dat).
        const std::wstring record = JoinPath2(cg.root, kProfileSourceName);
        CHECK(rep.profile == "kept" && IsFile(record) && rep.refreshed == 0);   // the first Join above wrote the record; nothing changed since
        CHECK(ReadTextShared(record, text) && text.find("account 104729\n") != std::string::npos && text.find("profile\\profile.dat\t") != std::string::npos &&
              text.find("bindings.cfg\t") != std::string::npos && text.find("steam_autocloud") == std::string::npos);
        CHECK(ProfileSourceRecord(acct, 104729) == text && ProfileSourceRecord(JoinPath2(real, L"nothing"), 104729).empty());
        // the real profile changed (a solo session, a language change without the mod): refreshed, co-op-only changes replaced
        WriteFile(JoinPath2(gacct, L"profile\\coop-only.tmp"), "made in co-op");
        WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "own profile, Russian now");
        const std::string real_changed = SaveTreeManifest(real);
        CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && SandboxSeeded(cg) && rep.profile == "refreshed" && rep.refreshed == 2 && rep.copied == 0);
        CHECK(ReadTextShared(JoinPath2(gacct, L"profile\\profile.dat"), text) && text == "own profile, Russian now");
        CHECK(ReadTextShared(JoinPath2(gacct, L"bindings.cfg"), text) && text == "own bindings");   // the co-op change replaced (the trade-off)
        CHECK(!IsFile(JoinPath2(gacct, L"profile\\coop-only.tmp")) && IsFile(JoinPath2(gacct, L"profile\\game_settings.cfg")));
        CHECK(!IsFile(JoinPath2(gacct, L"steam_autocloud.vdf")) && !IsDir(JoinPath2(cg.root, L"profile-refresh.tmp")) && !IsDir(JoinPath2(cg.root, L"profile-old.tmp")));
        CHECK(SaveTreeManifest(real) == real_changed);   // only read
        CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && rep.profile == "kept");
        // a copy from before r18 (no record): refreshed once, then kept
        CHECK(DeleteFileChecked(record));
        WriteFile(JoinPath2(gacct, L"profile\\profile.dat"), "old English copy");
        CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && rep.profile == "refreshed-no-record" && IsFile(record));
        CHECK(ReadTextShared(JoinPath2(gacct, L"profile\\profile.dat"), text) && text == "own profile, Russian now");
        CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && rep.profile == "kept");
        // an interrupted refresh's leftovers are cleared by the next one
        WriteFile(JoinPath2(cg.root, L"profile-refresh.tmp\\profile\\half.dat"), "half");
        WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "own profile");
        CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && rep.profile == "refreshed" && !IsDir(JoinPath2(cg.root, L"profile-refresh.tmp")));
        CHECK(ReadTextShared(JoinPath2(gacct, L"profile\\profile.dat"), text) && text == "own profile" && !IsFile(JoinPath2(gacct, L"profile\\half.dat")));
        // a refresh that cannot be made (a link in the real profile): the old copy kept, never a refusal, tried again next time
        const std::wstring link_target = NewTempDir(L"st-launcher-hs-link-");
        const std::wstring real_link = JoinPath2(acct, L"profile\\linked");
        CHECK(MakeJunction(real_link, link_target));
        CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && SandboxSeeded(cg) && rep.profile == "failed" && !rep.profile_error.empty());
        CHECK(ReadTextShared(JoinPath2(gacct, L"profile\\profile.dat"), text) && text == "own profile" && !IsDir(JoinPath2(gacct, L"profile\\linked")));
        CHECK(!IsFile(record) && !IsDir(JoinPath2(cg.root, L"profile-refresh.tmp")) && !IsDir(JoinPath2(cg.root, L"profile-old.tmp")));
        CHECK(RemoveDirectoryW(real_link.c_str()) != 0 && RemoveTree(link_target));
        CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && rep.profile == "refreshed-no-record" && IsFile(record));
        CHECK(SaveTreeManifest(real) == real_before);
        // no real profile: an existing copy stays
        CHECK(SeedSessionGuest(paths, JoinPath2(dir, L"no-real-saves"), 104729, rep, error) && rep.profile == "kept" && IsFile(JoinPath2(gacct, L"profile\\profile.dat")));
    }
    {
        // the local test's guest folder: never (start_local_test writes its own low-quality file)
        SessionGuestReport lrep;
        const SandboxPaths lgs = GetSandboxPaths(paths, kLocalGuestSandbox);
        CHECK(SeedSessionGuest(paths, real, 104729, lrep, error, kLocalGuestSandbox) && !lrep.settings_cfg_copied && !IsFile(lgs.settings));
        CHECK(RemoveTree(lgs.root));
    }
    // Never inside the real tree.
    CHECK(!SeedSessionGuest(paths, cg.root, 104729, rep, error));
    // A link below the co-op folder (the account folder, or DeathStrandingDC itself, pointing at the real one): refused
    // before anything is deleted; the real slots and the other accounts' folders stay.
    {
        WriteFile(JoinPath2(real, L"DeathStrandingDC\\555\\autosave1\\checkpoint.dat"), "another account's real save");
        const std::string real_with_555 = SaveTreeManifest(real);   // 555 is another (real) account with a slot now
        CHECK(RemoveTree(gacct) && MakeJunction(gacct, acct));
        CHECK(IsReparsePoint(gacct) && IsFile(JoinPath2(gacct, L"autosave0\\checkpoint.dat")));   // the real slot, through the link
        CHECK(!SeedSessionGuest(paths, real, 104729, rep, error) && error.find("link") != std::string::npos);
        CHECK(SaveTreeManifest(real) == real_with_555 && rep.wiped_slots == 0);
        CHECK(RemoveDirectoryW(gacct.c_str()) != 0 && SaveTreeManifest(real) == real_with_555);
        const std::wstring gdc = JoinPath2(cg.saves, L"DeathStrandingDC");
        CHECK(RemoveTree(gdc) && MakeJunction(gdc, JoinPath2(real, L"DeathStrandingDC")));
        CHECK(!SeedSessionGuest(paths, real, 104729, rep, error) && error.find("link") != std::string::npos);
        CHECK(SaveTreeManifest(real) == real_with_555 && rep.removed_accounts == 0);
        CHECK(RemoveDirectoryW(gdc.c_str()) != 0 && SaveTreeManifest(real) == real_with_555);
        CHECK(RemoveTree(JoinPath2(real, L"DeathStrandingDC\\555\\autosave1")) && SaveTreeManifest(real) == real_before);
        CHECK(SeedSessionGuest(paths, real, 104729, rep, error) && SandboxSeeded(cg));   // a normal folder again: seeded
    }

    // ---- BackupHostSaves ----
    HostBackupReport br;
    CHECK(!BackupHostSaves(paths, real, 104729, "not-a-stamp", 5, br, error));
    CHECK(!BackupHostSaves(paths, real, 0, "20261119-120000", 5, br, error));
    CHECK(BackupHostSaves(paths, real, 777, "20261119-120000", 5, br, error) && br.dir.empty());   // no saves yet: nothing to copy
    CHECK(BackupHostSaves(paths, real, 104729, "20261119-120000", 5, br, error));
    const std::wstring b0 = JoinPath2(HostBackupsDir(paths), L"20261119-120000");
    CHECK(IEquals(br.dir, b0) && br.slots == 2 && br.files == 5 && br.pruned == 0);
    CHECK(ReadTextShared(JoinPath2(b0, L"DeathStrandingDC\\104729\\autosave0\\checkpoint.dat"), text) && text == "own slot 0");
    CHECK(IsFile(JoinPath2(b0, L"DeathStrandingDC\\104729\\profile\\profile.dat")) && !IsFile(JoinPath2(b0, L"DeathStrandingDC\\104729\\steam_autocloud.vdf")));
    CHECK(ReadTextShared(JoinPath2(b0, L"backup.json"), text) && text.find("stranded-together-backup") != std::string::npos);
    CHECK(CheckSeedFolder(b0).ok && CheckSeedFolder(b0).slots == 2);   // a backup can be picked as a test save
    // The same second again: its own folder.
    CHECK(BackupHostSaves(paths, real, 104729, "20261119-120000", 5, br, error) && IEquals(br.dir, b0 + L"-2"));
    // Folders that are not ours are never pruned; half-done ones are cleared.
    WriteFile(JoinPath2(HostBackupsDir(paths), L"20200101-000000\\keep.txt"), "the user's own folder");
    WriteFile(JoinPath2(HostBackupsDir(paths), L"notes\\keep.txt"), "x");
    WriteFile(JoinPath2(HostBackupsDir(paths), L"20261119-110000.partial\\x"), "half done");
    for (int i = 1; i <= 6; ++i) CHECK(BackupHostSaves(paths, real, 104729, "20261119-12000" + std::to_string(i), 5, br, error));
    int ours = 0;
    for (const DirEntry& e : ListDirectory(HostBackupsDir(paths)))
        if (e.directory && IsFile(JoinPath2(JoinPath2(HostBackupsDir(paths), e.name), L"backup.json"))) ++ours;
    CHECK(ours == kHostBackupsKept);
    CHECK(!IsDir(b0) && !IsDir(b0 + L"-2") && IsDir(JoinPath2(HostBackupsDir(paths), L"20261119-120006")));   // the oldest went
    CHECK(IsFile(JoinPath2(HostBackupsDir(paths), L"20200101-000000\\keep.txt")) && IsFile(JoinPath2(HostBackupsDir(paths), L"notes\\keep.txt")));
    CHECK(!IsDir(JoinPath2(HostBackupsDir(paths), L"20261119-110000.partial")));
    CHECK(ReadTextShared(JoinPath2(JoinPath2(HostBackupsDir(paths), L"20261119-120006"), L"backup.json"), text) &&
          text.find("\"seq\":8") != std::string::npos);
    // The clock was set ahead once (five backups stamped 2030): a backup made after it was corrected is kept, the oldest
    // by seq goes, and the later-stamped ones that stay are counted for the log.
    CHECK(RemoveTree(HostBackupsDir(paths)));
    for (int i = 1; i <= 5; ++i) CHECK(BackupHostSaves(paths, real, 104729, "2030010" + std::to_string(i) + "-000000", 5, br, error));
    CHECK(BackupHostSaves(paths, real, 104729, "20261119-130000", 5, br, error));
    CHECK(IsDir(br.dir) && IEquals(br.dir, JoinPath2(HostBackupsDir(paths), L"20261119-130000")) && br.pruned == 1 && br.newer_named == 4);
    CHECK(!IsDir(JoinPath2(HostBackupsDir(paths), L"20300101-000000")) && IsDir(JoinPath2(HostBackupsDir(paths), L"20300105-000000")));
    CHECK(BackupHostSaves(paths, real, 104729, "20261119-130500", 5, br, error) && IsDir(br.dir) && br.pruned == 1);
    CHECK(IsDir(JoinPath2(HostBackupsDir(paths), L"20261119-130000")) && !IsDir(JoinPath2(HostBackupsDir(paths), L"20300102-000000")));
    CHECK(SaveTreeManifest(real) == real_before);   // only read

    // ---- The real model: Host / Join with the default (host_save on) and with the Debug option off ----
    auto env = std::make_shared<FakeEnv>();
    env->steam = true;
    {
        auto m = MakeRealModelWithEnv(dir, env);
        CHECK(m->phase() == Phase::ready && m->debug_options().host_save && m->debug_options().backup_host_saves);
        RemoveTree(HostBackupsDir(paths));
        std::string code;
        CHECK(m->host(code, error));
        SessionIni ini;
        CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error));
        CHECK(ini.role == "host" && ini.host_save && ini.sandbox_saves.empty());   // the host plays on its own saves
        // the online session's features: nothing turns the shared vehicles, riding or hits off
        CHECK(text.find("host_save=1\n") != std::string::npos && text.find("partner_body=real\n") != std::string::npos);
        for (const char* off : {"vehicle_sync", "ride_together", "partner_vehicle_damage=0"}) CHECK(text.find(off) == std::string::npos);
        int backups = 0;
        for (const DirEntry& e : ListDirectory(HostBackupsDir(paths))) backups += e.directory ? 1 : 0;
        CHECK(backups == 1);
        // The game runs and exits: the non-slot files are compared (launcher.log).
        env->game_running = true;
        env->game.pid = 9;
        env->game.path = paths.exe;
        m->tick();
        WriteFile(JoinPath2(acct, L"autosave3\\checkpoint.dat"), "the host's game saved");   // a slot: not reported
        env->game_running = false;
        m->tick();
        env->now += 5000;
        m->tick();
        CHECK(m->phase() == Phase::after_game);
        CHECK(ReadTextShared(paths.launcher_log, text) && text.find("host_save=checked nonslot_changed=0") != std::string::npos &&
              text.find("host_save=host backup=ok") != std::string::npos);
        env->now += 5000;
        m->tick();
        DeleteFileChecked(JoinPath2(acct, L"autosave3\\checkpoint.dat"));
        RemoveTree(JoinPath2(acct, L"autosave3"));

        // Join: the guest's game runs only on coop-guest (seeded, its keys together in session.ini).
        WriteFile(JoinPath2(gacct, L"manualsave6\\checkpoint.dat"), "last session");
        const std::string partner = FormatJoinCode("7QK2MX9RT4PB8WZ3HCNA", kSteamIdBase + 7919ull, JoinCodeVersion(m->version()));
        CHECK(m->join(partner, error));
        CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error));
        CHECK(ini.role == "guest" && ini.host_save && ini.sandbox_saves == "coop-guest" && ini.sandbox_foreign_saves && !ini.second_instance);
        CHECK(text.find("host_save=1\n") != std::string::npos && text.find("partner_body=real\n") != std::string::npos);
        // round 33: the guest's graphics settings come from the folder's copy (<game>\settings.cfg is never written)
        CHECK(ini.appdir_settings && text.find("appdir_settings=1\n") != std::string::npos);
        for (const char* off : {"vehicle_sync", "ride_together", "partner_vehicle_damage=0"}) CHECK(text.find(off) == std::string::npos);
        CHECK(!IsDir(JoinPath2(gacct, L"manualsave6")) && SandboxSeeded(cg));   // the last session's copy wiped (D1-9)
        // A refusal by the mod (no redirect) ends the session and says so.
        WriteFile(JoinPath2(paths.mod, L"sandbox-refused.txt"), "sandbox=REFUSED\nreason=role=guest with host_save=1 but no save redirect\n");
        m->tick();
        CHECK(m->phase() == Phase::ready && m->test_save().tone == TestSaveView::Tone::bad &&
              m->test_save().result.find("host_save") != std::string::npos);
        DeleteFileChecked(JoinPath2(paths.mod, L"sandbox-refused.txt"));
        // A normal guest game: confirmed redirect, the real tree checked after it.
        CHECK(m->join(partner, error));
        env->game_running = true;
        m->tick();
        WriteFile(JoinPath2(paths.mod, L"sandbox-active.txt"), "sandbox=redirected\n");
        env->now += 25000;
        m->tick();
        env->game_running = false;
        m->tick();
        env->now += 5000;
        m->tick();
        CHECK(m->phase() == Phase::after_game && m->test_save().tone == TestSaveView::Tone::good);
        env->now += 5000;
        m->tick();

        // The Debug option off: the host plays the old mode (no host_save, no backup); Join is unchanged (round 33: the guest
        // never has a save: always on the host's save from coop-guest).
        DebugOptions o = m->debug_options();
        o.host_save = false;
        m->set_debug_options(o);
        RemoveTree(HostBackupsDir(paths));
        CHECK(m->host(code, error));
        CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error) && !ini.host_save &&
              text.find("host_save") == std::string::npos);
        CHECK(!IsDir(HostBackupsDir(paths)));
        CHECK(m->cancel_launch(error));
        CHECK(m->join(partner, error));
        CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error) && ini.host_save && ini.sandbox_saves == "coop-guest" &&
              ini.sandbox_foreign_saves && ini.appdir_settings && text.find("host_save=1\n") != std::string::npos);
        CHECK(m->cancel_launch(error));
        // Backups off, host_save on: no backup.
        o.host_save = true;
        o.backup_host_saves = false;
        m->set_debug_options(o);
        CHECK(m->host(code, error) && !IsDir(HostBackupsDir(paths)));
        CHECK(m->cancel_launch(error));
    }
    {
        // Remembered (launcher-settings.json).
        auto m = MakeRealModelWithEnv(dir, env);
        CHECK(m->debug_options().host_save && !m->debug_options().backup_host_saves);
    }
    // --write-session local-test --out: the local test's two files from this folder's settings (read only), written only
    // into --out (the testenv's -LauncherIni runs play exactly these).
    {
        const std::wstring out = NewTempDir(L"st-launcher-ltini-");
        const std::string mod_before = SaveTreeManifest(paths.mod);
        std::string report;
        CHECK(RunWriteLocalTestIni(dir, JoinPath2(out, L"launcher-ini"), report) == 0 && report.find("result=ok") != std::string::npos);
        CHECK(report.find("host_save=1") != std::string::npos);
        SessionIni hi, gi;
        CHECK(ReadTextShared(JoinPath2(out, L"launcher-ini\\host.ini"), text) && ParseSessionIniText(text, hi, error) && hi.role == "host" &&
              hi.host_save && hi.sandbox_saves == "local-host");
        CHECK(ReadTextShared(JoinPath2(out, L"launcher-ini\\guest.ini"), text) && ParseSessionIniText(text, gi, error) && gi.role == "guest" &&
              gi.host_save && gi.sandbox_saves == "local-guest" && gi.secret == hi.secret);
        CHECK(SaveTreeManifest(paths.mod) == mod_before);   // nothing written in the game folder
        // Two players: no guest2.ini, no max_players in the host's file (byte for byte the two-player file)
        CHECK(!IsFile(JoinPath2(out, L"launcher-ini\\guest2.ini")) && text.find("max_players") == std::string::npos &&
              text.find("instance_number") == std::string::npos);
        CHECK(ReadTextShared(JoinPath2(out, L"launcher-ini\\host.ini"), text) && text.find("max_players") == std::string::npos);
        // More than two players, stage 0 (--second-guest): guest2.ini, a host_save guest on local-guest2, port 27557,
        // instance_number=3; the host takes two guests (max_players=3); the guest's file unchanged.
        {
            std::string two_guest_ini, r2;
            ReadTextShared(JoinPath2(out, L"launcher-ini\\guest.ini"), two_guest_ini);
            CHECK(RunWriteLocalTestIni(dir, JoinPath2(out, L"launcher-ini3"), r2, true) == 0 && r2.find("guest2_ini=") != std::string::npos);
            SessionIni h3, g3, g23;
            CHECK(ReadTextShared(JoinPath2(out, L"launcher-ini3\\host.ini"), text) && ParseSessionIniText(text, h3, error) && h3.max_players == 3 &&
                  text.find("max_players=3\n") != std::string::npos);
            CHECK(ReadTextShared(JoinPath2(out, L"launcher-ini3\\guest2.ini"), text) && ParseSessionIniText(text, g23, error) && g23.role == "guest" &&
                  g23.host_save && g23.sandbox_saves == "local-guest2" && g23.sandbox_foreign_saves && g23.second_instance && g23.instance_number == 3 &&
                  g23.udp_port_local == 27557 && g23.udp_port_peer == 27555 && g23.secret == h3.secret && g23.max_players == 2);
            std::string three_guest_ini;
            CHECK(ReadTextShared(JoinPath2(out, L"launcher-ini3\\guest.ini"), three_guest_ini) && ParseSessionIniText(three_guest_ini, g3, error) &&
                  g3.udp_port_local == 27556 && g3.instance_number == 0 && three_guest_ini.find("max_players") == std::string::npos);
            // Then two players again into the same folder: guest2.ini goes
            CHECK(RunWriteLocalTestIni(dir, JoinPath2(out, L"launcher-ini3"), r2) == 0 && !IsFile(JoinPath2(out, L"launcher-ini3\\guest2.ini")));
            CHECK(SaveTreeManifest(paths.mod) == mod_before);
            // The writer's rules: max_players above 2 only for a host; instance_number 3 only with second_instance
            SessionIni bad = g23;
            bad.max_players = 3;
            CHECK(!MakeSessionIniText(bad, text, error));
            bad = g23;
            bad.second_instance = false;
            CHECK(!MakeSessionIniText(bad, text, error));
        }
        CHECK(RunWriteLocalTestIni(dir, L"", report) != 0);
        // A folder without launcher settings: the launcher's defaults
        CHECK(RunWriteLocalTestIni(out, JoinPath2(out, L"defaults"), report) == 0 &&
              ReadTextShared(JoinPath2(out, L"defaults\\guest.ini"), text) && text.find("host_save=1\n") != std::string::npos);
        RemoveTree(out);
    }
    // Without a Steam account the guest's folder cannot be made: Join refuses (never the real saves).
    {
        auto nosteam = std::make_shared<FakeEnv>();
        auto m = MakeRealModelWithEnv(dir, nosteam);
        const std::string partner = FormatJoinCode("7QK2MX9RT4PB8WZ3HCNA", kSteamIdBase + 7919ull, JoinCodeVersion(m->version()));
        CHECK(!m->join(partner, error) && error.find("Steam") != std::string::npos && !IsFile(paths.session_ini));
    }
    CHECK(SaveTreeManifest(real) == real_before);   // after everything: the real tree untouched

    SetEnvironmentVariableW(L"LOCALAPPDATA", had ? old_local : nullptr);
    RemoveTree(dir);
    RemoveTree(local);
}

// Runs `f` with %LOCALAPPDATA% on an empty temporary folder: the real model's Host and Join (backups, the guest's
// folder) never read the user's own save tree in a test.
void WithFakeSaveRoot(void (*f)()) {
    const std::wstring local = NewTempDir(L"st-launcher-noroot-");
    wchar_t old_local[1024]{};
    const DWORD had = GetEnvironmentVariableW(L"LOCALAPPDATA", old_local, 1024);
    SetEnvironmentVariableW(L"LOCALAPPDATA", local.c_str());
    f();
    SetEnvironmentVariableW(L"LOCALAPPDATA", had ? old_local : nullptr);
    RemoveTree(local);
}

// Fragile's textures (docs/textures.md): session.ini textures_dir (written for every session and both Local test games,
// parsed strictly), the child's progress lines, the command line, the folder rules and the automation guard, the mock's
// card states and the command-line options.
void TexturesSettings() {
    SessionIni ini;
    ini.role = "guest";
    ini.secret = "K7RD3WQ9MP2XVB6TZHN4";
    ini.peer_steamid = "76561197960370457";
    ini.textures_dir = "C:\\Users\\player\\Documents\\Stranded Together\\Textures";
    std::string text, error;
    CHECK(MakeSessionIniText(ini, text, error));
    CHECK(text.find("\ntextures_dir=C:\\Users\\player\\Documents\\Stranded Together\\Textures\n") != std::string::npos);
    SessionIni back;
    CHECK(ParseSessionIniText(text, back, error) && back.textures_dir == ini.textures_dir);
    ini.textures_dir = "relative\\folder";
    CHECK(!MakeSessionIniText(ini, text, error));
    ini.textures_dir = "C:\\a\nrole=host";
    CHECK(!MakeSessionIniText(ini, text, error));
    ini.textures_dir.clear();
    CHECK(MakeSessionIniText(ini, text, error) && text.find("textures_dir") == std::string::npos);
    CHECK(!ParseSessionIniText("# Generated by Stranded Together\nrole=guest\ntextures_dir=nope\n", back, error));
    // Both Local test games get the folder (only the guest's Fragile uses it).
    LocalTestChoices c;
    c.textures_dir = "D:\\My textures";
    SessionIni h, g;
    MakeLocalTestInis(DebugOptions{}, c, h, g);
    CHECK(h.textures_dir == "D:\\My textures" && g.textures_dir == "D:\\My textures");
    // Settings: the default folder unless one was picked; previews on by default.
    json::Value s = json::Value::Object();
    const std::wstring def = DefaultTexturesDir();
    CHECK(TexturesDirFromSettings(s) == def && TexturePreviewsFromSettings(s));
    CHECK(def.empty() || def.find(L"\\Stranded Together\\Textures") != std::wstring::npos);
    json::Value t = json::Value::Object();
    t["dir"] = "E:\\Mods\\Fragile";
    t["previews"] = false;
    s["textures"] = t;
    CHECK(TexturesDirFromSettings(s) == L"E:\\Mods\\Fragile" && !TexturePreviewsFromSettings(s));
    // Her boots (round 6 T3): "own" unless "prop" was picked; written for both games and parsed strictly.
    CHECK(BootsLookFromSettings(s) == "own");
    t["boots"] = "prop";
    s["textures"] = t;
    CHECK(BootsLookFromSettings(s) == "prop");
    t["boots"] = "chunky";
    s["textures"] = t;
    CHECK(BootsLookFromSettings(s) == "own");
    {
        LocalTestChoices bc;
        bc.boots_look = "prop";
        SessionIni bh, bg;
        MakeLocalTestInis(DebugOptions{}, bc, bh, bg);
        CHECK(bh.boots_look == "prop" && bg.boots_look == "prop");
        std::string bt, be;
        CHECK(MakeSessionIniText(bg, bt, be) && bt.find("\nboots_look=prop\n") != std::string::npos);
        SessionIni bb;
        CHECK(ParseSessionIniText(bt, bb, be) && bb.boots_look == "prop");
        bg.boots_look = "chunky";
        CHECK(!MakeSessionIniText(bg, bt, be));
        CHECK(!ParseSessionIniText("# Generated by Stranded Together\nrole=guest\nboots_look=chunky\n", bb, be));
        bg.boots_look.clear();
        CHECK(MakeSessionIniText(bg, bt, be) && bt.find("boots_look") == std::string::npos);
    }
    // Fragile in the private room (round 11, section 34): "black" unless "suit" was picked; written for both games of the
    // Local test and parsed strictly.
    CHECK(RoomOutfitFromSettings(s) == "black");
    t["room"] = "suit";
    s["textures"] = t;
    CHECK(RoomOutfitFromSettings(s) == "suit");
    t["room"] = "leather";
    s["textures"] = t;
    CHECK(RoomOutfitFromSettings(s) == "black");
    {
        LocalTestChoices rc;
        rc.room_outfit = "black";
        SessionIni rh, rg;
        MakeLocalTestInis(DebugOptions{}, rc, rh, rg);
        CHECK(rh.room_outfit == "black" && rg.room_outfit == "black");
        std::string rt, re;
        CHECK(MakeSessionIniText(rg, rt, re) && rt.find("\nroom_outfit=black\n") != std::string::npos);
        SessionIni rb;
        CHECK(ParseSessionIniText(rt, rb, re) && rb.room_outfit == "black");
        rg.room_outfit = "suit";
        CHECK(MakeSessionIniText(rg, rt, re) && rt.find("\nroom_outfit=suit\n") != std::string::npos);
        rg.room_outfit = "leather";
        CHECK(!MakeSessionIniText(rg, rt, re));
        CHECK(!ParseSessionIniText("# Generated by Stranded Together\nrole=guest\nroom_outfit=leather\n", rb, re));
        rg.room_outfit.clear();
        CHECK(MakeSessionIniText(rg, rt, re) && rt.find("room_outfit") == std::string::npos);
    }
    // Folder rules.
    CHECK(TexturesFolderProblem(L"E:\\Mods\\Fragile", L"C:\\Games\\DS").empty());
    CHECK(!TexturesFolderProblem(L"C:\\Games\\DS\\textures", L"C:\\Games\\DS").empty());
    CHECK(!TexturesFolderProblem(L"textures", L"C:\\Games\\DS").empty());
    CHECK(!TexturesFolderProblem(L"\\\\server\\share\\x", L"C:\\Games\\DS").empty());
    wchar_t win[MAX_PATH] = {};
    GetWindowsDirectoryW(win, MAX_PATH);
    CHECK(!TexturesFolderProblem(std::wstring(win) + L"\\Textures", L"C:\\Games\\DS").empty());
    // session.ini gets the folder only when the mod can use it: a network (redirected) folder never stops a session.
    {
        json::Value ss = json::Value::Object();
        json::Value tt = json::Value::Object();
        tt["dir"] = "\\\\server\\home\\player\\Documents\\Stranded Together\\Textures";
        ss["textures"] = tt;
        std::string why;
        CHECK(TexturesDirForSession(ss, L"C:\\Games\\DS", &why).empty() && !why.empty());
        CHECK(!TexturesFolderNote(L"\\\\server\\home\\x", true, L"C:\\Games\\DS").empty());
        tt["dir"] = "E:\\Mods\\Fragile";
        ss["textures"] = tt;
        CHECK(TexturesDirForSession(ss, L"C:\\Games\\DS") == "E:\\Mods\\Fragile");
        tt["dir"] = "C:\\Games\\DS\\textures";
        ss["textures"] = tt;
        CHECK(TexturesDirForSession(ss, L"C:\\Games\\DS").empty());
        // the default is never a network path or inside OneDrive (it moves to LocalAppData then)
        if (!def.empty()) CHECK(TexturesFolderProblem(def, L"C:\\Games\\DS").empty() && !InOneDrive(def));
    }
    // OneDrive: a folder under the OneDrive root counts as synced.
    {
        wchar_t prev[MAX_PATH + 1] = {};
        const DWORD had = GetEnvironmentVariableW(L"OneDrive", prev, MAX_PATH + 1);
        SetEnvironmentVariableW(L"OneDrive", L"Q:\\OneDriveTest");
        CHECK(InOneDrive(L"Q:\\OneDriveTest\\Documents\\Stranded Together\\Textures") && !InOneDrive(L"Q:\\Other\\Textures"));
        CHECK(TexturesFolderNote(L"Q:\\OneDriveTest\\Textures", true, L"C:\\Games\\DS").find("OneDrive") != std::string::npos);
        SetEnvironmentVariableW(L"OneDrive", had ? prev : nullptr);
    }
    // The automation guard: never the user's Documents / Desktop / profile, the temp folder is fine.
    wchar_t tmp[MAX_PATH + 1] = {};
    GetTempPathW(MAX_PATH + 1, tmp);
    CHECK(AutomationOutProblem(std::wstring(tmp) + L"st-test\\textures").empty());
    if (!def.empty()) CHECK(!AutomationOutProblem(def).empty());
    // The child's lines.
    ExtractProgress p;
    ApplyExtractLine("progress 3 34 Fragile porter suit\\Original\\Boots\r", p);
    CHECK(p.done == 3 && p.total == 34 && p.current == "Fragile porter suit\\Original\\Boots");
    ApplyExtractLine("set fgl_body_suiti_v00_set: 6 maps, 14.4 MB", p);
    ApplyExtractLine("skip Sam porter suit\\16 Gold\\Hood (sea otter) - Normal: BC6U is not decoded", p);
    ApplyExtractLine("kept Fragile porter suit\\16 Gold\\Suit - Colour.png", p);
    ApplyExtractLine("progress 99 34 nonsense", p);   // out of range: ignored
    CHECK(p.sets == 1 && p.skipped == 1 && p.kept == 1 && p.done == 3 && !p.finished);
    ApplyExtractLine("done 284 80 285177111 7423", p);
    CHECK(p.finished && p.written == 284 && p.kept == 80 && p.bytes == 285177111ull && p.ms == 7423 && p.done == 34);
    CHECK(!p.defaults_seen);
    ApplyExtractLine("defaults 3 20 1 1520", p);
    CHECK(p.defaults_seen && p.defaults_written == 3 && p.defaults_replaced == 20 && p.folders_yours == 1 && p.defaults_ms == 1520);
    ApplyExtractLine("error Not enough free disk space", p);
    CHECK(p.error == "Not enough free disk space");
    // round 9 review: every note counts (a later one never hides "not made"), and the pictures left for the next run
    CHECK(p.note.empty() && !p.defaults_not_made && p.incomplete == 0);
    ApplyExtractLine("note ready-made colours not made: her Original pictures do not read (x) (the colour folders hold copies of her own pictures)", p);
    ApplyExtractLine("note 2 unedited seeds are from an older game version: delete them to refresh", p);
    CHECK(p.defaults_not_made && p.note.find("ready-made colours not made") == 0 && p.note.find(". 2 unedited seeds") != std::string::npos);
    ApplyExtractLine("incomplete 3 2", p);
    CHECK(p.incomplete == 3);
    CHECK(FormatMegabytes(285177111ull) == "272 MB");
    const std::wstring cmd = ExtractCommandLine(L"C:\\G\\StrandedTogether.exe", L"C:\\G\\", L"D:\\T", false);
    CHECK(cmd == L"\"C:\\G\\StrandedTogether.exe\" --extract-textures --game-dir \"C:\\G\" --out \"D:\\T\" --no-previews");
    // The command line it builds parses back.
    {
        const st::ui::Options o = st::ui::ParseCommandLine({L"--extract-textures", L"--game-dir", L"C:\\G", L"--out", L"D:\\T", L"--no-previews"});
        CHECK(o.error.empty() && o.mode == st::ui::Options::Mode::extract_textures && o.write_out == L"D:\\T" && !o.textures_previews);
        CHECK(!st::ui::ParseCommandLine({L"--extract-textures"}).error.empty());   // --out needed
        CHECK(!st::ui::ParseCommandLine({L"--extract-textures", L"--out", L"D:\\T", L"--code", L"x"}).error.empty());
        CHECK(!st::ui::ParseCommandLine({L"--no-previews"}).error.empty());
        CHECK(!st::ui::ParseCommandLine({L"--extract-textures", L"--selftest", L"--out", L"D:\\T"}).error.empty());
        const st::ui::Options k = st::ui::ParseCommandLine({L"--check-textures", L"--out", L"D:\\T"});
        CHECK(k.error.empty() && k.mode == st::ui::Options::Mode::check_textures);
        const st::ui::Options a = st::ui::ParseCommandLine({L"--extract-textures", L"--out", L"D:\\T", L"--allow-out-under", L"D:\\", L"--cancel-after-sets", L"10"});
        CHECK(a.error.empty() && a.textures_allow_under == L"D:\\" && a.textures_cancel_after == 10);
    }
    // The refusals of the --extract-textures entry itself (nothing is written).
    {
        std::vector<std::string> lines;
        auto print = [&](const std::string& l) { lines.push_back(l); };
        ExtractRequest r;
        r.out_dir = L"relative";
        CHECK(RunExtractTextures(r, print) == 1 && !lines.empty() && lines.back().rfind("error ", 0) == 0);
        r.out_dir = std::wstring(tmp) + L"st-test-none\\out";
        r.game_dir = std::wstring(tmp) + L"st-test-none\\no-game";
        CHECK(RunExtractTextures(r, print) == 1 && lines.back().find("ds.exe") != std::string::npos);
        CHECK(GetFileAttributesW(r.out_dir.c_str()) == INVALID_FILE_ATTRIBUTES);
    }
    // The card's child process and pipe (core::TextureTasks) with the real StrandedTogether.exe next to this test: a game
    // folder without ds.exe -> the child's "error ..." line arrives through the pipe and its exit code 1 is taken once.
    {
        const std::wstring exe = SelfExePath().substr(0, SelfExePath().find_last_of(L'\\') + 1) + L"StrandedTogether.exe";
        if (GetFileAttributesW(exe.c_str()) != INVALID_FILE_ATTRIBUTES) {
            TextureTasks tasks;
            std::string err;
            CHECK(tasks.StartExtract(exe, std::wstring(tmp) + L"st-test-none\\no-game", std::wstring(tmp) + L"st-test-none\\out", true, err));
            CHECK(!tasks.StartExtract(exe, L"C:\\x", L"C:\\y", true, err) || !tasks.extracting());   // one at a time
            ExtractProgress done;
            int code = -1;
            for (int i = 0; i < 200 && !tasks.TakeFinished(done, code); ++i) Sleep(50);
            CHECK(code == 1 && done.error.find("ds.exe") != std::string::npos && !done.finished);
            CHECK(!tasks.TakeFinished(done, code));   // once
        } else {
            std::printf("note: no StrandedTogether.exe next to the test; the child-process check is skipped\n");
        }
    }
    // The mock's card: not extracted -> extracting -> extracted with edits; Check my edits fills the report.
    st::MockOptions mo;
    st::MockModel m(mo);
    m.use_manual_clock(100.0);
    CHECK(m.textures().state == st::TexturesView::State::not_extracted);
    std::string err;
    CHECK(!m.check_textures(err));
    CHECK(m.extract_textures(err) && m.textures().state == st::TexturesView::State::extracting);
    CHECK(!m.extract_textures(err));
    m.advance(10.0);
    m.tick();
    const st::TexturesView v = m.textures();
    CHECK(v.state == st::TexturesView::State::extracted && v.tone == st::TexturesView::Tone::good && !v.edited.empty());
    CHECK(m.check_textures(err) && m.textures().report.find("Edited:") != std::string::npos);
}

// Round 9: the automatic extraction's decision (core_textures.hpp DecideAutoExtract), its persisted failure record, the
// manifest facts, READY-MADE COLOURS in session.ini.
void AutoExtractRules() {
    using st::tex::kExtractVersion;
    AutoExtractFacts f;
    f.folder_usable = true;
    f.now_s = 1763208000;
    // never extracted: start, whatever the folder holds (the extractor refuses a folder of someone else's files itself)
    AutoExtractDecision d = DecideAutoExtract(f);
    CHECK(d.what == AutoExtract::start && d.reason == "never extracted" && d.user_reason == "not extracted yet");
    // round 9 review: a folder that held an extraction and lost it (deleted to free space, a missing drive) is the player's
    // call; so is too little free space for an automatic run (looked at only when it would start)
    {
        AutoExtractFacts g = f;
        g.was_extracted = true;
        CHECK(DecideAutoExtract(g).what == AutoExtract::gone && !AutoExtractWillRun(AutoExtract::gone));
        g.enabled = false;
        CHECK(DecideAutoExtract(g).what == AutoExtract::off);
        g = f, g.low_disk = true;
        CHECK(DecideAutoExtract(g).what == AutoExtract::low_disk && !AutoExtractWillRun(AutoExtract::low_disk));
        g.game_running = true;
        CHECK(DecideAutoExtract(g).what == AutoExtract::low_disk);
    }
    CHECK(AutoExtractWillRun(AutoExtract::start) && AutoExtractWillRun(AutoExtract::busy) && AutoExtractWillRun(AutoExtract::wait_game) &&
          AutoExtractWillRun(AutoExtract::retry_later) && !AutoExtractWillRun(AutoExtract::not_needed) && !AutoExtractWillRun(AutoExtract::off) &&
          !AutoExtractWillRun(AutoExtract::onedrive) && !AutoExtractWillRun(AutoExtract::cancelled) && !AutoExtractWillRun(AutoExtract::gave_up) &&
          !AutoExtractWillRun(AutoExtract::unreadable) && !AutoExtractWillRun(AutoExtract::no_folder));
    // this version's (or a newer one's) extraction: nothing to do, whatever else is true; painted folders do not matter
    // (the decision reads only the manifest: a painted picture never makes the launcher extract again)
    f.manifest = ManifestFacts{true, true, kExtractVersion, true};
    CHECK(DecideAutoExtract(f).what == AutoExtract::not_needed && DecideAutoExtract(f).reason.empty());
    f.manifest.extract = kExtractVersion + 1;
    CHECK(DecideAutoExtract(f).what == AutoExtract::not_needed);
    {
        AutoExtractFacts g = f;
        g.enabled = false, g.game_running = true, g.failures = 5, g.cancelled = true;
        g.manifest.extract = kExtractVersion;
        CHECK(DecideAutoExtract(g).what == AutoExtract::not_needed);
    }
    // an older version (round 8's extract 2), another slot table: start, with the reason (the card's words without numbers)
    f.manifest.extract = kExtractVersion - 1;
    d = DecideAutoExtract(f);
    CHECK(d.what == AutoExtract::start && d.reason.find("older Stranded Together (extract " + std::to_string(kExtractVersion - 1) + ", now " +
                                                        std::to_string(kExtractVersion) + ")") != std::string::npos);
    CHECK(d.user_reason == "Stranded Together was updated");
    f.was_extracted = true;   // an older extraction is still one: updated by itself
    CHECK(DecideAutoExtract(f).what == AutoExtract::start);
    f.was_extracted = false;
    f.manifest = ManifestFacts{true, true, kExtractVersion, false};
    CHECK(DecideAutoExtract(f).what == AutoExtract::start && DecideAutoExtract(f).reason.find("texture table") != std::string::npos);
    // round 9 review: an index that does not read is never extracted over by itself (that extraction would have no record
    // of the unpainted pictures, and a newer Stranded Together's index must not be replaced by an older one); one another
    // program holds for a moment is looked at again
    f.manifest = ManifestFacts{true, false, 0, false};
    d = DecideAutoExtract(f);
    CHECK(d.what == AutoExtract::unreadable && d.reason.find("does not read") != std::string::npos && !AutoExtractWillRun(d.what));
    f.manifest.open_failed = true;
    d = DecideAutoExtract(f);
    CHECK(d.what == AutoExtract::look_again && d.reason.find("cannot be opened right now") != std::string::npos && AutoExtractWillRun(d.what));
    {
        AutoExtractFacts g = f;
        g.enabled = false;
        CHECK(DecideAutoExtract(g).what == AutoExtract::off);
    }
    f.manifest = ManifestFacts{true, true, 1, true};   // v0.24
    // the setting off; no usable folder; OneDrive; busy; cancelled by the player
    {
        AutoExtractFacts g = f;
        g.enabled = false;
        CHECK(DecideAutoExtract(g).what == AutoExtract::off);
        g = f, g.folder_usable = false;
        CHECK(DecideAutoExtract(g).what == AutoExtract::no_folder);
        g = f, g.onedrive = true;
        CHECK(DecideAutoExtract(g).what == AutoExtract::onedrive);
        g = f, g.extracting = true;
        CHECK(DecideAutoExtract(g).what == AutoExtract::busy);
        g = f, g.cancelled = true;
        CHECK(DecideAutoExtract(g).what == AutoExtract::cancelled);
        // a game runs (or a session is being started): after it closes, never under it
        g = f, g.game_running = true;
        CHECK(DecideAutoExtract(g).what == AutoExtract::wait_game);
    }
    // failures: 10 minutes after the 1st, 1 hour after the 2nd, none after the 3rd (for that key)
    CHECK(AutoExtractRetryAfterS(0) == 0 && AutoExtractRetryAfterS(1) == 600 && AutoExtractRetryAfterS(2) == 3600 && AutoExtractRetryAfterS(3) == -1 &&
          kAutoExtractMaxFailures == 3);
    f.failures = 1, f.last_failure_s = f.now_s - 300;
    d = DecideAutoExtract(f);
    CHECK(d.what == AutoExtract::retry_later && d.retry_at_s == f.now_s + 300);
    f.last_failure_s = f.now_s - 601;
    CHECK(DecideAutoExtract(f).what == AutoExtract::start);
    f.failures = 2, f.last_failure_s = f.now_s - 1800;
    d = DecideAutoExtract(f);
    CHECK(d.what == AutoExtract::retry_later && d.retry_at_s == f.now_s + 1800);
    f.last_failure_s = f.now_s - 3601;
    CHECK(DecideAutoExtract(f).what == AutoExtract::start);
    f.failures = 3, f.last_failure_s = f.now_s - 86400 * 30;
    CHECK(DecideAutoExtract(f).what == AutoExtract::gave_up);
    // a clock that went backwards never blocks it for longer than the wait itself
    f.failures = 1, f.last_failure_s = f.now_s + 86400;
    d = DecideAutoExtract(f);
    CHECK(d.what == AutoExtract::retry_later && d.retry_at_s == f.now_s + 600);
    // waiting for a retry comes before the game check (no process listing needed); a retry due under a game waits for it
    f.last_failure_s = f.now_s - 700, f.game_running = true;
    CHECK(DecideAutoExtract(f).what == AutoExtract::wait_game);

    // the record in launcher-settings.json: kept with the other "textures" fields, removed by an empty key
    json::Value s = json::Value::Object();
    json::Value t = json::Value::Object();
    t["dir"] = "E:\\Mods\\Fragile";
    t["boots"] = "prop";
    s["textures"] = t;
    CHECK(AutoExtractRecordFromSettings(s).key.empty() && AutoExtractFromSettings(s) && ReadyMadeFromSettings(s));
    const std::string key = AutoExtractKey(L"E:\\Mods\\Fragile", "123-456");
    // this build's version first (a Stranded Together update starts from zero), then the extract version, the game, the folder
    const std::string tail = std::to_string(kExtractVersion) + "|123-456|e:\\mods\\fragile";
    CHECK(key.size() > tail.size() && key.compare(key.size() - tail.size(), tail.size(), tail) == 0 && key[key.size() - tail.size() - 1] == '|');
    CHECK(key == AutoExtractKey(L"e:\\MODS\\fragile", "123-456"));
    // the folder last seen extracted: by its lower-case path, kept with the other fields, never twice
    CHECK(!WasExtractedHere(s, L"E:\\Mods\\Fragile") && RememberExtractedHere(s, L"E:\\Mods\\Fragile\\"));
    CHECK(WasExtractedHere(s, L"e:\\mods\\FRAGILE") && !WasExtractedHere(s, L"E:\\Mods\\Other") && !RememberExtractedHere(s, L"e:\\mods\\fragile"));
    CHECK(TexturesDirFromSettings(s) == L"E:\\Mods\\Fragile" && BootsLookFromSettings(s) == "prop");
    // a folder that does not exist yet: its drive's free space (never "unknown")
    CHECK(FreeBytesFor(L"C:\\") > 0 && FreeBytesFor(L"C:\\") != UINT64_MAX && FreeBytesFor(L"C:\\st-no-such-folder\\deeper") != UINT64_MAX);
    StoreAutoExtractRecord(s, AutoExtractRecord{key, 2, 1763208000, "No oo2core"});
    std::string text = json::Dump(s);
    json::Value back;
    CHECK(json::Parse(text, back));
    AutoExtractRecord r = AutoExtractRecordFromSettings(back);
    CHECK(r.key == key && r.failures == 2 && r.last_s == 1763208000 && r.error == "No oo2core");
    CHECK(TexturesDirFromSettings(back) == L"E:\\Mods\\Fragile" && BootsLookFromSettings(back) == "prop");
    StoreAutoExtractRecord(back, AutoExtractRecord{});
    CHECK(AutoExtractRecordFromSettings(back).key.empty() && TexturesDirFromSettings(back) == L"E:\\Mods\\Fragile" && BootsLookFromSettings(back) == "prop");
    t["auto_extract"] = false;
    t["defaults"] = false;
    s["textures"] = t;
    CHECK(!AutoExtractFromSettings(s) && !ReadyMadeFromSettings(s));

    // what the folder's manifest says
    {
        const std::wstring dir = NewTempDir(L"st-autoextract-facts-");
        std::string error;
        ManifestFacts mf = ReadManifestFacts(dir);
        CHECK(!mf.present && !mf.readable);
        CHECK(!ReadManifestFacts(dir + L"\\missing").present && !ReadManifestFacts(L"").present);
        CHECK(WriteAtomic(dir + L"\\.manifest.txt", std::string("not a manifest"), true, error));
        mf = ReadManifestFacts(dir);
        CHECK(mf.present && !mf.readable && !mf.open_failed);
        {   // held by another program (no sharing): there, nothing known, looked at again (never "does not read")
            const HANDLE h = CreateFileW((dir + L"\\.manifest.txt").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            mf = ReadManifestFacts(dir);
            CHECK(h != INVALID_HANDLE_VALUE && mf.present && !mf.readable && mf.open_failed);
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        }
        st::tex::Manifest m;
        m.table = st::tex::kTableVersion;
        m.game = "1-2";
        m.extract = kExtractVersion - 1;
        CHECK(WriteAtomic(dir + L"\\.manifest.txt", st::tex::WriteManifest(m), true, error));
        mf = ReadManifestFacts(dir);
        CHECK(mf.present && mf.readable && mf.table_ok && mf.extract == kExtractVersion - 1);
        m.table ^= 1u;
        m.extract = kExtractVersion;
        CHECK(WriteAtomic(dir + L"\\.manifest.txt", st::tex::WriteManifest(m), true, error));
        mf = ReadManifestFacts(dir);
        CHECK(mf.present && mf.readable && !mf.table_ok && mf.extract == kExtractVersion);
        RemoveTree(dir);
    }

    // READY-MADE COLOURS: only textures_defaults=0 is written (the mod's default is on), for both Local test games
    LocalTestChoices c;
    c.textures_defaults = false;
    SessionIni h, g;
    MakeLocalTestInis(DebugOptions{}, c, h, g);
    CHECK(!h.textures_defaults && !g.textures_defaults);
    std::string it, ie;
    CHECK(MakeSessionIniText(g, it, ie) && it.find("\ntextures_defaults=0\n") != std::string::npos);
    SessionIni ib;
    CHECK(ParseSessionIniText(it, ib, ie) && !ib.textures_defaults);
    g.textures_defaults = true;
    CHECK(MakeSessionIniText(g, it, ie) && it.find("textures_defaults") == std::string::npos);
    CHECK(ParseSessionIniText(it, ib, ie) && ib.textures_defaults);
    CHECK(!ParseSessionIniText("# Generated by Stranded Together\nrole=guest\ntextures_defaults=maybe\n", ib, ie));
    // the command line of an automation child (tests): --allow-out-under at the end
    CHECK(ExtractCommandLine(L"C:\\G\\StrandedTogether.exe", L"C:\\G", L"D:\\T\\x", true, L"D:\\T\\") ==
          L"\"C:\\G\\StrandedTogether.exe\" --extract-textures --game-dir \"C:\\G\" --out \"D:\\T\\x\" --allow-out-under \"D:\\T\"");
}

// Round 9: the real model's automatic extraction on a temporary fake game folder (zero-byte ds.exe, no game data), with
// the real StrandedTogether.exe next to this test as the child: the textures folder is a temporary one named in the fake
// folder's settings (never the player's). The child cannot read a game there, so every run fails: the failure record,
// the waits, the restart rule, the game check, a cancel and the setting are what is checked.
void AutoExtractModel() {
    const std::wstring exe = SelfExePath().substr(0, SelfExePath().find_last_of(L'\\') + 1) + L"StrandedTogether.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::printf("note: no StrandedTogether.exe next to the test; the automatic extraction model check is skipped\n");
        return;
    }
    const std::wstring dir = NewTempDir(L"st-autoextract-game-");
    const std::wstring tex = NewTempDir(L"st-autoextract-tex-") + L"\\Textures";
    std::string error;
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    const InstancePaths paths = GetInstancePaths(dir);
    CHECK(WriteAtomic(paths.mod_dll, FakeOurDll(), true, error));
    CHECK(CreateDirectories(paths.mod));
    {   // the fake folder's settings name the temporary textures folder, automatic extraction off at first
        json::Value s = json::Value::Object();
        s["product"] = "stranded-together-launcher-settings";
        s["v"] = 1;
        json::Value t = json::Value::Object();
        t["dir"] = st::tex::Narrow(tex);
        t["auto_extract"] = false;
        s["textures"] = t;
        CHECK(WriteAtomic(paths.settings, json::Dump(s), true, error));
    }
    {   // never the player's own folder: the model must read exactly this temporary one, or the check stops here
        json::Value s;
        if (!ReadSettings(paths, s) || TexturesDirFromSettings(s) != tex) {
            std::printf("the fake game folder's settings do not name the temporary textures folder: stopped\n");
            CHECK(false);
            RemoveTree(dir);
            return;
        }
    }
    auto env = std::make_shared<FakeEnv>();
    ModelStart start;
    start.auto_extract_textures = true;
    start.extract_exe = exe;
    auto settings = [&]() {
        json::Value s;
        std::string text;
        CHECK(ReadTextShared(paths.settings, text) && json::Parse(text, s));
        return s;
    };
    // ticks until the running extraction ended (the child fails within a second: no game here)
    auto run_out = [&](LauncherModel& m) {
        for (int i = 0; i < 300 && m.textures().state == TexturesView::State::extracting; ++i) {
            Sleep(20);
            m.tick();
        }
        m.tick();
        return m.textures().state != TexturesView::State::extracting;
    };
    // the card once its folder scan is in: the scan is a thread the tick starts (a new model's first one when textures()
    // was asked for, another after each extraction), and until it ends the status is "Looking at the folder..." -- on a
    // loaded machine (ctest -j) still at the next line. Only waits: no tick, so the fake clock's decisions are unchanged.
    auto scanned = [&](LauncherModel& m) {
        TexturesView v = m.textures();
        for (int i = 0; i < 500 && v.state == TexturesView::State::unknown; ++i) {
            Sleep(10);
            v = m.textures();
        }
        return v;
    };
    {
        auto m = MakeRealModelWithEnv(dir, env, start);
        CHECK(m->phase() == Phase::ready);
        // the setting off: nothing happens, the folder is not created
        m->tick();
        CHECK(m->textures().state != TexturesView::State::extracting && !m->textures().auto_extract && m->textures().auto_note.empty());
        CHECK(GetFileAttributesW(tex.c_str()) == INVALID_FILE_ATTRIBUTES);
        // on: the next tick starts it (never extracted), the card shows it as automatic
        m->set_auto_extract(true);
        CHECK(settings().Find("textures")->Bool("auto_extract", false));
        m->tick();
        TexturesView v = m->textures();
        CHECK(v.state == TexturesView::State::extracting && v.auto_running && v.status == "Extracting automatically...");
        CHECK(run_out(*m));
        // failure 1: recorded (persisted), a quiet line, no error result; the next try in 10 minutes
        v = m->textures();
        CHECK(v.result.empty() && v.auto_note.find("tries again in 10 minutes") != std::string::npos);
        AutoExtractRecord r = AutoExtractRecordFromSettings(settings());
        CHECK(r.failures == 1 && r.key == AutoExtractKey(tex, st::tex::GameStamp(dir)) && !r.error.empty());
        env->now += 5 * 60 * 1000;
        m->tick();
        CHECK(m->textures().state != TexturesView::State::extracting && m->textures().auto_note.find("5 minutes") != std::string::npos);
        env->now += 6 * 60 * 1000;
        m->tick();
        CHECK(m->textures().state == TexturesView::State::extracting && run_out(*m));
        CHECK(AutoExtractRecordFromSettings(settings()).failures == 2 && m->textures().auto_note.find("60 minutes") != std::string::npos);
    }
    {   // a launcher started again at once does not try again at once (the record is persisted)
        auto m = MakeRealModelWithEnv(dir, env, start);
        m->tick();
        CHECK(m->textures().state != TexturesView::State::extracting && m->textures().auto_note.find("tries again in") != std::string::npos);
        // a game of this folder runs when the wait is over: after it closes
        env->now += 61 * 60 * 1000;
        env->game_running = true;
        env->game.pid = 9;
        env->game.path = paths.exe;
        m->tick();
        CHECK(m->textures().state != TexturesView::State::extracting && m->textures().auto_note.find("once the game is closed") != std::string::npos &&
              m->textures().auto_note.find("not extracted yet") != std::string::npos && m->textures().auto_note.find("extract 2") == std::string::npos);
        // the status once this model's first folder scan (started by that tick) is in
        const TexturesView card = scanned(*m);
        CHECK(card.auto_will && card.state == TexturesView::State::not_extracted && card.status.find("by itself") != std::string::npos);
        env->game_running = false;
        env->now += 6000;
        m->tick();
        CHECK(m->textures().state == TexturesView::State::extracting && run_out(*m));
        // failure 3: no more automatic tries for this key, said once on the card (no dialog), even days later
        CHECK(AutoExtractRecordFromSettings(settings()).failures == 3 && m->textures().auto_note.find("stopped after 3 tries") != std::string::npos);
        // the card never says "by itself" then (its status, its intro)
        CHECK(!scanned(*m).auto_will && scanned(*m).status == "Not extracted yet.");
        env->now += 7ll * 86400 * 1000;
        m->tick();
        CHECK(m->textures().state != TexturesView::State::extracting && m->textures().auto_note.find("stopped after 3 tries") != std::string::npos);
        // Extract textures by hand forgets the record; that run fails too: its error is the card's result, and it counts as
        // the first failure (the automatic one waits 10 minutes instead of trying the same at once)
        CHECK(m->extract_textures(error) && run_out(*m));
        CHECK(AutoExtractRecordFromSettings(settings()).failures == 1 && m->textures().tone == TexturesView::Tone::bad && !m->textures().result.empty());
        // the error once (the card's result), not again in the note
        CHECK(m->textures().auto_note.find("tries again in 10 minutes") != std::string::npos &&
              m->textures().auto_note.find(m->textures().result) == std::string::npos);
        // ... then the automatic one tries again; the player cancels it: not again until the launcher starts again
        env->now += 11 * 60 * 1000;
        m->tick();
        CHECK(m->textures().state == TexturesView::State::extracting && m->textures().auto_running);
        m->cancel_textures();
        CHECK(run_out(*m));
        // one line about it (the result), the note says nothing more, and the card no longer says "by itself"
        CHECK(m->textures().result.find("cancelled") != std::string::npos && m->textures().result.find("launcher starts again") != std::string::npos);
        CHECK(m->textures().auto_note.empty() && !m->textures().auto_will && AutoExtractRecordFromSettings(settings()).failures == 1);
        env->now += 3600ll * 1000;
        m->tick();
        CHECK(m->textures().state != TexturesView::State::extracting);
        // READY-MADE COLOURS off: persisted, and the next session's session.ini says textures_defaults=0
        CHECK(m->textures().ready_made);
        m->set_ready_made(false);
        CHECK(!m->textures().ready_made && !settings().Find("textures")->Bool("defaults", true));
        env->steam = true;
        m->tick();
        std::string code, text;
        CHECK(m->host(code, error));
        SessionIni ini;
        CHECK(ReadTextShared(paths.session_ini, text) && ParseSessionIniText(text, ini, error) && !ini.textures_defaults);
        CHECK(text.find("\ntextures_defaults=0\n") != std::string::npos);
    }
    {   // the next start after the cancel: it tries again (a session starting meanwhile: it waits for it)
        auto m = MakeRealModelWithEnv(dir, env, start);
        m->tick();
        const TexturesView v = m->textures();
        CHECK(v.state == TexturesView::State::extracting || v.auto_note.find("once the game is closed") != std::string::npos);
        run_out(*m);
    }
    // a run that cannot read the game fails before anything in the textures folder is created or tidied (RunExtract reads
    // the game first): the temporary folder was never even made
    CHECK(GetFileAttributesW(tex.c_str()) == INVALID_FILE_ATTRIBUTES);
    // round 9 review: a folder this launcher saw extracted that loses its index is not filled again by itself, and an
    // index that does not read is never extracted over by itself
    {
        CHECK(CreateDirectories(tex));
        st::tex::Manifest mf;
        mf.table = st::tex::kTableVersion;
        mf.game = st::tex::GameStamp(dir);
        mf.extract = st::tex::kExtractVersion;
        CHECK(WriteAtomic(tex + L"\\.manifest.txt", st::tex::WriteManifest(mf), true, error));
        env->now += 30ll * 86400 * 1000;
        auto m = MakeRealModelWithEnv(dir, env, start);
        m->tick();
        CHECK(m->textures().state != TexturesView::State::extracting && m->textures().auto_note.empty());
        CHECK(WasExtractedHere(settings(), tex));
        CHECK(DeleteFileW((tex + L"\\.manifest.txt").c_str()));
        env->now += 60000;
        m->tick();
        CHECK(m->textures().state != TexturesView::State::extracting && m->textures().auto_note.find("no longer in this folder") != std::string::npos &&
              !m->textures().auto_will);
        CHECK(WriteAtomic(tex + L"\\.manifest.txt", std::string("table zz"), true, error));
        env->now += 60000;
        m->tick();
        CHECK(m->textures().state != TexturesView::State::extracting && m->textures().auto_note.find("does not read") != std::string::npos &&
              !m->textures().auto_will);
        DeleteFileW((tex + L"\\.manifest.txt").c_str());
        RemoveDirectoryW(tex.c_str());
    }
    RemoveTree(dir);
    RemoveTree(tex.substr(0, tex.find_last_of(L'\\')));
}

// Round 9, measured on the real game (never in ctest): ST_AUTOEXTRACT_GAME=<game folder> and ST_AUTOEXTRACT_UNDER=<a
// scratch folder outside Documents / Desktop / OneDrive>. The launcher's own decision and child (TextureTasks, the
// automation --allow-out-under) fill <scratch>\LocalAppData\Stranded Together\Textures as a first start would, then as
// the start after this update would (round 8's gold / silver, 09 Mustard painted). The game folder is only read. The
// pictures (game data) are deleted at the end unless ST_AUTOEXTRACT_KEEP=1.
void AutoExtractLive() {
    wchar_t game_buf[MAX_PATH] = {}, under_buf[MAX_PATH] = {}, keep_buf[8] = {};
    if (!GetEnvironmentVariableW(L"ST_AUTOEXTRACT_GAME", game_buf, MAX_PATH) || !GetEnvironmentVariableW(L"ST_AUTOEXTRACT_UNDER", under_buf, MAX_PATH)) return;
    const bool keep = GetEnvironmentVariableW(L"ST_AUTOEXTRACT_KEEP", keep_buf, 8) && keep_buf[0] == L'1';
    const std::wstring game = game_buf, under = under_buf;
    const std::wstring here = SelfExePath().substr(0, SelfExePath().find_last_of(L'\\') + 1);
    const std::wstring exe = here + L"StrandedTogether.exe", textool = here + L"st_textool.exe";
    const std::wstring out = under + L"\\LocalAppData\\Stranded Together\\Textures";
    std::printf("live: game %s, textures %s\n", st::tex::Narrow(game).c_str(), st::tex::Narrow(out).c_str());
    // never a folder the automation may not write (it also paints and deletes there): stopped, not only counted
    if (!AutomationOutProblem(out).empty()) {
        std::printf("live: %s is not a test folder: stopped\n", st::tex::Narrow(out).c_str());
        CHECK(false);
        return;
    }
    auto folder_bytes = [](const std::wstring& root, int& files) {
        std::uint64_t total = 0;
        files = 0;
        std::vector<std::wstring> todo{root};
        while (!todo.empty()) {
            const std::wstring d = todo.back();
            todo.pop_back();
            WIN32_FIND_DATAW fd{};
            HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &fd);
            if (h == INVALID_HANDLE_VALUE) continue;
            do {
                if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) todo.push_back(d + L"\\" + fd.cFileName);
                else total += (static_cast<std::uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow, ++files;
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        return total;
    };
    auto facts = [&]() {
        AutoExtractFacts f;
        f.folder_usable = TexturesFolderProblem(out, game).empty();
        f.onedrive = InOneDrive(out);
        f.manifest = ReadManifestFacts(out);
        f.now_s = 1;
        return f;
    };
    auto run = [&](const char* what, ExtractProgress& p) {
        TextureTasks tasks;
        std::string err;
        const auto t0 = std::chrono::steady_clock::now();
        CHECK(tasks.StartExtract(exe, game, out, true, err, under));
        int code = -1;
        while (!tasks.TakeFinished(p, code)) Sleep(25);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        int files = 0;
        const std::uint64_t bytes = folder_bytes(out, files);
        std::printf("live: %s: exit %d in %.1f s wall (the child's own %.1f s), %d pictures written, %d kept, ready-made %d written / %d replaced / %d "
                    "yours in %llu ms; folder %d files, %.1f MB on disk%s%s\n",
                    what, code, s, static_cast<double>(p.ms) / 1000.0, p.written, p.kept, p.defaults_written, p.defaults_replaced, p.folders_yours,
                    static_cast<unsigned long long>(p.defaults_ms), files, static_cast<double>(bytes) / 1048576.0, p.error.empty() ? "" : "; error ",
                    p.error.c_str());
        CHECK(code == 0 && p.finished);
    };
    // 1. a first start: never extracted
    AutoExtractDecision d = DecideAutoExtract(facts());
    std::printf("live: decision before: %d (%s)\n", static_cast<int>(d.what), d.reason.c_str());
    CHECK(d.what == AutoExtract::start && d.reason == "never extracted");
    ExtractProgress p;
    run("first start", p);
    CHECK(p.defaults_seen && p.defaults_written == 48 && p.folders_yours == 0);
    CHECK(DecideAutoExtract(facts()).what == AutoExtract::not_needed);
    auto file_sha = [](const std::wstring& f) {
        st::tex::Sha256 h{};
        return st::tex::HashFileSha256(f, h) ? st::tex::Hex(h) : std::string();
    };
    const std::wstring suit = out + L"\\Fragile porter suit\\";
    const wchar_t* names[3] = {L"Suit - Colour.png", L"Suit - Reflectance.png", L"Suit - Roughness.png"};
    std::string gold[3], silver[3];
    for (int k = 0; k < 3; ++k) gold[k] = file_sha(suit + L"16 Gold\\" + names[k]), silver[k] = file_sha(suit + L"15 Silver\\" + names[k]);
    // 2. the start after this update on a round-8 folder: generator 1's gold / silver (st_textool gen1), 09 painted
    if (GetFileAttributesW(textool.c_str()) != INVALID_FILE_ATTRIBUTES) {
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::wstring cmd = L"\"" + textool + L"\" gen1 --dir \"" + out + L"\"";
        CHECK(CreateProcessW(textool.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
        WaitForSingleObject(pi.hProcess, 120000);
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CHECK(code == 0 && file_sha(suit + L"16 Gold\\Suit - Colour.png") != gold[0]);
        {   // 09 painted: one byte appended to its Colour (the user's picture)
            HANDLE h = CreateFileW((suit + L"09 Mustard\\Suit - Colour.png").c_str(), FILE_APPEND_DATA, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            DWORD put = 0;
            WriteFile(h, "x", 1, &put, nullptr);
            CloseHandle(h);
        }
        const std::string painted = file_sha(suit + L"09 Mustard\\Suit - Colour.png");
        d = DecideAutoExtract(facts());
        std::printf("live: decision after round 8's folder: %d (%s)\n", static_cast<int>(d.what), d.reason.c_str());
        CHECK(d.what == AutoExtract::start && d.reason.find("extract 2, now 3") != std::string::npos);
        run("update from round 8", p);
        CHECK(p.defaults_written == 0 && p.defaults_replaced == 6 && p.folders_yours == 1);
        for (int k = 0; k < 3; ++k)
            CHECK(file_sha(suit + L"16 Gold\\" + names[k]) == gold[k] && file_sha(suit + L"15 Silver\\" + names[k]) == silver[k]);
        CHECK(file_sha(suit + L"09 Mustard\\Suit - Colour.png") == painted);
        CHECK(DecideAutoExtract(facts()).what == AutoExtract::not_needed);
    } else {
        std::printf("live: no st_textool.exe: the update case is skipped\n");
    }
    if (!keep) {
        RemoveTree(under + L"\\LocalAppData");
        std::printf("live: the extracted pictures were deleted\n");
    }
}

// Round 49 (M15 G133 = M2 G23): Tools > Save backups: ListHostBackups, RestoreHostBackup (undoable, Steam's file kept, links
// refused, leftovers of an interrupted restore handled) and the model's rows and refusals. Own temp folders only.
void HostSaveRestore() {
    const std::wstring local = NewTempDir(L"st-launcher-rs-local-");
    wchar_t old_local[1024]{};
    const DWORD had = GetEnvironmentVariableW(L"LOCALAPPDATA", old_local, 1024);
    SetEnvironmentVariableW(L"LOCALAPPDATA", local.c_str());
    const std::wstring real = JoinPath2(local, L"KojimaProductions");
    const std::wstring dc = JoinPath2(real, L"DeathStrandingDC");
    const std::wstring acct = JoinPath2(dc, L"104729");
    WriteFile(JoinPath2(acct, L"profile\\profile.dat"), "own profile");
    WriteFile(JoinPath2(acct, L"bindings.cfg"), "own bindings");
    WriteFile(JoinPath2(acct, L"autosave0\\checkpoint.dat"), "slot 0 before co-op");
    WriteFile(JoinPath2(acct, L"manualsave1\\checkpoint.dat"), "manual 1 before co-op");
    WriteFile(JoinPath2(acct, L"steam_autocloud.vdf"), "steam");
    WriteFile(JoinPath2(dc, L"555\\autosave0\\checkpoint.dat"), "another account's save");
    WriteFile(JoinPath2(real, L"DeathStranding\\104729\\transfer\\x.dat"), "transfer");
    std::string text, error;
    const std::wstring dir = NewTempDir(L"st-launcher-rs-game-");
    CHECK(WriteAtomic(JoinPath2(dir, L"ds.exe"), std::string(), true, error));
    CHECK(WriteAtomic(JoinPath2(dir, L"winhttp.dll"), FakeOurDll(), true, error));
    const InstancePaths paths = GetInstancePaths(dir);
    const std::string before_coop = SaveTreeManifest(acct);
    const std::string other_before = SaveTreeManifest(JoinPath2(dc, L"555")) + SaveTreeManifest(JoinPath2(real, L"DeathStranding"));

    // ---- The backup before co-op, then the session changes the saves (and Steam its own file) ----
    CHECK(ListHostBackups(paths).empty());
    HostBackupReport br;
    CHECK(BackupHostSaves(paths, real, 104729, "20261201-100000", 5, br, error) && !br.dir.empty());
    CHECK(ReadTextShared(JoinPath2(br.dir, L"backup.json"), text) && text.find("\"reason\":\"co-op\"") != std::string::npos &&
          text.find("\"from\"") == std::string::npos);
    WriteFile(JoinPath2(acct, L"autosave0\\checkpoint.dat"), "slot 0 after co-op");
    WriteFile(JoinPath2(acct, L"autosave1\\checkpoint.dat"), "a new slot from the session");
    WriteFile(JoinPath2(acct, L"bindings.cfg"), "bindings changed in co-op");
    WriteFile(JoinPath2(acct, L"steam_autocloud.vdf"), "steam, changed by Steam");
    const std::string after_coop = SaveTreeManifest(acct);
    CHECK(after_coop != before_coop);
    {
        const std::vector<HostBackupInfo> list = ListHostBackups(paths);
        CHECK(list.size() == 1 && list[0].name == L"20261201-100000" && list[0].reason == "co-op" && list[0].restored_from.empty());
        CHECK(list.size() == 1 && list[0].accounts.size() == 1 && list[0].accounts[0] == 104729u && list[0].slots == 2 && list[0].files == 4 &&
              list[0].bytes > 0);
    }
    CHECK(BackupWhen(L"20261201-100000") == "2026-12-01 10:00:00" && BackupWhen(L"20261201-100000-2") == "2026-12-01 10:00:00 (2)" &&
          BackupWhen(L"notes") == "notes");

    // ---- Refusals: nothing changes ----
    HostRestoreReport rr;
    CHECK(!RestoreHostBackup(paths, real, 104729, L"..\\..\\x", "20261201-110000", 5, rr, error) && error.find("not one") != std::string::npos);
    CHECK(!RestoreHostBackup(paths, real, 0, L"20261201-100000", "20261201-110000", 5, rr, error) && error.find("Steam") != std::string::npos);
    CHECK(!RestoreHostBackup(paths, L"", 104729, L"20261201-100000", "20261201-110000", 5, rr, error));
    CHECK(!RestoreHostBackup(paths, real, 104729, L"20261130-100000", "20261201-110000", 5, rr, error) && error.find("gone") != std::string::npos);
    WriteFile(JoinPath2(HostBackupsDir(paths), L"20261130-090000\\DeathStrandingDC\\104729\\autosave0\\checkpoint.dat"), "not ours");
    CHECK(!RestoreHostBackup(paths, real, 104729, L"20261130-090000", "20261201-110000", 5, rr, error));   // no backup.json: not ours
    CHECK(ListHostBackups(paths).size() == 1);   // never listed either
    CHECK(!RestoreHostBackup(paths, real, 31337, L"20261201-100000", "20261201-110000", 5, rr, error) &&
          error.find("another Steam account") != std::string::npos);
    {
        // a link in the backup, or in your save folder: refused before anything is copied
        const std::wstring elsewhere = NewTempDir(L"st-launcher-rs-link-");
        WriteFile(JoinPath2(elsewhere, L"checkpoint.dat"), "elsewhere");
        const std::wstring in_backup = JoinPath2(br.dir, L"DeathStrandingDC\\104729\\autosave7");
        CHECK(MakeJunction(in_backup, elsewhere));
        CHECK(!RestoreHostBackup(paths, real, 104729, L"20261201-100000", "20261201-110000", 5, rr, error) && error.find("link") != std::string::npos);
        CHECK(RemoveDirectoryW(in_backup.c_str()) != 0);
        const std::wstring in_real = JoinPath2(acct, L"autosave7");
        CHECK(MakeJunction(in_real, elsewhere));
        CHECK(!RestoreHostBackup(paths, real, 104729, L"20261201-100000", "20261201-110000", 5, rr, error) && error.find("link") != std::string::npos);
        CHECK(RemoveDirectoryW(in_real.c_str()) != 0);
        CHECK(IsFile(JoinPath2(elsewhere, L"checkpoint.dat")));
        RemoveTree(elsewhere);
    }
    CHECK(SaveTreeManifest(acct) == after_coop && ListHostBackups(paths).size() == 1);   // no undo backup was made by a refusal

    // ---- The restore: your saves as they were before co-op, Steam's file as Steam left it, the undo backup first ----
    WriteFile(JoinPath2(dc, L"104729.st-restore\\half.dat"), "a half-done copy of an earlier restore");
    CHECK(RestoreHostBackup(paths, real, 104729, L"20261201-100000", "20261201-110000", 5, rr, error));
    CHECK(rr.verified && rr.kept_autocloud && !rr.old_left && rr.slots == 2 && rr.files == 4);
    CHECK(IEquals(rr.undo_dir, JoinPath2(HostBackupsDir(paths), L"20261201-110000")));
    CHECK(ReadTextShared(JoinPath2(acct, L"autosave0\\checkpoint.dat"), text) && text == "slot 0 before co-op");
    CHECK(ReadTextShared(JoinPath2(acct, L"bindings.cfg"), text) && text == "own bindings");
    CHECK(!IsDir(JoinPath2(acct, L"autosave1")));   // made by the session: gone (it is in the undo backup)
    CHECK(ReadTextShared(JoinPath2(acct, L"steam_autocloud.vdf"), text) && text == "steam, changed by Steam");   // never restored
    CHECK(!PathExists(JoinPath2(dc, L"104729.st-restore")) && !PathExists(JoinPath2(dc, L"104729.st-old")));
    {
        // exactly the backup apart from Steam's file
        std::string expected = before_coop, now = SaveTreeManifest(acct);
        CHECK(now.find("steam_autocloud.vdf\t") != std::string::npos);
        CHECK(ManifestChanges(before_coop, now).size() == 1);   // only steam_autocloud.vdf (changed by Steam) differs
    }
    CHECK(SaveTreeManifest(JoinPath2(dc, L"555")) + SaveTreeManifest(JoinPath2(real, L"DeathStranding")) == other_before);
    {
        const std::vector<HostBackupInfo> list = ListHostBackups(paths);
        CHECK(list.size() == 2 && list[0].name == L"20261201-110000" && list[0].reason == "restore" &&
              list[0].restored_from == L"20261201-100000" && list[0].slots == 3);
        CHECK(list.size() == 2 && list[1].name == L"20261201-100000" && list[1].reason == "co-op");
        CHECK(ReadTextShared(JoinPath2(list[0].dir, L"backup.json"), text) && text.find("\"reason\":\"restore\"") != std::string::npos &&
              text.find("\"from\":\"20261201-100000\"") != std::string::npos);
    }

    // ---- Undo: the backup made before the restore puts the session's saves back ----
    CHECK(RestoreHostBackup(paths, real, 104729, L"20261201-110000", "20261201-120000", 5, rr, error) && rr.verified && rr.slots == 3);
    CHECK(SaveTreeManifest(acct) == after_coop);   // byte for byte the folder before the restore (Steam's file the same too)
    CHECK(ListHostBackups(paths).size() == 3);

    // ---- The restored backup is never pruned by the undo backup it makes (it is the oldest of more than 5) ----
    for (int i = 1; i <= 2; ++i) CHECK(BackupHostSaves(paths, real, 104729, "2026120" + std::to_string(i + 1) + "-100000", 5, br, error));
    CHECK(ListHostBackups(paths).size() == 5 && ListHostBackups(paths).back().name == L"20261201-100000");
    CHECK(RestoreHostBackup(paths, real, 104729, L"20261201-100000", "20261205-100000", 5, rr, error) && rr.verified);
    {
        const std::vector<HostBackupInfo> list = ListHostBackups(paths);
        CHECK(list.size() == 5 && list.front().name == L"20261205-100000" && list.back().name == L"20261201-100000");
    }
    CHECK(ManifestChanges(before_coop, SaveTreeManifest(acct)).size() == 1);

    // ---- An earlier restore stopped between its renames: the old folder is put back first, then backed up ----
    CHECK(MovePath(acct, JoinPath2(dc, L"104729.st-old"), error));
    CHECK(RestoreHostBackup(paths, real, 104729, L"20261201-100000", "20261205-110000", 5, rr, error) && rr.verified && !rr.undo_dir.empty());
    CHECK(!PathExists(JoinPath2(dc, L"104729.st-old")) && ManifestChanges(before_coop, SaveTreeManifest(acct)).size() == 1);

    // ---- No save folder yet (a fresh PC): restored, nothing to undo ----
    CHECK(RemoveTree(acct));
    CHECK(RestoreHostBackup(paths, real, 104729, L"20261201-100000", "20261205-120000", 5, rr, error) && rr.verified && rr.undo_dir.empty() &&
          !rr.kept_autocloud);
    CHECK(ReadTextShared(JoinPath2(acct, L"autosave0\\checkpoint.dat"), text) && text == "slot 0 before co-op" &&
          !IsFile(JoinPath2(acct, L"steam_autocloud.vdf")));
    WriteFile(JoinPath2(acct, L"steam_autocloud.vdf"), "steam");
    CHECK(SaveTreeManifest(acct) == before_coop);

    // ---- The model: the rows, the refusals, the restore and its log line ----
    {
        auto env = std::make_shared<FakeEnv>();
        env->steam = true;
        auto m = MakeRealModelWithEnv(dir, env);
        std::vector<SaveBackupRow> rows = m->save_backups();
        CHECK(rows.size() == 5 && rows[0].name == "20261205-110000" && rows[0].kind == "Before a restore (undo)" && rows[0].restorable);
        CHECK(rows.size() == 5 && rows[0].when == "2026-12-05 11:00:00" && rows[0].detail.find("save slots") != std::string::npos &&
              rows[0].detail.find("then 2026-12-01 10:00:00 was restored") != std::string::npos);
        CHECK(rows.size() == 5 && rows[4].name == "20261201-100000" && rows[4].kind == "Before co-op" && rows[4].detail.find("2 save slots") == 0);
        CHECK(IEquals(Wide(m->save_backups_dir()), HostBackupsDir(paths)));
        std::string message;
        env->game_running = true;
        env->game.pid = 9;
        env->game.path = paths.exe;
        CHECK(!m->restore_save_backup("20261201-100000", message, error) && error.find("running") != std::string::npos);
        env->game.path = JoinPath2(local, L"another-copy\\ds.exe");   // a ds.exe of another folder uses the same saves
        CHECK(!m->restore_save_backup("20261201-100000", message, error) && error.find("running") != std::string::npos);
        env->game.path = paths.exe;
        env->game_running = false;
        CHECK(SaveTreeManifest(acct) == before_coop);
        WriteFile(JoinPath2(acct, L"autosave0\\checkpoint.dat"), "slot 0 after another session");
        CHECK(m->restore_save_backup("20261201-100000", message, error));
        CHECK(message.find("2026-12-01 10:00:00") != std::string::npos && message.find("To undo this") != std::string::npos);
        CHECK(ReadTextShared(JoinPath2(acct, L"autosave0\\checkpoint.dat"), text) && text == "slot 0 before co-op");
        rows = m->save_backups();   // rescanned after the restore (the clock did not move)
        CHECK(!rows.empty() && rows[0].kind == "Before a restore (undo)" && rows.back().name == "20261201-100000");
        CHECK(ReadTextShared(paths.launcher_log, text) && text.find("save_restore ok=1 from=20261201-100000 undo=20251115-120000 ") != std::string::npos);
        {
            const std::size_t at = text.find("save_restore ok=1");
            const std::string line = at == std::string::npos ? std::string() : text.substr(at, text.find('\n', at) - at);
            CHECK(line.find("verified=1") != std::string::npos && line.find("autocloud=kept") != std::string::npos &&
                  line.find("104729") == std::string::npos && line.find("Kojima") == std::string::npos);
        }
        CHECK(!m->restore_save_backup("..\\x", message, error));
    }
    {
        // Steam not running: the rows say so, the restore refuses
        auto m = MakeRealModelWithEnv(dir, std::make_shared<FakeEnv>());
        const std::vector<SaveBackupRow> rows = m->save_backups();
        CHECK(!rows.empty() && !rows[0].restorable && rows[0].note.find("Steam") != std::string::npos);
        std::string message;
        CHECK(!m->restore_save_backup(rows.empty() ? std::string() : rows[0].name, message, error) && error.find("Steam") != std::string::npos);
    }
    CHECK(SaveTreeManifest(JoinPath2(dc, L"555")) + SaveTreeManifest(JoinPath2(real, L"DeathStranding")) == other_before);

    SetEnvironmentVariableW(L"LOCALAPPDATA", had ? old_local : nullptr);
    RemoveTree(dir);
    RemoveTree(local);
}

// v1.0.1: Steam's ActiveProcess can be stale (a dead pid, ActiveUser 0x1234 after Steam restarted itself) while Steam runs
// signed in; the launcher refused Local test and Host with "Start Steam and log in first".
void SteamStaleRegistry() {
    const std::string vdf =
        "\"users\"\n{\n\t\"76561197960370457\"\n\t{\n\t\t\"AccountName\"\t\t\"a\"\n\t\t\"timestamp\"\t\t\"1700000000\"\n\t}\n"
        "\t\"76561197960265800\"\n\t{\n\t\t\"AccountName\"\t\t\"b\"\n\t\t\"Timestamp\"\t\t\"1800000000\"\n\t}\n}\n";
    auto acc = ParseLoginUsers(vdf);
    CHECK(acc.size() == 2 && acc[0] == 72 && acc[1] == 104729);   // the newest timestamp first
    acc = ParseLoginUsers("\"users\" { \"76561197960265800\" { \"MostRecent\" \"0\" \"timestamp\" \"9\" } "
                          "\"76561197960370457\" { \"MostRecent\" \"1\" \"timestamp\" \"1\" } }");
    CHECK(acc.size() == 2 && acc[0] == 104729);                     // MostRecent wins over the timestamp
    CHECK(ParseLoginUsers("\"users\" { \"12345\" { } \"76561197960265728\" { } \"99999999999999999\" { } }").empty());
    CHECK(ParseLoginUsers("").empty() && ParseLoginUsers("{{{\"").empty());
    CHECK(ParseLoginUsers("\"users\" { \"76561197960370457\" { \"PersonaName\" \"a \\\"q\\\" {x}\" } }").size() == 1);  // quotes, braces in a value

    const std::wstring root = NewTempDir(L"st-launcher-steamuser-");
    std::string error;
    CHECK(CreateDirectories(JoinPath2(root, L"config")));
    CHECK(WriteAtomic(JoinPath2(root, L"config\\loginusers.vdf"),
                      std::string("\"users\"\n{\n\t\"76561197960370457\"\n\t{\n\t\t\"timestamp\"\t\t\"1796481249\"\n\t}\n}\n"), true, error));
    FakeEnv env;
    env.steam = true;
    CHECK(SteamClientRunning(env) && SteamActiveUser(env) == 104729);   // no loginusers.vdf: the registry as before
    env.steam_root = root;
    CHECK(SteamActiveUser(env) == 104729 && OwnSteamId(env) == kSteamIdBase + 104729);   // a known login
    env.active_user = 0x1234;                                            // the stale placeholder seen on a real PC
    CHECK(SteamActiveUser(env) == 104729 && OwnSteamId(env) == kSteamIdBase + 104729);   // replaced by the real login
    env.steam_pid_alive = false;                                         // and a dead ActiveProcess pid
    CHECK(!SteamClientRunning(env));                                     // no steam.exe either: not running
    env.steam_exe = true;
    CHECK(SteamClientRunning(env));                                      // steam.exe runs: running and signed in
    env.active_user = 0;
    CHECK(!SteamClientRunning(env) && SteamActiveUser(env) == 0 && OwnSteamId(env) == 0);   // logged out stays logged out
    env.steam = false;
    CHECK(!SteamClientRunning(env));                                     // no ActiveProcess key at all
}

int main() {
    SteamStaleRegistry();
    JoinCodes();
    SessionIniText();
    Characters();
    StatusParse();
    Discovery();
    PackageAndMod();
    DebugOptionsPersist();
    Redaction();
    RedactionCollect();
    JoinRequestFile();
    UiLogic();
    SplitAndFunPages();
    MockFlow();
    SessionRoundTrip();
    WithFakeSaveRoot(&RealModelFlow);
    TestSaves();
    HostSaveSession();
    HostSaveRestore();
    LocalTestSettings();
    MouseLockSettings();
    FriendlyFireSettings();
    HostPlayersSettings();
    FunIniLines();
    FunSettingsStore();
    SplitIniFiles();
    SplitOffPath();
    SplitLayouts();
    SplitGraphics();
    SplitChecks();
    SplitSettingsStore();
    SplitSteps();
    SplitWindowsCalls();
    SplitUi();
    SplitWriteFiles();
    WithFakeSaveRoot(&SplitSessionModel);
    WithFakeSaveRoot(&SplitReconnect);
    WithFakeSaveRoot(&WineRules);
    WithFakeSaveRoot(&WineModel);
    WithFakeSaveRoot(&SplitGivenDevices);
    VisitSettings();
    VisitEpisodePick();
    TexturesSettings();
    AutoExtractRules();
    WithFakeSaveRoot(&AutoExtractModel);
    AutoExtractLive();
    WithFakeSaveRoot(&CollectLogsZip);
    std::printf("launcher core tests: %d/%d passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
