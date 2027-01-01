// Stranded Together launcher core: install gate, Steam account, settings and
// Collect logs (see core_install.hpp).
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include "core_install.hpp"
#include "core_sandbox.hpp"   // RealSaveRoot (Wine's account fallback)

#include <algorithm>
#include <cstdlib>
#include <functional>

#include "core_text.hpp"
#include "launcher/zip.hpp"
#include "log_rules.hpp"   // native/mod, pure: the rotated log names, the minidump names (round 49)

namespace st::core {
namespace {

bool ReadJson(const std::wstring& path, json::Value& out, std::uint64_t max = 4u << 20) {
    std::string text;
    if (!IsFile(path) || !ReadTextShared(path, text, max)) return false;
    return json::Parse(text, out);
}

std::int64_t WriteTimeMs(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    const std::uint64_t ticks = (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
                                data.ftLastWriteTime.dwLowDateTime;
    return static_cast<std::int64_t>(ticks / 10000ull) - 11644473600000ll;
}

// The SHA-256 of `path`, from settings[key] when its size and write time are unchanged.
bool CachedHash(const std::wstring& path, json::Value& settings, const char* key, std::string& hex) {
    const std::uint64_t size = FileSizeOrZero(path);
    const std::int64_t written = WriteTimeMs(path);
    if (const json::Value* c = settings.Find(key)) {
        if (c->is_object() && static_cast<std::uint64_t>(c->Int("size", -1)) == size && c->Int("write_ms", -1) == written &&
            IsHexText(c->Str("sha256"), 64)) {
            hex = c->Str("sha256");
            return true;
        }
    }
    if (!Sha256FileHex(path, hex)) return false;
    json::Value entry = json::Value::Object();
    entry["size"] = size;
    entry["write_ms"] = written;
    entry["sha256"] = hex;
    settings[key] = entry;
    return true;
}

}  // namespace

GateResult CheckGate(Env&, const InstancePaths& paths, json::Value& settings) {
    GateResult g;
    g.game_found = IsFile(paths.exe);
    if (!g.game_found) return g;
    g.path_problem = GamePathProblem(paths.game);
    std::string hex;
    if (CachedHash(paths.exe, settings, "exe_cache", hex)) {
        g.exe_hashed = true;
        g.exe_known = hex == kExeSha256;
    }
    if (IsFile(paths.steam_api) && CachedHash(paths.steam_api, settings, "steam_api_cache", hex)) g.steam_api_known = hex == kSteamApiSha256;
    g.mod_present = IsFile(paths.mod_dll) && !IsReparsePoint(paths.mod_dll);
    return g;
}

std::string ModMissingText() {
    return "The co-op mod is not installed in this game folder. Extract everything from the Stranded Together zip into the "
           "game folder, so winhttp.dll sits next to ds.exe, then press Check again.";
}

std::string UntestedVersionText(const GateResult& gate) {
    if (!gate.game_found) return {};
    if (!gate.exe_hashed)
        return "ds.exe could not be read to check its version. Co-op may still work; if the game misbehaves, verify the game "
               "files in Steam.";
    if (!gate.exe_known)
        return "This ds.exe is not the build Stranded Together was made for (Steam may have updated the game). You can still "
               "play, but co-op may misbehave or crash until the mod is updated.";
    if (!gate.steam_api_known)
        return "steam_api64.dll is not the one Stranded Together was tested with. You can still play, but Steam co-op may not "
               "work; LAN mode is unaffected.";
    return {};
}

// ---- package.json and winhttp.dll ----------------------------------------------------
PackageInfo ParsePackageText(const std::string& text) {
    PackageInfo p;
    p.present = true;
    const std::string damaged = "stranded_together\\package.json is damaged. Extract the whole Stranded Together zip into the game folder again.";
    json::Value v;
    if (!json::Parse(text, v) || !v.is_object() || v.Str("product") != kPackageProduct || v.Int("v", 0) != 1) {
        p.problem = damaged;
        return p;
    }
    p.version = v.Str("version");
    p.build_id = v.Str("build_id");
    if (const json::Value* c = v.Find("source_commit"); c && c->is_string()) p.source_commit = c->StringRef();
    int dlls = 0;
    if (const json::Value* files = v.Find("files"); files && files->is_array()) {
        for (const json::Value& row : files->Elements()) {
            if (!row.is_object()) continue;
            const std::string path = LowerAscii(row.Str("path"));
            const std::string sha = UpperAscii(row.Str("sha256"));
            if (path == "winhttp.dll") {
                ++dlls;
                p.dll_sha256 = sha;
            } else if (path == "strandedtogether.exe") {
                p.exe_sha256 = sha;
            }
        }
    }
    if (p.version.empty() || dlls != 1 || !IsHexText(p.dll_sha256, 64) || (!p.exe_sha256.empty() && !IsHexText(p.exe_sha256, 64))) {
        p.problem = damaged;
        p.dll_sha256.clear();
        p.exe_sha256.clear();
        return p;
    }
    if (p.build_id.empty()) p.build_id = p.version;
    p.ok = true;
    return p;
}

PackageInfo ReadPackage(const InstancePaths& paths) {
    PackageInfo p;
    if (!IsFile(paths.package_json)) return p;
    std::string text;
    if (IsReparsePoint(paths.package_json) || !ReadTextShared(paths.package_json, text, 1u << 20)) {
        p.present = true;
        p.problem = "stranded_together\\package.json could not be read. Extract the whole Stranded Together zip into the game folder again.";
        return p;
    }
    return ParsePackageText(text);
}

bool LooksLikeOurDllBytes(const std::string& bytes) {
    if (bytes.size() < 64 || bytes[0] != 'M' || bytes[1] != 'Z') return false;
    // Runtime proxy marker (current builds) or static PE forwarders (legacy v1.5.3 Windows / Proton).
    static const char kRuntimeProxy[] = "StrandedTogether.WinHttpProxy.v1";
    static const char kForwarder[] = "\\\\.\\GLOBALROOT\\SystemRoot\\System32\\winhttp.dll.";
    static const char kProtonForwarder[] = "C:\\windows\\system32\\winhttp.dll.";
    const bool has_proxy = bytes.find(kRuntimeProxy) != std::string::npos || bytes.find(kForwarder) != std::string::npos ||
                           bytes.find(kProtonForwarder) != std::string::npos;
    if (!has_proxy) return false;
    static const char kFolder[] = "stranded_together";
    if (bytes.find(kFolder) != std::string::npos) return true;
    std::string wide;
    for (const char* c = kFolder; *c; ++c) {
        wide.push_back(*c);
        wide.push_back('\0');
    }
    return bytes.find(wide) != std::string::npos;
}

bool LooksLikeOurDll(const std::wstring& path) {
    Bytes data;
    std::string error;
    if (!IsFile(path) || IsReparsePoint(path) || !ReadFileShared(path, data, 64u << 20, error)) return false;
    return LooksLikeOurDllBytes(std::string(data.begin(), data.end()));
}

ModCheck CheckMod(const InstancePaths& paths, const PackageInfo& package, const std::string& launcher_version) {
    ModCheck m;
    if (!IsFile(paths.mod_dll)) {
        std::string hex;
        if (IsFile(paths.mod_dll_disabled) && !IsReparsePoint(paths.mod_dll_disabled) &&
            ((package.ok && Sha256FileHex(paths.mod_dll_disabled, hex) && hex == package.dll_sha256) || LooksLikeOurDll(paths.mod_dll_disabled))) {
            m.state = ModState::disabled;
            m.note = ModDisabledText();
        }
        return m;
    }
    if (IsReparsePoint(paths.mod_dll)) {
        m.state = ModState::foreign;
        m.note = "winhttp.dll in the game folder is a link (junction or symbolic link), not the Stranded Together file. "
                 "Replace it with the one from the zip.";
        return m;
    }
    if (!Sha256FileHex(paths.mod_dll, m.dll_sha256)) {
        m.state = ModState::foreign;
        m.note = "winhttp.dll in the game folder could not be read. Close programs that may hold it, then press Check again.";
        return m;
    }
    const bool hash_ok = package.ok && m.dll_sha256 == package.dll_sha256;
    if (!hash_ok && !LooksLikeOurDll(paths.mod_dll)) {
        m.state = ModState::foreign;
        m.note = ModForeignText();
        return m;
    }
    if (!package.present) {
        m.state = ModState::dev_build;
        m.note = "Development build: there is no stranded_together\\package.json, so winhttp.dll is not checked against a release.";
        return m;
    }
    if (!package.ok) {
        m.state = ModState::mismatch;
        m.note = package.problem;
        return m;
    }
    if (!hash_ok) {
        m.state = ModState::mismatch;
        m.note = "winhttp.dll is not the one from this Stranded Together package (" + package.version +
                 "). Extract the whole zip into the game folder again; both players need the same version.";
        return m;
    }
    std::string exe_hex;
    if (!package.exe_sha256.empty() && IsFile(paths.launcher_exe) && Sha256FileHex(paths.launcher_exe, exe_hex) &&
        exe_hex != package.exe_sha256) {
        m.state = ModState::mismatch;
        m.note = "StrandedTogether.exe is not the one from this package (" + package.version +
                 "). Extract the whole zip into the game folder again.";
        return m;
    }
    if (!launcher_version.empty() && package.build_id != launcher_version) {
        m.state = ModState::mismatch;
        m.note = "The files in this folder come from different Stranded Together builds (the package is " + package.build_id +
                 ", this launcher is " + launcher_version + "). Extract the whole zip into the game folder again.";
        return m;
    }
    m.state = ModState::ok;
    return m;
}

std::string ModForeignText() {
    return "There is a winhttp.dll in the game folder that is not Stranded Together (another mod or tool uses the same file name). "
           "Stranded Together never replaces it. Move it out of the game folder yourself, extract the Stranded Together zip again, "
           "then press Check again.";
}

std::string ModDisabledText() {
    return "The co-op mod is switched off (winhttp.dll.disabled), so the game runs unmodded. Press Enable mod to switch it back on.";
}

bool SetModEnabled(Env& env, const InstancePaths& paths, const PackageInfo& package, bool enable, std::string& error) {
    if (AnyGameRunningIn(env, paths.game)) {
        error = "DEATH STRANDING is running. Quit it first; Windows keeps winhttp.dll in use while the game runs.";
        return false;
    }
    const std::wstring& from = enable ? paths.mod_dll_disabled : paths.mod_dll;
    const std::wstring& to = enable ? paths.mod_dll : paths.mod_dll_disabled;
    if (!IsFile(from)) {
        error = enable ? "There is no winhttp.dll.disabled to switch back on." : "There is no winhttp.dll to switch off.";
        return false;
    }
    std::string hex;
    const bool ours = !IsReparsePoint(from) &&
                      ((package.ok && Sha256FileHex(from, hex) && hex == package.dll_sha256) || LooksLikeOurDll(from));
    if (!ours) {
        error = enable ? "winhttp.dll.disabled is not the Stranded Together file, so it is left alone."
                       : "winhttp.dll is not the Stranded Together file (another mod or tool), so it is left alone.";
        return false;
    }
    if (PathExists(to)) {
        if (enable) {
            error = "There already is a winhttp.dll in the game folder. Move it away first; Stranded Together never overwrites it.";
            return false;
        }
        // An older winhttp.dll.disabled of ours makes way for the current one.
        if (!LooksLikeOurDll(to) || !DeleteFileChecked(to)) {
            error = "winhttp.dll.disabled already exists and could not be replaced.";
            return false;
        }
    }
    if (!MovePath(from, to, error)) {
        error = "Could not rename " + Utf8(LeafOf(from)) + ": " + error;
        return false;
    }
    return true;
}

// ---- Steam account ---------------------------------------------------------------------
std::vector<std::uint32_t> ParseLoginUsers(const std::string& vdf) {
    // "users" { "<SteamID64>" { "Key" "value" ... } ... }: a flat scan of quoted tokens with brace depth.
    struct Row {
        std::uint32_t account = 0;
        bool most_recent = false;
        std::uint64_t timestamp = 0;
        std::size_t order = 0;
    };
    std::vector<Row> rows;
    int depth = 0;
    std::string pending_key;   // the last quoted token at this depth (a key until a value or a '{' follows)
    bool have_key = false;
    Row* cur = nullptr;
    const std::size_t n = vdf.size();
    for (std::size_t i = 0; i < n; ++i) {
        const char c = vdf[i];
        if (c == '{') {
            ++depth;
            cur = nullptr;
            if (depth == 2 && have_key && pending_key.size() == 17 &&
                std::all_of(pending_key.begin(), pending_key.end(), [](char d) { return d >= '0' && d <= '9'; })) {
                const std::uint64_t id = std::strtoull(pending_key.c_str(), nullptr, 10);
                if ((id >> 32) == 0x01100001ull && (id & 0xFFFFFFFFull) != 0) {
                    rows.push_back(Row{static_cast<std::uint32_t>(id & 0xFFFFFFFFull), false, 0, rows.size()});
                    cur = &rows.back();
                }
            }
            have_key = false;
        } else if (c == '}') {
            if (depth > 0) --depth;
            cur = nullptr;
            have_key = false;
        } else if (c == '"') {
            std::string tok;
            std::size_t j = i + 1;
            for (; j < n && vdf[j] != '"'; ++j) {
                if (vdf[j] == '\\' && j + 1 < n) ++j;
                tok.push_back(vdf[j]);
            }
            i = j;   // at the closing quote (or the end)
            if (!have_key) {
                pending_key = tok;
                have_key = true;
            } else {
                if (depth == 2 && cur) {
                    std::string k = pending_key;
                    std::transform(k.begin(), k.end(), k.begin(), [](char ch) { return static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch); });
                    if (k == "mostrecent") cur->most_recent = tok == "1";
                    else if (k == "timestamp") cur->timestamp = std::strtoull(tok.c_str(), nullptr, 10);
                }
                have_key = false;
            }
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        if (a.most_recent != b.most_recent) return a.most_recent;
        if (a.timestamp != b.timestamp) return a.timestamp > b.timestamp;
        return a.order < b.order;
    });
    std::vector<std::uint32_t> out;
    for (const Row& r : rows)
        if (std::find(out.begin(), out.end(), r.account) == out.end()) out.push_back(r.account);
    return out;
}

std::vector<std::uint32_t> SteamLoginAccounts(Env& env) {
    std::wstring root;
    if (!env.RegString(false, L"Software\\Valve\\Steam", L"SteamPath", root) || root.empty()) return {};
    std::string text;
    if (!ReadTextShared(root + L"\\config\\loginusers.vdf", text, 1u << 20)) return {};
    return ParseLoginUsers(text);
}

// ---- Linux (Wine / Proton) ----
std::wstring WineUnixPath(const std::wstring& path) {
    if (path.empty() || path[0] != L'/') return {};
    std::wstring out = L"Z:" + path;
    std::replace(out.begin(), out.end(), L'/', L'\\');
    return out;
}

WineSteam DecideWineSteam(const WineSteamFacts& f) {
    WineSteam s;
    const auto has = [](const std::vector<std::uint32_t>& v, std::uint32_t a) { return std::find(v.begin(), v.end(), a) != v.end(); };
    for (const auto& [on, what] : {std::pair<bool, const char*>{f.pid_alive, "registry pid"}, {f.exe, "steam.exe"}, {f.environment, "environment"}})
        if (on) s.running_why += (s.running_why.empty() ? "" : ",") + std::string(what);
    s.running = !s.running_why.empty();
    if (!s.running) s.running_why = "no sign of Steam";
    const auto take = [&](std::uint32_t account, const char* why) {
        s.account = account;
        s.account_why = why;
        return s;
    };
    // The registry's user when nothing speaks against it (Steam can leave a placeholder there).
    if (f.registry_user && (has(f.logins, f.registry_user) || (f.logins.empty() && (f.saves.empty() || has(f.saves, f.registry_user)))))
        return take(f.registry_user, "registry");
    for (std::uint32_t a : f.logins)
        if (has(f.saves, a)) return take(a, "loginusers.vdf");
    if (f.saves.size() == 1) return take(f.saves[0], "save folder");
    if (!f.logins.empty()) return take(f.logins[0], "loginusers.vdf");
    return take(0, "not found");
}

WineSteam ReadWineSteam(Env& env) {
    WineSteamFacts f;
    std::uint32_t pid = 0;
    f.pid_alive = env.RegDword(false, L"Software\\Valve\\Steam\\ActiveProcess", L"pid", pid) && pid != 0 && env.ProcessAlive(pid);
    f.exe = env.ProcessNameRunning(L"steam.exe");
    for (const wchar_t* name : {L"SteamAppId", L"SteamGameId", L"STEAM_COMPAT_DATA_PATH", L"STEAM_COMPAT_CLIENT_INSTALL_PATH"})
        f.environment = f.environment || !env.EnvVar(name).empty();
    if (!env.RegDword(false, L"Software\\Valve\\Steam\\ActiveProcess", L"ActiveUser", f.registry_user)) f.registry_user = 0;
    f.logins = SteamLoginAccounts(env);
    if (f.logins.empty()) {   // the Linux client's own file
        const std::wstring client = WineUnixPath(env.EnvVar(L"STEAM_COMPAT_CLIENT_INSTALL_PATH"));
        std::string text;
        if (!client.empty() && ReadTextShared(client + L"\\config\\loginusers.vdf", text, 1u << 20)) f.logins = ParseLoginUsers(text);
    }
    const std::wstring root = RealSaveRoot();
    if (!root.empty())
        for (const DirEntry& e : ListDirectory(JoinPath2(root, L"DeathStrandingDC"))) {
            if (!e.directory || e.name.empty() || e.name.size() > 10 || e.name.find_first_not_of(L"0123456789") != std::wstring::npos) continue;
            const unsigned long long a = std::wcstoull(e.name.c_str(), nullptr, 10);
            if (a && a <= 0xFFFFFFFFull) f.saves.push_back(static_cast<std::uint32_t>(a));
        }
    return DecideWineSteam(f);
}

std::string WineReport(Env& env) {
    const std::string wine = env.WineVersion();
    if (wine.empty()) return {};
    const WineSteam s = ReadWineSteam(env);
    return "wine=" + wine + " steam=" + (s.running ? "passed (" : "failed (") + s.running_why + ") account=" + s.account_why;
}

std::string WineSteamNote(Env& env) {
    if (env.WineVersion().empty()) return {};
    const WineSteam s = ReadWineSteam(env);
    if (!s.running || s.account_why == "registry") return {};
    return "Linux (Wine / Proton, experimental): the launcher cannot tell whether Steam is signed in. If co-op does not connect, check that "
           "Steam is online.";
}

std::wstring WineDllOverrides(const std::wstring& existing) {
    // "name,name=mode;name=mode": every other entry stays, winhttp gets ours.
    std::wstring out;
    for (std::size_t at = 0; at < existing.size();) {
        std::size_t end = existing.find(L';', at);
        if (end == std::wstring::npos) end = existing.size();
        const std::wstring entry = existing.substr(at, end - at);
        at = end + 1;
        const std::size_t eq = entry.find(L'=');
        const std::wstring names = entry.substr(0, eq), mode = eq == std::wstring::npos ? std::wstring() : entry.substr(eq);
        std::wstring kept;
        for (std::size_t n = 0; n < names.size();) {
            std::size_t comma = names.find(L',', n);
            if (comma == std::wstring::npos) comma = names.size();
            const std::wstring name = names.substr(n, comma - n);
            n = comma + 1;
            if (name.empty() || IEquals(name, L"winhttp") || IEquals(name, L"winhttp.dll")) continue;
            kept += (kept.empty() ? L"" : L",") + name;
        }
        if (!kept.empty()) out += kept + mode + L";";
    }
    return out + L"winhttp=n,b";
}

std::uint32_t SteamActiveUser(Env& env) {
    if (!env.WineVersion().empty()) return ReadWineSteam(env).account;
    std::uint32_t v = 0;
    if (!env.RegDword(false, L"Software\\Valve\\Steam\\ActiveProcess", L"ActiveUser", v) || v == 0) return 0;   // logged out
    // Steam can leave ActiveUser stale (seen: 0x1234 with a dead pid after Steam restarted itself): trust it only when it
    // is one of this PC's Steam logins; otherwise the most recent login. No loginusers.vdf: the registry as it is.
    const std::vector<std::uint32_t> logins = SteamLoginAccounts(env);
    if (logins.empty() || std::find(logins.begin(), logins.end(), v) != logins.end()) return v;
    return logins.front();
}

std::uint64_t OwnSteamId(Env& env) {
    const std::uint32_t a = SteamActiveUser(env);
    return a ? kSteamIdBase + a : 0;
}

bool SteamClientRunning(Env& env) {
    if (!env.WineVersion().empty()) return ReadWineSteam(env).running;
    // ActiveProcess\pid can name a process that is gone while Steam runs (Steam restarted itself): any steam.exe counts too.
    std::uint32_t pid = 0;
    const bool by_pid = env.RegDword(false, L"Software\\Valve\\Steam\\ActiveProcess", L"pid", pid) && pid != 0 && env.ProcessAlive(pid);
    if (!by_pid && !env.ProcessNameRunning(L"steam.exe")) return false;
    return SteamActiveUser(env) != 0;
}

bool SteamAppRunningFlag(Env& env) {
    std::uint32_t running = 0, app = 0;
    const bool have_running = env.RegDword(false, L"Software\\Valve\\Steam\\Apps\\1850570", L"Running", running);
    const bool have_app = env.RegDword(false, L"Software\\Valve\\Steam", L"RunningAppID", app);
    return (have_running && running != 0) || (have_app && app == kSteamAppId);
}

// ---- launcher-settings.json -----------------------------------------------------------
bool ReadSettings(const InstancePaths& paths, json::Value& out) {
    json::Value v;
    if (ReadJson(paths.settings, v) && v.is_object() && v.Str("product") == "stranded-together-launcher-settings") {
        out = std::move(v);
        return true;
    }
    out = json::Value::Object();
    out["product"] = "stranded-together-launcher-settings";
    out["v"] = 1;
    return false;
}

bool SaveSettings(const InstancePaths& paths, const json::Value& settings, std::string& error) {
    if (!IsDir(paths.mod) && !CreateDirectories(paths.mod)) {
        error = "Could not create the stranded_together folder in the game folder.";
        return false;
    }
    return WriteAtomic(paths.settings, json::Dump(settings, true), true, error);
}

// ---- Collect logs -----------------------------------------------------------------------
// Round 49 (M15 G132 + M2 G13): see core_install.hpp.
std::vector<std::pair<std::string, std::wstring>> ModLogFolders(const InstancePaths& paths) {
    std::vector<std::pair<std::string, std::wstring>> out;
    out.push_back({"mod", paths.mod});
    for (const wchar_t* who : {L"host", L"guest", L"split-guest"}) {
        const std::wstring dir = JoinPath2(JoinPath2(paths.mod, L"instances"), who);
        if (IsDir(dir) && !IsReparsePoint(dir)) out.push_back({"instances/" + Utf8(who), dir});
    }
    return out;
}

namespace {
std::int64_t NewestSessionMs(const std::wstring& dir, std::string* role) {
    std::int64_t best = 0;
    for (const wchar_t* n : {L"session.ini", L"session.last.ini"}) {
        const std::wstring p = JoinPath2(dir, n);
        if (!IsFile(p)) continue;
        const std::int64_t t = WriteTimeMs(p);
        if (t <= best) continue;
        best = t;
        if (role) {
            std::string text;
            ReadTextShared(p, text, 256u << 10);
            role->clear();
            bool split = false;
            for (const std::string& line : SplitLines(text)) {
                const std::string l = Trim(line);
                if (StartsWith(l, "role=")) *role = Trim(l.substr(5));
                if (StartsWith(l, "split_player=")) split = true;
            }
            if (split) *role = "split";   // player 1 of split screen: his partner's logs are in instances\split-guest
        }
    }
    return best;
}

bool IsTestDumpW(const std::wstring& name) { return logrules::IsTestDumpName(Utf8(name)); }
bool IsDumpW(const std::wstring& name) { return logrules::IsDumpName(Utf8(name)); }

std::string LowerExt(const std::wstring& name) {
    const std::size_t dot = name.rfind(L'.');
    return dot == std::wstring::npos ? std::string() : LowerAscii(Utf8(name.substr(dot)));
}

// "GPU name" of the primary display adapter, "unknown" when none is reported.
// summary.txt: a steam.exe process (the registry's ActiveProcess pid can be stale)
bool SteamExeRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe)) found = _wcsicmp(pe.szExeFile, L"steam.exe") == 0;
    CloseHandle(snap);
    return found;
}

