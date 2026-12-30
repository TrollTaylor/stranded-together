#pragma once
// Stranded Together launcher: the model behind the GUI shell. Adapted from
// Diamond Dogs Together's LauncherModel, trimmed: no setup steps, HUD or saves;
// added the install checks, the transport (Steam or LAN/UDP), the solo echo
// test and the character choice (the real partner body). The update
// check and self-update from GitHub Releases are DDT's (core/core_update.hpp).
//
// Every string is UTF-8 and player-facing. Threading: the GUI calls every
// member from its one UI thread; tick() runs every frame (at least once a
// second, about 4 Hz while a game runs).
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "split_view.hpp"

namespace st {

// solo: the debug tools only (in-game debug menu, logging), no partner and no network.
enum class Role { host, join, echo, solo };
enum class Transport { steam, udp };
// not_in_game_folder: no ds.exe next to the launcher (a full-window message).
// error: co-op cannot start here (the mod is missing, a folder problem).
enum class Phase { not_in_game_folder, error, ready, launching, in_game, after_game };

// What winhttp.dll in the game folder is.
//  ok         its SHA-256 is the one stranded_together\package.json names (a release install)
//  dev_build  ours (the Stranded Together proxy), but there is no package.json (a developer deploy)
//  mismatch   ours, but not the package's file (or the package is damaged / of another version): a warning
//  foreign    another program's winhttp.dll (another mod, a loader): never touched, co-op can't start
//  disabled   only winhttp.dll.disabled (ours) is there: Debug > Enable mod brings it back
//  missing    neither
enum class ModState { missing, ok, dev_build, mismatch, foreign, disabled };

// The install gate as the Play page shows it.
struct InstallChecks {
    bool game_found = false;       // ds.exe next to the launcher
    bool version_tested = true;    // ds.exe / steam_api64.dll are the tested build (false: warning only)
    std::string version_note;      // the warning sentence when not
    bool mod_present = false;      // winhttp.dll in the game folder is ours (ok, dev_build or mismatch)
    ModState mod_state = ModState::missing;
    std::string mod_note;          // mismatch / foreign / disabled: the sentence for the player
    std::string package_version;   // package.json "version" ("" without one)
    bool steam_running = false;    // Steam runs with a logged-in user
    std::string steam_note;        // Wine / Proton: running, but it cannot be told whether it is signed in ("" else)
};

// The Debug page's options. Saved in launcher-settings.json ("debug") and written
// into every session.ini (Host, Join, Solo test, Debug tools only).
struct DebugOptions {
    double echo_delay_s = 2.0;     // echo: the clone replays your movement this far behind (0..10)
    double echo_offset_m = 1.5;    // echo: sideways offset (0..20)
    int send_hz = 30;              // pose packets per second (1..120)
    int interp_delay_ms = 100;     // partner interpolation delay (0..1000)
    bool partner_activate = true;  // wake the spawned partner clone (0 = leave it asleep)
    bool verbose = false;          // verbose mod log
    bool debug_menu = true;        // the in-game debug menu
    int debug_menu_key = 9;        // its key: F1..F12 (the number)
    // Dev tools (session.ini dev_tools=1): the in-game debug menu's Dev tools page (spawn vehicles, weather, enemies, refill,
    // god mode, teleport to places). Tools that change what a save keeps work only on a test save (the Local test).
    bool dev_tools = false;
    // Mouse lock (session.ini mouse_lock=1, the Local test only): the cursor stays inside the game window you play in;
    // F10 switches to the other game's window, Alt+Tab leaves. Host and Join never write it.
    bool mouse_lock = true;
    // How your partner is drawn on your screen: true = partner_body=real (a solid character that
    // copies their real animation; experimental), false = partner_body=holo (the hologram).
    bool real_partner_body = true;
    // Self view: on your own screen you appear as your chosen character too (session.ini
    // self_character=1, written only with the real partner body and a character other than Sam; host and guest alike).
    bool self_character = true;
    // Self voice: Sam's voice (lines, grunts, breathing) is muted on your own game when your character is not
    // Sam (session.ini self_voice=auto; off writes self_voice=sam). docs/audio-research.md section 9, Phase 1.
    bool mute_sam_voice = true;
    // Partner voice: you hear your partner's voice from their body, and they hear yours (session.ini voice_sync=1;
    // off writes nothing, the mod's default is off). docs/audio-research.md section 15, Phase 2.
    bool partner_voice_sync = true;
    // Round 48 (M14 G124): your partner's lines as subtitles with their name ("<name>: ..."), in the game's own subtitles
    // (session.ini voice_subtitles=1 with voice_sync; off writes nothing, the mod's default is off).
    bool partner_subtitles = true;
    // Partner sounds: you hear your partner's footsteps, foley and gun from their body, and they hear yours (session.ini
    // sound_sync=1; off writes nothing, the mod's default is off). docs/audio-research.md section 16, Phase 3.
    bool partner_sound_sync = true;
    // Partner sound volume (Phase 4): the partner's footsteps, foley and weapon sounds at this percent (0..100; session.ini
    // partner_volume, written only with partner sounds on and below 100). docs/audio-research.md section 17.
    int partner_volume = 100;

