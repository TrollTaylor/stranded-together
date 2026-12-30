// Stranded Together launcher core: the real LauncherModel (see core_model.hpp).
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core_model.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <thread>

#include "core_install.hpp"
#include "core_log.hpp"
#include "core_paths.hpp"
#include "core_sandbox.hpp"
#include "core_session.hpp"
#include "core_textures.hpp"
#include "extract_plan.hpp"
#include "core_split.hpp"
#include "core_text.hpp"
#include "core_update.hpp"
#include "fun_table.hpp"   // native/mod, pure data: the Fun modes
#include "launcher_join_code.hpp"
#include "sandbox.hpp"   // native/mod: kLocalTestFps, the game's frame limit range

#ifndef ST_LAUNCHER_VERSION
#define ST_LAUNCHER_VERSION "0.0.0-dev"
#endif

namespace st::core {
namespace {

constexpr std::int64_t kCheckEveryMs = 2000;
constexpr std::int64_t kStatusEveryMs = 500;
constexpr std::int64_t kExitConfirmMs = 4000;     // the game gone this long counts as exited
constexpr std::int64_t kAfterGameMs = 4000;

const char* TransportName(Transport t) { return t == Transport::udp ? "udp" : "steam"; }

LinkView::Tone ToneOf(StatusView::Tone t) {
    switch (t) {
    case StatusView::Tone::good: return LinkView::Tone::good;
    case StatusView::Tone::warn: return LinkView::Tone::warn;
    case StatusView::Tone::bad: return LinkView::Tone::bad;
    case StatusView::Tone::neutral: break;
    }
    return LinkView::Tone::neutral;
}

std::string RoleIniName(Role r) {
    switch (r) {
    case Role::host: return "host";
    case Role::join: return "guest";
    case Role::echo: return "echo";
    case Role::solo: return "solo";
    }
    return "echo";
}

Role RoleFromIni(const std::string& role) {
    return role == "guest" ? Role::join : role == "echo" ? Role::echo : role == "solo" ? Role::solo : Role::host;
}

const char* ModStateName(ModState s) {
    switch (s) {
    case ModState::missing: return "missing";
    case ModState::ok: return "ok";
    case ModState::dev_build: return "dev_build";
    case ModState::mismatch: return "mismatch";
    case ModState::foreign: return "foreign";
    case ModState::disabled: return "disabled";
    }
    return "?";
}

// Size and last write of a file ("-" when absent): a change re-runs the mod check.
std::string FileStamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return "-";
    return std::to_string(data.nFileSizeHigh) + ":" + std::to_string(data.nFileSizeLow) + ":" + std::to_string(data.ftLastWriteTime.dwHighDateTime) +
           ":" + std::to_string(data.ftLastWriteTime.dwLowDateTime);
}

}  // namespace

DebugOptions ClampDebugOptions(DebugOptions o) {
    const DebugOptions d;
    if (o.host_players < 2 || o.host_players > kMaxSessionPlayers) o.host_players = d.host_players;
    else if (o.host_players > kOfferedSessionPlayers) o.host_players = kOfferedSessionPlayers;
    if (o.visit_minutes != 10 && o.visit_minutes != 20 && o.visit_minutes != 30 && o.visit_minutes != 60) o.visit_minutes = d.visit_minutes;
    if (o.visit_ep_max < 0 || o.visit_ep_max > 15) o.visit_ep_max = d.visit_ep_max;
    if (!VisitBlockListValid(o.visit_blocked)) o.visit_blocked = d.visit_blocked;
    if (!(o.echo_delay_s >= 0.0 && o.echo_delay_s <= kMaxEchoDelayS)) o.echo_delay_s = d.echo_delay_s;
    if (!(o.echo_offset_m >= 0.0 && o.echo_offset_m <= kMaxEchoOffsetM)) o.echo_offset_m = d.echo_offset_m;
    // Two decimals at most: what session.ini carries.
    o.echo_delay_s = static_cast<double>(static_cast<long long>(o.echo_delay_s * 100.0 + 0.5)) / 100.0;
    o.echo_offset_m = static_cast<double>(static_cast<long long>(o.echo_offset_m * 100.0 + 0.5)) / 100.0;
    if (o.send_hz < 1 || o.send_hz > 120) o.send_hz = d.send_hz;
    if (o.interp_delay_ms < 0 || o.interp_delay_ms > 1000) o.interp_delay_ms = d.interp_delay_ms;
    if (o.partner_volume < 0 || o.partner_volume > 100) o.partner_volume = d.partner_volume;
    if (o.debug_menu_key < 1 || o.debug_menu_key > 12) o.debug_menu_key = d.debug_menu_key;
    return o;
}

DebugOptions DebugOptionsFromSettings(const json::Value& settings) {
    DebugOptions o;
    const json::Value* d = settings.Find("debug");
    if (!d || !d->is_object()) return o;
    auto num = [&](const char* key, double fallback) {
        const json::Value* v = d->Find(key);
        return v && v->is_number() ? v->AsDouble(fallback) : fallback;
    };
    o.echo_delay_s = num("echo_delay_s", o.echo_delay_s);
    o.echo_offset_m = num("echo_offset_m", o.echo_offset_m);
    // A hand-edited or damaged file may hold any number: out-of-range (or NaN) values fall
    // back before the cast, which is undefined for doubles an int cannot hold.
    auto whole = [&](const char* key, int fallback, int lo, int hi) {
        const double v = num(key, fallback);
        return v >= lo && v <= hi ? static_cast<int>(v) : fallback;
    };
    o.send_hz = whole("send_hz", o.send_hz, 1, 120);
    o.interp_delay_ms = whole("interp_delay_ms", o.interp_delay_ms, 0, 1000);
    o.partner_activate = d->Bool("partner_activate", o.partner_activate);
    o.verbose = d->Bool("verbose", o.verbose);
    o.debug_menu = d->Bool("debug_menu", o.debug_menu);
    o.dev_tools = d->Bool("dev_tools", o.dev_tools);
    o.mouse_lock = d->Bool("mouse_lock", o.mouse_lock);
    const int key = ParseFunctionKey(d->Str("debug_menu_key"));
    if (key) o.debug_menu_key = key;
    // Only an explicit "holo" picks the hologram: missing or unknown keeps the default (real).
    o.real_partner_body = d->Str("partner_body") != "holo";
    o.self_character = d->Bool("self_character", o.self_character);
    // Only an explicit "sam" keeps Sam's voice: missing or unknown keeps the default (auto).
    o.mute_sam_voice = d->Str("self_voice") != "sam";
    o.partner_voice_sync = d->Bool("voice_sync", o.partner_voice_sync);
    o.partner_subtitles = d->Bool("voice_subtitles", o.partner_subtitles);
    o.partner_sound_sync = d->Bool("sound_sync", o.partner_sound_sync);
    o.partner_volume = whole("partner_volume", o.partner_volume, 0, 100);
    o.name_tags = d->Bool("name_tags", o.name_tags);
    o.partner_collision = d->Bool("partner_collision", o.partner_collision);
    o.partner_vehicle_damage = d->Bool("partner_vehicle_damage", o.partner_vehicle_damage);
    o.partner_gunfire = d->Bool("partner_gunfire", o.partner_gunfire);
    o.friendly_fire = d->Bool("friendly_fire", o.friendly_fire);
    o.host_players = whole("host_players", o.host_players, 2, kMaxSessionPlayers);
    o.allow_visitors = d->Bool("allow_visitors", o.allow_visitors);
    o.visit_minutes = whole("visit_minutes", o.visit_minutes, 10, 60);
    o.visit_ep_max = whole("visit_ep_max", o.visit_ep_max, 0, 15);
    o.visit_blocked = d->Str("visit_blocked");
    o.allow_other_characters = d->Bool("allow_other_characters", o.allow_other_characters);
    o.host_save = d->Bool("host_save", o.host_save);
    o.backup_host_saves = d->Bool("backup_host_saves", o.backup_host_saves);
    o.share_world = d->Bool("share_world", o.share_world);
    o.guest_orders_lock = d->Bool("guest_orders_lock", o.guest_orders_lock);
    o.strip_order_cargo = d->Bool("strip_order_cargo", o.strip_order_cargo);
    o.guest_kit = d->Bool("guest_kit", o.guest_kit);
    o.resource_ledger = d->Bool("resource_ledger", o.resource_ledger);
    o.follow_quicksave = d->Bool("follow_quicksave", o.follow_quicksave);
    return ClampDebugOptions(o);
}

void DebugOptionsToSettings(const DebugOptions& o, json::Value& settings) {
    json::Value d = json::Value::Object();
    d["echo_delay_s"] = o.echo_delay_s;
    d["echo_offset_m"] = o.echo_offset_m;
    d["send_hz"] = o.send_hz;
    d["interp_delay_ms"] = o.interp_delay_ms;
    d["partner_activate"] = o.partner_activate;
    d["verbose"] = o.verbose;
    d["debug_menu"] = o.debug_menu;
    d["dev_tools"] = o.dev_tools;
    d["mouse_lock"] = o.mouse_lock;
    d["debug_menu_key"] = FunctionKeyName(o.debug_menu_key);
    d["partner_body"] = o.real_partner_body ? "real" : "holo";
    d["self_character"] = o.self_character;
    d["self_voice"] = o.mute_sam_voice ? "auto" : "sam";
    d["voice_sync"] = o.partner_voice_sync;
    d["voice_subtitles"] = o.partner_subtitles;
    d["sound_sync"] = o.partner_sound_sync;
    d["partner_volume"] = o.partner_volume;
    d["name_tags"] = o.name_tags;
    d["partner_collision"] = o.partner_collision;
    d["partner_vehicle_damage"] = o.partner_vehicle_damage;
    d["partner_gunfire"] = o.partner_gunfire;
    d["friendly_fire"] = o.friendly_fire;
    if (o.host_players != 2) d["host_players"] = o.host_players;   // (only when not 2: the file stays as before otherwise)
    // Friendly visits: only when set (the file stays as before otherwise).
    if (o.allow_visitors) d["allow_visitors"] = true;
    if (o.visit_minutes != 20) d["visit_minutes"] = o.visit_minutes;
    if (o.visit_ep_max) d["visit_ep_max"] = o.visit_ep_max;
    if (!o.visit_blocked.empty()) d["visit_blocked"] = o.visit_blocked;
    d["allow_other_characters"] = o.allow_other_characters;
    d["host_save"] = o.host_save;
    d["backup_host_saves"] = o.backup_host_saves;
    d["share_world"] = o.share_world;
    d["guest_orders_lock"] = o.guest_orders_lock;
    d["strip_order_cargo"] = o.strip_order_cargo;
    d["guest_kit"] = o.guest_kit;
    d["resource_ledger"] = o.resource_ledger;
    d["follow_quicksave"] = o.follow_quicksave;
    settings["debug"] = d;
}

FunSettings NormalizeFun(const FunSettings& settings) {
    FunSettings out;
    std::uint32_t on = 0;
    std::size_t count = 0;
    const fun::Mode* modes = fun::Modes(&count);
    for (std::size_t i = 0; i < count; ++i) {
        const fun::Mode& m = modes[i];
        if (settings.on(m.key) && !(on & m.excludes)) {
            on |= fun::Mask(m.bit);
            out.values[m.key] = 1;
        }
        for (int k = 0; k < m.option_count; ++k) {
            const fun::Option& o = m.options[k];
            const int v = fun::ClampOption(o, settings.option(o.key, o.def));
            if (v != o.def) out.values[o.key] = v;
        }
    }
    return out;
}

namespace {
// "fun_tether_length" of "fun_tether" -> "length": the name in launcher-settings.json.
std::string FunOptionName(const fun::Mode& m, const fun::Option& o) {
    const std::string key = o.key, prefix = std::string(m.key) + "_";
    return StartsWith(key, prefix) ? key.substr(prefix.size()) : key;
}
}  // namespace

FunSettings FunFromSettings(const json::Value& settings) {
    FunSettings out;
    const json::Value* fun = settings.Find("fun");
    if (!fun || !fun->is_object()) return out;
    std::size_t count = 0;
    const fun::Mode* modes = fun::Modes(&count);
    for (std::size_t i = 0; i < count; ++i) {
        const json::Value* m = fun->Find(modes[i].id);
        if (!m || !m->is_object()) continue;
        if (m->Bool("on", false)) out.values[modes[i].key] = 1;
        for (int k = 0; k < modes[i].option_count; ++k) {
            const fun::Option& o = modes[i].options[k];
            const json::Value* v = m->Find(FunOptionName(modes[i], o));
            if (!v || !v->is_number()) continue;
            const double n = v->AsDouble(o.def);   // (a hand-edited file may hold any number: into the range before the cast)
            if (n >= o.min && n <= o.max) out.values[o.key] = static_cast<int>(n);
        }
    }
    return NormalizeFun(out);
}

void FunToSettings(const FunSettings& in, json::Value& settings) {
    const FunSettings set = NormalizeFun(in);
    json::Value all = json::Value::Object();
    std::size_t count = 0;
    const fun::Mode* modes = fun::Modes(&count);
    for (std::size_t i = 0; i < count; ++i) {
        json::Value m = json::Value::Object();
        if (set.on(modes[i].key)) m["on"] = true;
        for (int k = 0; k < modes[i].option_count; ++k) {
            const auto at = set.values.find(modes[i].options[k].key);
            if (at != set.values.end()) m[FunOptionName(modes[i], modes[i].options[k])] = at->second;
        }
        if (m.size()) all[modes[i].id] = m;
    }
    if (all.size()) settings["fun"] = all;
    else settings.Remove("fun");
}

std::map<std::string, int> FunIni(const FunSettings& in, int players) {
    const FunSettings set = NormalizeFun(in);
    std::map<std::string, int> out;
    std::size_t count = 0;
    const fun::Mode* modes = fun::Modes(&count);
    for (std::size_t i = 0; i < count; ++i) {
        if (!set.on(modes[i].key) || players < modes[i].min_players || players > modes[i].max_players) continue;
        out[modes[i].key] = 1;
        for (int k = 0; k < modes[i].option_count; ++k) out[modes[i].options[k].key] = set.option(modes[i].options[k].key, modes[i].options[k].def);
    }
    return out;
}

const int kOnlineGuestFun = static_cast<int>(fun::kAllModes);

int FunMask(const std::map<std::string, int>& ini) {
    std::uint32_t mask = 0;
    for (const auto& kv : ini) {
        const fun::Option* option = nullptr;
        const fun::Mode* mode = fun::FindByKey(kv.first, &option);
        if (mode && !option && kv.second) mask |= fun::Mask(mode->bit);
    }
    return static_cast<int>(mask);
}

FunSettings SwitchFun(const FunSettings& settings, const std::string& mode_key, bool on, std::vector<std::string>* switched_off) {
    if (switched_off) switched_off->clear();
    FunSettings out = NormalizeFun(settings);
    const fun::Option* option = nullptr;
    const fun::Mode* mode = fun::FindByKey(mode_key, &option);
    if (!mode || option) return out;
    if (!on) {
        out.values.erase(mode->key);
        return out;
    }
    std::size_t count = 0;
    const fun::Mode* modes = fun::Modes(&count);
    for (std::size_t i = 0; i < count; ++i) {
        const bool clash = (modes[i].excludes & fun::Mask(mode->bit)) || (mode->excludes & fun::Mask(modes[i].bit));
        if (&modes[i] == mode || !clash || !out.on(modes[i].key)) continue;
        out.values.erase(modes[i].key);
        if (switched_off) switched_off->push_back(modes[i].title);
    }
    out.values[mode->key] = 1;
    return out;
}

std::vector<std::string> FunTitles(const FunSettings& settings, int players, bool fits) {
    std::vector<std::string> out;
    std::size_t count = 0;
    const fun::Mode* modes = fun::Modes(&count);
    for (std::size_t i = 0; i < count; ++i)
        if (settings.on(modes[i].key) && (players >= modes[i].min_players && players <= modes[i].max_players) == fits) out.push_back(modes[i].title);
    return out;
}

std::string GuestPickFromSettings(const json::Value& settings, const std::string& stored) {
    // (The keys compare as the mod finds them, without case: a hand-edited "Sam" is the old default too.)
    const std::string pick = CharacterPickOrDefault(stored, kGuestCharacter);
    if (settings.Int("character_defaults", 0) < kCharacterDefaults && (stored.empty() || pick == kHostCharacter)) return kGuestCharacter;
    return pick;
}

static_assert(kLocalTestFpsDefault == static_cast<int>(st::sandbox::kLocalTestFps), "the launcher's and the testenv's Local test frame rate");
int LocalTestFps(int stored) { return stored == 30 || stored == 60 || stored == 120 || stored == 0 ? stored : kLocalTestFpsDefault; }
unsigned LocalTestGameFps(int choice) {
    const int c = LocalTestFps(choice);
    return c == 0 ? st::sandbox::kGameMaxFps : static_cast<unsigned>(c);
}
int LocalTestFrameCap(int choice) { return LocalTestFps(choice); }

void MakeLocalTestInis(const DebugOptions& options, const LocalTestChoices& choices, SessionIni& host, SessionIni& guest) {
    SessionIni unused;
    MakeLocalTestInis(options, choices, host, guest, unused);
}

void MakeLocalTestInis(const DebugOptions& options, const LocalTestChoices& choices, SessionIni& host, SessionIni& guest, SessionIni& guest2) {
    host = SessionIni{};
    host.role = "host";
    host.name = choices.name;
    host.my_character = PickCharacter(choices.host_character, kHostCharacter);
    ApplyDebugOptions(options, host);
    host.secret = choices.secret.empty() ? NewSecret() : choices.secret;
    host.transport = "udp";
    host.udp_peer = "127.0.0.1";
    host.udp_port_local = kDefaultUdpPort;
    host.udp_port_peer = kDefaultUdpPort + 1;
    host.debug_menu = true;   // the input split lives in the overlay
    host.sandbox_saves = kLocalHostSandbox;
    host.sandbox_foreign_saves = true;
    host.appdir_settings = true;
    host.local_input = choices.host_pad ? "host_pad" : "host";
    host.frame_cap = LocalTestFrameCap(LocalTestFps(choices.fps));   // v0.23: 60 by default (was 30)
    host.local_window = "left";   // the two windows side by side
    // The host-held save (the Debug option, default on): the session the online Host / Join play, so the local test
    // shows the waiting screen, the save transfer, the shared vehicles, riding together and vehicle hits. The host
    // plays its local-host copy (never the real saves); the guest's local-guest folder is wiped like coop-guest.
    host.host_save = options.host_save;
    // Two windows side by side: the cursor stays in the one in front (the Debug option, default on; Local test only).
    host.mouse_lock = options.mouse_lock;
    // Shared structures, ladders and ropes (docs/world-sync.md): the Debug option (default on), as for the online sessions.
    host.world_sync = options.share_world;
    // Fragile's textures (docs/textures.md): both games get the folder; the game whose own character is Fragile (porter suit) uses it.
    host.textures_dir = choices.textures_dir;
    host.boots_look = choices.boots_look;
    host.room_outfit = choices.room_outfit;
    host.textures_defaults = choices.textures_defaults;   // the card's READY-MADE COLOURS (only =0 is written)
    guest = host;
    // The Fun modes: the host's file has them, the guests on this PC get only which ones to expect.
    host.fun = FunIni(choices.fun, choices.second_guest ? 3 : 2);
    guest.fun_expected = FunMask(host.fun);
    guest.role = "guest";
    guest.udp_port_local = kDefaultUdpPort + 1;
    guest.udp_port_peer = kDefaultUdpPort;
    guest.sandbox_saves = kLocalGuestSandbox;
    guest.second_instance = true;
    guest.local_input = "guest";
    guest.local_window = "right";
    guest.my_character = PickCharacter(choices.guest_character, kGuestCharacter);
    guest.story_guest_lock = options.guest_orders_lock ? 3 : 0;   // round 39 G41 (written with host_save)
    guest.strip_order_cargo = options.strip_order_cargo ? 1 : 0;  // round 40 G50 (written with host_save)
    guest.guest_kit = options.guest_kit ? 1 : 0;                  // round 42 G62 (written with host_save)
    guest.friendly_fire = false;   // the host's rule: her game follows his over the link (the writer never gives a guest the key)
    guest2 = guest;
    if (!choices.second_guest) return;
    // More than two players, stage 0: the third game (the host's second guest slot). Its own port and folder, the third
    // mutex name; the same pad split as the guest (both guest windows follow a pad) and the same character pick (two
    // players may play the same character). The host takes two guests.
    host.max_players = 3;
    guest2.udp_port_local = kDefaultUdpPort + 2;
    guest2.udp_port_peer = kDefaultUdpPort;
    guest2.sandbox_saves = kLocalGuest2Sandbox;
    guest2.instance_number = 3;
}

void ApplyDebugOptions(const DebugOptions& o, SessionIni& ini) {
    ini.echo_delay_s = o.echo_delay_s;
    ini.echo_offset_m = o.echo_offset_m;
    ini.send_hz = o.send_hz;
    ini.interp_delay_ms = o.interp_delay_ms;
    ini.partner_activate = o.partner_activate;
    ini.verbose = o.verbose;
    ini.debug_menu = o.debug_menu;
    ini.debug_menu_key = o.debug_menu_key;
    ini.dev_tools = o.dev_tools;
    ini.partner_body = o.real_partner_body ? "real" : "holo";
    // The self view needs the pose hook, which only partner_body=real installs; the writer adds
    // the key only for a player (host or guest) whose character is not Sam.
    ini.self_character = o.self_character && o.real_partner_body;
    // auto: the mod mutes Sam's voice only when this player's character is not Sam (host or guest).
    ini.self_voice = o.mute_sam_voice ? "auto" : "sam";
    ini.voice_sync = o.partner_voice_sync;
    ini.voice_subtitles = o.partner_voice_sync && o.partner_subtitles;  // round 48 (M14 G124): only with the voice
    ini.sound_sync = o.partner_sound_sync;
    ini.partner_volume = o.partner_volume;

    ini.name_tags = o.name_tags;
    ini.partner_collision = o.partner_collision;
    ini.partner_vehicle_damage = o.partner_vehicle_damage;
    ini.shots_sync = o.partner_gunfire;
    ini.friendly_fire = o.friendly_fire;   // the host's rule: written for a host only (Host, the Local test's host)
    ini.story_follow_quicksave = o.follow_quicksave;   // round 39 G42: written for host_save hosts only (Host, the Local test's host)
    ini.resource_ledger = o.resource_ledger ? 1 : 0;   // round 42 G63: written for host_save hosts and guests (Host, Join, the Local test)
    ini.one_shot = true;
}

