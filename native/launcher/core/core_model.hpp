// Stranded Together launcher core: the real LauncherModel and the windowless
// entries (--watch, --write-session, --end-session, the core self-test).
// A slim rewrite of Diamond Dogs Together's core_model on the same patterns.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core_env.hpp"
#include "core_json.hpp"
#include "core_text.hpp"
#include "core_update.hpp"
#include "launcher_model.hpp"

namespace st::core {

// The update's seams (tests): the HTTP client (null = System32's WinHTTP), the
// restart into the new launcher (null = StartSuccessor of <game>\StrandedTogether.exe)
// and whether update jobs run inline instead of on their own thread.
struct UpdateSeams {
    std::shared_ptr<HttpClient> http;
    std::function<bool(const std::wstring& exe, const std::vector<std::wstring>& args, std::string& error)> relaunch;
    bool synchronous = false;
};

std::unique_ptr<LauncherModel> MakeRealModelWithEnv(const std::wstring& exe_dir, std::shared_ptr<Env> env, const ModelStart& start = {},
                                                    UpdateSeams seams = {});

// The Debug page's options: clamped to what session.ini (and the mod) accept,
// kept in launcher-settings.json under "debug", copied into every session.ini
// (with one_shot=1).
DebugOptions ClampDebugOptions(DebugOptions options);
DebugOptions DebugOptionsFromSettings(const json::Value& settings);
void DebugOptionsToSettings(const DebugOptions& options, json::Value& settings);
void ApplyDebugOptions(const DebugOptions& options, SessionIni& ini);

// ---- The Fun modes (native/mod/fun_table.hpp is the one list of modes, options and ranges) ----
// Only known keys, options in their range and on a step (one at its default is dropped), of two modes that exclude each other the
// one earlier in the table.
FunSettings NormalizeFun(const FunSettings& settings);
// launcher-settings.json "fun": {"tether":{"on":true,"length":6}}, only modes that are on or have a changed option; no "fun" at all
// when there is none.
FunSettings FunFromSettings(const json::Value& settings);
void FunToSettings(const FunSettings& fun, json::Value& settings);
// SessionIni::fun of a host with this many players: every mode that is on and goes with them, with all its options (the log then
// says what was played). Empty when nothing is on.
std::map<std::string, int> FunIni(const FunSettings& settings, int players);
int FunMask(const std::map<std::string, int>& ini);   // the modes in such a map as bits (SessionIni::fun_expected)
// fun_expected of an online guest: every mode. Her launcher does not know the host's choice, and what a mode needs is hooked best
// while her game starts. Until his rule comes the hooks only pass the game's own calls on.
extern const int kOnlineGuestFun;
// The Fun page's switch: `mode_key` on or off. Switching one on switches the modes off that cannot be on with it; their titles.
FunSettings SwitchFun(const FunSettings& settings, const std::string& mode_key, bool on, std::vector<std::string>* switched_off = nullptr);
// The titles of the modes that are on: with `fits` the ones that go with this many players, without it the ones that do not.
std::vector<std::string> FunTitles(const FunSettings& settings, int players, bool fits = true);

// launcher-settings.json "character_defaults": 2 since Fragile (porter suit) is the guest's default
// character. A stored guest pick ("my_character", "test_save"."guest_character") from before it
// that is empty or "sam" (the old default) reads as kGuestCharacter; any other pick is kept
// (CharacterPickOrDefault) and counts when it is Sam or Fragile (porter suit), or with the Debug
// option "Allow other characters". The host's picks ("host_character", "test_save"."host_character")
// are newer and need no migration (default kHostCharacter).
inline constexpr int kCharacterDefaults = 2;
std::string GuestPickFromSettings(const json::Value& settings, const std::string& stored);

// The local two-player test's two session.ini (Debug > Test saves > Local test; docs/launcher.md): one place for the
// launcher (start_local_test) and the testenv (--write-session local-test, Start-TestRun.ps1 -LauncherIni), so a hidden
// run plays exactly what the button writes. The host game (the host's character, left, keyboard + mouse) on sandbox
// local-host, the guest game (the guest's character, right, pads) on sandbox local-guest; loopback UDP between them; the Debug page's options.
// With options.host_save (default on) both carry host_save=1: the host-held save session (the guest's waiting screen,
// the save transfer) and on it the shared vehicles, riding together and vehicle hits (docs/coop-session.md). Its guest
// folder is then prepared like coop-guest (SeedSessionGuest(local-guest)); the host plays its test-save copy, never the
// real saves, so no host backup is made.
struct LocalTestChoices {
    std::string name;              // the player name ("" = none)
    std::string host_character;    // the stored host pick (PickCharacter(.., kHostCharacter): any offered key, else Sam)
    std::string guest_character;   // the stored guest pick (PickCharacter(.., kGuestCharacter): any offered key, else Fragile)
    bool host_pad = false;         // "Pads on the host too"
    int fps = 60;                  // "Frame rate" (v0.23): 30, 60 (default), 120 or 0 = the game's maximum (LocalTestFps)
    std::string secret;            // "" = a new one
    std::string textures_dir;      // Fragile's textures folder for both games (session.ini textures_dir; "" = none)
    std::string boots_look;        // her boots: "own" / "prop" (session.ini boots_look; "" = not written)
    std::string room_outfit;       // Fragile in the private room: "black" / "suit" (session.ini room_outfit; "" = not written)
    bool textures_defaults = true; // ready-made colours (session.ini textures_defaults=0 when off)
    // More than two players, stage 0: "A second guest" (a third game on sandbox local-guest2, UDP port 27557,
    // instance_number=3; the host gets max_players=3). Link and presence only (docs/coop-session.md).
    bool second_guest = false;
    // The Fun page's choices: the host's fun_ keys, and fun_expected for the guests on this PC.
    FunSettings fun;
};
// The Local test's frame rate choice: 30, 60, 120 or 0 (uncapped: the game's own maximum, 240); anything else -> 60.
constexpr int kLocalTestFpsDefault = 60;
int LocalTestFps(int stored);
// That choice as the game's settings.cfg "fps" / "limit_fps" (0 -> 240: the game turns 0 into 15) and as session.ini
// frame_cap (the mod's own wait, a safety net under the game's limit; 0 = off for the maximum).
unsigned LocalTestGameFps(int choice);
int LocalTestFrameCap(int choice);
void MakeLocalTestInis(const DebugOptions& options, const LocalTestChoices& choices, SessionIni& host, SessionIni& guest);
// With choices.second_guest: guest2 is the third game's file (else guest2 is a copy of guest, unused).
void MakeLocalTestInis(const DebugOptions& options, const LocalTestChoices& choices, SessionIni& host, SessionIni& guest, SessionIni& guest2);
// Developer / testenv: the two files MakeLocalTestInis + MakeSessionIniText give, written as <out_dir>\host.ini and
// <out_dir>\guest.ini, with the Debug page's options and test-save picks read (read only) from the game folder's
// launcher-settings.json (defaults when there is none). Writes nothing in the game folder. second_guest (the command
// line's --second-guest, never the stored card option, so two-game runs stay two-game): guest2.ini too, host max_players=3.
int RunWriteLocalTestIni(const std::wstring& game_dir, const std::wstring& out_dir, std::string& report, bool second_guest = false);

// --watch <session_id> from the exe's folder.
int RunWatch(const std::wstring& game_dir, const std::string& session_id);

// Developer only: write session.ini exactly as Host / Join / Solo test do,
// without the helper, Steam or the clipboard. `report` gets key=value lines.
struct WriteSessionRequest {
    std::string role;          // host | join | echo | solo
    std::string code;          // join: the host's code
    std::string transport;     // "" (steam) | steam | udp
    std::string udp_peer;
    int udp_port_local = 0;    // 0 = the default
    int udp_port_peer = 0;
};
int RunWriteSession(const std::wstring& game_dir, const WriteSessionRequest& request, std::string& report);
// Developer / testenv: the two files Play > Split screen would write now, from the stored settings, as <out_dir>\host.ini and
// guest.ini, with the two graphics files as host-settings.cfg and guest-settings.cfg. Writes nothing in the game folder.
int RunWriteSplitIni(const std::wstring& game_dir, const std::wstring& out_dir, std::string& report);
int RunEndSession(const std::wstring& game_dir, std::string& report);

// The core's part of --selftest: pure checks (join code, session.ini, status
// view, Steam library parsing) plus a read-only report on the folder the exe
// runs from. Never writes anything. 0 = the pure checks passed (a folder
// that is not a game folder is reported, not failed).
int RunSelfTest(const std::wstring& exe_dir, std::string& report);

}  // namespace st::core