    // Name tags: your partner's name above their head, and yours sent to them (session.ini
    // name_tags; the mod's default is on, so only name_tags=0 is written).
    bool name_tags = true;
    // Player collision: you cannot walk through your partner's body (session.ini partner_collision;
    // the mod's default is on, so only partner_collision=0 is written).
    bool partner_collision = true;
    // Vehicle hits: your partner's vehicles knock you down and hurt you like an NPC truck (never an instant kill; session.ini
    // partner_vehicle_damage; the mod's default is on, so only partner_vehicle_damage=0 is written). Applies to your own Sam.
    bool partner_vehicle_damage = true;
    // Gunfire: your partner's shots shown on your screen with the game's own muzzle flash, tracer and impacts, visual only
    // (session.ini shots_sync; the mod's default is on, so only shots_sync=0 is written; docs/enemy-sync.md 7.5).
    bool partner_gunfire = true;
    // Friendly fire (the host's session rule; Play > Host and the Local test card, default off): you and your partner can hurt
    // each other with gunfire and fists (tackles, cargo, blasts by the same relay, untested), full damage. session.ini friendly_fire=1, written
    // only for a host (Host, the Local test's host) and only when on; the guest's game follows the host's rule over the link.
    // Vehicles keep their own per-player option (partner_vehicle_damage).
    bool friendly_fire = false;
    // More than two players (Play > Host, "Players"; docs/coop-session.md "More than two players"): 2 (default) up to
    // core::kOfferedSessionPlayers, written for a host only as session.ini max_players=N (nothing for 2). Every guest joins with the
    // same code. What is shared with everyone and what only with the first guest: ui::PlayersNoteFor.
    int host_players = 2;
    // Friendly visits (docs/coop-session.md "Friendly visits"). allow_visitors (Play > Host, "Allow friendly visitors", default
    // off): a Host session also takes one random Stranded Together visitor at a time with no prompt while no friend is linked
    // (session.ini visits=1, visit_len_s = visit_minutes * 60, visit_lobby=1). visit_ep_max (Play > Join, "Visit someone"): only
    // hosts at that episode or earlier (0 = any; the spoiler filter). visit_blocked: the block list (SteamID64s, "id,id"), both
    // ways. Nothing of it is written while allow_visitors is off and no visit is started.
    bool allow_visitors = false;
    int visit_minutes = 20;
    int visit_ep_max = 0;
    std::string visit_blocked;
    // Retired 2026-12-08 (the user's decision: every offered character is selectable for every player, no Debug gate): still
    // read from and saved to launcher-settings.json "debug" "allow_other_characters" so older files keep it, but it does nothing.
    bool allow_other_characters = false;
    // The host-held save (docs/coop-session.md, M1): Host writes host_save=1. The host plays on its own saves and its save
    // holds the co-op progress. Join always runs the guest on the host's save (round 33: the guest never has a save, this
    // option does not apply to it): the guest's game runs on the private coop-guest folder and loads the copy of the host's
    // save the link brings (its own saves are never opened). Off = the host and the Local test play the old mode (each game
    // on its own save); a guest joining such a host still plays from its coop-guest folder.
    bool host_save = true;
    // With host_save, before each hosted session: a read-only copy of your account's save folder in
    // stranded_together\backups (the newest 5 stay).
    bool backup_host_saves = true;
    // With host_save: structures, ladders and climbing ropes either player builds are shared (docs/world-sync.md; session.ini
    // world_sync, on by default in the mod with host_save=1). Off writes world_sync=0.
    bool share_world = true;
    // Round 39 (M5 G41): as a guest (Join, the Local test's guest), your own copy of the world never completes a main or sub order
    // nor starts a main order: your deliveries count on the host's game (their relay to the host comes later). session.ini
    // story_guest_lock=3 (on) / 0 (off), written for every host_save guest.
    bool guest_orders_lock = true;
    // Round 40 (M6 G50): as a guest, after each load of the host's save your copy of the order cargo his Sam carries is removed
    // from your Sam (the host carries it; your equipment, materials and other cargo stay). session.ini strip_order_cargo=1 (on) /
    // 0 (off: the duplicate stays), written for every host_save guest.
    bool strip_order_cargo = true;
    // Round 42 (M8 G62): as a guest, your own gear (weapons, grenades, tools, equipment, boots, blood bags) is kept across each
    // load of the host's save: what you lack after the load is given back, surplus consumables are removed (never the host's
    // order cargo). session.ini guest_kit=1 (on) / 0 (off: your Sam is the host's copy after each load), written for every
    // host_save guest.
    bool guest_kit = true;
    // Round 42 (M8 G63): in a host_save session, what the guest pays at a structure (chiral crystals, materials) is taken once
    // from the host's stock, so it does not refill at her next load. session.ini resource_ledger=1 (on) / 0 (off), written for
    // every host_save host and guest.
    bool resource_ledger = true;
    // Round 39 (M5 G42): as the host of a host_save session, right after one of your orders starts, completes or fails, your
    // game is asked for its own autosave at your next safe point, so your partner follows your story within seconds.
    // session.ini story_follow_quicksave=1 (on) / 0 (off), written for every host_save host.
    bool follow_quicksave = true;
};

// The Fun page's choices, by the ini keys of native/mod/fun_table.hpp: "fun_tether" = 1 for a mode that is on (absent = off), an
// option's key = its value where the player changed it (absent = its default). An option keeps its value while its mode is off.
// Saved in launcher-settings.json "fun"; the host decides, so only a host's session.ini gets them.
struct FunSettings {
    std::map<std::string, int> values;
    bool on(const std::string& mode_key) const {
        const auto at = values.find(mode_key);
        return at != values.end() && at->second != 0;
    }
    int option(const std::string& key, int fallback) const {
        const auto at = values.find(key);
        return at == values.end() ? fallback : at->second;
    }
    bool operator==(const FunSettings& o) const { return values == o.values; }
};

// The Advanced / LAN section (transport udp).
// Round 49 (M15 G133 = M2 G23): Tools > Save backups, one row per backup of the host's saves (newest first).
struct SaveBackupRow {
    std::string name;     // the backup's folder (yyyyMMdd-HHmmss[-N]): restore_save_backup's argument
    std::string when;     // "2026-12-06 18:02:03" (local time it was made)
    std::string kind;     // "Before co-op" / "Before a restore (undo)"
    std::string detail;   // "12 save slots, 31 MB"
    bool restorable = true;   // it holds the logged-in Steam account's saves
    std::string note;     // why not ("Another Steam account's saves")
};

struct LanSettings {
    std::string peer_ip;           // the partner's IPv4
    int port_local = 27555;
    int port_peer = 27555;
};

struct LinkView {
    std::string state;             // the mod's state ("" before the first status)
    bool fresh = false;            // the status is recent and its game runs
    bool connected = false;
    int ping_ms = 0;               // <= 0: unknown
    std::string transport;         // steam | udp
    std::string route;             // relay | direct | ""
    std::string peer;              // the partner as the mod names them
    std::string remote;            // none | spawning | visible | failed
    std::string headline;          // one short line, e.g. "Connected to Sam"
    std::string detail;            // plain-language sentence(s)
    enum class Tone { neutral, good, warn, bad } tone = Tone::neutral;
    // The co-op features the running game has off, with the reason (link-status.json "features_off", written by the
    // mod: the waiting screen, shared vehicles, riding together, vehicle hits). "" = all on (or an older mod).
    std::string features_off;
    std::string quality;           // round 49 (M2 G15): "Loss 0.2 %, jitter 3 ms, up 12.0 KB/s, down 2.1 KB/s" ("" = unknown)
};

// The launcher's update from GitHub Releases (core/core_update.hpp).
//  idle             nothing checked yet in this window
//  checking         the release feed is being read
//  up_to_date       no newer release (or none with a StrandedTogether-<version>.zip)
//  available        latest_version is newer: Update now can be pressed
//  downloading      the zip is downloading (progress)
//  applying         the zip is verified and installed, then the new launcher starts
//  ready_to_restart the new launcher runs: this window closes
//  error            the check or the update failed; `error` says why (Update now / Check again retry)
enum class UpdateStatus { idle, checking, up_to_date, available, downloading, applying, ready_to_restart, error };

struct UpdateInfo {
    UpdateStatus status = UpdateStatus::idle;
    std::string current_version;      // this launcher ("0.1.0+abc1234")
    std::string latest_version;       // "0.2.0" (the tag without its v)
    std::string tag;                  // "v0.2.0"
    std::string release_title;
    std::string release_notes;        // the release body (Markdown as written)
    std::string html_url;             // the release page
    std::string asset_name;           // StrandedTogether-0.2.0.zip
    std::string download_url;
    std::string asset_sha256;         // upper case, from the feed's asset digest ("" when GitHub gave none)
    std::uint64_t download_size = 0;
    std::uint64_t bytes_downloaded = 0;
    float progress = 0.0f;            // 0..1 while downloading
    std::string error;                // status error: a sentence for the player
    bool error_after_check = false;   // the error came from a check (no release is known), not from Update now
    std::string updated_to;           // right after a self-update: the version now running ("" otherwise)
    bool auto_check = true;           // the setting: check once when the window opens
};

struct CodeCheck {
    bool ok = false;
    std::string message;           // "" for an empty field; otherwise a sentence for the player
};

// Debug > Test saves (docs/sandbox-and-local-test.md): a save the user picked once (a downloaded
// 100% save, a friend's save), played on a sandbox copy; the real save folder is never written.
struct TestSaveView {
    std::string folder;            // the remembered test save folder ("" = none picked)
    bool folder_ok = false;        // it holds save slots
    std::string folder_note;       // "12 save slots found" / why not
    bool use_for_all = false;      // Host, Join and Solo test use the test save too
    bool seeded = false;           // the sandbox copy exists (its progress is kept between games)
    std::string sandbox_dir;       // <game>\stranded_together\sandbox
    std::string result;            // after a test-save game: what happened to your saves / why the game refused
    enum class Tone { neutral, good, warn, bad } tone = Tone::neutral;
};

// Debug > Test saves > Local two-player test: two games on this PC (host + guest), linked over
// UDP loopback, each on its own sandbox copy, the guest started directly (second instance).
struct LocalTestView {
    bool running = false;          // started and at least one game still runs (or is starting)
    std::uint32_t host_pid = 0, guest_pid = 0;
    std::string host_state, guest_state;   // each game's link state ("" before its first status)
    std::string headline, detail;
    LinkView::Tone tone = LinkView::Tone::neutral;
    bool host_pad = false;         // the option: XInput pads on the host too (else keyboard + mouse only)
    int fps = 60;                  // the option "Frame rate": 30, 60, 120 or 0 = the game's maximum (240)
    std::string host_character = "sam";    // the host game's my_character
    std::string guest_character = "sam";   // the guest game's my_character
    // What either game reports off (link-status.json "features_off"): "Host: ...", "Guest: ..." lines; "" = all on.
    std::string features_off;
    // More than two players, stage 0: the option "A second guest" (a third game: what a third player gets) and that game.
    bool second_guest = false;
    std::uint32_t guest2_pid = 0;
    std::string guest2_state;
};

// Tools > Fragile's textures (docs/textures.md): the game's suit and boots textures extracted into a folder of PNGs the
// player edits (core/core_textures.hpp). The folder is created only by Extract textures / Open textures folder.
struct TexturesView {
    std::string folder;            // where they are (or will go); "" when Windows names no Documents folder
    bool custom_folder = false;    // picked with Change folder... (else the default: <Documents>\Stranded Together\Textures, or
                                   // <LocalAppData>\... when Documents is synced by OneDrive or not on this PC)
    std::string folder_note;       // a warning about the folder (OneDrive-synced, not usable by the mod) or "" (TexturesFolderNote)
    enum class State { unknown, not_extracted, extracted, outdated, extracting } state = State::unknown;
    std::string status;            // one line: "Not extracted yet" / "Extracted 2026-11-22 10:15: 17 suit colours, 10 boot types"
    std::string edited;            // "Edited: 16 Gold (Colour, Reflectance), 09 Chiral boots (Colour)" or ""
    std::string estimate;          // "about 330 MB": shown before an extraction
    float progress = 0.0f;         // 0..1 while extracting
    std::string progress_text;     // what it works on
    bool checking = false;         // Check my edits runs
    std::string result;            // the last extraction's / check's sentence(s)
    enum class Tone { neutral, good, warn, bad } tone = Tone::neutral;
    std::string report;            // Check my edits: several lines
    bool boots_own = true;         // her boots: her own, painted (true) / Sam's boots on her feet (session.ini boots_look)
    bool room_black = true;        // Fragile in the private room: her black suit (true) / her porter suit (session.ini room_outfit)
    // Round 9.
    bool ready_made = true;        // READY-MADE COLOURS: On (default) / Off (session.ini textures_defaults=0)
    bool auto_extract = true;      // "Extract automatically" ("textures"."auto_extract", default on)
    bool auto_running = false;     // the extraction in progress was started automatically
    bool auto_will = false;        // the automatic extraction will run (now, or by itself later: after the game, a retry):
                                   // the card says "by itself" only then
    std::string auto_note;         // a quiet line about the automatic extraction ("" = nothing to say): waiting for the
                                   // game to close, trying again later, stopped after 3 failures, not in a OneDrive folder
};

class LauncherModel {
public:
    virtual ~LauncherModel() = default;
    virtual Phase phase() const = 0;
    virtual std::string version() const = 0;
    virtual std::string game_dir() const = 0;
    // not_in_game_folder: the DEATH STRANDING folder Steam knows about, "" when unknown.
    virtual std::string discovered_game_dir() const = 0;
    virtual InstallChecks checks() const = 0;
    virtual std::string last_error() const = 0;
    // error / not_in_game_folder: run the start-up checks again.
    virtual void recheck() = 0;