namespace {

const char* UpdateStatusName(UpdateStatus s) {
    switch (s) {
    case UpdateStatus::idle: return "idle";
    case UpdateStatus::checking: return "checking";
    case UpdateStatus::up_to_date: return "up_to_date";
    case UpdateStatus::available: return "available";
    case UpdateStatus::downloading: return "downloading";
    case UpdateStatus::applying: return "applying";
    case UpdateStatus::ready_to_restart: return "ready_to_restart";
    case UpdateStatus::error: return "error";
    }
    return "?";
}

bool UpdateBusy(UpdateStatus s) {
    return s == UpdateStatus::checking || s == UpdateStatus::downloading || s == UpdateStatus::applying || s == UpdateStatus::ready_to_restart;
}

class RealModel final : public LauncherModel {
public:
    RealModel(const std::wstring& exe_dir, std::shared_ptr<Env> env, const ModelStart& start, UpdateSeams seams)
        : env_(std::move(env)), paths_(GetInstancePaths(exe_dir)), start_(start), seams_(std::move(seams)) {
        ReadSettings(paths_, settings_);
        LoadChoices();
        crash_present_ = IsFile(paths_.crash_report);
        UpdateCrashNotice();   // round 49 (M15 G132)
        Recheck();
        LauncherLog(*env_, paths_, std::string("window=open phase=") + PhaseName(phase_));
        InitUpdate();
    }

    ~RealModel() override {
        if (split_.running) env_->SplitZOrder(SplitPids(), true);   // the two games go on without this window
        env_->SplitBackdrop({});
        CloseSplitBlock();
        update_cancel_ = true;   // a download stops at its next read
        if (update_thread_.joinable()) update_thread_.join();
    }

    Phase phase() const override { return phase_; }
    std::string version() const override { return ST_LAUNCHER_VERSION; }
    std::string game_dir() const override { return Utf8(paths_.game); }
    std::string discovered_game_dir() const override { return discovered_; }
    InstallChecks checks() const override { return checks_; }
    std::string last_error() const override { return last_error_; }
    void recheck() override { Recheck(); }

    Transport transport() const override { return transport_; }
    void set_transport(Transport t) override {
        transport_ = t;
        settings_["transport"] = TransportName(t);
        SaveChoices();
    }
    LanSettings lan() const override { return lan_; }
    void set_lan(const LanSettings& lan) override {
        lan_ = lan;
        settings_["udp_peer"] = lan.peer_ip;
        settings_["udp_port_local"] = lan.port_local;
        settings_["udp_port_peer"] = lan.port_peer;
        SaveChoices();
    }
    std::string player_name() const override { return name_; }
    void set_player_name(const std::string& name) override {
        name_ = name;
        settings_["name"] = name;
        SaveChoices();
    }
    // The stored picks are kept as they are; each player plays PickCharacter(pick, default):
    // Sam or Fragile (porter suit) always, any other offered body only with "Allow other characters"
    // (without it such a key is not taken: the pick stays as it was).
    std::string my_character() const override { return PickCharacter(my_character_, kGuestCharacter); }
    void set_my_character(const std::string& key) override {
        if (!Selectable(key)) return;
        my_character_ = CharacterPickOrDefault(key, kGuestCharacter);
        settings_["my_character"] = my_character_;
        SaveChoices();
    }
    std::string host_character() const override { return PickCharacter(host_character_, kHostCharacter); }
    void set_host_character(const std::string& key) override {
        if (!Selectable(key)) return;
        host_character_ = CharacterPickOrDefault(key, kHostCharacter);
        settings_["host_character"] = host_character_;
        SaveChoices();
    }

    bool host(std::string& code_out, std::string& error_out) override {
        code_out.clear();
        if (!ReadyFor(error_out)) return false;
        if (!SteamClientRunning(*env_)) {
            error_out = "Start Steam and log in first. Your join code carries your Steam account.";
            return false;
        }
        const std::uint64_t self = OwnSteamId(*env_);
        if (!self && !env_->WineVersion().empty()) {
            error_out = "Your Steam account number was not found. Start DEATH STRANDING once on its own (same Proton prefix as this launcher), "
                        "then try again.";
            return false;
        }
        // Round 49 (M2 G09): the host's secret is kept (launcher-settings.json "host_secret", never logged; Collect logs
        // redacts it): Host again gives the same code, so the partner's saved code keeps working. "New code" drops it.
        std::string secret = SavedSecret();
        const bool fresh = secret.empty();
        if (fresh) secret = NewSecret();
        const std::string code = FormatJoinCode(secret, self, JoinCodeVersion(ST_LAUNCHER_VERSION));
        if (code.empty()) {
            error_out = "Could not make a join code from your Steam account. Restart Steam, then try again.";
            return false;
        }
        if (fresh) {
            settings_["host_secret"] = secret;
            SaveChoices();
            LauncherLog(*env_, paths_, "host_code=new");
        } else {
            LauncherLog(*env_, paths_, "host_code=kept");
        }
        SessionIni ini = BaseIni("host");
        ini.secret = secret;
        ini.host_save = debug_.host_save;   // the host plays on its own saves either way; the mod then offers them to the guest
        ini.world_sync = debug_.share_world;   // shared structures, ladders and ropes (written with host_save)
        if (!ApplyTransport(ini, error_out)) return false;
        // Friendly visits (Play > Host, "Allow friendly visitors"; off by default): Steam lobbies, with host_save only.
        if (debug_.allow_visitors && debug_.host_save && ini.transport == "steam") {
            ini.visits = true;
            ini.visit_len_s = debug_.visit_minutes * 60;
            ini.visit_lobby = true;
            ini.visit_blocked = debug_.visit_blocked;
        }
        session_visit_ = false;
        if (!StartSession(ini, Role::host, error_out)) return false;
        code_ = code;
        code_out = code;
        return true;
    }

    CodeCheck check_code(const std::string& code) const override {
        return CheckJoinCode(code, OwnSteamId(*env_), JoinCodeVersion(ST_LAUNCHER_VERSION));
    }

    // Round 49 (M2 G09): the kept host secret ("" when none or not a canonical secret).
    std::string SavedSecret() const {
        const std::string s = settings_.Str("host_secret");
        return FormatJoinCode(s, kSteamIdBase + 1).empty() ? std::string() : s;
    }
    bool has_saved_code() const override { return !SavedSecret().empty(); }
    bool new_code(std::string& error_out) override {
        error_out.clear();
        if (phase_ == Phase::launching || phase_ == Phase::in_game) {   // (split screen has a secret of its own)
            error_out = "End the session first: the running game uses the current code.";
            return false;
        }
        settings_["host_secret"] = NewSecret();
        SaveChoices();
        LauncherLog(*env_, paths_, "host_code=renewed");
        return true;
    }

    bool join(const std::string& code, std::string& error_out) override {
        if (!ReadyFor(error_out)) return false;
        const CodeCheck check = check_code(code);
        if (!check.ok) {
            error_out = check.message.empty() ? "Paste the code your partner sent you." : check.message;
            return false;
        }
        std::string secret;
        std::uint64_t host = 0;
        if (!ParseJoinCode(code, secret, host)) {
            error_out = "That code doesn't work. Ask your partner to send it again.";
            return false;
        }
        SessionIni ini = BaseIni("guest");
        ini.secret = secret;
        ini.peer_steamid = Decimal(host);
        if (!ApplyTransport(ini, error_out)) return false;
        // The guest never has a save (round 33): Join always runs this game on the host's save, from the private coop-guest
        // folder (a dummy folder wiped each session; never your own saves). The Debug option "Host holds the save" is the
        // host's and the Local test's only; the mod refuses any guest without the redirect.
        if (!PrepareCoopGuest(ini, error_out)) return false;
        ini.world_sync = debug_.share_world;   // shared structures, ladders and ropes: both games must have it (the mod's HELLO)
        ini.story_guest_lock = debug_.guest_orders_lock ? 3 : 0;   // round 39 G41: her copy never completes orders alone
        ini.strip_order_cargo = debug_.strip_order_cargo ? 1 : 0;  // round 40 G50: her copy of his order cargo goes after each load
        ini.guest_kit = debug_.guest_kit ? 1 : 0;                  // round 42 G62: her own kit across loads of his save
        ini.fun_expected = kOnlineGuestFun;
        session_visit_ = false;
        return StartSession(ini, Role::join, error_out);
    }

    // Friendly visits (Play > Join, "Visit someone"): a guest with no code (visit=1), on the coop-guest sandbox like Join.
    bool visit(std::string& error_out) override {
        if (!ReadyFor(error_out)) return false;
        error_out = VisitEpisodeProblem(debug_.visit_ep_max);   // the spoiler filter: never "any episode" by default
        if (!error_out.empty()) return false;
        if (transport_ != Transport::steam) {
            error_out = "Visits go through Steam: switch Connection to Steam (Advanced).";
            return false;
        }
        if (!SteamClientRunning(*env_)) {
            error_out = "Start Steam and log in first: visits find a host through Steam.";
            return false;
        }
        SessionIni ini = BaseIni("guest");
        ini.transport = "steam";
        ini.visit = true;
        ini.visit_lobby = true;
        ini.visit_ep_max = debug_.visit_ep_max;   // 1..15 (VisitEpisodeProblem above refuses 0: the mod's 0 matches no host)
        ini.visit_blocked = debug_.visit_blocked;
        // The visitor never runs on her own saves: the same private folder as Join (the mod refuses visit=1 without it).
        if (!PrepareCoopGuest(ini, error_out)) return false;
        ini.world_sync = debug_.share_world;
        ini.story_guest_lock = debug_.guest_orders_lock ? 3 : 0;
        ini.strip_order_cargo = debug_.strip_order_cargo ? 1 : 0;
        ini.guest_kit = debug_.guest_kit ? 1 : 0;
        session_visit_ = true;
        if (StartSession(ini, Role::join, error_out)) return true;
        session_visit_ = false;
        return false;
    }
    bool session_visit() const override { return session_visit_; }

    VisitTally visit_tally() const override {
        VisitTally t;
        const std::wstring path = JoinPath2(paths_.mod, L"visit-tally.txt");
        if (!IsFile(path)) return t;
        const std::string text = ReadTail(path, 256 * 1024);
        std::size_t at = 0;
        while (at < text.size()) {
            std::size_t end = text.find('\n', at);
            if (end == std::string::npos) end = text.size();
            const std::string line = text.substr(at, end - at);
            if (line.rfind("helped ", 0) == 0) ++t.helped;
            else if (line.rfind("helper ", 0) == 0) ++t.helpers;
            at = end + 1;
        }
        return t;
    }

    bool solo_test(std::string& error_out) override {
        if (!ReadyFor(error_out)) return false;
        // The echo needs no partner: loopback UDP, so nothing reaches the network or Steam.
        SessionIni ini = BaseIni("echo");
        Loopback(ini);
        return StartSession(ini, Role::echo, error_out);
    }

    bool debug_solo(std::string& error_out) override {
        if (!ReadyFor(error_out)) return false;
        // No partner and no network; loopback in case the mod opens its transport anyway.
        SessionIni ini = BaseIni("solo");
        ini.debug_menu = true;   // the menu is the point of "debug tools only", whatever the checkbox says
        Loopback(ini);
        return StartSession(ini, Role::solo, error_out);
    }

    bool cancel_launch(std::string& error_out) override {
        if (phase_ != Phase::launching) {
            error_out = "The game is already running. Quit it from the game's menu.";
            return false;
        }
        if (AnyGameRunningIn(*env_, paths_.game)) {
            error_out = "The game has already started. Quit it from the game's menu; co-op tidies up after it.";
            return false;
        }
        const CleanupResult r = CleanupSession(*env_, paths_);
        if (!r.ran) {
            error_out = r.message;
            return false;
        }
        LauncherLog(*env_, paths_, "launch=cancelled");
        EndSessionState();
        phase_ = Phase::ready;
        return true;
    }

    bool end_session(std::string& error_out) override {
        if (AnyGameRunningIn(*env_, paths_.game)) {
            error_out = "DEATH STRANDING is running. Quit it from the game's menu first; co-op tidies up after it.";
            return false;
        }
        const CleanupResult r = CleanupSession(*env_, paths_);
        if (!r.ran) {
            error_out = r.message;
            return false;
        }
        if (r.ini_kept) {
            error_out = r.message;
            return false;
        }
        if (split_.running) FinishSplit();   // Steam had not started player 1's game yet
        EndSessionState();
        if (phase_ == Phase::launching || phase_ == Phase::in_game || phase_ == Phase::after_game) phase_ = Phase::ready;
        pending_ = false;
        return true;
    }

    Role session_role() const override { return role_; }
    Transport session_transport() const override { return session_transport_; }
    std::string join_code() const override { return role_ == Role::host && SessionPhase() ? code_ : std::string(); }
    // Round 48 (M14 G25): a code from Steam's Join Game (join-request.txt), once.
    std::string take_join_request() override {
        std::string out;
        out.swap(join_request_);
        return out;
    }
    LinkView link() const override { return link_; }
    bool session_pending() const override { return pending_; }

    std::string mod_dir() const override { return Utf8(paths_.mod); }
    std::string mod_log_path() const override { return Utf8(paths_.mod_log); }

    DebugOptions debug_options() const override { return debug_; }
    void set_debug_options(const DebugOptions& options) override {
        debug_ = ClampDebugOptions(options);
        DebugOptionsToSettings(debug_, settings_);
        SaveChoices();
    }
    FunSettings fun_settings() const override { return fun_; }
    void set_fun_settings(const FunSettings& settings) override {
        const FunSettings next = NormalizeFun(settings);
        if (next == fun_) return;
        fun_ = next;
        FunToSettings(fun_, settings_);
        SaveChoices();
    }
    std::string mod_log_tail(std::size_t max_bytes) const override {
        if (!IsFile(paths_.mod_log)) return {};
        return ReadTail(paths_.mod_log, max_bytes);
    }
    bool has_crash_report() const override { return crash_present_; }
    bool crash_report(std::string& text_out) const override {
        text_out.clear();
        return IsFile(paths_.crash_report) && ReadTextShared(paths_.crash_report, text_out, 4u << 20);
    }

    bool set_mod_enabled(bool enabled, std::string& error_out) override {
        if (SessionPhase() || split_.running) {
            error_out = "A game session is running. Switch the mod on or off after the game has closed.";
            return false;
        }
        if (UpdateRunning()) {
            error_out = kUpdateRunningText;
            return false;
        }
        if (!SetModEnabled(*env_, paths_, package_, enabled, error_out)) return false;
        LauncherLog(*env_, paths_, std::string("mod ") + (enabled ? "enabled" : "disabled"));
        Recheck();
        return true;
    }

    bool clear_session(std::string& error_out) override {
        if (AnyGameRunningIn(*env_, paths_.game)) {
            error_out = "DEATH STRANDING is running. Quit it from the game's menu first.";
            return false;
        }
        const CleanupResult r = CleanupSession(*env_, paths_);
        if (!r.ran) {
            error_out = r.message;
            return false;
        }
        // Also a session.ini written by hand or by tools\deploy.ps1: the player asked for it.
        if (IsFile(paths_.session_ini) && !DeleteFileChecked(paths_.session_ini)) {
            error_out = "session.ini could not be deleted (is it open in another program?).";
            return false;
        }
        LauncherLog(*env_, paths_, "session=cleared");
        if (split_.running) FinishSplit();
        EndSessionState();
        if (SessionPhase()) phase_ = Phase::ready;
        pending_ = false;
        return true;
    }

    // Round 49 (M15 G132): the once-per-crash notice (core_install FindCrashEvidence against settings "crash_seen_ms").
    std::string crash_notice() const override { return crash_notice_; }
    void dismiss_crash_notice() override {
        if (crash_notice_.empty()) return;
        crash_notice_.clear();
        settings_["crash_seen_ms"] = crash_newest_ms_;
        SaveChoices();
        LauncherLog(*env_, paths_, "crash_notice=dismissed");
    }

    bool collect_logs(bool include_dumps, std::string& path_out, std::string& error_out) override {
        std::string summary;
        summary += "Stranded Together launcher " + version() + "\n";
        summary += "Windows " + env_->OsVersion() + "\n";
        summary += std::string("phase=") + PhaseName(phase_) + "\n";
        summary += std::string("game_found=") + (checks_.game_found ? "1" : "0") + " version_tested=" + (checks_.version_tested ? "1" : "0") +
                   " mod_present=" + (checks_.mod_present ? "1" : "0") + " steam_running=" + (checks_.steam_running ? "1" : "0") + "\n";
        summary += std::string("mod_state=") + ModStateName(checks_.mod_state) + " package=" +
                   (package_.present ? (package_.ok ? package_.build_id : std::string("damaged")) : std::string("none")) + "\n";
        summary += "debug: echo_delay_s=" + std::to_string(debug_.echo_delay_s) + " echo_offset_m=" + std::to_string(debug_.echo_offset_m) +
                   " send_hz=" + std::to_string(debug_.send_hz) + " interp_delay_ms=" + std::to_string(debug_.interp_delay_ms) +
                   " partner_activate=" + (debug_.partner_activate ? "1" : "0") + " verbose=" + (debug_.verbose ? "1" : "0") +
                   " debug_menu=" + (debug_.debug_menu ? "1" : "0") + " key=" + FunctionKeyName(debug_.debug_menu_key) +
                   " host_save=" + (debug_.host_save ? "1" : "0") + " backup_host_saves=" + (debug_.backup_host_saves ? "1" : "0") + "\n";
        summary += std::string("transport=") + TransportName(transport_) + "\n";
        {
            const UpdateInfo u = update_info();
            summary += std::string("update=") + UpdateStatusName(u.status) + " auto_check=" + (u.auto_check ? "1" : "0") +
                       (u.latest_version.empty() ? std::string() : " latest=" + u.latest_version) + "\n";
        }
        if (SessionPhase()) summary += "session_role=" + RoleIniName(role_) + " link_state=" + link_.state + "\n";
        if (!last_error_.empty()) summary += "last_error=" + last_error_ + "\n";
        CollectOptions options;
        options.summary = summary;
        options.include_dumps = include_dumps;
        if (local_.running) options.role = "local";
        else if (split_.running) options.role = "split";
        else if (SessionPhase()) options.role = role_ == Role::host ? "host" : role_ == Role::join ? "guest" : "solo";
        CollectResult result;
        const bool ok = CollectLogs(*env_, paths_, options, result, error_out);
        path_out = result.path;
        LauncherLog(*env_, paths_, std::string("collect_logs ok=") + (ok ? "1" : "0") + " files=" + std::to_string(result.entries.size()) +
                                       " missing=" + std::to_string(result.missing.size()) + " dumps=" + std::to_string(result.dumps.size()) +
                                       (result.dumps_packed ? " (packed)" : ""));
        if (ok) dismiss_crash_notice();   // the notice asked for exactly this
        return ok;
    }

    // ---- Round 49 (M15 G133 = M2 G23): Tools > Save backups --------------------------------------------------------
    std::vector<SaveBackupRow> save_backups() const override {
        const std::int64_t now = env_->NowMs();
        if (backups_dirty_ || now < backups_at_ || now - backups_at_ >= 3000) {
            backups_dirty_ = false;
            backups_at_ = now;
            backups_.clear();
            const std::uint32_t me = Account();
            for (const HostBackupInfo& b : ListHostBackups(paths_)) {
                SaveBackupRow row;
                row.name = Utf8(b.name);
                row.when = BackupWhen(b.name);
                row.kind = b.reason == "restore" ? "Before a restore (undo)" : "Before co-op";
                const double mb = static_cast<double>(b.bytes) / (1024.0 * 1024.0);
                char size[32];
                if (mb >= 10.0) std::snprintf(size, sizeof size, "%.0f MB", mb);
                else if (mb >= 0.1) std::snprintf(size, sizeof size, "%.1f MB", mb);
                else std::snprintf(size, sizeof size, "%llu KB", static_cast<unsigned long long>((b.bytes + 1023) / 1024));
                row.detail = std::to_string(b.slots) + (b.slots == 1 ? " save slot, " : " save slots, ") + size;
                if (b.reason == "restore" && !b.restored_from.empty()) row.detail += "; then " + BackupWhen(b.restored_from) + " was restored";
                row.restorable = me != 0 && std::find(b.accounts.begin(), b.accounts.end(), me) != b.accounts.end();
                if (!row.restorable)
                    row.note = me == 0 ? "Start Steam and log in to restore" : b.accounts.empty() ? "Holds no saves" : "Another Steam account's saves";
                backups_.push_back(row);
            }
        }
        return backups_;
    }
    std::string save_backups_dir() const override { return Utf8(HostBackupsDir(paths_)); }