std::string PrimaryGpu() {
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &dd, 0); ++i) {
        if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) return Utf8(dd.DeviceString);
        dd.cb = sizeof(dd);
    }
    return "unknown";
}

// The newest "[session] peer ..." lines of a mod log (the partner's build and caps), at most 6.
std::string PeerLines(const std::string& log) {
    std::vector<std::string> found;
    for (const std::string& line : SplitLines(log))
        if (line.find("[session] peer:") != std::string::npos) found.push_back(line);
    std::string out;
    const std::size_t from = found.size() > 6 ? found.size() - 6 : 0;
    for (std::size_t i = from; i < found.size(); ++i) out += "  " + found[i] + "\n";
    return out;
}
}  // namespace

std::string LogsRole(const InstancePaths& paths) {
    std::string main_role, guest_role;
    const std::int64_t main_ms = NewestSessionMs(paths.mod, &main_role);
    const std::int64_t local_ms = std::max(NewestSessionMs(JoinPath2(paths.mod, L"instances\\host"), nullptr),
                                           NewestSessionMs(JoinPath2(paths.mod, L"instances\\guest"), &guest_role));
    if (local_ms > main_ms) return "local";
    if (main_role == "host" || main_role == "split") return main_role;
    if (main_role == "guest" || main_role == "join") return "guest";
    if (main_ms) return main_role.empty() ? std::string("none") : LowerAscii(main_role) == "echo" || LowerAscii(main_role) == "solo" ? "solo" : "none";
    return "none";
}