    // Persisted choices (launcher-settings.json).
    virtual Transport transport() const = 0;
    virtual void set_transport(Transport transport) = 0;
    virtual LanSettings lan() const = 0;
    virtual void set_lan(const LanSettings& lan) = 0;
    virtual std::string player_name() const = 0;   // "" = the mod picks (Steam name)
    virtual void set_player_name(const std::string& name) = 0;
    // Join: the character you appear as on the other player's screen (session.ini my_character, a
    // key of core::OfferedCharacters(); default Fragile (porter suit)). Host: the same for the host
    // (launcher-settings.json "host_character"; default Sam). Any offered body is accepted (2026-12-08: no
    // Debug gate); an unknown key is not (the setter keeps the pick it had). Both players may pick the same one. On your own screen you
    // appear as it too (DebugOptions::self_character); cutscenes always show Sam on both screens.
    virtual std::string my_character() const = 0;
    virtual void set_my_character(const std::string& key) = 0;
    virtual std::string host_character() const = 0;
    virtual void set_host_character(const std::string& key) = 0;

    // Sessions: each writes session.ini and starts the game through Steam.
    virtual bool host(std::string& code_out, std::string& error_out) = 0;
    virtual CodeCheck check_code(const std::string& code) const = 0;
    // Round 49 (M2 G09): the host's code is kept across Host presses (the same secret). has_saved_code: one is kept;
    // new_code drops it for a fresh one (refused while a game runs: it uses the current code).
    virtual bool has_saved_code() const { return false; }
    virtual bool new_code(std::string& error_out) {
        error_out.clear();
        return true;
    }
    virtual bool join(const std::string& code, std::string& error_out) = 0;
    // Friendly visits (Play > Join, "Visit someone"): the game starts as a visitor (session.ini role=guest visit=1 on the
    // coop-guest sandbox, no code); it finds a host that allows visitors, plays one visit, then goes back to the title.
    virtual bool visit(std::string& error_out) {
        error_out = "Visits are not available here.";
        return false;
    }
    // The session runs as a visit (Role::join with visit=1).
    virtual bool session_visit() const { return false; }
    // The tally (stranded_together\visit-tally.txt, one line per finished visit, written by the mod): visits you made where
    // you reached the host's world ("Porters helped"), and visitors who reached yours ("Visitors who helped you").
    struct VisitTally {
        int helped = 0;
        int helpers = 0;
    };
    virtual VisitTally visit_tally() const { return {}; }
    virtual bool solo_test(std::string& error_out) = 0;
    // Debug > Debug tools only: role=solo (the in-game debug menu and logging, no partner, no network).
    virtual bool debug_solo(std::string& error_out) = 0;
    // launching, before the game process exists: undo the session and go back to ready.
    virtual bool cancel_launch(std::string& error_out) = 0;
    // No game running: remove a leftover session (Tools > End session).
    virtual bool end_session(std::string& error_out) = 0;