    bool restore_save_backup(const std::string& name, std::string& message_out, std::string& error_out) override {
        message_out.clear();
        backups_dirty_ = true;
        if (UpdateRunning()) {
            error_out = kUpdateRunningText;
            return false;
        }
        // any ds.exe (also one of another game folder: it would use the same save folder)
        if (SessionPhase() || local_.running || split_.running || AnyGameRunningIn(*env_, paths_.game) || !env_->GameProcesses().empty()) {
            error_out = "DEATH STRANDING is running (or a co-op session is on). Quit the game first: a restore replaces the save "
                        "folder the game uses.";
            return false;
        }
        const std::uint32_t account = Account();
        if (!account) {
            error_out = "Start Steam and log in first: a backup goes back into your Steam account's save folder.";
            return false;
        }
        const std::wstring wname = Wide(name);
        const std::string stamp = FormatStamp(env_->LocalTime(env_->NowMs()));
        HostRestoreReport report;
        const bool ok = RestoreHostBackup(paths_, RealSaveRoot(), account, wname, stamp, kHostBackupsKept, report, error_out);
        // the backup names are local time stamps; no account, path or file name goes into the log
        const auto stamp_like = [](const std::string& s) {
            if (s.size() < 15 || s.size() > 18) return false;
            for (char c : s)
                if ((c < '0' || c > '9') && c != '-') return false;
            return true;
        };
        LauncherLog(*env_, paths_, std::string("save_restore ok=") + (ok ? "1" : "0") + " from=" + (stamp_like(name) ? name : std::string("?")) +
                                       " undo=" + (report.undo_dir.empty() ? std::string("none") : Utf8(LeafOf(report.undo_dir))) +
                                       " slots=" + std::to_string(report.slots) + " files=" + std::to_string(report.files) +
                                       " autocloud=" + (report.kept_autocloud ? "kept" : "none") + " verified=" + (report.verified ? "1" : "0") +
                                       (report.old_left ? " old_left=1" : ""));
        if (!ok) return false;
        message_out = "Your saves are back as they were on " + BackupWhen(wname) + " (" + std::to_string(report.slots) +
                      (report.slots == 1 ? " save slot)." : " save slots).");
        message_out += report.undo_dir.empty() ? std::string(" You had no saves before, so there is nothing to undo.")
                                               : " To undo this, restore the backup of " + BackupWhen(LeafOf(report.undo_dir)) +
                                                     " (Before a restore).";
        message_out += " If Steam asks about a cloud conflict when the game starts, keep the files on this PC (Local).";
        if (report.old_left)
            message_out += " The replaced folder (DeathStrandingDC\\<your account number>.st-old) could not be deleted; you can delete it.";
        return true;
    }

    // ---- Updates ------------------------------------------------------------------------
    UpdateInfo update_info() const override {
        std::lock_guard<std::mutex> lock(update_mutex_);
        UpdateInfo info = update_;
        info.updated_to = updated_to_;
        info.auto_check = auto_check_;
        return info;
    }

    // ---- Debug > Test saves -----------------------------------------------------------------
    TestSaveView test_save() const override {
        TestSaveView v;
        v.folder = test_folder_;
        v.folder_ok = test_check_.ok;
        v.folder_note = test_folder_.empty() ? std::string("No test save picked yet.") : test_check_.note;
        v.use_for_all = test_use_;
        v.seeded = test_seeded_;
        v.sandbox_dir = Utf8(JoinPath2(paths_.mod, L"sandbox"));
        v.result = test_result_;
        v.tone = test_tone_;
        return v;
    }

    bool set_test_save_folder(const std::string& folder, std::string& error_out) override {
        if (folder.empty()) {
            test_folder_.clear();
            test_check_ = SeedCheck{};
            SaveTestChoices();
            return true;
        }
        // The launcher's own copies are deleted below when the folder changes (and by Reset test saves):
        // picking one would delete the save the user just picked.
        if (PathInside(FullPath(Wide(folder)), FullPath(JoinPath2(paths_.mod, L"sandbox")))) {
            error_out = "That folder is one of the launcher's own test copies, which it deletes when you reset or change the test save. "
                        "Pick the original save folder instead (for example the one you downloaded).";
            return false;
        }
        const SeedCheck check = CheckSeedFolder(Wide(folder));
        if (!check.ok) {
            error_out = check.note;
            return false;
        }
        if (local_.running || split_.running || SessionPhase() || AnyGameRunningIn(*env_, paths_.game)) {
            error_out = "Quit DEATH STRANDING first: the test save copy is in use.";
            return false;
        }
        const bool changed = !IEquals(Wide(folder), Wide(test_folder_));
        test_folder_ = folder;
        test_check_ = check;
        SaveTestChoices();
        if (changed) {
            // A new test save: the old copies were seeded from the previous folder.
            std::string ignored;
            for (const char* name : {kTestSaveSandbox, kLocalHostSandbox, kLocalGuestSandbox, kLocalGuest2Sandbox})
                ResetSandbox(paths_, GetSandboxPaths(paths_, name), ignored);
        }
        RefreshTestSave();
        LauncherLog(*env_, paths_, "test_save=folder_set slots=" + std::to_string(check.slots));
        return true;
    }

    void set_use_test_save(bool on) override {
        test_use_ = on;
        SaveTestChoices();
    }

    bool play_test_save(std::string& error_out) override {
        if (!ReadyFor(error_out)) return false;
        SessionIni ini = BaseIni("solo");
        ini.debug_menu = true;
        Loopback(ini);
        if (!PrepareSandbox(ini, kTestSaveSandbox, error_out)) return false;
        return StartSession(ini, Role::solo, error_out);
    }

    bool reset_test_saves(std::string& error_out) override {
        if (local_.running || split_.running || SessionPhase() || AnyGameRunningIn(*env_, paths_.game)) {
            error_out = "Quit DEATH STRANDING first: the test save copies are in use.";
            return false;
        }
        for (const char* name : {kTestSaveSandbox, kLocalHostSandbox, kLocalGuestSandbox, kLocalGuest2Sandbox})
            if (!ResetSandbox(paths_, GetSandboxPaths(paths_, name), error_out)) return false;
        RefreshTestSave();
        test_result_.clear();
        LauncherLog(*env_, paths_, "test_save=reset");
        return true;
    }

    LocalTestView local_test() const override {
        LocalTestView v;
        v.running = local_.running;
        v.host_pid = local_.host_pid;
        v.guest_pid = local_.guest_pid;
        v.host_state = local_.host_state;
        v.guest_state = local_.guest_state;
        v.headline = local_.headline;
        v.detail = local_.detail;
        v.features_off = local_.running ? local_.features_off : std::string();
        v.tone = local_.tone;
        v.host_pad = local_host_pad_;
        v.fps = local_fps_;
        v.host_character = PickCharacter(local_host_character_, kHostCharacter);
        v.guest_character = PickCharacter(local_guest_character_, kGuestCharacter);
        v.second_guest = local_second_guest_;
        v.guest2_pid = local_.guest2_pid;
        v.guest2_state = local_.guest2_state;
        return v;
    }

    void set_local_test_host_pad(bool on) override {
        local_host_pad_ = on;
        SaveTestChoices();
    }
    void set_local_test_second_guest(bool on) override {
        if (local_.running) return;
        local_second_guest_ = on;
        SaveTestChoices();
    }
    void set_local_test_fps(int fps) override {
        local_fps_ = LocalTestFps(fps);
        SaveTestChoices();
    }
    void set_local_test_host_character(const std::string& key) override {
        if (!Selectable(key)) return;
        local_host_character_ = CharacterPickOrDefault(key, kHostCharacter);
        SaveTestChoices();
    }
    void set_local_test_guest_character(const std::string& key) override {
        if (!Selectable(key)) return;
        local_guest_character_ = CharacterPickOrDefault(key, kGuestCharacter);
        SaveTestChoices();
    }

    bool start_local_test(std::string& error_out) override {
        if (!ReadyFor(error_out)) return false;
        if (local_.running) {
            error_out = "The local two-player test is already running.";
            return false;
        }
        if (!SteamClientRunning(*env_)) {
            error_out = "Start Steam and log in first: both games sign in with your Steam account.";
            return false;
        }
        // Both games: their own sandbox copy (the test save, or a copy of your own saves), low-quality
        // windowed graphics, a frame cap, loopback UDP between them, the input split.
        const SeedCheck* seed = test_check_.ok ? &test_check_ : nullptr;
        const std::wstring real = RealSaveRoot();
        const bool host_save = debug_.host_save;
        SessionGuestReport guest_report;
        const bool second_guest = local_second_guest_;
        for (const char* name : {kLocalHostSandbox, kLocalGuestSandbox, kLocalGuest2Sandbox}) {
            if (!second_guest && std::string(name) == kLocalGuest2Sandbox) continue;
            const SandboxPaths sp = GetSandboxPaths(paths_, name);
            const bool guest_folder = std::string(name) == kLocalGuestSandbox || std::string(name) == kLocalGuest2Sandbox;
            if (guest_folder && host_save) {
                // The host-held save: the guest game gets the host's save over the link, as an online guest does. Its
                // folder is prepared like coop-guest every time (slots and incoming\ wiped, your profile kept).
                SessionGuestReport guest2_report;
                if (!SeedSessionGuest(paths_, real, Account(), std::string(name) == kLocalGuestSandbox ? guest_report : guest2_report, error_out, name))
                    return false;
            } else if (!SandboxSeeded(sp) || (guest_folder && SandboxIsSessionGuest(sp))) {
                // (a guest folder left without slots by a host-save local test gets its test-save copy back)
                if (!SeedSandbox(paths_, sp, seed, real, Account(), seed ? test_folder_ : std::string("your own saves"), error_out))
                    return false;
            }
            std::string werr;
            // Every time: the game rewrites this file on exit (fullscreen again, its own size).
            std::string current;
            if (IsFile(sp.settings)) ReadTextShared(sp.settings, current);
            if (!WriteAtomic(sp.settings, LocalTestSettingsCfg(current, LocalTestGameFps(local_fps_)), true, werr)) {
                error_out = "Could not write the test games' graphics settings: " + werr;
                return false;
            }
        }
        LocalTestChoices choices;
        choices.name = name_;
        choices.host_character = local_host_character_;
        choices.guest_character = local_guest_character_;
        choices.host_pad = local_host_pad_;
        choices.fps = local_fps_;
        choices.textures_dir = TexturesDirForSession(settings_, paths_.game);
        choices.boots_look = BootsLookFromSettings(settings_);
        choices.room_outfit = RoomOutfitFromSettings(settings_);
        choices.textures_defaults = ReadyMadeFromSettings(settings_);
        choices.second_guest = second_guest;
        choices.fun = fun_;
        SessionIni host, guest, guest2;
        MakeLocalTestInis(debug_, choices, host, guest, guest2);
        DeleteFileChecked(JoinPath2(LocalDir(L"guest2"), L"session.ini"));
        for (const auto& [ini, dir] : {std::pair<const SessionIni*, std::wstring>{&host, LocalDir(L"host")}, {&guest, LocalDir(L"guest")},
                                       {&guest2, LocalDir(L"guest2")}}) {
            if (ini == &guest2 && !second_guest) continue;
            std::string text, werr;
            if (!MakeSessionIniText(*ini, text, error_out)) return false;
            CreateDirectories(dir);
            for (const wchar_t* stale : {L"link-status.json", L"sandbox-refused.txt", L"sandbox-active.txt"}) DeleteFileChecked(JoinPath2(dir, stale));
            if (!WriteAtomic(JoinPath2(dir, L"session.ini"), text, true, werr)) {
                error_out = "Could not write " + Utf8(JoinPath2(dir, L"session.ini")) + ": " + werr;
                return false;
            }
        }
        real_before_ = SaveTreeManifest(real);
        std::uint32_t pid = 0;
        if (!env_->StartProcess(paths_.exe, paths_.game, LocalEnv(L"host"), pid) || !pid) {
            error_out = "DEATH STRANDING could not be started for the local test.";
            CleanupLocalIni();
            return false;
        }
        local_ = LocalTest{};
        local_.running = true;
        local_.host_save = host.host_save;
        local_.host_pid = pid;
        local_.started_ms = env_->NowMs();
        local_.guest_due_ms = local_.started_ms + kLocalGuestDelayMs;
        local_.second_guest = second_guest;
        local_.guest2_started = !second_guest;
        local_.headline = "Starting the first game (host)...";
        local_.detail = second_guest ? "The second game (guest) starts a few seconds later, then the third (second guest)."
                                     : "The second game (guest) starts a few seconds later. Each window shows the other player.";
        local_.tone = LinkView::Tone::neutral;
        test_result_.clear();
        LauncherLog(*env_, paths_, "local_test=start host_pid=" + std::to_string(pid) + (local_host_pad_ ? " host_pad=1" : "") +
                                       " fps=" + std::to_string(LocalTestGameFps(local_fps_)) + " guest_character=" + guest.my_character + " partner_body=" + host.partner_body +
                                       " host_save=" + (host.host_save ? "1" : "0") + (second_guest ? " second_guest=1 max_players=3" : "") +
                                       (host.host_save ? " guest_wiped_slots=" + std::to_string(guest_report.wiped_slots) + " guest_profile=" + guest_report.profile : std::string()));
        return true;
    }

    void set_auto_update_check(bool on) override {
        {
            std::lock_guard<std::mutex> lock(update_mutex_);
            auto_check_ = on;
        }
        settings_["auto_update_check"] = on;
        SaveChoices();
        LauncherLog(*env_, paths_, std::string("update auto_check=") + (on ? "1" : "0"));
    }

    void check_for_updates() override {
        {
            std::lock_guard<std::mutex> lock(update_mutex_);
            if (UpdateBusy(update_.status)) return;
            update_.status = UpdateStatus::checking;
            update_.error.clear();
            update_.error_after_check = false;
        }
        JoinUpdateThread();
        const std::string feed = FeedUrl();
        FeedOptions options;
        options.local_feed = feed != kReleasesUrl;
        const std::string current = version();
        RunUpdateJob([this, feed, options, current]() {
            std::string body, error;
            UpdateInfo found;
            const bool ok = Http().Get(feed, kMaxFeedBytes, body, error) && ParseReleasesFeed(body, current, found, error, options);
            std::lock_guard<std::mutex> lock(update_mutex_);
            if (!ok) {
                LauncherLog(*env_, paths_, "update=check_failed; error=" + error);
                update_.status = UpdateStatus::error;
                update_.error = "Could not check for updates. Check your internet connection, then try again.";
                update_.error_after_check = true;
                update_.download_url.clear();
                return;
            }
            update_ = found;
            LauncherLog(*env_, paths_, std::string("update=checked; status=") + UpdateStatusName(found.status) +
                                           (found.latest_version.empty() ? std::string() : "; latest=" + found.latest_version));
        });
    }

    void start_update() override {
        UpdateInfo target;
        {
            std::lock_guard<std::mutex> lock(update_mutex_);
            const bool retry = update_.status == UpdateStatus::error && !update_.error_after_check;
            if ((update_.status != UpdateStatus::available && !retry) || update_.download_url.empty() || update_.latest_version.empty()) return;
            const std::string blocked = UpdateBlocker();
            if (!blocked.empty()) {
                update_.status = UpdateStatus::error;
                update_.error = blocked;
                update_.error_after_check = false;
                LauncherLog(*env_, paths_, "update=refused; reason=game_or_session");
                return;
            }
            update_.status = UpdateStatus::downloading;
            update_.bytes_downloaded = 0;
            update_.progress = 0.0f;
            update_.error.clear();
            target = update_;
        }
        JoinUpdateThread();
        update_cancel_ = false;
        std::vector<std::wstring> args = {L"--after-update", std::to_wstring(env_->CurrentPid())};
        if (FeedUrl() != kReleasesUrl) {
            args.push_back(L"--update-feed");
            args.push_back(Wide(FeedUrl()));
        }
        LauncherLog(*env_, paths_, "update=start; version=" + target.latest_version + "; asset=" + target.asset_name);
        RunUpdateJob([this, target, args]() { UpdateJob(target, args); });
    }

    // ---- Tools > Fragile's textures ----
    std::wstring TexturesDir() const { return TexturesDirFromSettings(settings_); }

    TexturesView textures() const override {
        tex_wanted_ = true;   // the Tools page shows the card: tick() scans the folder once
        TexturesView v;
        const std::wstring dir = TexturesDir();
        v.folder = Utf8(dir);
        if (const json::Value* t = settings_.Find("textures"); t && t->is_object()) v.custom_folder = !t->Str("dir").empty();
        v.folder_note = TexturesFolderNote(dir, v.custom_folder, paths_.game);
        v.estimate = "about " + FormatMegabytes(st::tex::EstimatedBytes(TexturePreviewsFromSettings(settings_)));
        v.result = tex_result_;
        v.tone = tex_tone_;
        v.checking = tex_checking_;
        v.boots_own = BootsLookFromSettings(settings_) != "prop";
        v.room_black = RoomOutfitFromSettings(settings_) != "suit";
        v.ready_made = ReadyMadeFromSettings(settings_);
        v.auto_extract = AutoExtractFromSettings(settings_);
        v.auto_note = tex_auto_note_;
        // "by itself" only when it will: not for OneDrive, a cancel, 3 failures, an index that does not read...
        v.auto_will = start_.auto_extract_textures && v.auto_extract && AutoExtractWillRun(tex_auto_last_);
        if (tex_.extracting()) {
            const ExtractProgress p = tex_.progress();
            v.state = TexturesView::State::extracting;
            v.auto_running = tex_auto_;
            v.progress = p.total > 0 ? static_cast<float>(p.done) / static_cast<float>(p.total) : 0.0f;
            v.progress_text = p.current;
            // unticking the setting never stops a run half-way (a half-updated folder would wait for the next one)
            v.status = !tex_auto_ ? "Extracting..."
                       : v.auto_extract ? "Extracting automatically..."
                                        : "Extracting automatically: this run finishes, then no more automatic ones (the setting is off).";
            return v;
        }
        const TextureTasks::ScanResult r = tex_.scan();
        v.report = r.full ? r.report : std::string();
        if (!r.valid) {
            v.state = TexturesView::State::unknown;
            v.status = "Looking at the folder...";
            return v;
        }
        if (!r.extracted) {
            v.state = TexturesView::State::not_extracted;
            v.status = v.auto_will ? "Not extracted yet: the launcher does it by itself in the background." : "Not extracted yet.";
            return v;
        }
        v.edited = r.edited;
        const bool outdated = !r.table_ok || !r.extract_ok || r.game != st::tex::GameStamp(paths_.game);
        // the automatic extraction covers a Stranded Together update (the extract version, the table); a game update stays
        // the player's call (the pictures the mod reads are still checked against the manifest)
        const bool auto_covers = v.auto_will && (!r.table_ok || !r.extract_ok);
        v.state = outdated ? TexturesView::State::outdated : TexturesView::State::extracted;
        v.status = outdated ? std::string(auto_covers ? "Stranded Together was updated since the extraction: the launcher extracts again by itself."
                                                      : "The game or Stranded Together was updated since the extraction: press Extract textures again.")
                            : "Extracted " + r.extracted_at + ": " + std::to_string(r.colour_folders) + " suit colours, " +
                                  std::to_string(r.boot_folders) + " boot types.";
        if (!outdated && r.colour_folders) {
            v.status += v.ready_made ? " " + std::to_string(r.ready_made) + " ready-made colour" + (r.ready_made == 1 ? "" : "s")
                                     : std::string(" Ready-made colours are off (her own suit where nothing is painted)");
            if (r.painted_colours) v.status += ", " + std::to_string(r.painted_colours) + " folder" + (r.painted_colours == 1 ? "" : "s") + " painted by you";
            v.status += ".";
        }
        if (r.outdated_seeds)
            v.status += " " + std::to_string(r.outdated_seeds) + " unedited pictures are from an older game version: delete them to refresh.";
        return v;
    }

    bool extract_textures(std::string& error_out) override {
        if (tex_.extracting()) return error_out = "The textures are already being extracted.", false;
        if (AnyGameRunningIn(*env_, paths_.game) || local_.running || split_.running)
            return error_out = "Quit DEATH STRANDING first: the textures are extracted while the game is closed.", false;
        const std::wstring dir = TexturesDir();
        if (dir.empty()) return error_out = "Windows names no Documents folder: pick a folder with Change folder... first.", false;
        const std::string problem = TexturesFolderProblem(dir, paths_.game);
        if (!problem.empty()) return error_out = problem, false;
        if (!tex_.StartExtract(ExtractExe(), paths_.game, dir, TexturePreviewsFromSettings(settings_), error_out)) return false;
        tex_result_.clear();
        tex_tone_ = TexturesView::Tone::neutral;
        tex_auto_ = false;
        // by hand: the automatic extraction starts from zero again (its failures and a cancel are forgotten); if this run
        // fails too, it counts as the first failure (the automatic one then waits instead of trying the same at once)
        tex_auto_cancelled_ = false;
        tex_auto_note_.clear();
        tex_auto_key_ = AutoExtractKey(dir, st::tex::GameStamp(paths_.game));
        tex_auto_next_ms_ = 0;
        if (!AutoExtractRecordFromSettings(settings_).key.empty()) {
            StoreAutoExtractRecord(settings_, AutoExtractRecord{});
            SaveChoices();
        }
        LauncherLog(*env_, paths_, "textures=extract");
        return true;
    }

    void cancel_textures() override {
        if (!tex_.extracting()) return;
        tex_.Cancel();
        tex_cancelled_ = true;
    }

    void set_ready_made(bool on) override {
        json::Value t = json::Value::Object();
        if (const json::Value* old = settings_.Find("textures"); old && old->is_object()) t = *old;
        t["defaults"] = on;
        settings_["textures"] = t;
        SaveChoices();
        if (!tex_.extracting()) tex_.StartScan(TexturesDir(), tex_.scan().full, on);   // the status and a shown report in the new words
    }