std::vector<std::string> WindowsUserWords() {
    std::vector<std::string> out;
    wchar_t buf[512] = {};
    DWORD n = GetEnvironmentVariableW(L"USERNAME", buf, 512);
    if (n > 0 && n < 512) out.push_back(Utf8(std::wstring(buf, n)));
    n = GetEnvironmentVariableW(L"USERPROFILE", buf, 512);
    if (n > 0 && n < 512) {
        const std::string leaf = Utf8(LeafOf(std::wstring(buf, n)));
        if (!leaf.empty() && (out.empty() || !IEqualsAscii(out[0], leaf))) out.push_back(leaf);
    }
    return out;
}

CrashEvidence FindCrashEvidence(const InstancePaths& paths) {
    CrashEvidence ev;
    for (const auto& folder : ModLogFolders(paths)) {
        for (const DirEntry& e : ListDirectory(JoinPath2(folder.second, Wide(logrules::kCrashDir)))) {
            // (an empty dump: a writer the process end cut off, older builds; not a crash the user saw)
            if (e.directory || !IsDumpW(e.name) || IsTestDumpW(e.name) || e.size == 0 || e.write_ms <= ev.newest_ms) continue;
            ev.newest_ms = e.write_ms;
            ev.what = "a crash dump of the game with the mod (" + Utf8(e.name) + ")";
        }
    }
    if (IsFile(paths.crash_report)) {
        const std::int64_t t = WriteTimeMs(paths.crash_report);
        if (t > ev.newest_ms) {
            ev.newest_ms = t;
            ev.what = "the game's crash report (error.txt)";
        }
    }
    return ev;
}