    // While a session runs (launching, in_game, after_game).
    virtual Role session_role() const = 0;
    virtual Transport session_transport() const = 0;
    virtual std::string join_code() const = 0;     // the host's code ("" otherwise). Never logged.
    // Round 48 (M14 G25): a code Steam's Join Game handed over (the mod's join-request.txt, docs/launcher.md "Steam Join
    // Game"): "+stranded_join <code>", returned once, then "". The Play page puts it into the Join tab. Never logged.
    virtual std::string take_join_request() { return std::string(); }
    virtual LinkView link() const = 0;
    virtual bool session_pending() const = 0;      // a session record or session.ini exists (End session can do something)

    // Tools.
    virtual std::string mod_dir() const = 0;       // <game>\stranded_together
    virtual std::string mod_log_path() const = 0;  // <game>\stranded_together\stranded_together.log
    // Round 49 (M15 G132): include_dumps packs the minidumps themselves (the player's tick, default off); path_out is the zip.
    virtual bool collect_logs(bool include_dumps, std::string& path_out, std::string& error_out) = 0;
    // Round 49 (M15 G132): after the game crashed (error.txt) or the mod wrote a minidump since the launcher last said so: the
    // sentence for the once-per-crash notice that offers Collect logs ("" = nothing to say). Collect logs or Dismiss ends it.
    virtual std::string crash_notice() const { return std::string(); }
    virtual void dismiss_crash_notice() {}
    // Round 49 (M15 G133 = M2 G23): the backups of your saves (stranded_together\backups) and putting one back. The restore is
    // refused while a game runs, a session or the local test is on, or an update runs; your current saves are backed up first
    // (a row "Before a restore (undo)"), so a restore can be undone. message_out: what happened, for the result line.
    virtual std::vector<SaveBackupRow> save_backups() const { return {}; }
    virtual std::string save_backups_dir() const { return std::string(); }
    virtual bool restore_save_backup(const std::string& name, std::string& message_out, std::string& error_out) {
        (void)name;
        message_out.clear();
        error_out = "Not available.";
        return false;
    }