    void set_auto_extract(bool on) override {
        json::Value t = json::Value::Object();
        if (const json::Value* old = settings_.Find("textures"); old && old->is_object()) t = *old;
        t["auto_extract"] = on;
        settings_["textures"] = t;
        SaveChoices();
        tex_auto_next_ms_ = 0;   // decide again at the next tick
        if (!on) tex_auto_note_.clear();
    }

    std::wstring ExtractExe() const { return start_.extract_exe.empty() ? SelfExePath() : start_.extract_exe; }

    // Round 9: the automatic extraction (core_textures.hpp DecideAutoExtract). Decided on the UI thread from the folder's
    // manifest, at most every few seconds; started with the same child as Extract textures.
    void TickAutoExtract() {
        if (!start_.auto_extract_textures || tex_.extracting()) return;
        if (phase_ != Phase::ready && !SessionPhase()) return;   // not in a game folder, or an install problem
        const std::int64_t now = env_->NowMs();
        if (now < tex_auto_next_ms_) return;
        tex_auto_next_ms_ = now + 5000;
        const std::wstring dir = TexturesDir();
        AutoExtractFacts f;
        f.enabled = AutoExtractFromSettings(settings_);
        f.manifest = ReadManifestFacts(dir);
        // a folder seen extracted (by any Stranded Together): if it loses its index later, filling it again is the player's call
        if (f.manifest.present && f.manifest.readable && RememberExtractedHere(settings_, dir)) SaveChoices();
        f.was_extracted = WasExtractedHere(settings_, dir);
        f.folder_usable = !dir.empty() && TexturesFolderProblem(dir, paths_.game).empty();
        f.onedrive = f.folder_usable && InOneDrive(dir);
        f.cancelled = tex_auto_cancelled_;
        const std::string stamp = st::tex::GameStamp(paths_.game);
        const std::string key = AutoExtractKey(dir, stamp);
        const AutoExtractRecord rec = AutoExtractRecordFromSettings(settings_);
        if (rec.key == key) f.failures = rec.failures, f.last_failure_s = rec.last_s;
        f.now_s = now / 1000;
        // the processes only when it would start (a cheap manifest read every few seconds otherwise)
        AutoExtractDecision d = DecideAutoExtract(f);
        std::uint64_t free_bytes = UINT64_MAX;
        if (d.what == AutoExtract::start) {
            f.game_running = SessionPhase() || local_.running || split_.running || AnyGameRunningIn(*env_, paths_.game);
            free_bytes = FreeBytesFor(dir);
            f.low_disk = free_bytes < kAutoExtractMinFreeBytes;
            d = DecideAutoExtract(f);
        }
        tex_auto_last_ = d.what;
        std::string note;
        switch (d.what) {
            case AutoExtract::not_needed:
            case AutoExtract::off:
            case AutoExtract::no_folder:   // the card's folder note says why
            case AutoExtract::busy:
                tex_auto_next_ms_ = now + 30000;
                break;
            case AutoExtract::look_again:   // another program holds the index for a moment: the next tick looks again
                break;
            case AutoExtract::unreadable:
                note = "Not extracted automatically: the folder's index file (.manifest.txt) does not read (damaged, or written by a newer "
                       "Stranded Together). Press Extract textures to extract again.";
                tex_auto_next_ms_ = now + 30000;
                break;
            case AutoExtract::gone:
                note = "The extracted textures are no longer in this folder (deleted, or its drive is missing), so they are not extracted again "
                       "by themselves: press Extract textures to get them back.";
                tex_auto_next_ms_ = now + 30000;
                break;
            case AutoExtract::low_disk:
                note = "Not extracted automatically: only " + FormatMegabytes(free_bytes) + " free on this drive (it needs " +
                       FormatMegabytes(kAutoExtractMinFreeBytes) + " free). Free some space, or press Extract textures.";
                tex_auto_next_ms_ = now + 60000;
                break;
            case AutoExtract::onedrive:
                note = "Not extracted automatically: this folder is synced by OneDrive. Press Extract textures if you want it here anyway.";
                tex_auto_next_ms_ = now + 30000;
                break;
            case AutoExtract::cancelled:   // the cancel's own result line says it (one line, not two)
                tex_auto_next_ms_ = now + 30000;
                break;
            case AutoExtract::gave_up:
                // the key holds this build's version, the game's stamp and the folder: any of them changing starts from zero
                note = "Automatic extraction stopped after " + std::to_string(kAutoExtractMaxFailures) + " tries" +
                       (rec.error.empty() ? std::string() : " (" + rec.error + ")") +
                       ". It tries again by itself after a Stranded Together or game update; press Extract textures to try now.";
                tex_auto_next_ms_ = now + 60000;
                break;
            case AutoExtract::retry_later: {
                const std::int64_t mins = std::max<std::int64_t>(1, (d.retry_at_s - f.now_s + 59) / 60);
                // the error once: a run started by hand already shows it as the card's result
                const bool show_error = !rec.error.empty() && tex_result_.empty();
                note = "The extraction did not finish" + (show_error ? " (" + rec.error + ")" : std::string()) + ". It tries again in " +
                       std::to_string(mins) + " minute" + (mins == 1 ? "" : "s") + " by itself (or press Extract textures).";
                tex_auto_next_ms_ = std::min(now + 30000, d.retry_at_s * 1000);
                break;
            }
            case AutoExtract::wait_game:
                note = std::string(f.manifest.present ? "Fragile's textures need extracting again (" + d.user_reason + ")"
                                                      : std::string("Fragile's textures are not extracted yet")) +
                       ": the launcher does it by itself once the game is closed and no session is running.";
                break;
            case AutoExtract::start: {
                std::string error;
                const bool previews = TexturePreviewsFromSettings(settings_);
                LauncherLog(*env_, paths_, "textures=auto-extract; reason=" + d.reason + "; failures_before=" + std::to_string(f.failures));
                if (tex_.StartExtract(ExtractExe(), paths_.game, dir, previews, error)) {
                    tex_auto_ = true;
                    tex_auto_key_ = key;
                    tex_result_.clear();
                    tex_tone_ = TexturesView::Tone::neutral;
                } else {
                    AutoFailed(key, error, true);
                }
                break;
            }
        }
        if (d.what != AutoExtract::start) tex_auto_note_ = note;
        else tex_auto_note_.clear();
    }

    // A failure for the automatic extraction's record (the next try waits). log: its own launcher.log line (a finished
    // child's failure is already in TickTextures' line). The new failure count.
    int AutoFailed(const std::string& key, const std::string& error, bool log) {
        AutoExtractRecord rec = AutoExtractRecordFromSettings(settings_);
        if (rec.key != key) rec = AutoExtractRecord{};
        rec.key = key;
        ++rec.failures;
        rec.last_s = env_->NowMs() / 1000;
        rec.error = error;
        StoreAutoExtractRecord(settings_, rec);
        SaveChoices();
        if (log) LauncherLog(*env_, paths_, "textures=auto-failed; failures=" + std::to_string(rec.failures) + "; error=" + error);
        tex_auto_next_ms_ = 0;
        return rec.failures;
    }

    bool check_textures(std::string& error_out) override {
        if (tex_.extracting()) return error_out = "Wait for the extraction to finish.", false;
        const std::wstring dir = TexturesDir();
        if (dir.empty()) return error_out = "No textures folder.", false;
        tex_.StartScan(dir, true, ReadyMadeFromSettings(settings_));
        tex_checking_ = true;
        return true;
    }

    bool textures_folder_for_open(std::string& path_out, std::string& error_out) override {
        const std::wstring dir = TexturesDir();
        if (dir.empty()) return error_out = "Windows names no Documents folder: pick a folder with Change folder... first.", false;
        const std::string problem = TexturesFolderProblem(dir, paths_.game);
        if (!problem.empty()) return error_out = problem, false;
        if (!IsDir(dir) && !CreateDirectories(dir)) return error_out = "Could not create " + Utf8(dir) + ".", false;
        path_out = Utf8(dir);
        return true;
    }

    void set_boots_look(bool own) override {
        json::Value t = json::Value::Object();
        if (const json::Value* old = settings_.Find("textures"); old && old->is_object()) t = *old;
        t["boots"] = std::string(own ? "own" : "prop");
        settings_["textures"] = t;
        SaveChoices();
    }

    void set_room_outfit(bool black) override {
        json::Value t = json::Value::Object();
        if (const json::Value* old = settings_.Find("textures"); old && old->is_object()) t = *old;
        t["room"] = std::string(black ? "black" : "suit");
        settings_["textures"] = t;
        SaveChoices();
    }

    bool set_textures_folder(const std::string& folder, std::string& error_out) override {
        if (tex_.extracting()) return error_out = "Wait for the extraction to finish.", false;
        if (!folder.empty()) {
            const std::string problem = TexturesFolderProblem(Wide(folder), paths_.game);
            if (!problem.empty()) return error_out = problem, false;
        }
        json::Value t = json::Value::Object();
        if (const json::Value* old = settings_.Find("textures"); old && old->is_object()) t = *old;
        t["dir"] = folder;
        settings_["textures"] = t;
        SaveChoices();
        tex_result_.clear();
        tex_auto_next_ms_ = 0;   // another folder: the automatic extraction decides again
        tex_auto_note_.clear();
        tex_.StartScan(TexturesDir(), false, ReadyMadeFromSettings(settings_));
        return true;
    }

    void TickTextures() {
        ExtractProgress p;
        int code = 0;
        if (tex_.TakeFinished(p, code)) {
            const bool was_auto = tex_auto_;
            tex_auto_ = false;
            const bool automatic = start_.auto_extract_textures && AutoExtractFromSettings(settings_);
            std::string failed;   // the launcher.log tail of a failure the automatic record counts
            if (tex_cancelled_) {
                // one line (the automatic note stays quiet about a cancel)
                tex_result_ = std::string("Extraction cancelled. Your edited pictures are untouched; press Extract textures to finish") +
                              (automatic ? " (it does not start by itself again until the launcher starts again)." : ".");
                tex_tone_ = TexturesView::Tone::warn;
                tex_auto_cancelled_ = true;   // either kind: no automatic one until the launcher starts next time
                tex_auto_next_ms_ = 0;
            } else if (code == 0 && p.finished) {
                const bool ready = ReadyMadeFromSettings(settings_) && !p.defaults_not_made;
                tex_result_ = std::string(was_auto ? "Extracted automatically: " : "Done: ") + std::to_string(p.written) + " pictures written (" +
                              FormatMegabytes(p.bytes) + ") in " + std::to_string((p.ms + 500) / 1000) + " s." +
                              (was_auto && ready ? " Fragile's ready-made colours are ready." : "") + (p.kept ? " Your edited pictures were kept." : "");
                if (!AutoExtractRecordFromSettings(settings_).key.empty()) {
                    StoreAutoExtractRecord(settings_, AutoExtractRecord{});
                    SaveChoices();
                }
                if (RememberExtractedHere(settings_, TexturesDir())) SaveChoices();
                if (p.defaults_replaced)
                    tex_result_ += " " + std::to_string(p.defaults_replaced) + " unpainted picture(s) now show the newest ready-made colours.";
                if (p.skipped) tex_result_ += " " + std::to_string(p.skipped) + " picture(s) could not be read (see launcher.log).";
                if (!p.note.empty()) tex_result_ += " " + p.note + ".";
                tex_tone_ = p.incomplete ? TexturesView::Tone::warn : TexturesView::Tone::good;
                // pictures left for the next extraction (another program had them open): the index says so, and the
                // automatic one waits like after a failure instead of trying the same at once
                if (p.incomplete && start_.auto_extract_textures && !tex_auto_key_.empty()) {
                    const std::string why = std::to_string(p.incomplete) + " unpainted picture(s) were open in another program";
                    failed = "; failures=" + std::to_string(AutoFailed(tex_auto_key_, why, false)) + "; error=" + why;
                }
            } else if (was_auto) {
                // quietly: a warn line on the card (no dialog); the next try waits (AutoExtractRetryAfterS)
                const std::string why = p.error.empty() ? "the extraction stopped (exit code " + std::to_string(code) + ")" : p.error;
                failed = "; failures=" + std::to_string(AutoFailed(tex_auto_key_, why, false)) + "; error=" + why;
                tex_result_.clear();
                tex_tone_ = TexturesView::Tone::neutral;
            } else {
                tex_result_ = p.error.empty() ? "The extraction stopped (exit code " + std::to_string(code) + ")." : p.error;
                tex_tone_ = TexturesView::Tone::bad;
                if (start_.auto_extract_textures && !tex_auto_key_.empty())
                    failed = "; failures=" + std::to_string(AutoFailed(tex_auto_key_, tex_result_, false)) + "; error=" + tex_result_;
            }
            LauncherLog(*env_, paths_, std::string(was_auto ? "textures=auto-" : "textures=") + (tex_cancelled_ ? "cancelled" : code == 0 ? "done" : "failed") + " exit=" +
                                           std::to_string(code) + " sets=" + std::to_string(p.sets) + " skipped=" + std::to_string(p.skipped) +
                                           " written=" + std::to_string(p.written) + " kept=" + std::to_string(p.kept) + " bytes=" +
                                           std::to_string(p.bytes) + " ms=" + std::to_string(p.ms) +
                                           (p.incomplete ? " incomplete=" + std::to_string(p.incomplete) : std::string()) + failed);
            tex_cancelled_ = false;
            tex_.StartScan(TexturesDir(), false, ReadyMadeFromSettings(settings_));
        }
        if (tex_wanted_ && !tex_scanned_ && !tex_.extracting()) {
            tex_scanned_ = true;
            tex_.StartScan(TexturesDir(), false, ReadyMadeFromSettings(settings_));
        }
        if (tex_checking_ && !tex_.scanning()) tex_checking_ = false;
        TickAutoExtract();
    }

    // Round 48 (M14 G25): the mod wrote <mod>/join-request.txt (Steam's Join Game started the game with a code, or a running
    // game got a friend's join request; native/mod/steam_invite_rules.hpp). Taken once (deleted) while no session runs here:
    // the code goes into the Join tab (take_join_request); the player still presses Join. Stale or bad ones are deleted.
    void PollJoinRequest(std::int64_t now) {
        const std::wstring path = paths_.mod + L"\\" + std::wstring(kJoinRequestFile, kJoinRequestFile + sizeof(kJoinRequestFile) - 1);
        if (!IsFile(path)) return;
        if ((phase_ != Phase::ready && phase_ != Phase::error) || split_.running) return;   // a session runs: it waits (and goes stale after 5 min)
        std::string text, invite;
        const bool read = ReadTextShared(path, text, 4096);
        DeleteFileW(path.c_str());
        const JoinRequestStatus st = read ? ParseJoinRequestFile(text, now, invite) : JoinRequestStatus::empty;
        std::fill(text.begin(), text.end(), '\0');
        if (st != JoinRequestStatus::ok) {
            LauncherLog(*env_, paths_, std::string("join_request=refused reason=") + JoinRequestStatusName(st));
            return;
        }
        const CodeCheck check = CheckJoinCode(invite, OwnSteamId(*env_));
        if (!check.ok) {
            LauncherLog(*env_, paths_, "join_request=refused reason=code");
            std::fill(invite.begin(), invite.end(), '\0');
            return;
        }
        join_request_ = invite;
        std::fill(invite.begin(), invite.end(), '\0');
        LauncherLog(*env_, paths_, "join_request=taken (Steam Join Game): the code is in the Join tab");
    }

    void tick() override {
        TickTextures();
        if (start_.check_on_start && !auto_checked_ && phase_ != Phase::not_in_game_folder) {
            auto_checked_ = true;   // at most once per launch; Check for updates is always there
            bool check = !start_.update_feed.empty();
            {
                std::lock_guard<std::mutex> lock(update_mutex_);
                check = check || auto_check_;
            }
            if (check) check_for_updates();
        }
        // Developer --update-now (with a loopback --update-feed): install what the check found, once.
        if (start_.update_now && !update_now_started_ && !start_.update_feed.empty() && update_info().status == UpdateStatus::available) {
            update_now_started_ = true;
            LauncherLog(*env_, paths_, "update=auto; reason=update_now");
            start_update();
        }
        const std::int64_t now = env_->NowMs();
        if (now >= next_check_ms_) {
            next_check_ms_ = now + kCheckEveryMs;
            checks_.steam_running = SteamClientRunning(*env_);
            checks_.steam_note = WineSteamNote(*env_);
            crash_present_ = IsFile(paths_.crash_report);
            if (phase_ != Phase::in_game && phase_ != Phase::launching) UpdateCrashNotice();   // round 49: a crash while this window was open
            if (phase_ == Phase::error || phase_ == Phase::ready) {
                // The DLL, its .disabled twin, package.json or the exe changed: check them again.
                if (ModSignature() != mod_sig_) Recheck();
                else if (phase_ == Phase::ready) AdoptSession();   // another window may have started a game
            }
            json::Value r;
            const bool active = ReadSessionRecord(paths_, r) && RecordIsActive(r);
            pending_ = active || IsFile(paths_.session_ini);
            record_lost_ = SessionPhase() && !(active && r.Str("session_id") == session_id_);
        }
        if (now >= next_join_poll_ms_) {  // round 48 (M14 G25): Steam's Join Game, handed over by the mod
            next_join_poll_ms_ = now + kJoinPollMs;
            PollJoinRequest(now);
        }
        TickLocalTest(now);
        TickSplit(now);
        if (session_sandbox_ && (phase_ == Phase::launching || phase_ == Phase::in_game) && IsFile(SandboxRefusedPath())) {
            // The mod ended the game in DllMain: the test-save redirect could not be installed.
            FinishSandboxCheck();
            CleanupSession(*env_, paths_);
            EndSessionState();
            phase_ = Phase::ready;
            pending_ = false;
        }
        if (session_sandbox_ && phase_ == Phase::in_game && sandbox_check_at_ && now >= sandbox_check_at_) {
            sandbox_check_at_ = 0;
            if (!IsFile(SandboxActivePath()) && !IsFile(SandboxRefusedPath())) {
                sandbox_unconfirmed_ = true;
                test_tone_ = TestSaveView::Tone::bad;
                test_result_ = "WARNING: the running game has not confirmed the test save (no sandbox-active.txt from the mod). It may be "
                               "running on your own saves: quit it without saving.";
                LauncherLog(*env_, paths_, "test_save=unconfirmed (no sandbox-active.txt " + std::to_string(kSandboxConfirmMs / 1000) +
                                               " s after the game started)");
            }
        }
        switch (phase_) {
        case Phase::launching: {
            if (AnyGameRunningIn(*env_, paths_.game)) {
                LauncherLog(*env_, paths_, "game=started");
                phase_ = Phase::in_game;
                gone_since_ = 0;
                if (session_sandbox_) sandbox_check_at_ = now + kSandboxConfirmMs;
            } else if (record_lost_) {
                // The helper gave up (the game never started) or another window cancelled.
                EndSessionState();
                phase_ = Phase::ready;
                last_error_.clear();
            }
            PollStatus(now);
            break;
        }
        case Phase::in_game: {
            if (AnyGameRunningIn(*env_, paths_.game)) {
                gone_since_ = 0;
            } else {
                if (!gone_since_) gone_since_ = now;
                if (now - gone_since_ >= kExitConfirmMs) {
                    LauncherLog(*env_, paths_, "game=exited");
                    CleanupSession(*env_, paths_);   // the helper may have done it already
                    FinishSandboxCheck();
                    FinishHostCheck();
                    phase_ = Phase::after_game;
                    after_until_ = now + kAfterGameMs;
                    link_ = LinkView{};
                    link_.headline = "The game has closed";
                    link_.detail = "Co-op is switched off again. Starting DEATH STRANDING from Steam now runs it unmodded.";
                    pending_ = false;
                    break;
                }
            }
            PollStatus(now);
            break;
        }
        case Phase::after_game:
            if (now >= after_until_) {
                EndSessionState();
                phase_ = Phase::ready;
            }
            break;
        default: break;
        }
    }

private:
    // ---- Updates ------------------------------------------------------------------------
    void InitUpdate() {
        auto_check_ = settings_.Bool("auto_update_check", true);
        update_.current_version = version();
        // What an update left behind: StrandedTogether.exe.old (the old launcher may still be exiting
        // right after a handoff), and *.st-new / *.st-old of an update that was ended half way.
        const bool old_gone = CleanOldExecutable(paths_, start_.after_update ? 5000 : 0);
        const std::size_t leftovers = IsFile(paths_.exe) ? CleanUpdateLeftovers(paths_) : 0;
        if (start_.after_update) {
            SemVer v;
            updated_to_ = ParseSemVer(version(), v) ? FormatSemVer(v) : version();
            LauncherLog(*env_, paths_, "update=finished; version=" + version() + (old_gone ? "" : "; old_exe=kept"));
        } else if (!old_gone) {
            LauncherLog(*env_, paths_, "update=old_exe_kept");
        }
        if (leftovers) LauncherLog(*env_, paths_, "update=leftovers_cleaned; count=" + std::to_string(leftovers));
        if (!start_.update_feed.empty() && !IsLoopbackUrl(start_.update_feed)) {
            LauncherLog(*env_, paths_, "update=feed_refused (not a loopback url)");
            start_.update_feed.clear();
        }
    }

    std::string FeedUrl() const { return start_.update_feed.empty() ? std::string(kReleasesUrl) : start_.update_feed; }

    HttpClient& Http() {
        std::call_once(http_once_, [this] {
            if (!seams_.http) seams_.http = MakeWinHttpClient("StrandedTogether-Launcher/" + version());
        });
        return *seams_.http;
    }

    void JoinUpdateThread() {
        if (update_thread_.joinable()) update_thread_.join();
    }

