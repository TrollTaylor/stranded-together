// Stranded Together launcher core: the install gate, the Steam account, the
// launcher settings and Collect logs. Slimmed from Diamond Dogs Together's
// core_install: there is no setup step any more (no save backup, no runtime
// archive); the player extracts the release zip into the game folder and the
// launcher checks what it finds there.
//
// Gate:
//  - ds.exe next to the launcher (else the wrong-folder page);
//  - ds.exe / steam_api64.dll SHA-256 equal to the tested build: a mismatch
//    is a warning ("untested game version"), never a block;
//  - winhttp.dll (the mod) in the game folder and ours (CheckMod): its SHA-256
//    against stranded_together\package.json (a mismatch is a warning; without
//    package.json it is a development build); missing, switched off or another
//    program's winhttp.dll: co-op cannot start (a foreign one is never touched);
//  - Steam running with a logged-in user: Host and Steam joins need it.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "core_env.hpp"
#include "core_json.hpp"
#include "core_paths.hpp"
#include "launcher_model.hpp"

namespace st::core {

// The DEATH STRANDING DIRECTOR'S CUT build the mod was made for (Steam build 13300582).
inline constexpr char kExeSha256[] = "9D5306D7EB2F5D3135C63ACCC3E74B8F9B029F9D76112A6AAE4A38FDBB4EDD2B";
inline constexpr char kSteamApiSha256[] = "F1EB582E607A1E43CDB1654BFB7CB29AD46F6728B3FB89A14F7727E0E8DAAB69";

struct GateResult {
    bool game_found = false;        // ds.exe exists
    bool exe_known = false;         // its SHA-256 is the tested one
    bool exe_hashed = false;        // the hash could be computed
    bool steam_api_known = false;
    bool mod_present = false;       // winhttp.dll exists (and is not a link)
    std::string path_problem;       // GamePathProblem, "" when fine
};
// Hashes ds.exe and steam_api64.dll; the result is cached in the settings by
// size and last-write time (ds.exe is 86 MB).
GateResult CheckGate(Env& env, const InstancePaths& paths, json::Value& settings);
// The sentence for a missing mod (how to install it).
std::string ModMissingText();
std::string UntestedVersionText(const GateResult& gate);   // "" when both hashes match

// ---- package.json and winhttp.dll ----------------------------------------------------
// stranded_together\package.json, written by tools/package.ps1 into the release zip:
//   {"product":"stranded-together-package","v":1,"version":"0.1.0","build_id":"0.1.0+abc1234",
//    "built_utc":"...","source_commit":"<40 hex>"|null,"source_dirty":false,
//    "files":[{"path":"winhttp.dll","sha256":"<64 hex>","size":n},
//             {"path":"StrandedTogether.exe","sha256":"<64 hex>","size":n}, ...]}
inline constexpr char kPackageProduct[] = "stranded-together-package";
struct PackageInfo {
    bool present = false;        // the file exists
    bool ok = false;             // it parses, is ours and names exactly one winhttp.dll hash
    std::string problem;         // present && !ok: why
    std::string version, build_id, source_commit;
    std::string dll_sha256;      // upper case
    std::string exe_sha256;      // upper case, "" when not listed
};
PackageInfo ReadPackage(const InstancePaths& paths);
PackageInfo ParsePackageText(const std::string& text);
// The file is a PE image that forwards winhttp's exports to System32 through
// \.\GLOBALROOT\SystemRoot\System32\winhttp.dll (the Stranded Together proxy)
// and names its stranded_together folder. Another mod's or loader's winhttp.dll does not.
bool LooksLikeOurDll(const std::wstring& path);
bool LooksLikeOurDllBytes(const std::string& bytes);
struct ModCheck {
    ModState state = ModState::missing;
    std::string note;            // the player's sentence for mismatch / foreign / disabled / dev_build
    std::string dll_sha256;
};
// `launcher_version` is this program's build id: a package of another build is a mismatch.
ModCheck CheckMod(const InstancePaths& paths, const PackageInfo& package, const std::string& launcher_version);
// The sentences for the Play page's not-ready card.
std::string ModForeignText();
std::string ModDisabledText();
// Debug > Disable / Enable mod: renames winhttp.dll <-> winhttp.dll.disabled. Only
// our own DLL is ever moved, never while ds.exe runs from the folder, and never
// over an existing file.
bool SetModEnabled(Env& env, const InstancePaths& paths, const PackageInfo& package, bool enable, std::string& error);

// ---- Steam account ----------------------------------------------------------------
// The accounts of <SteamPath>\config\loginusers.vdf (32-bit account ids of individual SteamID64 keys), the most recent
// first ("MostRecent" "1", then the newest "timestamp"/"Timestamp"). Pure: `vdf` is the file's text.
std::vector<std::uint32_t> ParseLoginUsers(const std::string& vdf);
std::vector<std::uint32_t> SteamLoginAccounts(Env& env);
// The logged-in account, 0 = none. HKCU\Software\Valve\Steam\ActiveProcess\ActiveUser, checked against loginusers.vdf:
// Steam can leave ActiveProcess stale (a dead pid, a placeholder ActiveUser such as 0x1234 after it restarts itself), so a
// nonzero ActiveUser that is not one of this PC's Steam logins is replaced by the most recent login. 0 stays 0 (logged out).
std::uint32_t SteamActiveUser(Env& env);
std::uint64_t OwnSteamId(Env& env);        // 0 when nobody is logged in
// Steam's client process runs (ActiveProcess\pid alive, or any steam.exe: that pid can be stale) and a user is logged in.
bool SteamClientRunning(Env& env);
// ---- Linux (Wine / Proton) -------------------------------------------------------------------
// Under Proton steam.exe is a stub and HKCU\...\ActiveProcess is partly unset or says ActiveUser 0 while the real client is signed
// in. There a missing sign-in means "cannot tell": Steam counts as running when there is any sign of it, and the account (the save
// folders and the join code need it) has fallbacks. SteamClientRunning and SteamActiveUser use this when Env::WineVersion is set;
// on Windows nothing of it is looked at.
struct WineSteamFacts {
    bool pid_alive = false;             // ActiveProcess\pid is a running process
    bool exe = false;                   // a steam.exe process
    bool environment = false;           // SteamAppId, SteamGameId or STEAM_COMPAT_*: started by Steam / Proton
    std::uint32_t registry_user = 0;    // ActiveProcess\ActiveUser
    std::vector<std::uint32_t> logins;  // loginusers.vdf, the most recent first
    std::vector<std::uint32_t> saves;   // the account folders under KojimaProductions\DeathStrandingDC
};
struct WineSteam {
    bool running = false;
    std::uint32_t account = 0;          // 0: none found
    std::string running_why;            // "steam.exe,environment" / "no sign of Steam"
    std::string account_why;            // "registry", "loginusers.vdf", "save folder", "not found"
};
WineSteam DecideWineSteam(const WineSteamFacts& facts);   // pure
WineSteam ReadWineSteam(Env& env);
// "" on Windows. Else the lines for launcher.log and summary.txt: "wine=<version>" and why each check passed (no account number).
std::string WineReport(Env& env);
// The warning on the pages: Wine, Steam taken as running, and the registry does not say who is signed in. "" else.
std::string WineSteamNote(Env& env);
// WINEDLLOVERRIDES for a game started from here: what was set, with winhttp (the mod) taken from the game folder first. Pure.
std::wstring WineDllOverrides(const std::wstring& existing);
// A Linux path as Wine sees it (drive Z: is /); "" for anything else. Pure.
std::wstring WineUnixPath(const std::wstring& path);

// Steam's own "app running" flag for DEATH STRANDING (HKCU\...\Apps\1850570\Running).
bool SteamAppRunningFlag(Env& env);

// ---- launcher-settings.json -----------------------------------------------------------
bool ReadSettings(const InstancePaths& paths, json::Value& out);    // an object, empty when absent or invalid
bool SaveSettings(const InstancePaths& paths, const json::Value& settings, std::string& error);

// ---- Collect logs -----------------------------------------------------------------------
// Round 49 (M15 G132 + M2 G13), Diamond Dogs Together's Collect-Logs for this mod. One zip,
// stranded-together-logs-<host|guest|local|none>-<yyyyMMdd-HHmmss>.zip on the Desktop (Documents when there is no Desktop;
// out_dir overrides both), with one folder inside:
//   mod/        the mod log and its rotated ones (.prev, .prev2, .prev3), session.ini, session.last.ini, link-status.json,
//               session-record.json, package.json, launcher-settings.json, join-request.txt, sandbox-*.txt, launcher.log
//               and launcher.old.log
//   instances/host/, instances/guest/   the same for the Local test's two games (when their folders exist)
//   crash/      the mod's minidump notes (crash-*.txt); the dumps themselves (crash-*.dmp, the game's own *.dmp) only with
//               include_dumps (they hold the game's memory: identifiers may be in them)
//   game/       the game's error.txt (its crash report) and settings.cfg
//   manifest.txt   every installed mod file and the game's ds.exe / steam_api64.dll: size, SHA-256, package.json's value
//   saves.txt      the guest sandbox's save list (names and sizes only, never a save)
//   summary.txt    role, versions, Windows, GPU, Steam running, the partner's build from the mod log, included / missing files
// Every text is redacted (Redact: SteamIDs, join codes, secrets, public addresses, e-mail addresses, X:\Users\<name>; then
// RedactWords with the Windows user name). Never collected: the side seats' pose cache (mule_ride_lib), saves, anything else.
inline constexpr char kLogsZipPrefix[] = "stranded-together-logs-";
struct CollectOptions {
    std::string role;                     // host | guest | local | none ("" = LogsRole(paths))
    bool include_dumps = false;           // pack the minidumps themselves (default off)
    std::wstring out_dir;                 // "" = Desktop, else Documents
    std::string summary;                  // the caller's lines for summary.txt (the launcher's state)
    std::vector<std::string> private_words;   // empty = WindowsUserWords()
};
struct CollectResult {
    std::string path;                     // the zip
    std::vector<std::string> entries;     // its entries, in order
    std::vector<std::string> missing;     // expected files that were not there
    std::vector<std::string> dumps;       // minidumps found ("instances/guest/crash/crash-....dmp (2048 KB)"), packed or not
    bool dumps_packed = false;
};
bool CollectLogs(Env& env, const InstancePaths& paths, const CollectOptions& options, CollectResult& result, std::string& error);
// host | guest | local | none from the session files: the newest of session.ini / session.last.ini in the mod folder and the
// Local test's instances (an instance newer than the main one: local).
std::string LogsRole(const InstancePaths& paths);
// The mod folders a game of this folder logs into: <mod> ("mod") and the Local test's instances\host and instances\guest
// ("instances/host", "instances/guest") that exist.
std::vector<std::pair<std::string, std::wstring>> ModLogFolders(const InstancePaths& paths);
// The Windows user name and the profile folder's name (Collect logs replaces them with <user>).
std::vector<std::string> WindowsUserWords();
// The newest crash evidence: the mod's minidumps (not test dumps) in every mod folder's crash\ and the game's error.txt.
struct CrashEvidence {
    std::int64_t newest_ms = 0;           // 0: none
    std::string what;                     // "the game's crash report (error.txt)" / "a crash dump of the mod (crash-....dmp)"
};
CrashEvidence FindCrashEvidence(const InstancePaths& paths);

}  // namespace st::core