    // Debug page.
    virtual DebugOptions debug_options() const = 0;
    virtual void set_debug_options(const DebugOptions& options) = 0;
    // The last `max_bytes` of the mod's log ("" when it does not exist yet).
    virtual std::string mod_log_tail(std::size_t max_bytes) const = 0;
    // The game's crash report (<game>\error.txt); false when there is none.
    virtual bool has_crash_report() const = 0;
    virtual bool crash_report(std::string& text_out) const = 0;
    // Renames winhttp.dll <-> winhttp.dll.disabled, only when it is ours and the game is not running.
    virtual bool set_mod_enabled(bool enabled, std::string& error_out) = 0;
    // Removes session.ini (also one this launcher did not write) and ends the recorded session.
    // Not while the game runs.
    virtual bool clear_session(std::string& error_out) = 0;

    // Updates (GitHub Releases). check_for_updates: Check for updates (a no-op while one runs);
    // start_update: Update now (download, verify, install, restart), refused with a sentence in
    // update_info().error while the game runs or a session is active.
    virtual UpdateInfo update_info() const = 0;
    virtual void check_for_updates() = 0;
    virtual void start_update() = 0;
    virtual void set_auto_update_check(bool on) = 0;   // persisted ("auto_update_check")

    // Debug > Test saves. The folder is remembered (launcher-settings.json "test_save").
    virtual TestSaveView test_save() const = 0;
    virtual bool set_test_save_folder(const std::string& folder, std::string& error_out) = 0;
    virtual void set_use_test_save(bool on) = 0;
    // Debug tools only (solo) on the test save; the sandbox is seeded on first use.
    virtual bool play_test_save(std::string& error_out) = 0;
    // Deletes the sandbox copies (test save and both local-test games); the next game seeds them again.
    virtual bool reset_test_saves(std::string& error_out) = 0;
    virtual LocalTestView local_test() const = 0;
    virtual void set_local_test_host_pad(bool on) = 0;
    virtual void set_local_test_second_guest(bool on) = 0;   // persisted, like host_pad (not while the test runs)
    virtual void set_local_test_fps(int fps) = 0;   // persisted, like host_pad (30 / 60 / 120 / 0 = maximum)
    virtual void set_local_test_host_character(const std::string& key) = 0;    // persisted, like host_pad
    virtual void set_local_test_guest_character(const std::string& key) = 0;   // persisted, like host_pad
    virtual bool start_local_test(std::string& error_out) = 0;