    void RunUpdateJob(std::function<void()> job) {
        if (seams_.synchronous) {
            job();
            return;
        }
        update_thread_ = std::thread(std::move(job));
    }

    // "" when Update now may install here, otherwise the player's sentence.
    std::string UpdateBlocker() const {
        if (phase_ == Phase::not_in_game_folder) return "Updates install into the game folder. Move the launcher there first.";
        if (SessionPhase() || split_.running || AnyGameRunningIn(*env_, paths_.game))
            return "Quit DEATH STRANDING first: the update replaces files the game uses. Then press Update now again.";
        return {};
    }

    // On the update thread (or inline): download, check, install, restart.
    void UpdateJob(const UpdateInfo& target, const std::vector<std::wstring>& args) {
        auto fail = [this](const std::string& sentence) {
            std::lock_guard<std::mutex> lock(update_mutex_);
            update_.status = UpdateStatus::error;
            update_.error = sentence;
            update_.error_after_check = false;
        };
        const std::wstring zip = JoinPath2(paths_.mod, L"update.zip");
        CreateDirectories(paths_.mod);
        std::string error;
        const std::uint64_t limit = target.download_size ? std::min<std::uint64_t>(target.download_size, kMaxUpdateZipBytes) : kMaxUpdateZipBytes;
        const bool downloaded = Http().Download(target.download_url, zip, limit, [this](const HttpProgress& p) {
            std::lock_guard<std::mutex> lock(update_mutex_);
            update_.bytes_downloaded = p.bytes;
            if (p.total) update_.download_size = p.total;
            update_.progress = update_.download_size ? static_cast<float>(static_cast<double>(p.bytes) / static_cast<double>(update_.download_size)) : 0.0f;
        }, &update_cancel_, error);
        if (update_cancel_) {
            DeleteFileChecked(zip);
            return;   // the window is closing
        }
        if (!downloaded) {
            LauncherLog(*env_, paths_, "update=download_failed; error=" + error);
            DeleteFileChecked(zip);
            fail("The update could not be downloaded. Check your internet connection, then try again.");
            return;
        }
        // The feed's own size and SHA-256 (GitHub's asset digest), when it gave them.
        std::string hex;
        std::uint64_t size = 0;
        const bool hashed = Sha256FileHex(zip, hex, &size);
        if (!hashed || (target.download_size && size != target.download_size) || (!target.asset_sha256.empty() && hex != target.asset_sha256)) {
            LauncherLog(*env_, paths_, std::string("update=download_mismatch; size=") + std::to_string(size) + (hashed ? "" : "; unreadable"));
            DeleteFileChecked(zip);
            fail("The downloaded update is damaged or incomplete. Nothing was changed. Try again later.");
            return;
        }
        {
            std::lock_guard<std::mutex> lock(update_mutex_);
            update_.status = UpdateStatus::applying;
            update_.progress = 1.0f;
        }
        ApplyOptions options;
        const std::shared_ptr<Env> env = env_;
        const std::wstring game = paths_.game;
        options.game_running = [env, game]() { return AnyGameRunningIn(*env, game); };
        options.start_new = [this, &args](std::string& start_error) {
            LauncherLog(*env_, paths_, "update=installed; starting the new launcher");
            if (seams_.relaunch) return seams_.relaunch(paths_.launcher_exe, args, start_error);
            return StartSuccessor(paths_.launcher_exe, args, paths_.game, kSuccessorReadyWaitMs, start_error);
        };
        ApplyReport report;
        if (!ApplyUpdate(paths_, zip, target.latest_version, options, report, error)) {
            DeleteFileChecked(zip);
            LauncherLog(*env_, paths_, std::string("update=apply_failed; reason=") + ApplyFailureName(report.failure) + "; error=" + error +
                                           "; restored=" + (report.restored ? "yes" : "no"));
            fail(ApplyFailureSentence(report));
            return;
        }
        LauncherLog(*env_, paths_, "update=handed_over; version=" + target.latest_version + "; files=" + std::to_string(report.files));
        std::lock_guard<std::mutex> lock(update_mutex_);
        update_.status = UpdateStatus::ready_to_restart;
    }

    static const char* PhaseName(Phase p) {
        switch (p) {
        case Phase::not_in_game_folder: return "not_in_game_folder";
        case Phase::error: return "error";
        case Phase::ready: return "ready";
        case Phase::launching: return "launching";
        case Phase::in_game: return "in_game";
        case Phase::after_game: return "after_game";
        }
        return "?";
    }

    bool SessionPhase() const { return phase_ == Phase::launching || phase_ == Phase::in_game || phase_ == Phase::after_game; }

    void LoadChoices() {
        debug_ = DebugOptionsFromSettings(settings_);
        fun_ = FunFromSettings(settings_);
        transport_ = settings_.Str("transport") == "udp" ? Transport::udp : Transport::steam;
        lan_.peer_ip = settings_.Str("udp_peer");
        const std::int64_t pl = settings_.Int("udp_port_local", kDefaultUdpPort);
        const std::int64_t pp = settings_.Int("udp_port_peer", kDefaultUdpPort);
        lan_.port_local = pl >= 1 && pl <= 65535 ? static_cast<int>(pl) : kDefaultUdpPort;
        lan_.port_peer = pp >= 1 && pp <= 65535 ? static_cast<int>(pp) : kDefaultUdpPort;
        name_ = settings_.Str("name");
        if (!name_.empty() && !IsValidPlayerName(name_)) name_.clear();
        // The stored picks: a hand-edited or no longer offered character, and the old default "sam"
        // from before Fragile (porter suit) became the guest's character, become kGuestCharacter
        // (GuestPickFromSettings). The marker goes into the next save.
        my_character_ = GuestPickFromSettings(settings_, settings_.Str("my_character"));
        host_character_ = CharacterPickOrDefault(settings_.Str("host_character"), kHostCharacter);
        if (const json::Value* t = settings_.Find("test_save"); t && t->is_object()) {
            test_folder_ = t->Str("folder");
            test_use_ = t->Bool("use", false);
            local_host_pad_ = t->Bool("host_pad", false);
            local_second_guest_ = t->Bool("second_guest", false);
            local_fps_ = LocalTestFps(static_cast<int>(t->Int("fps", kLocalTestFpsDefault)));
            local_guest_character_ = GuestPickFromSettings(settings_, t->Str("guest_character"));
            local_host_character_ = CharacterPickOrDefault(t->Str("host_character"), kHostCharacter);
        }
        if (settings_.Int("character_defaults", 0) < kCharacterDefaults) {
            // Migrated: the picks as read go back with the marker on the next save.
            settings_["my_character"] = my_character_;
            if (const json::Value* t = settings_.Find("test_save"); t && t->is_object())
                settings_["test_save"]["guest_character"] = local_guest_character_;
            settings_["character_defaults"] = kCharacterDefaults;
        }
        RefreshTestSave();
    }

    void SaveTestChoices() {
        json::Value t = json::Value::Object();
        t["folder"] = test_folder_;
        t["use"] = test_use_;
        t["host_pad"] = local_host_pad_;
        if (local_second_guest_) t["second_guest"] = true;   // (only when on: the file stays as before otherwise)
        t["fps"] = local_fps_;
        t["host_character"] = local_host_character_;
        t["guest_character"] = local_guest_character_;
        settings_["test_save"] = t;
        SaveChoices();
    }

    void RefreshTestSave() {
        test_check_ = test_folder_.empty() ? SeedCheck{} : CheckSeedFolder(Wide(test_folder_));
        test_seeded_ = SandboxSeeded(GetSandboxPaths(paths_, kTestSaveSandbox));
    }

    std::uint32_t Account() const {
        const std::uint64_t id = OwnSteamId(*env_);
        return id > 76561197960265728ull ? static_cast<std::uint32_t>(id - 76561197960265728ull) : 0u;
    }

    std::wstring SandboxRefusedPath() const { return JoinPath2(paths_.mod, L"sandbox-refused.txt"); }
    std::wstring SandboxActivePath() const { return JoinPath2(paths_.mod, L"sandbox-active.txt"); }
    // A test-save game must report its redirect (the mod writes sandbox-active.txt in DllMain, before
    // ds.exe's own code). Missing this long after the game started: the session.ini did not reach it.
    static constexpr std::int64_t kSandboxConfirmMs = 20000;

    // The test save for this session: seeded on first use, the real tree hashed before the game.
    bool PrepareSandbox(SessionIni& ini, const char* name, std::string& error) {
        if (!test_check_.ok) {
            error = test_folder_.empty() ? "Pick a test save folder first (Debug > Test saves)." : test_check_.note;
            return false;
        }
        const SandboxPaths sp = GetSandboxPaths(paths_, name);
        const std::wstring real = RealSaveRoot();
        if (!SandboxSeeded(sp) && !SeedSandbox(paths_, sp, &test_check_, real, Account(), test_folder_, error)) return false;
        ini.sandbox_saves = name;
        ini.sandbox_foreign_saves = true;   // a downloaded save belongs to another account; applied only after the redirect self-test
        real_before_ = SaveTreeManifest(real);
        std::string werr;
        WriteAtomic(JoinPath2(JoinPath2(paths_.mod, L"sandbox"), L"real-saves-before.txt"), real_before_, true, werr);
        DeleteFileChecked(SandboxRefusedPath());
        DeleteFileChecked(SandboxActivePath());   // the mod writes it again in DllMain of this game
        session_sandbox_ = true;
        sandbox_unconfirmed_ = false;
        sandbox_check_at_ = 0;
        test_seeded_ = true;
        LauncherLog(*env_, paths_, std::string("test_save=on sandbox=") + name);
        return true;
    }

    // The host-held save, guest (M1.2; round 33: every Join): the private coop-guest folder (its slots and incoming\ wiped,
    // your own profile, game settings and graphics settings copied on first use), session.ini's keys together (host_save,
    // sandbox_saves, sandbox_foreign_saves, appdir_settings: <game>\settings.cfg is read from the folder's copy), the real
    // tree hashed before the game (the same check as a test save after it).
    bool PrepareCoopGuest(SessionIni& ini, std::string& error) {
        const std::uint32_t account = Account();
        if (!account) {
            error = "Start Steam and log in first: the co-op save folder is made for your Steam account.";
            return false;
        }
        const std::wstring real = RealSaveRoot();
        SessionGuestReport report;
        if (!SeedSessionGuest(paths_, real, account, report, error)) return false;
        ini.host_save = true;
        ini.sandbox_saves = kCoopGuestSandbox;
        ini.sandbox_foreign_saves = true;   // the host's save belongs to the host's account; applied only after the redirect self-test
        ini.appdir_settings = true;   // the graphics settings: the folder's copy of <game>\settings.cfg (seeded once if missing)
        real_before_ = SaveTreeManifest(real);
        std::string werr;
        WriteAtomic(JoinPath2(JoinPath2(paths_.mod, L"sandbox"), L"real-saves-before.txt"), real_before_, true, werr);
        DeleteFileChecked(SandboxRefusedPath());
        DeleteFileChecked(SandboxActivePath());   // the mod writes it again in DllMain of this game
        session_sandbox_ = true;
        sandbox_unconfirmed_ = false;
        sandbox_check_at_ = 0;
        LauncherLog(*env_, paths_, "host_save=guest sandbox=" + std::string(kCoopGuestSandbox) + " wiped_slots=" + std::to_string(report.wiped_slots) +
                                       " wiped_incoming=" + (report.wiped_incoming ? "1" : "0") + " removed_accounts=" +
                                       std::to_string(report.removed_accounts) + " copied=" + std::to_string(report.copied) +
                                       " settings_cfg=" + (report.settings_cfg_copied ? "copied" : "kept") + " profile=" + report.profile +
                                       (report.refreshed ? " refreshed=" + std::to_string(report.refreshed) : std::string()) +
                                       (report.profile_error.empty() ? std::string() : " profile_error=\"" + report.profile_error + "\""));
        return true;
    }

    // The host-held save, host (M1.2, M1.8): the optional backup (D1-2) and the hash of every file of the real tree that
    // is not a save slot, compared after the game (FinishHostCheck). The host's game itself runs on the real saves.
    bool PrepareHostSave(std::string& error) {
        host_check_ = false;
        const std::wstring real = RealSaveRoot();
        std::string backup = "off";
        if (debug_.backup_host_saves) {
            HostBackupReport report;
            const std::string stamp = FormatStamp(env_->LocalTime(env_->NowMs()));
            if (!BackupHostSaves(paths_, real, Account(), stamp, kHostBackupsKept, report, error)) {
                LauncherLog(*env_, paths_, "host_save=backup_failed");
                error += " Turn off \"Back up my saves before co-op\" on the Debug page to host without a backup.";
                return false;
            }
            backup = report.dir.empty() ? std::string("nothing_to_copy")
                                        : "ok slots=" + std::to_string(report.slots) + " files=" + std::to_string(report.files) +
                                              " pruned=" + std::to_string(report.pruned) +
                                              (report.newer_named ? " later_stamped_kept=" + std::to_string(report.newer_named) +
                                                                        " (the clock was set back: backups are ordered by their seq)"
                                                                  : std::string());
        }
        backups_dirty_ = true;
        host_nonslot_before_ = NonSlotManifest(SaveTreeManifest(real));
        host_check_ = true;
        LauncherLog(*env_, paths_, "host_save=host backup=" + backup + " nonslot_files=" + std::to_string(SplitLines(host_nonslot_before_).size()));
        return true;
    }

    // After a hosted host-save game: every non-slot file of the real tree compared (launcher.log only; the game itself
    // may write its profile and settings, the mod writes nothing there).
    void FinishHostCheck() {
        if (!host_check_) return;
        host_check_ = false;
        const std::vector<std::string> changes = ManifestChanges(host_nonslot_before_, NonSlotManifest(SaveTreeManifest(RealSaveRoot())));
        std::string first;
        if (!changes.empty()) {
            // Account folders (all digits) never go into the log.
            std::string c = changes[0];
            std::string masked;
            for (std::size_t i = 0; i < c.size();) {
                std::size_t j = i;
                while (j < c.size() && c[j] >= '0' && c[j] <= '9') ++j;
                if (j > i && j - i >= 5) masked += "<id>", i = j;
                else masked += c[i++];
            }
            first = " first=" + masked;
        }
        LauncherLog(*env_, paths_, "host_save=checked nonslot_changed=" + std::to_string(changes.size()) + first);
    }

    // After a game on a sandbox: did it refuse, and is the real save tree what it was?
    // local: the local two-player test (its games' refusals are in instances\host|guest; a
    // "Play with test save" game's in the mod folder: never another mode's leftover file).
    std::string CheckRealSaves(TestSaveView::Tone& tone, bool local) {
        std::string text;
        if (local ? ReadLocalRefusal(text) : ReadTextShared(SandboxRefusedPath(), text, 1u << 16)) {
            std::string reason;
            for (const std::string& l : SplitLines(text))
                if (StartsWith(l, "reason=")) reason = l.substr(7);
            tone = TestSaveView::Tone::bad;
            return "The game refused to start with the test save, so it never touched any save: " +
                   (reason.empty() ? std::string("the save redirect could not be installed.") : reason);
        }
        const std::vector<std::string> changes = ManifestChanges(real_before_, SaveTreeManifest(RealSaveRoot()));
        if (!local && sandbox_unconfirmed_) {
            tone = TestSaveView::Tone::bad;
            return "The game never confirmed the test save (the mod wrote no sandbox-active.txt), so it may have run on your own saves" +
                   (changes.empty() ? std::string(" (your save folder is unchanged).")
                                    : " (" + std::to_string(changes.size()) + " file(s) changed in your save folder, e.g. " + changes[0] + ").");
        }
        if (changes.empty()) {
            tone = TestSaveView::Tone::good;
            return "Your own saves were not changed (every file checked by SHA-256 before and after).";
        }
        tone = TestSaveView::Tone::warn;
        LauncherLog(*env_, paths_, "test_save=real_tree_changed count=" + std::to_string(changes.size()));
        return "Your save folder changed while the test save ran (" + std::to_string(changes.size()) + " file(s), e.g. " + changes[0] +
               "). The game itself only wrote to the test copy; Steam Cloud may have synced. Check before you play normally.";
    }

    bool ReadLocalRefusal(std::string& text) {
        for (const wchar_t* who : {L"host", L"guest", L"guest2"})
            if (ReadTextShared(JoinPath2(LocalDir(who), L"sandbox-refused.txt"), text, 1u << 16)) return true;
        return false;
    }

    void FinishSandboxCheck() {
        if (!session_sandbox_) return;
        session_sandbox_ = false;
        sandbox_check_at_ = 0;
        test_result_ = CheckRealSaves(test_tone_, false);
        sandbox_unconfirmed_ = false;
        LauncherLog(*env_, paths_, std::string("test_save=checked tone=") + std::to_string(static_cast<int>(test_tone_)));
    }

    // ---- local two-instance test --------------------------------------------------------
    static constexpr std::int64_t kLocalGuestDelayMs = 8000;
    struct LocalTest {
        bool running = false;
        bool guest_started = false;
        bool second_guest = false, guest2_started = true;   // more than two players, stage 0: the third game
        std::uint32_t host_pid = 0, guest_pid = 0, guest2_pid = 0;
        std::int64_t started_ms = 0, guest_due_ms = 0, guest2_due_ms = 0, gone_since = 0, next_status_ms = 0;
        std::string host_state, guest_state, guest2_state, headline, detail, features_off;
        bool host_save = false;   // the two games run the host-held save session
        LinkView::Tone tone = LinkView::Tone::neutral;
    };

    std::wstring LocalDir(const wchar_t* who) const { return JoinPath2(JoinPath2(paths_.mod, L"instances"), who); }
    std::vector<std::wstring> LocalEnv(const wchar_t* who) {
        // ST_INSTANCE_DIR: the mod's per-game folder (session.ini, log, link status).
        std::vector<std::wstring> vars = GameEnv();
        vars.push_back(std::wstring(L"ST_INSTANCE_DIR=instances\\") + who);
        return vars;
    }
    void CleanupLocalIni() {
        for (const wchar_t* who : {L"host", L"guest", L"guest2"}) DeleteFileChecked(JoinPath2(LocalDir(who), L"session.ini"));
    }
    std::string LocalState(const wchar_t* who, std::uint32_t pid, std::string* features_off = nullptr) {
        return LinkStateIn(JoinPath2(LocalDir(who), L"link-status.json"), pid, features_off);
    }
    static std::string LinkStateIn(const std::wstring& path, std::uint32_t pid, std::string* features_off) {
        std::string text;
        if (!ReadTextShared(path, text, 1u << 20)) return {};
        const json::Value st = ParseStatusText(text, pid);
        if (features_off && st.is_object()) *features_off = st.Str("features_off");
        return st.is_object() ? st.Str("state") : std::string();
    }

    void TickLocalTest(std::int64_t now) {
        if (!local_.running) return;
        const bool host_alive = local_.host_pid && env_->ProcessAlive(local_.host_pid);
        if (!local_.guest_started && now >= local_.guest_due_ms) {
            if (host_alive) {
                std::uint32_t pid = 0;
                local_.guest_started = true;
                if (env_->StartProcess(paths_.exe, paths_.game, LocalEnv(L"guest"), pid) && pid) {
                    local_.guest_pid = pid;
                    local_.guest2_due_ms = now + kLocalGuestDelayMs;
                    LauncherLog(*env_, paths_, "local_test=guest_started pid=" + std::to_string(pid));
                } else {
                    local_.detail = "The second game could not be started.";
                    LauncherLog(*env_, paths_, "local_test=guest_start_failed");
                }
            } else {
                local_.guest_started = true;   // nothing to start next to
            }
        }
        if (local_.guest_started && !local_.guest2_started && local_.guest2_due_ms && now >= local_.guest2_due_ms) {
            // The third game (the host's second guest), once the guest runs: the guest takes the host's first guest slot.
            std::uint32_t pid = 0;
            local_.guest2_started = true;
            if (host_alive && env_->StartProcess(paths_.exe, paths_.game, LocalEnv(L"guest2"), pid) && pid) {
                local_.guest2_pid = pid;
                LauncherLog(*env_, paths_, "local_test=guest2_started pid=" + std::to_string(pid));
            } else if (host_alive) {
                local_.detail = "The third game (second guest) could not be started.";
                LauncherLog(*env_, paths_, "local_test=guest2_start_failed");
            }
        } else if (local_.guest_started && !local_.guest2_started && !local_.guest_pid) {
            local_.guest2_started = true;   // no guest: no second guest either
        }
        const bool guest_alive = local_.guest_pid && env_->ProcessAlive(local_.guest_pid);
        const bool guest2_alive = local_.guest2_pid && env_->ProcessAlive(local_.guest2_pid);
        if (now >= local_.next_status_ms) {
            local_.next_status_ms = now + 1000;
            std::string host_off, guest_off;
            local_.host_state = host_alive ? LocalState(L"host", local_.host_pid, &host_off) : std::string();
            local_.guest_state = guest_alive ? LocalState(L"guest", local_.guest_pid, &guest_off) : std::string();
            local_.guest2_state = guest2_alive ? LocalState(L"guest2", local_.guest2_pid) : std::string();
            local_.features_off = (host_off.empty() ? std::string() : "Host game: " + host_off) +
                                  (!host_off.empty() && !guest_off.empty() ? "\n" : "") +
                                  (guest_off.empty() ? std::string() : "Guest game: " + guest_off);
        }
        if (host_alive || guest_alive || guest2_alive || !local_.guest_started || !local_.guest2_started) {
            local_.gone_since = 0;
            const bool both = host_alive && guest_alive;
            const bool linked = local_.host_state == "connected" && local_.guest_state == "connected";
            local_.headline = linked ? "Both games are linked" : both ? "Both games are running" : host_alive ? "The first game (host) runs" : "The second game (guest) runs";
            local_.detail = linked ? "Each window shows the other player. Keyboard + mouse play the host window, a pad plays the guest."
                            : local_.host_save
                                ? "Continue (or New Game) in the host window; the guest window waits for the host and then loads the host's save. "
                                  "The second game may first say it cannot reach the game server: press OK."
                                : "Load a save in each window (Continue). The second game may first say it cannot reach the game server: press OK.";
            local_.tone = linked ? LinkView::Tone::good : LinkView::Tone::neutral;
            if (local_.second_guest)
                local_.detail += " The second guest gets what a third player gets online: Play > Host lists it under Players.";
            return;
        }
        if (!local_.gone_since) local_.gone_since = now;
        if (now - local_.gone_since < 3000) return;
        // Both games are gone: unread one-shot files go, the real save tree is compared.
        CleanupLocalIni();
        TestSaveView::Tone tone = TestSaveView::Tone::neutral;
        test_result_ = CheckRealSaves(tone, true);
        test_tone_ = tone;
        local_.running = false;
        local_.headline = "The local test has ended";
        local_.detail = test_result_;
        local_.tone = tone == TestSaveView::Tone::good ? LinkView::Tone::good : tone == TestSaveView::Tone::bad ? LinkView::Tone::bad : LinkView::Tone::warn;
        LauncherLog(*env_, paths_, "local_test=ended");
    }