bool CollectLogs(Env& env, const InstancePaths& paths, const CollectOptions& options, CollectResult& result, std::string& error) {
    result = CollectResult{};
    std::wstring out_dir = options.out_dir;
    std::string where = "folder";
    if (out_dir.empty()) {
        out_dir = env.DesktopDir();
        where = "Desktop";
        if (out_dir.empty() || !IsDir(out_dir)) {
            out_dir = env.DocumentsDir();
            where = "Documents";
        }
    }
    if (out_dir.empty() || !IsDir(out_dir)) {
        error = "Neither your Desktop nor your Documents folder was found.";
        return false;
    }
    const std::string role = options.role.empty() ? LogsRole(paths) : options.role;
    const Civil now = env.LocalTime(env.NowMs());
    const std::string stamp = FormatStamp(now);
    const std::string folder = std::string(kLogsZipPrefix) + role + "-" + stamp;
    const std::vector<std::string> words = options.private_words.empty() ? WindowsUserWords() : options.private_words;
    auto clean = [&](const std::string& text) { return RedactWords(Redact(text), words); };

    ZipWriter zip;
    std::uint16_t dos_time = 0, dos_date = 0;
    ToDosDateTime(now.year, now.month, now.day, now.hour, now.minute, now.second, dos_time, dos_date);
    zip.SetTimestamp(dos_time, dos_date);
    auto add = [&](const std::string& name, const void* data, std::size_t size) {
        std::string e;
        if (zip.AddFile(folder + "/" + name, data, size, e)) result.entries.push_back(folder + "/" + name);
    };
    auto add_text = [&](const std::string& name, const std::string& text) {
        const std::string c = clean(text);
        add(name, c.data(), c.size());
    };
    // A text file (its tail): redacted into the zip, or named in `missing`. Never the side seats' pose cache.
    auto add_file = [&](const std::string& name, const std::wstring& path, std::uint64_t max, bool expected) {
        if (path.find(L"mule_ride_lib") != std::wstring::npos) return false;
        if (!IsFile(path) || IsReparsePoint(path)) {
            if (expected) result.missing.push_back(name);
            return false;
        }
        add_text(name, ReadTail(path, max));
        return true;
    };

    std::string peers;   // each folder's "[session] peer" lines (the partner's build and caps) for the summary
    std::vector<std::pair<std::string, DirEntry>> dumps;   // (zip folder, entry)
    std::vector<std::pair<std::string, std::wstring>> dump_paths;
    for (const auto& f : ModLogFolders(paths)) {
        const bool main = f.first == "mod";
        for (int k = 0; k <= logrules::kKeepPrevious; ++k) {
            const std::wstring p = JoinPath2(f.second, logrules::LogNameW(k));
            if (add_file(f.first + "/" + logrules::LogName(k), p, k == 0 ? 8u << 20 : 4u << 20, k == 0) && k == 0) {
                const std::string lines = PeerLines(ReadTail(p, 8u << 20));
                if (!lines.empty()) peers += "  " + f.first + ":\n" + lines;
            }
        }
        add_file(f.first + "/session.ini", JoinPath2(f.second, L"session.ini"), 256u << 10, false);
        add_file(f.first + "/session.last.ini", JoinPath2(f.second, L"session.last.ini"), 256u << 10, main);
        add_file(f.first + "/link-status.json", JoinPath2(f.second, L"link-status.json"), 1u << 20, main);
        for (const wchar_t* n : {L"sandbox-refused.txt", L"sandbox-active.txt"}) add_file(f.first + "/" + Utf8(n), JoinPath2(f.second, n), 64u << 10, false);
        if (main) {
            add_file("mod/session-record.json", paths.record, 1u << 20, false);
            add_file("mod/package.json", paths.package_json, 64u << 10, true);
            add_file("mod/launcher-settings.json", paths.settings, 256u << 10, false);
            add_file("mod/join-request.txt", JoinPath2(paths.mod, Wide(kJoinRequestFile)), 16u << 10, false);
            add_file("mod/launcher.log", paths.launcher_log, 2u << 20, true);
            add_file("mod/launcher.old.log", paths.launcher_old_log, 2u << 20, false);
        }
        // the mod's minidumps: their notes always, the dumps listed (packed below only when asked)
        const std::wstring crash = JoinPath2(f.second, Wide(logrules::kCrashDir));
        for (const DirEntry& e : ListDirectory(crash)) {
            if (e.directory || e.reparse) continue;
            const std::string n = Utf8(e.name);
            if (LowerExt(e.name) == ".txt" && StartsWith(n, "crash-")) add_file(f.first + "/crash/" + n, JoinPath2(crash, e.name), 64u << 10, false);
            else if (IsDumpW(e.name)) dumps.push_back({f.first + "/crash", e}), dump_paths.push_back({f.first + "/crash/" + n, JoinPath2(crash, e.name)});
        }
    }
    // the game's own files
    add_file("game/error.txt", paths.crash_report, 1u << 20, false);
    add_file("game/settings.cfg", JoinPath2(paths.game, L"settings.cfg"), 256u << 10, false);
    for (const DirEntry& e : ListDirectory(paths.game))
        if (!e.directory && !e.reparse && LowerExt(e.name) == ".dmp")
            dumps.push_back({"game", e}), dump_paths.push_back({"game/" + Utf8(e.name), JoinPath2(paths.game, e.name)});
    for (const auto& d : dumps) result.dumps.push_back(d.first + "/" + Utf8(d.second.name) + " (" + Decimal((d.second.size + 1023) / 1024) + " KB)");
    if (options.include_dumps) {
        // the newest 3, at most 256 MB in all (stored as they are: binary, not redacted)
        std::vector<std::size_t> order(dumps.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return dumps[a].second.write_ms > dumps[b].second.write_ms; });
        std::uint64_t total = 0;
        for (std::size_t k = 0; k < order.size() && k < 3; ++k) {
            const auto& dp = dump_paths[order[k]];
            Bytes data;
            std::string e;
            if (!ReadFileShared(dp.second, data, 256ull << 20, e) || total + data.size() > (256ull << 20)) continue;
            total += data.size();
            add(dp.first, data.data(), data.size());
            result.dumps_packed = true;
        }
    }

    // manifest.txt: the installed mod files against package.json, and the game's two checked files
    std::string manifest = "Installed files (size, SHA-256, package.json's SHA-256, match)\n";
    json::Value pkg;
    std::string pkg_text;
    const bool have_pkg = IsFile(paths.package_json) && ReadTextShared(paths.package_json, pkg_text, 1u << 20) && json::Parse(pkg_text, pkg) && pkg.is_object();
    manifest += "package.json: " + std::string(have_pkg ? "version " + pkg.Str("version") + " build " + pkg.Str("build_id") : "absent or unreadable") + "\n";
    auto expected_sha = [&](const std::string& rel) -> std::string {
        if (!have_pkg) return {};
        const json::Value* files = pkg.Find("files");
        if (!files || !files->is_array()) return {};
        for (const json::Value& f : files->Elements())
            if (f.is_object() && IEqualsAscii(f.Str("path"), rel)) return UpperAscii(f.Str("sha256"));
        return {};
    };
    auto manifest_row = [&](const std::string& rel, const std::wstring& path, const std::string& want) {
        if (!IsFile(path)) {
            manifest += rel + ": absent\n";
            return;
        }
        std::string hex;
        std::uint64_t size = 0;
        if (!Sha256FileHex(path, hex, &size)) {
            manifest += rel + ": unreadable\n";
            return;
        }
        manifest += rel + ": " + Decimal(size) + " bytes, " + hex + ", expected " + (want.empty() ? std::string("-") : want) + ", " +
                    (want.empty() ? "not listed" : want == hex ? "matches" : "DIFFERS") + "\n";
    };
    manifest_row("winhttp.dll", paths.mod_dll, expected_sha("winhttp.dll"));
    manifest_row("winhttp.dll.disabled", paths.mod_dll_disabled, expected_sha("winhttp.dll"));
    manifest_row("StrandedTogether.exe", paths.launcher_exe, expected_sha("StrandedTogether.exe"));
    for (const DirEntry& e : ListDirectory(paths.mod)) {
        if (e.directory || e.reparse) continue;
        const std::string rel = "stranded_together/" + Utf8(e.name);
        const std::string want = expected_sha(rel);
        if (!want.empty() || rel == "stranded_together/package.json") manifest_row(rel, JoinPath2(paths.mod, e.name), want);
    }
    if (have_pkg)
        if (const json::Value* files = pkg.Find("files"))
            for (const json::Value& f : files->Elements())
                if (f.is_object() && !IsFile(JoinPath2(paths.game, Wide(f.Str("path"))))) manifest += f.Str("path") + ": MISSING (listed in package.json)\n";
    manifest_row("ds.exe", paths.exe, kExeSha256);
    manifest_row("steam_api64.dll", paths.steam_api, kSteamApiSha256);
    add_text("manifest.txt", manifest);

    // saves.txt: the sandboxes' save lists, names and sizes only
    std::string saves = "The launcher's test and guest save copies (stranded_together\\sandbox): names and sizes only, no save is collected.\n";
    std::size_t listed = 0;
    std::function<void(const std::wstring&, const std::string&, int)> walk = [&](const std::wstring& dir, const std::string& rel, int depth) {
        for (const DirEntry& e : ListDirectory(dir)) {
            if (listed >= 2000) return;
            if (e.reparse) continue;
            const std::string r = rel + Utf8(e.name);
            if (e.directory) {
                if (depth < 8) walk(JoinPath2(dir, e.name), r + "/", depth + 1);
            } else {
                saves += "  " + r + "  " + Decimal(e.size) + "\n";
                ++listed;
            }
        }
    };
    walk(JoinPath2(paths.mod, L"sandbox"), "sandbox/", 0);
    if (!listed) saves += "  (none)\n";
    add_text("saves.txt", saves);

    // summary.txt last: it names everything above
    std::string summary = "Stranded Together logs (" + role + ", " + stamp + ")\n";
    summary += options.summary;
    if (!options.summary.empty() && options.summary.back() != '\n') summary += "\n";
    summary += "Windows " + env.OsVersion() + "\n";
    summary += "GPU " + PrimaryGpu() + "\n";
    summary += std::string("Steam running ") + (SteamExeRunning() ? "yes" : "no") + " (steam.exe), signed in per the registry " +
               (SteamClientRunning(env) ? "yes" : "no") + "\n";
    if (const std::string wine = WineReport(env); !wine.empty()) summary += wine + " (under Wine \"signed in\" above means: taken as running)\n";
    const PackageInfo package = ReadPackage(paths);
    summary += "package " + (package.present ? (package.ok ? package.version + " (" + package.build_id + ")" : "damaged: " + package.problem) : std::string("none")) + "\n";
    const CrashEvidence ev = FindCrashEvidence(paths);
    if (ev.newest_ms) {
        const Civil c = env.LocalTime(ev.newest_ms);
        summary += "newest crash evidence: " + ev.what + ", " + FormatStamp(c) + "\n";
    }
    summary += peers.empty() ? "partner: no '[session] peer' line in the mod logs\n" : "partner (the mod logs' '[session] peer' lines):\n" + peers;
    summary += "minidumps found: " + Decimal(dumps.size()) + (dumps.empty() ? "" : options.include_dumps ? " (the newest packed: they may contain identifiers)" : " (listed only: tick 'Include crash dumps' to send them)") + "\n";
    for (const std::string& d : result.dumps) summary += "  " + d + "\n";
    summary += "included (" + Decimal(result.entries.size() + 1) + "):\n";
    for (const std::string& e : result.entries) summary += "  " + e.substr(folder.size() + 1) + "\n";
    summary += "  summary.txt\nmissing (" + Decimal(result.missing.size()) + "):\n";
    for (const std::string& m : result.missing) summary += "  " + m + "\n";
    add_text("summary.txt", summary);

    std::vector<std::uint8_t> bytes;
    if (!zip.Finish(bytes, error)) return false;
    const std::wstring path = UniquePath(JoinPath2(out_dir, Wide(folder)), L".zip");
    if (!WriteAtomic(path, bytes.data(), bytes.size(), false, error)) return false;
    result.path = Utf8(path);
    (void)where;
    return true;
}

}  // namespace st::core