    // The Fun page (all off by default). A value outside its range, an unknown key and a mode that excludes one before it in the
    // table are put right on the way in.
    virtual FunSettings fun_settings() const { return {}; }
    virtual void set_fun_settings(const FunSettings& settings) { (void)settings; }

    // Play > Split screen: two games on this PC, one window each (split_view.hpp, core/core_split.hpp). phase() stays `ready` while it
    // runs, as with the Local test. split() looks at the PC (controllers, memory, screens) while it is asked for.
    virtual SplitView split() const { return {}; }
    virtual bool split_running() const { return false; }
    virtual SplitOptions split_options() const { return {}; }
    // Saved. While split screen runs only the controllers and the volumes take effect at once; the rest counts for the next start.
    // A device the other player has: the two swap.
    virtual void set_split_options(const SplitOptions& options) { (void)options; }
    virtual bool start_split(std::string& error_out) {
        error_out = "Split screen is not available here.";
        return false;
    }
    // Asks both games to close, as their own X does: player 2 first, then player 1. Never ends player 1's game by force.
    virtual void close_split() {}
    // SplitView::can_restart_guest: player 2's game again, into the running session.
    virtual bool restart_split_guest(std::string& error_out) {
        error_out = "Split screen is not running.";
        return false;
    }
    // SplitView::can_reconnect_guest: player 2's game is closed (ended if it does not close) and started again into the running session.
    virtual bool reconnect_split_guest(std::string& error_out) {
        error_out = "Split screen is not running.";
        return false;
    }
    // SplitView::can_end_guest: player 2's game did not close by itself. Ends it by force (it has no save to lose).
    virtual bool end_split_guest(std::string& error_out) {
        error_out = "Split screen is not running.";
        return false;
    }