    // ---- split screen (core_split.hpp) -----------------------------------------------------------
    struct SplitSession {
        bool running = false;
        SplitRun run;
        SplitOptions options;         // devices and volumes: what the games have now; the rest: what they were started with
        SplitPlan plan;
        SessionIni guest_ini;         // for player 2's (next) start
        std::string control, session_id;
        split::SplitBlock* block = nullptr;
        std::uint32_t pid[kSplitPlayers] = {};
        std::int64_t start_ms[kSplitPlayers] = {};
        SplitNow now;
        std::string link[kSplitPlayers], off[kSplitPlayers];
        split::SplitReport report[kSplitPlayers] = {};
        std::int64_t beat_at[kSplitPlayers] = {};   // when the report last moved
        std::int64_t next_scan_ms = 0, next_status_ms = 0;
        std::string guest_error;      // why player 2's game did not start
    };
    // What the PC looks like, for the tab's checks and lists (refreshed while split() is asked for).
    struct SplitPc {
        std::vector<MonitorRow> monitors;
        std::vector<PadRow> pads;
        std::vector<SplitAudioDevice> audio;
        SplitFacts facts;
        SplitOptions defaults;
        std::int64_t at_ms = 0, pads_ms = 0, audio_ms = 0;   // 0 = never
    };

    std::wstring SplitDir() const { return JoinPath2(paths_.mod, L"split"); }
    std::wstring SplitRecordPath() const { return JoinPath2(SplitDir(), L"record.json"); }
    std::wstring SplitHostSettings() const { return JoinPath2(SplitDir(), L"host-settings.cfg"); }   // the mod reads this one with split_settings=1
    std::wstring SplitGuestIni() const { return JoinPath2(LocalDir(kSplitGuestInstance), L"session.ini"); }
    std::vector<std::uint32_t> SplitPids() const { return {split_.now.host_alive ? split_.pid[0] : 0u, split_.now.guest_alive ? split_.pid[1] : 0u}; }

    // Why co-op cannot start at all right now, for the tab ("" = it can; a running game is said on its own line).
    std::string SplitNotReady() const {
        if (UpdateRunning()) return kUpdateRunningText;
        if (local_.running) return "The local two-player test is still running. Close both test games first.";
        if (SessionPhase()) return "A game is already running. Close it first.";
        if (phase_ != Phase::ready) return last_error_.empty() ? "Co-op can't start from this folder right now." : last_error_;
        return {};
    }

    void RefreshSplitPc(bool force) const {
        const std::int64_t now = env_->NowMs();
        SplitPc& pc = split_pc_;
        const auto due = [&](std::int64_t at, std::int64_t every) { return force || !at || now < at || now - at >= every; };
        if (due(pc.pads_ms, 150)) {   // often: the page shows which controller a button is held on
            pc.pads_ms = now;
            pc.pads = env_->Pads();
        }
        if (due(pc.at_ms, 1000)) {
            pc.at_ms = now;
            pc.monitors = env_->Monitors();
            if (due(pc.audio_ms, 3000)) {
                pc.audio_ms = now;
                pc.audio = env_->AudioOutputs();
            }
            pc.facts.memory = env_->Memory();
            pc.facts.steam = SteamClientRunning(*env_);
            pc.facts.steam_note = WineSteamNote(*env_);
            pc.facts.disk_free = FreeBytesFor(paths_.game);
            const std::uint32_t account = Account();
            const std::wstring real = RealSaveRoot();
            pc.facts.save_found = (!account && env_->WineVersion().empty()) || (account && !real.empty() && IsDir(JoinPath2(JoinPath2(real, L"DeathStrandingDC"), std::to_wstring(account))));
            pc.facts.busy_port = 0;
            if (!split_.running) {
                pc.facts.game_running = AnyGameRunningIn(*env_, paths_.game);
                for (int port : {kSplitPortGuest, kSplitPortHost})
                    if (!env_->UdpPortFree(port)) pc.facts.busy_port = port;
            }
        }
        pc.defaults = SplitDefaults(pc.pads, pc.facts.memory);
        SplitOptions options = SplitOptionsFromSettings(settings_, pc.defaults);
        // While the games run the tab shows what they were given: a default that followed a controller plugged in since would be wrong.
        for (int i = 0; split_.running && i < kSplitPlayers; ++i) {
            options.player[i].device = split_.options.player[i].device;
            options.player[i].volume = split_.options.player[i].volume;
            options.player[i].audio = split_.options.player[i].audio;
        }
        pc.facts.not_ready = SplitNotReady();
        pc.facts.test_save_on = test_use_;
        pc.facts.options = options;
        pc.facts.devices = SplitDevices(pc.pads, options);
        pc.facts.plan = PlanSplit(pc.monitors, options.layout, options.monitor, options.quality);
        // A PlayStation controller answers to a running game only; its report says which one a button is held on.
        if (split_.running)
            for (SplitDevice& d : pc.facts.devices)
                for (int i = 0; i < 4; ++i)
                    if (d.id == "ps:" + std::to_string(i))
                        for (const split::SplitReport& r : split_.report) d.active = d.active || (r.pid && (r.ps_active >> i & 1u));
    }

    bool split_running() const override { return split_.running; }
    SplitOptions split_options() const override {
        if (!split_pc_.at_ms) RefreshSplitPc(true);
        return split_pc_.facts.options;
    }
    void set_split_options(const SplitOptions& options) override {
        const SplitOptions now = split_options();
        SplitOptions next = ClampSplitOptions(ChangeSplitOptions(now, options), split_pc_.defaults);
        // A game takes its output device when it starts: no change while they run.
        for (int i = 0; split_.running && i < kSplitPlayers; ++i) next.player[i].audio = now.player[i].audio;
        if (next == now) return;
        SplitOptionsToSettings(next, split_pc_.defaults, settings_);
        SaveChoices();
        split_pc_.facts.options = next;
        split_pc_.facts.plan = PlanSplit(split_pc_.monitors, next.layout, next.monitor, next.quality);
        split_pc_.facts.devices = SplitDevices(split_pc_.pads, next);
        if (!split_.running) return;
        bool live = false;
        for (int i = 0; i < kSplitPlayers; ++i) {
            live = live || split_.options.player[i].device != next.player[i].device || split_.options.player[i].volume != next.player[i].volume;
            split_.options.player[i].device = next.player[i].device;
            split_.options.player[i].volume = next.player[i].volume;
        }
        if (!live) return;
        const bool sent = WriteSplitCmds();
        SplitGuestFollowsOptions();
        LauncherLog(*env_, paths_, "split=controls player1=" + next.player[0].device + "/" + std::to_string(next.player[0].volume) + " player2=" + next.player[1].device +
                                       "/" + std::to_string(next.player[1].volume) + (sent ? "" : " not_sent"));
    }
    bool WriteSplitCmds() {
        const split::SplitPlayerCmd cmd[split::kSplitSlots] = {SplitCmd(split_.options.player[0]), SplitCmd(split_.options.player[1])};
        return split_.block && split::WriteCmds(split_.block, cmd);
    }
    // Player 2's next start begins with what she has now.
    void SplitGuestFollowsOptions() {
        const SplitPlayer& p = split_.options.player[1];
        split_.guest_ini.split_input = p.device == "kbm" ? "kbm" : "pad";
        split_.guest_ini.split_pad = p.device == "kbm" ? "none" : p.device;
        split_.guest_ini.split_volume = p.volume;
        split_.guest_ini.mouse_lock = p.device == "kbm";
    }

    void CloseSplitBlock() {
        if (split_.block) env_->UnmapBlock(split_.block);
        split_.block = nullptr;
    }
    void SaveSplitRecord() {
        SplitRecord r;
        r.session_id = split_.session_id;
        r.control = split_.control;
        r.started_ms = split_.run.started_ms;
        r.host_pid = split_.pid[0];
        r.guest_pid = split_.pid[1];
        r.host_start_ms = split_.start_ms[0];
        r.guest_start_ms = split_.start_ms[1];
        std::string error;
        if (!WriteAtomic(SplitRecordPath(), SplitRecordText(r), true, error)) LauncherLog(*env_, paths_, "split=record_failed; error=" + error);
    }

    // One game's graphics file. The player's own settings.cfg is only read.
    bool WriteSplitSettings(int player, std::string& error) {
        std::string own, werr;
        const std::wstring real = JoinPath2(paths_.game, L"settings.cfg");
        if (IsFile(real)) ReadTextShared(real, own);
        const std::wstring to = player == 0 ? SplitHostSettings() : GetSandboxPaths(paths_, kSplitGuestSandbox).settings;
        if (WriteAtomic(to, SplitSettingsCfg(own, split_.plan.pane[player], split_.options.quality, split_.options.fps), true, werr)) return true;
        error = "Could not write the split screen's graphics settings: " + werr;
        return false;
    }
    bool WriteSplitGuestIni(std::string& error) {
        std::string text, werr;
        if (!MakeSessionIniText(split_.guest_ini, text, error)) {
            error = "Player 2's session settings are invalid: " + error + ".";
            return false;
        }
        const std::wstring dir = LocalDir(kSplitGuestInstance);
        CreateDirectories(dir);
        for (const wchar_t* stale : {L"link-status.json", L"sandbox-refused.txt", L"sandbox-active.txt"}) DeleteFileChecked(JoinPath2(dir, stale));
        if (WriteAtomic(SplitGuestIni(), text, true, werr)) return true;
        error = "Could not write player 2's session.ini: " + werr;
        return false;
    }

    bool start_split(std::string& error_out) override {
        if (!ReadyFor(error_out)) return false;
        RefreshSplitPc(true);
        for (const SplitCheck& c : SplitPreflight(split_pc_.facts))
            if (c.blocking) {
                error_out = c.text;
                return false;
            }
        const std::uint32_t account = Account();
        const std::wstring real = RealSaveRoot();
        split_ = SplitSession{};
        split_.options = split_pc_.facts.options;
        split_.plan = split_pc_.facts.plan;
        split_.control = RandomHex(4);
        SplitIniParts parts;
        parts.debug = debug_;
        parts.options = split_.options;
        parts.plan = split_.plan;
        parts.fun = fun_;
        parts.name = name_;
        parts.control = split_.control;
        parts.textures_dir = TexturesDirForSession(settings_, paths_.game);
        parts.boots_look = BootsLookFromSettings(settings_);
        parts.room_outfit = RoomOutfitFromSettings(settings_);
        parts.textures_defaults = ReadyMadeFromSettings(settings_);
        SessionIni host;
        MakeSplitInis(parts, host, split_.guest_ini);
        // Player 2's folder (never a save of hers), the graphics files and her session.ini; nothing of player 1's yet.
        SessionGuestReport guest;
        const bool files = SeedSessionGuest(paths_, real, account, guest, error_out, kSplitGuestSandbox) &&
                           (IsDir(SplitDir()) || CreateDirectories(SplitDir()) || (error_out = "Could not create the stranded_together\\split folder.", false)) &&
                           WriteSplitSettings(0, error_out) && WriteSplitSettings(1, error_out) && WriteSplitGuestIni(error_out);
        if (!files) {
            DeleteFileChecked(SplitGuestIni());
            return false;
        }
        const auto undo = [&]() {
            CloseSplitBlock();
            DeleteFileChecked(SplitGuestIni());
            DeleteFileChecked(SplitRecordPath());
            host_check_ = false;
            split_ = SplitSession{};
            return false;
        };
        // The control block is there before any game can look for it. Without one the games keep what their session.ini says.
        split_.block = static_cast<split::SplitBlock*>(env_->MapBlock(split::ControlName(split_.control), sizeof(split::SplitBlock), true));
        if (split_.block) {
            const split::SplitPlayerCmd cmd[kSplitPlayers] = {SplitCmd(split_.options.player[0]), SplitCmd(split_.options.player[1])};
            const MonitorRow& m = split_.plan.screens[0];
            const std::int32_t area[4] = {m.x, m.y, m.w, m.h};
            split::InitBlock(split_.block, env_->CurrentPid(), kSplitPlayers, area, cmd);
        } else {
            LauncherLog(*env_, paths_, "split=no_control_block (controllers and volume cannot change while the games run)");
        }
        // Player 1 on the real save, exactly as an online host: the backup and the check first, then Steam.
        session_sandbox_ = false;
        DeleteFileChecked(SandboxRefusedPath());
        if (!PrepareHostSave(error_out)) return undo();
        std::string id;
        if (!ActivateSession(*env_, paths_, host, id, error_out)) return undo();
        if (!StartWatchdogFor(*env_, paths_, id)) LauncherLog(*env_, paths_, "watchdog=unavailable; the window tidies up while it stays open");
        split_.session_id = id;
        split_.run.started_ms = env_->NowMs();
        SaveSplitRecord();   // before the start: a launcher that ends now finds the two games again
        std::uint32_t game_pid = 0;
        if (!StartGame(game_pid, error_out)) {
            CleanupSession(*env_, paths_);
            return undo();
        }
        if (game_pid) {   // started from here (Wine): no need to look for it
            split_.pid[0] = game_pid;
            env_->ProcessStartMs(game_pid, split_.start_ms[0]);
            SaveSplitRecord();
        }
        split_.running = true;
        pending_ = true;
        last_error_.clear();
        LauncherLog(*env_, paths_, "split=start rects=" + host.split_rect + ";" + split_.guest_ini.split_rect + " render=" + std::to_string(split_.plan.pane[0].render.w) + "x" +
                                       std::to_string(split_.plan.pane[0].render.h) + " fps=" + std::to_string(split_.options.fps) + " player1=" + host.split_input + "/" + host.split_pad +
                                       " player2=" + split_.guest_ini.split_input + "/" + split_.guest_ini.split_pad + " characters=" + host.my_character + "," +
                                       split_.guest_ini.my_character + " guest_wiped_slots=" + std::to_string(guest.wiped_slots) + " guest_profile=" + guest.profile +
                                       " fun=" + std::to_string(FunMask(host.fun)));
        return true;
    }

    // Player 2's game, started directly: Steam starts one game only. `again`: into the running session.
    bool StartSplitGuest(bool again, std::string& error) {
        if (split_.guest_ini.split_player != 2 || split_.plan.pane.size() != static_cast<std::size_t>(kSplitPlayers)) {
            error = "This window did not start the session and cannot start player 2's game. Close both games and start split screen again.";
            return false;
        }
        if (again) {
            // Her last copy of the host's save goes, as at every start. Her profile stays: player 1's game may be writing the real one now.
            SessionGuestReport report;
            if (!env_->UdpPortFree(kSplitPortGuest)) {
                error = "Network port " + std::to_string(kSplitPortGuest) + " is still in use. Wait a moment, then press Restart player 2.";
                return false;
            }
            if (!SeedSessionGuest(paths_, RealSaveRoot(), Account(), report, error, kSplitGuestSandbox, false) || !WriteSplitSettings(1, error)) return false;
            LauncherLog(*env_, paths_, "split=guest_prepared wiped_slots=" + std::to_string(report.wiped_slots));
            // A game that was ended may have left its word about a cutscene in the block; player 1's game must not act on it.
            if (split_.block) split::WriteScene(split_.block, 2, 0);
        }
        if (!WriteSplitGuestIni(error)) return false;
        std::uint32_t pid = 0;
        if (!env_->StartProcess(paths_.exe, paths_.game, LocalEnv(kSplitGuestInstance), pid) || !pid) {
            DeleteFileChecked(SplitGuestIni());
            error = "Windows could not start the second game.";
            return false;
        }
        split_.pid[1] = pid;
        split_.start_ms[1] = 0;
        env_->ProcessStartMs(pid, split_.start_ms[1]);
        split_.link[1].clear();
        split_.off[1].clear();
        SaveSplitRecord();
        return true;
    }
    bool GuestStart(bool again, std::int64_t now) {
        split_.guest_error.clear();
        const bool ok = StartSplitGuest(again, split_.guest_error);
        SplitDid(split_.run, SplitAct::start_guest, ok, now);
        split_.now.guest_alive = ok;
        LauncherLog(*env_, paths_, ok ? std::string("split=guest_") + (again ? "restarted" : "started") + " pid=" + std::to_string(split_.pid[1])
                                      : "split=guest_start_failed; error=" + split_.guest_error);
        return ok;
    }
    bool restart_split_guest(std::string& error_out) override {
        if (!split_.running || !SplitCanRestartGuest(split_.run, split_.now)) {
            error_out = split_.running ? "Player 2's game is still running." : "Split screen is not running.";
            return false;
        }
        if (GuestStart(true, env_->NowMs())) return true;
        error_out = split_.guest_error;
        return false;
    }
    bool reconnect_split_guest(std::string& error_out) override {
        if (!split_.running || !SplitCanReconnectGuest(split_.run, split_.now) || !split_.plan.ok() || split_.guest_ini.split_player != 2) {
            error_out = split_.running ? "Player 2's game cannot be reconnected right now." : "Split screen is not running.";
            return false;
        }
        split_.guest_error.clear();
        SplitReconnectGuest(split_.run);
        LauncherLog(*env_, paths_, "split=reconnect_asked");
        return true;
    }
    // Ends player 2's game by force: she has no save to lose. Never player 1's.
    bool KillSplitGuest() {
        const bool ok = split_.pid[1] != split_.pid[0] && env_->EndProcess(split_.pid[1], split_.start_ms[1]);
        LauncherLog(*env_, paths_, std::string("split=guest_ended ok=") + (ok ? "1" : "0"));
        return ok;
    }
    void close_split() override {
        if (!split_.running || split_.run.closing) return;
        split_.run.closing = true;
        split_.run.next_close_ms = 0;
        LauncherLog(*env_, paths_, "split=close_asked");
    }
    bool end_split_guest(std::string& error_out) override {
        if (!split_.running || !SplitCanEndGuest(split_.run, split_.now, env_->NowMs()) || split_.pid[1] == split_.pid[0]) {
            error_out = "Player 2's game can be ended only after it did not close by itself.";
            return false;
        }
        const bool ok = KillSplitGuest();
        if (!ok) error_out = "Windows did not let the launcher end player 2's game.";
        return ok;
    }

    bool SplitAlive(int i) { return split_.pid[i] && ProcessAliveSince(*env_, split_.pid[i], split_.start_ms[i]); }

    void TickSplit(std::int64_t now) {
        if (!split_.running) return;
        SplitSession& s = split_;
        s.now.host_alive = SplitAlive(0);
        // Steam starts player 1's game, so its number is not known: no game ran before, and player 2's is not started yet.
        if (!s.now.host_alive && !s.run.guest_started_ms && now >= s.next_scan_ms) {
            s.next_scan_ms = now + kStatusEveryMs;
            for (const ProcessRow& p : GameProcessesIn(*env_, paths_.game)) {
                if (p.unknown || !p.pid || p.pid == s.pid[1]) continue;
                s.pid[0] = p.pid;
                s.start_ms[0] = 0;
                env_->ProcessStartMs(p.pid, s.start_ms[0]);
                s.now.host_alive = true;
                SaveSplitRecord();
                LauncherLog(*env_, paths_, "split=host_seen pid=" + std::to_string(p.pid));
                break;
            }
        }
        s.now.guest_alive = SplitAlive(1);
        // The mod ended player 1's game while it loaded, maybe before we ever saw it: no reason to wait for Steam.
        if (!s.now.host_alive && !s.now.guest_alive && !s.run.guest_started_ms && IsFile(SandboxRefusedPath())) return FinishSplit();
        const bool alive[kSplitPlayers] = {s.now.host_alive, s.now.guest_alive};
        for (int i = 0; i < kSplitPlayers; ++i) {
            split::SplitReport r{};
            const bool there = alive[i] && s.block && split::ReadReport(s.block, i + 1, &r) && r.pid == s.pid[i];
            if (there && (r.beat_ms != s.report[i].beat_ms || !s.report[i].pid)) s.beat_at[i] = now;
            s.report[i] = there ? r : split::SplitReport{};
        }
        s.now.guest_port_busy = s.run.reconnect && !s.now.guest_alive && !env_->UdpPortFree(kSplitPortGuest);
        s.now.host_placed = (s.report[0].state & split::kRepPlaced) != 0;
        s.now.guest_placed = (s.report[1].state & split::kRepPlaced) != 0;
        if (now >= s.next_status_ms) {
            s.next_status_ms = now + kStatusEveryMs;
            const std::wstring status[kSplitPlayers] = {paths_.link_status, JoinPath2(LocalDir(kSplitGuestInstance), L"link-status.json")};
            for (int i = 0; i < kSplitPlayers; ++i) {
                s.off[i].clear();
                s.link[i] = alive[i] ? LinkStateIn(status[i], s.pid[i], &s.off[i]) : std::string();
            }
            json::Value r;
            s.now.session_over = !(ReadSessionRecord(paths_, r) && RecordIsActive(r) && r.Str("session_id") == s.session_id);
        }
        s.now.linked = s.link[0] == "connected" && s.link[1] == "connected";
        const SplitView::State before = s.run.state;
        const SplitAct act = SplitAdvance(s.run, s.now, now);
        if (s.run.state != before) LauncherLog(*env_, paths_, std::string("split=state ") + SplitStateName(s.run.state));
        switch (act) {
        case SplitAct::none: break;
        case SplitAct::start_guest: GuestStart(s.run.reconnect, now); break;
        case SplitAct::kill_guest: SplitDid(s.run, act, KillSplitGuest(), now); break;
        case SplitAct::close_guest: SplitDid(s.run, act, env_->PostCloseTo(s.pid[1]), now); break;
        case SplitAct::close_host: SplitDid(s.run, act, env_->PostCloseTo(s.pid[0]), now); break;
        case SplitAct::show:
            env_->SplitBackdrop(s.plan.screens);
            env_->MinimiseSelf();
            SplitDid(s.run, act, true, now);
            break;
        case SplitAct::finish: FinishSplit(); return;
        }
        env_->SplitZOrder(SplitPids(), false);
    }

    static const char* SplitStateName(SplitView::State s) {
        switch (s) {
        case SplitView::State::idle: return "idle";
        case SplitView::State::starting_host: return "starting_host";
        case SplitView::State::starting_guest: return "starting_guest";
        case SplitView::State::playing: return "playing";
        case SplitView::State::guest_lost: return "guest_lost";
        case SplitView::State::reconnecting: return "reconnecting";
        case SplitView::State::host_lost: return "host_lost";
        case SplitView::State::closing: return "closing";
        case SplitView::State::ended: return "ended";
        }
        return "?";
    }

    // Both games are gone (or never came): the folder is as before.
    void FinishSplit() {
        env_->SplitZOrder({}, true);
        env_->SplitBackdrop({});
        CloseSplitBlock();
        CleanupSession(*env_, paths_);   // the helper may have done it already
        FinishHostCheck();
        DeleteFileChecked(SplitGuestIni());
        DeleteFileChecked(SplitRecordPath());
        const bool asked = split_.run.closing, seen = split_.run.host_seen_ms != 0;
        split_result_ = SplitRefusal(SandboxRefusedPath(), "Player 1's");
        split_result_bad_ = !split_result_.empty();
        if (split_result_.empty() && !seen && !asked) split_result_ = env_->WineVersion().empty() ? "Steam did not start the game. Look at the Steam window, then try again."
                                                                                              : "DEATH STRANDING did not start.";
        if (split_result_.empty()) split_result_ = "Co-op is switched off again. Starting DEATH STRANDING from Steam now runs it without the mod.";
        split_ = SplitSession{};
        split_.run.state = SplitView::State::ended;
        split_pc_.at_ms = 0;
        pending_ = false;
        LauncherLog(*env_, paths_, "split=ended");
    }

    // The mod ends a game it cannot start safely before the game does anything, and says why.
    static std::string SplitRefusal(const std::wstring& path, const std::string& whose) {
        std::string text;
        if (!IsFile(path) || !ReadTextShared(path, text, 1u << 16)) return {};
        for (const std::string& l : SplitLines(text))
            if (StartsWith(l, "reason=")) return whose + " game did not start, and no save was touched: " + l.substr(7);
        return whose + " game did not start, and no save was touched.";
    }

    // A session another launcher window started (this one was closed and opened again): follow its two games.
    bool AdoptSplit() {
        const std::wstring path = SplitRecordPath();
        if (!IsFile(path)) return false;
        std::string text, error;
        SplitRecord r;
        const bool ok = ReadTextShared(path, text, 1u << 16) && ParseSplitRecord(text, r);
        const bool host = ok && r.host_pid && ProcessAliveSince(*env_, r.host_pid, r.host_start_ms);
        const bool guest = ok && r.guest_pid && ProcessAliveSince(*env_, r.guest_pid, r.guest_start_ms);
        json::Value session;
        const bool waiting = ok && !r.host_pid && ReadSessionRecord(paths_, session) && RecordIsActive(session) && session.Str("session_id") == r.session_id &&
                             (SessionOwnerLive(*env_, session) || AnyGameRunningIn(*env_, paths_.game));
        if (!host && !guest && !waiting) {
            DeleteFileChecked(path);
            DeleteFileChecked(SplitGuestIni());
            LauncherLog(*env_, paths_, "split=stale_record_removed");
            return false;
        }
        const std::int64_t now = env_->NowMs();
        RefreshSplitPc(true);
        split_ = SplitSession{};
        split_.running = true;
        split_.options = split_pc_.facts.options;
        split_.control = r.control;
        split_.session_id = r.session_id;
        split_.pid[0] = r.host_pid;
        split_.pid[1] = r.guest_pid;
        split_.start_ms[0] = r.host_start_ms;
        split_.start_ms[1] = r.guest_start_ms;
        split_.run.started_ms = r.started_ms;
        split_.run.host_seen_ms = r.host_pid ? now : 0;
        split_.run.guest_started_ms = r.guest_pid ? now : 0;
        split_.run.guest_seen = r.guest_pid != 0;
        split_.run.shown = r.guest_pid != 0;   // this window stays open: the player just opened it
        // The two files the games were started with (a game renames its file once it has read it): the windows' places, and what a
        // restart of player 2 needs.
        SessionIni host_ini;
        const std::wstring dir = LocalDir(kSplitGuestInstance);
        const auto read = [&](const std::wstring& first, const std::wstring& last, int player, SessionIni& ini) {
            for (const std::wstring& p : {first, last})
                if (IsFile(p) && ReadTextShared(p, text, 1u << 20) && ParseSessionIniText(text, ini, error) && ini.split_player == player && ini.split_control == r.control)
                    return true;
            ini = SessionIni{};
            return false;
        };
        const bool have = read(paths_.session_ini, paths_.session_last_ini, 1, host_ini) &
                          read(JoinPath2(dir, L"session.ini"), JoinPath2(dir, L"session.last.ini"), 2, split_.guest_ini);
        split::Rect rect[kSplitPlayers];
        if (have && split::ParseRect(host_ini.split_rect, &rect[0]) && split::ParseRect(split_.guest_ini.split_rect, &rect[1]))
            split_.plan = PlanFromRects(split_pc_.monitors, rect[0], rect[1], split_.options.quality);
        split_.block = static_cast<split::SplitBlock*>(env_->MapBlock(split::ControlName(r.control), sizeof(split::SplitBlock), false));
        if (split_.block && !split::BlockOk(split_.block)) CloseSplitBlock();
        split::TakeBlock(split_.block, env_->CurrentPid());
        // What the games play with now: the last commands, else what they were started with (the saved choices may say something else).
        // The output devices are only in the files.
        const SessionIni* const ini[kSplitPlayers] = {&host_ini, &split_.guest_ini};
        for (int i = 0; i < kSplitPlayers; ++i)
            if (ini[i]->split_player == i + 1) split_.options.player[i].audio = ini[i]->split_audio;
        SplitOptions given = split_.options;
        split::SplitPlayerCmd cmd[split::kSplitSlots] = {};
        std::uint32_t players = 0;
        const bool told = split_.block && split::ReadAllCmds(split_.block, cmd, &players) == split::ReadCmds::ok;
        bool known = told || have;
        for (int i = 0; known && i < kSplitPlayers; ++i) {
            split::Live live = split::FromCmd(cmd[i]);
            if (!told) {
                live = split::Live{};
                live.input = ini[i]->split_input == "kbm" ? split::Input::kbm : split::Input::pad;
                if (live.input == split::Input::pad) split::ParsePad(ini[i]->split_pad, &live.pad);
                live.volume = ini[i]->split_volume;
            }
            known = SplitPlayerFollows(given.player[i], live);
        }
        if (known && given.player[0].device != given.player[1].device) split_.options = given;
        if (split_.guest_ini.split_player == 2) SplitGuestFollowsOptions();
        RefreshSplitPc(false);   // the tab shows them too
        if (split_.run.shown && host && guest) env_->SplitBackdrop(split_.plan.screens);
        LauncherLog(*env_, paths_, std::string("split=adopted host=") + (host ? "1" : "0") + " guest=" + (guest ? "1" : "0") + " control=" + (split_.block ? "1" : "0") +
                                       " restart=" + (split_.plan.ok() ? "1" : "0"));
        TickSplit(now);
        return true;
    }

    SplitView split() const override {
        RefreshSplitPc(false);
        const SplitFacts& f = split_pc_.facts;
        const SplitSession& s = split_;
        SplitView v;
        v.running = s.running;
        v.state = s.run.state;
        if (!s.running && s.run.state != SplitView::State::ended) v.state = SplitView::State::idle;
        v.devices = f.devices;
        v.screens = SplitScreens(split_pc_.monitors);
        v.audio = split_pc_.audio;
        const SplitPlan& plan = s.running && s.plan.ok() ? s.plan : f.plan;
        for (const SplitPane& p : plan.pane) v.panes.push_back({p.rect.x, p.rect.y, p.rect.w, p.rect.h, p.render.w, p.render.h});
        for (const MonitorRow& m : plan.screens) v.areas.push_back({m.x, m.y, m.w, m.h});
        v.backup = debug_.backup_host_saves;
        if (!s.running) {
            v.checks = SplitPreflight(f);
            v.can_start = std::none_of(v.checks.begin(), v.checks.end(), [](const SplitCheck& c) { return c.blocking; });
            if (v.state == SplitView::State::ended) {
                v.headline = "Split screen has ended";
                v.detail = split_result_;
                v.tone = split_result_bad_ ? SplitView::Tone::bad : SplitView::Tone::neutral;
            }
            return v;
        }
        const std::int64_t now = env_->NowMs();
        v.can_restart_guest = SplitCanRestartGuest(s.run, s.now) && s.plan.ok() && s.guest_ini.split_player == 2;
        v.can_end_guest = SplitCanEndGuest(s.run, s.now, now);
        v.can_reconnect_guest = SplitCanReconnectGuest(s.run, s.now) && s.plan.ok() && s.guest_ini.split_player == 2;
        v.live = s.block && s.report[0].pid && s.report[1].pid && now - s.beat_at[0] < 3000 && now - s.beat_at[1] < 3000;
        const bool alive[kSplitPlayers] = {s.now.host_alive, s.now.guest_alive};
        const bool started[kSplitPlayers] = {s.run.host_seen_ms != 0, s.run.guest_started_ms != 0};
        for (int i = 0; i < kSplitPlayers; ++i) {
            v.game[i].pid = alive[i] ? s.pid[i] : 0;
            v.game[i].state = alive[i] && i == 1 && s.run.reconnect ? "closing"
                              : alive[i] ? (s.link[i] == "connected" ? "linked" : s.report[i].state & split::kRepPlaced ? "title screen or loading" : "starting")
                              : i == 1 && s.run.reconnect ? "starting again"
                              : !started[i] ? (i == 0 ? "Steam starts it" : "starts after player 1") : s.run.closing ? "closed" : "stopped";
            const std::string who = "Player " + std::to_string(i + 1) + "'s game: ";
            const auto add = [&](const std::string& what) { v.features_off += (v.features_off.empty() ? "" : "\n") + who + what; };
            if (!s.off[i].empty()) add("off: " + s.off[i]);
            if (s.report[i].errors & split::kErrPad) add("PlayStation controllers cannot be kept apart with this version of DEATH STRANDING.");
            if (s.report[i].errors & split::kErrAudio) add("the volume cannot be changed.");
            if (s.report[i].errors & split::kErrWindow) add("the window is not at its place.");
            if (s.report[i].errors & split::kErrScaling) add("the picture may be cut off or have borders.");
        }
        std::string why = s.guest_error;
        if (why.empty() && s.run.state == SplitView::State::guest_lost)
            why = SplitRefusal(JoinPath2(LocalDir(kSplitGuestInstance), L"sandbox-refused.txt"), "Player 2's");
        SplitTexts(v, s.run, s.now, now, why);
        return v;
    }

    // Round 49 (M15 G132): newer crash evidence than the last one the player saw (or collected) -> the notice's sentence.
    void UpdateCrashNotice() {
        const CrashEvidence ev = FindCrashEvidence(paths_);
        if (!ev.newest_ms || ev.newest_ms <= settings_.Int("crash_seen_ms", 0) || ev.newest_ms == crash_newest_ms_) return;
        crash_newest_ms_ = ev.newest_ms;
        const Civil c = env_->LocalTime(ev.newest_ms);
        char when[48];
        std::snprintf(when, sizeof(when), "%04d-%02d-%02d %02d:%02d", c.year, c.month, c.day, c.hour, c.minute);
        crash_notice_ = std::string("DEATH STRANDING crashed (") + when + ": " + ev.what +
                        "). Press Collect logs and send the zip to the person you test with; it helps find the cause.";
        LauncherLog(*env_, paths_, "crash_notice=shown");
    }

    void SaveChoices() {
        if (!IsDir(paths_.mod) && !checks_.mod_present) return;   // nothing of ours in the folder yet
        std::string error;
        SaveSettings(paths_, settings_, error);
    }

    void Recheck() {
        last_error_.clear();
        discovered_.clear();
        checks_ = InstallChecks{};
        if (!IsFile(paths_.exe)) {
            phase_ = Phase::not_in_game_folder;
            for (const std::wstring& f : FindGameFolders(*env_))
                if (!IEquals(f, paths_.game)) {
                    discovered_ = Utf8(f);
                    break;
                }
            return;
        }
        gate_ = CheckGate(*env_, paths_, settings_);
        mod_sig_ = ModSignature();
        package_ = ReadPackage(paths_);
        const ModCheck mod = CheckMod(paths_, package_, version());
        checks_.game_found = gate_.game_found;
        checks_.version_note = UntestedVersionText(gate_);
        checks_.version_tested = checks_.version_note.empty();
        checks_.mod_state = mod.state;
        checks_.mod_note = mod.note;
        checks_.package_version = package_.ok ? package_.version : std::string();
        checks_.mod_present = mod.state == ModState::ok || mod.state == ModState::dev_build || mod.state == ModState::mismatch;
        checks_.steam_running = SteamClientRunning(*env_);
        checks_.steam_note = WineSteamNote(*env_);
        if (const std::string wine = WineReport(*env_); wine != logged_wine_) {
            logged_wine_ = wine;
            LauncherLog(*env_, paths_, wine);
        }
        SaveChoices();   // keeps the hash cache
        if (mod.state != logged_mod_state_) {
            logged_mod_state_ = mod.state;
            LauncherLog(*env_, paths_, std::string("mod_state=") + ModStateName(mod.state) +
                                           (package_.ok ? " package=" + package_.build_id : std::string()));
        }
        if (!gate_.path_problem.empty()) {
            phase_ = Phase::error;
            last_error_ = gate_.path_problem;
            return;
        }
        if (!checks_.mod_present) {
            phase_ = Phase::error;
            last_error_ = mod.state == ModState::foreign    ? mod.note
                          : mod.state == ModState::disabled ? ModDisabledText()
                                                            : ModMissingText();
            return;
        }
        if (SessionPhase()) return;   // a running session keeps its phase
        phase_ = Phase::ready;
        AdoptSession();
    }

    // A session this window did not start (a window closed and opened again,
    // or another window): follow it, or tidy a leftover one.
    void AdoptSession() {
        // Split screen first: its player 1 has a session record like an online host, and would be taken for one.
        if (split_.running || AdoptSplit()) return;
        json::Value r;
        const bool active = ReadSessionRecord(paths_, r) && RecordIsActive(r);
        const bool game = AnyGameRunningIn(*env_, paths_.game);
        if (active && (game || SessionOwnerLive(*env_, r))) {
            session_id_ = r.Str("session_id");
            role_ = RoleFromIni(r.Str("role"));
            session_transport_ = r.Str("transport") == "udp" ? Transport::udp : Transport::steam;
            code_.clear();
            if (role_ == Role::host) {
                std::string text, error;
                SessionIni ini;
                // A one-shot session.ini is renamed to session.last.ini by the mod once the game has read it.
                const std::string recorded = r.Str("ini_sha256");
                for (const std::wstring* path : {&paths_.session_ini, &paths_.session_last_ini}) {
                    if (!IsFile(*path) || !ReadTextShared(*path, text, 1u << 20)) continue;
                    if (!recorded.empty() && Sha256Hex(text) != recorded) continue;
                    if (ParseSessionIniText(text, ini, error)) code_ = FormatJoinCode(ini.secret, OwnSteamId(*env_), JoinCodeVersion(ST_LAUNCHER_VERSION));
                    break;
                }
            }
            phase_ = game ? Phase::in_game : Phase::launching;
            launch_ms_ = env_->NowMs();
            gone_since_ = 0;
            LauncherLog(*env_, paths_, std::string("session=adopted phase=") + PhaseName(phase_));
            return;
        }
        if (!game && StaleSessionPending(*env_, paths_)) {
            const CleanupResult c = CleanupSession(*env_, paths_);
            LauncherLog(*env_, paths_, std::string("session=stale_cleanup ran=") + (c.ran ? "1" : "0"));
        }
    }

    // Downloading or installing an update: the game folder's files are about to change
    // (and the update refuses to install while ds.exe runs), so nothing starts the game
    // or switches the mod meanwhile.
    bool UpdateRunning() const {
        std::lock_guard<std::mutex> lock(update_mutex_);
        return update_.status == UpdateStatus::downloading || update_.status == UpdateStatus::applying ||
               update_.status == UpdateStatus::ready_to_restart;
    }
    static constexpr char kUpdateRunningText[] = "An update is being installed. Wait until the launcher restarts, then try again.";

    // A pick a setter takes: any offered character (2026-12-08: no Debug gate); an unknown key is not taken.
    bool Selectable(const std::string& key) const { return !CharacterPickOrDefault(key, std::string()).empty(); }

    bool ReadyFor(std::string& error) {
        if (UpdateRunning()) {
            error = kUpdateRunningText;
            return false;
        }
        switch (phase_) {
        case Phase::ready: break;
        case Phase::launching:
        case Phase::in_game:
        case Phase::after_game: error = "A game is already running. Close it first."; return false;
        default: error = last_error_.empty() ? "Co-op can't start from this folder right now." : last_error_; return false;
        }
        if (local_.running) {
            error = "The local two-player test is still running. Close both test games first.";
            return false;
        }
        if (split_.running) {
            error = "Split screen is still running. Close both games first.";
            return false;
        }
        if (AnyGameRunningIn(*env_, paths_.game)) {
            error = "DEATH STRANDING is already running. Close it first, then start co-op from here so the mod gets its settings.";
            return false;
        }
        return true;
    }

    SessionIni BaseIni(const char* role) const {
        SessionIni ini;
        ini.role = role;
        ini.name = name_;
        // The host carries the Host tab's pick; every other role the Join tab's.
        ini.my_character = std::string(role) == "host" ? host_character() : my_character();
        ApplyDebugOptions(debug_, ini);
        if (std::string(role) == "host") {   // the host decides these for everybody
            ini.max_players = debug_.host_players;
            ini.fun = FunIni(fun_, ini.max_players);
        }
        ini.textures_dir = TexturesDirForSession(settings_, paths_.game);   // Fragile's textures (read by the mod of the player who is Fragile; "" when not usable)
        ini.boots_look = BootsLookFromSettings(settings_);             // her boots (the Fragile player's choice is sent to the partner)
        ini.room_outfit = RoomOutfitFromSettings(settings_);           // Fragile in the private room (read by the Fragile player's mod)
        ini.textures_defaults = ReadyMadeFromSettings(settings_);      // ready-made colours (read by the Fragile player's mod)
        return ini;
    }

    static void Loopback(SessionIni& ini) {
        ini.transport = "udp";
        ini.udp_peer = "127.0.0.1";
        ini.udp_port_local = kDefaultUdpPort;
        ini.udp_port_peer = kDefaultUdpPort + 1;
    }

    std::string ModSignature() const {
        return FileStamp(paths_.mod_dll) + "|" + FileStamp(paths_.mod_dll_disabled) + "|" + FileStamp(paths_.package_json) + "|" +
               FileStamp(paths_.launcher_exe);
    }

    bool ApplyTransport(SessionIni& ini, std::string& error) const {
        if (transport_ == Transport::steam) {
            ini.transport = "steam";
            return true;
        }
        ini.transport = "udp";
        if (!IsCanonicalIPv4(lan_.peer_ip)) {
            error = "LAN mode: enter your partner's IPv4 address (for example 192.168.1.20) under Advanced.";
            return false;
        }
        if (lan_.port_local < 1 || lan_.port_local > 65535 || lan_.port_peer < 1 || lan_.port_peer > 65535) {
            error = "LAN mode: the ports must be numbers from 1 to 65535.";
            return false;
        }
        ini.udp_peer = lan_.peer_ip;
        ini.udp_port_local = lan_.port_local;
        ini.udp_port_peer = lan_.port_peer;
        return true;
    }