    // Tools > Fragile's textures.
    virtual TexturesView textures() const = 0;
    // Starts the extraction (refused while a game started here runs, or while one runs already).
    virtual bool extract_textures(std::string& error_out) = 0;
    virtual void cancel_textures() = 0;
    // Check my edits: a full scan of the folder (every edited picture decoded); the result arrives in textures().report.
    virtual bool check_textures(std::string& error_out) = 0;
    // Open textures folder: creates it when missing and returns its path.
    virtual bool textures_folder_for_open(std::string& path_out, std::string& error_out) = 0;
    // Change folder...: "" goes back to the default. Persisted ("textures"."dir").
    virtual bool set_textures_folder(const std::string& folder, std::string& error_out) = 0;
    // Her boots: her own boots painted with the boot pictures (true, the default) or Sam's boots on her feet. Persisted
    // ("textures"."boots"); written into session.ini boots_look at the next launch.
    virtual void set_boots_look(bool own) = 0;
    // Fragile in the private room: her black suit (true, the default) or her porter suit. Persisted ("textures"."room");
    // written into session.ini room_outfit at the next launch.
    virtual void set_room_outfit(bool black) = 0;
    // READY-MADE COLOURS (round 8/9): On (the default) / Off. Persisted ("textures"."defaults"); session.ini
    // textures_defaults=0 at the next launch when off.
    virtual void set_ready_made(bool on) = 0;
    // Extract automatically (round 9): persisted ("textures"."auto_extract", default on).
    virtual void set_auto_extract(bool on) = 0;

    virtual void tick() = 0;
};

// How the window was started (launcher_main.cpp).
struct ModelStart {
    bool check_on_start = false;      // check for updates once (when the setting allows): the real window only
    std::uint32_t after_update = 0;   // --after-update <pid>: this exe replaced that launcher
    std::string update_feed;          // --update-feed <url> (developer): this release feed instead of GitHub's
    bool update_now = false;          // --update-now (developer, with --update-feed): install a found update at once
    // Round 9: fill the textures folder by itself when it was never extracted or by an older version (the setting
    // "textures"."auto_extract" allows it; core_textures.hpp DecideAutoExtract). The real window only: a model made by a
    // test never touches a textures folder unless the test asks for it.
    bool auto_extract_textures = false;
    std::wstring extract_exe;         // the exe started for --extract-textures ("" = this program; tests: StrandedTogether.exe)
};

std::unique_ptr<LauncherModel> MakeRealModel(const std::wstring& exe_dir, const ModelStart& start);

}  // namespace st