    bool StartSession(SessionIni ini, Role role, std::string& error) {
        if (ini.sandbox_saves.empty()) {
            session_sandbox_ = false;
            if (test_use_ && !PrepareSandbox(ini, kTestSaveSandbox, error)) return false;
        }
        host_check_ = false;
        // A host-save host on its real saves (not on a test save): backup and the non-slot hash first.
        if (ini.role == "host" && ini.host_save && ini.sandbox_saves.empty() && !PrepareHostSave(error)) return false;
        std::string id;
        if (!ActivateSession(*env_, paths_, ini, id, error)) return false;
        if (!StartWatchdogFor(*env_, paths_, id))
            LauncherLog(*env_, paths_, "watchdog=unavailable; the window tidies up while it stays open");
        std::uint32_t game_pid = 0;
        if (!StartGame(game_pid, error)) {
            CleanupSession(*env_, paths_);
            return false;
        }
        LauncherLog(*env_, paths_, std::string("launch=") + (game_pid ? "direct" : "steam") + " role=" + ini.role + " transport=" + ini.transport + " my_character=" + ini.my_character +
                                       " partner_body=" + ini.partner_body + " host_save=" + (ini.host_save ? "1" : "0"));
        session_id_ = id;
        role_ = role;
        session_transport_ = ini.transport == "udp" ? Transport::udp : Transport::steam;
        phase_ = Phase::launching;
        launch_ms_ = env_->NowMs();
        gone_since_ = 0;
        pending_ = true;
        record_lost_ = false;
        last_error_.clear();
        link_ = LinkView{};
        link_.headline = "Starting DEATH STRANDING...";
        link_.detail = game_pid ? "This can take a minute." : "Steam is starting the game. This can take a minute.";
        return true;
    }

    // Windows: Steam starts the game (pid stays 0). Wine / Proton: steam:// from inside the prefix may not reach the Steam client,
    // so ds.exe is started here, in this prefix, as player 2's game is.
    bool StartGame(std::uint32_t& pid, std::string& error) {
        pid = 0;
        const std::string wine = WineReport(*env_);
        if (wine.empty()) {
            if (env_->OpenUrl(Wide(kSteamUrl))) return true;
            error = "Steam could not be started. Start Steam, log in, then try again.";
            return false;
        }
        LauncherLog(*env_, paths_, wine);
        if (env_->StartProcess(paths_.exe, paths_.game, GameEnv(), pid) && pid) return true;
        pid = 0;
        error = "DEATH STRANDING could not be started from the launcher.";
        return false;
    }
    // The environment of a game started from here. SteamAppId: steam_api64.dll's RestartAppIfNecessary answers false (no relaunch
    // through Steam). Wine also needs to be told to load the mod's winhttp.dll instead of its own.
    std::vector<std::wstring> GameEnv() {
        std::vector<std::wstring> vars = {L"SteamAppId=1850570", L"SteamGameId=1850570"};
        if (!env_->WineVersion().empty()) vars.push_back(L"WINEDLLOVERRIDES=" + WineDllOverrides(env_->EnvVar(L"WINEDLLOVERRIDES")));
        return vars;
    }

    void EndSessionState() {
        session_id_.clear();
        code_.clear();
        gone_since_ = 0;
        link_ = LinkView{};
    }

    void PollStatus(std::int64_t now) {
        if (now < next_status_ms_) return;
        next_status_ms_ = now + kStatusEveryMs;
        std::string text;
        json::Value status;
        if (IsFile(paths_.link_status) && ReadTextShared(paths_.link_status, text, 1u << 20)) status = ParseStatusText(text, 0);
        bool fresh = false;
        if (status.is_object()) {
            const std::int64_t pid = status.Int("pid", 0);
            fresh = pid > 0 && env_->ProcessAlive(static_cast<std::uint32_t>(pid)) && StatusTimeFresh(status, now);
        }
        // While the game starts, an old or foreign status means nothing yet.
        if (phase_ == Phase::launching && !fresh) status = json::Value();
        if (phase_ == Phase::launching && !status.is_object()) {
            link_ = LinkView{};
            link_.headline = "Starting DEATH STRANDING...";
            link_.detail = "Steam is starting the game. This can take a minute.";
            return;
        }
        // In game without any status for a while: the mod did not load.
        const StatusView v = StatusViewOf(status, fresh, RoleIniName(role_));
        LinkView l;
        l.state = v.state;
        l.fresh = v.fresh;
        l.connected = v.connected;
        l.ping_ms = v.rtt_ms;
        l.transport = v.transport;
        l.route = v.route;
        l.peer = v.peer;
        l.remote = v.remote;
        l.headline = v.headline;
        l.detail = v.detail;
        l.tone = ToneOf(v.tone);
        l.features_off = v.fresh ? v.features_off : std::string();
        l.quality = v.fresh ? v.quality : std::string();
        if (!status.is_object() && phase_ == Phase::in_game && now - launch_ms_ > 120000) {
            l.headline = "The mod has not reported in";
            l.detail = "The game runs, but co-op has not written its status. Check that winhttp.dll is the Stranded Together one, "
                       "then Collect logs from Tools.";
            l.tone = LinkView::Tone::warn;
        }
        if (l.state != link_.state) LauncherLog(*env_, paths_, "link state=" + (l.state.empty() ? std::string("none") : l.state));
        link_ = l;
    }

    std::shared_ptr<Env> env_;
    InstancePaths paths_;
    json::Value settings_;
    GateResult gate_;
    PackageInfo package_;
    std::string mod_sig_;
    ModState logged_mod_state_ = static_cast<ModState>(-1);
    DebugOptions debug_;
    FunSettings fun_;
    bool crash_present_ = false;
    std::string crash_notice_;          // round 49 (M15 G132): "" = nothing to say
    // round 49 (M15 G133): Tools > Save backups, rescanned every 3 s while shown and after a backup or a restore
    mutable std::vector<SaveBackupRow> backups_;
    mutable std::int64_t backups_at_ = 0;
    mutable bool backups_dirty_ = true;
    std::int64_t crash_newest_ms_ = 0;  // the evidence the notice is about
    Phase phase_ = Phase::ready;
    InstallChecks checks_;
    std::string last_error_, discovered_;
    Transport transport_ = Transport::steam;
    LanSettings lan_;
    std::string name_;

    std::string session_id_, code_;
    Role role_ = Role::host;
    bool session_visit_ = false;   // friendly visits: the session started from here is a visit (Play > Join, "Visit someone")
    // Test saves and the local test.
    std::string test_folder_;
    SeedCheck test_check_;
    bool test_use_ = false, test_seeded_ = false, local_host_pad_ = false;
    bool local_second_guest_ = false;   // local test: "test_save" / "second_guest" (a third game; stage 0)
    int local_fps_ = kLocalTestFpsDefault;                   // local test: "test_save" / "fps" (LocalTestFps)
    std::string my_character_ = kGuestCharacter;            // Join tab: "my_character" (the stored pick)
    std::string host_character_ = kHostCharacter;           // Host tab: "host_character" (the stored pick)
    std::string local_host_character_ = kHostCharacter;     // local test: "test_save" / "host_character"
    std::string local_guest_character_ = kGuestCharacter;   // local test: "test_save" / "guest_character"
    bool session_sandbox_ = false;   // the session started from here runs on a sandbox
    bool sandbox_unconfirmed_ = false;   // that game never wrote sandbox-active.txt
    std::int64_t sandbox_check_at_ = 0;  // when to look for sandbox-active.txt (0 = not pending)
    std::string real_before_;        // the real save tree's manifest before that game
    bool host_check_ = false;        // a host-save host on the real saves: compare host_nonslot_before_ after the game
    std::string host_nonslot_before_;
    std::string test_result_;
    TestSaveView::Tone test_tone_ = TestSaveView::Tone::neutral;
    LocalTest local_;
    SplitSession split_;
    mutable SplitPc split_pc_;
    std::string split_result_;        // after split screen: how it ended
    std::string logged_wine_;         // the last WineReport written to launcher.log
    bool split_result_bad_ = false;
    // Tools > Fragile's textures (core_textures.hpp).
    TextureTasks tex_;
    mutable bool tex_wanted_ = false;   // textures() was asked for (the Tools page): tick() scans the folder once
    bool tex_scanned_ = false, tex_checking_ = false, tex_cancelled_ = false;
    // Round 9, the automatic extraction (TickAutoExtract): the running one was started automatically; the player
    // cancelled one since this launcher started; when to decide again; the card's quiet line; the running one's key.
    bool tex_auto_ = false, tex_auto_cancelled_ = false;
    std::int64_t tex_auto_next_ms_ = 0;
    std::string tex_auto_note_, tex_auto_key_;
    AutoExtract tex_auto_last_ = AutoExtract::not_needed;   // the last decision (the card's "by itself" wording)
    std::string tex_result_;
    TexturesView::Tone tex_tone_ = TexturesView::Tone::neutral;
    Transport session_transport_ = Transport::steam;
    std::int64_t launch_ms_ = 0, gone_since_ = 0, after_until_ = 0;
    std::int64_t next_check_ms_ = 0, next_status_ms_ = 0;
    // Round 48 (M14 G25): <mod>\join-request.txt, polled once a second while no session runs here.
    static constexpr std::int64_t kJoinPollMs = 1000;
    std::int64_t next_join_poll_ms_ = 0;
    std::string join_request_;   // the "+stranded_join <code>" line for the Join tab ("" = none); never logged
    bool pending_ = false;
    bool record_lost_ = false;   // a session phase, but its record was ended elsewhere (helper timeout, End session)
    LinkView link_;

    // Updates. update_ and auto_check_ are shared with the update thread (update_mutex_).
    ModelStart start_;
    UpdateSeams seams_;
    std::once_flag http_once_;
    mutable std::mutex update_mutex_;
    UpdateInfo update_;
    bool auto_check_ = true;
    std::string updated_to_;
    bool auto_checked_ = false;
    bool update_now_started_ = false;
    std::atomic<bool> update_cancel_{false};
    std::thread update_thread_;
};

}  // namespace

std::unique_ptr<LauncherModel> MakeRealModelWithEnv(const std::wstring& exe_dir, std::shared_ptr<Env> env, const ModelStart& start,
                                                    UpdateSeams seams) {
    return std::make_unique<RealModel>(exe_dir, std::move(env), start, std::move(seams));
}

int RunWatch(const std::wstring& game_dir, const std::string& session_id) {
    std::shared_ptr<Env> env = MakeWin32Env();
    return RunWatchdog(*env, game_dir, session_id);
}

int RunWriteSession(const std::wstring& game_dir, const WriteSessionRequest& request, std::string& report) {
    std::shared_ptr<Env> env = MakeWin32Env();
    const InstancePaths paths = GetInstancePaths(game_dir);
    auto fail = [&](const std::string& why) {
        report += "result=failed\nerror=" + why + "\n";
        return 1;
    };
    if (!IsFile(paths.exe)) return fail("no ds.exe in " + Utf8(paths.game));
    SessionIni ini;
    json::Value settings;
    ReadSettings(paths, settings);
    ApplyDebugOptions(DebugOptionsFromSettings(settings), ini);   // the Debug page's options, one_shot=1
    // The Join tab's choice as the launcher would write it (a host gets the Host tab's below).
    ini.my_character = PickCharacter(GuestPickFromSettings(settings, settings.Str("my_character")), kGuestCharacter);
    ini.transport = request.transport.empty() ? "steam" : request.transport;
    if (ini.transport == "udp") {
        ini.udp_peer = request.udp_peer.empty() ? std::string("127.0.0.1") : request.udp_peer;
        ini.udp_port_local = request.udp_port_local ? request.udp_port_local : kDefaultUdpPort;
        ini.udp_port_peer = request.udp_port_peer ? request.udp_port_peer : kDefaultUdpPort;
    }
    std::string code;
    const bool host_save = DebugOptionsFromSettings(settings).host_save;
    ini.world_sync = DebugOptionsFromSettings(settings).share_world;   // written with host_save (world_sync=0 when off)
    ini.textures_dir = TexturesDirForSession(settings, paths.game);
    ini.boots_look = BootsLookFromSettings(settings);
    ini.room_outfit = RoomOutfitFromSettings(settings);
    ini.textures_defaults = ReadyMadeFromSettings(settings);
    const std::uint64_t self_id = OwnSteamId(*env);
    const std::uint32_t account = self_id > kSteamIdBase ? static_cast<std::uint32_t>(self_id - kSteamIdBase) : 0u;
    if (request.role == "host") {
        ini.role = "host";
        ini.my_character = PickCharacter(settings.Str("host_character"), kHostCharacter);
        ini.max_players = DebugOptionsFromSettings(settings).host_players;   // more than two players
        ini.fun = FunIni(FunFromSettings(settings), ini.max_players);
        ini.secret = NewSecret();
        if (!self_id) return fail("Steam is not logged in (no ActiveUser): a host code needs your SteamID64");
        code = FormatJoinCode(ini.secret, self_id, JoinCodeVersion(ST_LAUNCHER_VERSION));
        ini.host_save = host_save;   // no backup here (developer tool); the Host button makes one
    } else if (request.role == "join") {
        ini.role = "guest";
        std::uint64_t host = 0;
        if (!ParseJoinCode(request.code, ini.secret, host)) return fail("--code is not a valid DST1 join code");
        ini.peer_steamid = Decimal(host);
        {
            // As Join does (round 33: always, the guest never has a save): the private coop-guest folder, never the real saves.
            SessionGuestReport seeded;
            std::string error;
            if (!SeedSessionGuest(paths, RealSaveRoot(), account, seeded, error)) return fail(error);
            ini.host_save = true;
            ini.sandbox_saves = kCoopGuestSandbox;
            ini.sandbox_foreign_saves = true;
            ini.appdir_settings = true;
            ini.story_guest_lock = DebugOptionsFromSettings(settings).guest_orders_lock ? 3 : 0;   // round 39 G41, as Join
            ini.strip_order_cargo = DebugOptionsFromSettings(settings).strip_order_cargo ? 1 : 0;  // round 40 G50, as Join
            ini.guest_kit = DebugOptionsFromSettings(settings).guest_kit ? 1 : 0;                  // round 42 G62, as Join
            ini.fun_expected = kOnlineGuestFun;                                                    // as Join
        }
    } else if (request.role == "echo" || request.role == "solo") {
        ini.role = request.role;
        if (request.role == "solo") ini.debug_menu = true;
        if (request.transport.empty()) {
            ini.transport = "udp";
            ini.udp_peer = "127.0.0.1";
            ini.udp_port_local = kDefaultUdpPort;
            ini.udp_port_peer = kDefaultUdpPort + 1;
        }
    } else {
        return fail("role must be host, join, echo or solo");
    }
    std::string id, error;
    if (!ActivateSession(*env, paths, ini, id, error)) return fail(error);
    report += "result=ok\nrole=" + ini.role + "\ntransport=" + ini.transport + "\nhost_save=" + (ini.host_save ? "1" : "0") +
              "\nsession_ini=" + Utf8(paths.session_ini) + "\n";
    if (!code.empty()) report += "code=" + code + "\n";
    report += "note=one_shot: the mod renames session.ini to session.last.ini when the game reads it. No helper runs: "
              "--end-session (or the next launcher start with the game closed) removes an unread session.ini\n";
    return 0;
}

int RunWriteLocalTestIni(const std::wstring& game_dir, const std::wstring& out_dir, std::string& report, bool second_guest) {
    auto fail = [&](const std::string& why) {
        report += "result=failed\nerror=" + why + "\n";
        return 1;
    };
    if (out_dir.empty()) return fail("--out <folder> is needed (nothing is written into the game folder)");
    // The Debug page's options and the local test's picks as the launcher in that folder has them (read only).
    json::Value settings;
    if (!game_dir.empty()) {
        const InstancePaths paths = GetInstancePaths(game_dir);
        ReadSettings(paths, settings);
    }
    const DebugOptions options = DebugOptionsFromSettings(settings);
    LocalTestChoices choices;
    choices.name = settings.Str("name");
    if (!choices.name.empty() && !IsValidPlayerName(choices.name)) choices.name.clear();
    std::string stored_pick;
    if (const json::Value* t = settings.Find("test_save"); t && t->is_object()) {
        stored_pick = t->Str("guest_character");
        choices.host_character = CharacterPickOrDefault(t->Str("host_character"), kHostCharacter);
        choices.host_pad = t->Bool("host_pad", false);
        choices.fps = LocalTestFps(static_cast<int>(t->Int("fps", kLocalTestFpsDefault)));
    }
    choices.guest_character = GuestPickFromSettings(settings, stored_pick);
    choices.textures_dir = TexturesDirForSession(settings, game_dir);   // as the launcher writes it (the testenv swaps it)
    choices.boots_look = BootsLookFromSettings(settings);
    choices.room_outfit = RoomOutfitFromSettings(settings);
    choices.textures_defaults = ReadyMadeFromSettings(settings);
    choices.second_guest = second_guest;
    choices.fun = FunFromSettings(settings);
    SessionIni host, guest, guest2;
    MakeLocalTestInis(options, choices, host, guest, guest2);
    if (!CreateDirectories(out_dir)) return fail("could not create " + Utf8(out_dir));
    DeleteFileChecked(JoinPath2(out_dir, L"guest2.ini"));
    for (const auto& [ini, file] : {std::pair<const SessionIni*, const wchar_t*>{&host, L"host.ini"}, {&guest, L"guest.ini"}, {&guest2, L"guest2.ini"}}) {
        if (ini == &guest2 && !second_guest) continue;
        std::string text, error, werr;
        if (!MakeSessionIniText(*ini, text, error)) return fail(Utf8(file) + ": " + error);
        if (!WriteAtomic(JoinPath2(out_dir, file), text, true, werr)) return fail("could not write " + Utf8(JoinPath2(out_dir, file)) + ": " + werr);
    }
    report += "result=ok\nhost_save=" + std::string(host.host_save ? "1" : "0") + "\ngame_fps=" + std::to_string(LocalTestGameFps(choices.fps)) + "\nhost_ini=" + Utf8(JoinPath2(out_dir, L"host.ini")) +
              "\nguest_ini=" + Utf8(JoinPath2(out_dir, L"guest.ini")) + "\n";
    if (second_guest) report += "guest2_ini=" + Utf8(JoinPath2(out_dir, L"guest2.ini")) + "\nmax_players=3\n";
    return 0;
}

int RunWriteSplitIni(const std::wstring& game_dir, const std::wstring& out_dir, std::string& report) {
    const auto fail = [&](const std::string& why) {
        report += "result=failed\nerror=" + why + "\n";
        return 1;
    };
    if (out_dir.empty()) return fail("--out <folder> is needed (nothing is written into the game folder)");
    const InstancePaths paths = GetInstancePaths(game_dir);
    json::Value settings;
    ReadSettings(paths, settings);
    std::shared_ptr<Env> env = MakeWin32Env();
    SplitIniParts parts;
    parts.debug = DebugOptionsFromSettings(settings);
    parts.options = SplitOptionsFromSettings(settings, SplitDefaults(env->Pads(), env->Memory()));
    parts.plan = PlanSplit(env->Monitors(), parts.options.layout, parts.options.monitor, parts.options.quality);
    if (!parts.plan.ok()) return fail(parts.plan.error);
    parts.fun = FunFromSettings(settings);
    parts.name = settings.Str("name");
    if (!parts.name.empty() && !IsValidPlayerName(parts.name)) parts.name.clear();
    parts.control = RandomHex(4);
    parts.textures_dir = TexturesDirForSession(settings, game_dir);
    parts.boots_look = BootsLookFromSettings(settings);
    parts.room_outfit = RoomOutfitFromSettings(settings);
    parts.textures_defaults = ReadyMadeFromSettings(settings);
    SessionIni host, guest;
    MakeSplitInis(parts, host, guest);
    if (!CreateDirectories(out_dir)) return fail("could not create " + Utf8(out_dir));
    std::string own, error, werr;
    const std::wstring real = JoinPath2(paths.game, L"settings.cfg");
    if (IsFile(real)) ReadTextShared(real, own);
    const auto write = [&](const wchar_t* file, const std::string& text) {
        if (WriteAtomic(JoinPath2(out_dir, file), text, true, werr)) return true;
        error = "could not write " + Utf8(JoinPath2(out_dir, file)) + ": " + werr;
        return false;
    };
    for (int i = 0; i < kSplitPlayers; ++i) {
        std::string text;
        if (!MakeSessionIniText(i == 0 ? host : guest, text, error)) return fail(std::string(i == 0 ? "host.ini: " : "guest.ini: ") + error);
        if (!write(i == 0 ? L"host.ini" : L"guest.ini", text) ||
            !write(i == 0 ? L"host-settings.cfg" : L"guest-settings.cfg", SplitSettingsCfg(own, parts.plan.pane[i], parts.options.quality, parts.options.fps)))
            return fail(error);
    }
    report += "result=ok\nhost_save=1\ngame_fps=" + std::to_string(parts.options.fps) + "\nhost_ini=" + Utf8(JoinPath2(out_dir, L"host.ini")) + "\nguest_ini=" +
              Utf8(JoinPath2(out_dir, L"guest.ini")) + "\nhost_settings=" + Utf8(JoinPath2(out_dir, L"host-settings.cfg")) + "\nguest_settings=" +
              Utf8(JoinPath2(out_dir, L"guest-settings.cfg")) + "\n";
    return 0;
}

int RunEndSession(const std::wstring& game_dir, std::string& report) {
    std::shared_ptr<Env> env = MakeWin32Env();
    const InstancePaths paths = GetInstancePaths(game_dir);
    const CleanupResult r = CleanupSession(*env, paths);
    report += std::string("result=") + (r.ran && !r.ini_kept ? "ok" : "failed") + "\n";
    report += std::string("session_ini_removed=") + (r.ini_removed ? "1" : "0") + "\n";
    if (!r.message.empty()) report += "message=" + r.message + "\n";
    return r.ran && !r.ini_kept ? 0 : 1;
}

}  // namespace st::core

namespace st {
std::unique_ptr<LauncherModel> MakeRealModel(const std::wstring& exe_dir, const ModelStart& start) {
    return core::MakeRealModelWithEnv(exe_dir, core::MakeWin32Env(), start);
}
}  // namespace st
