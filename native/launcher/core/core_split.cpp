// Split screen without Windows calls (core_split.hpp).
#include "core_split.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "core_model.hpp"
#include "core_util.hpp"
#include "sandbox.hpp"   // native/mod: the complete low settings.cfg, MergeGameSettings

namespace st::core {
namespace {

constexpr std::uint64_t kGiB = 1ull << 30;
// Two games need more than this much memory of the graphics card (measured: 8.5 to 9.6 GB). A card sold as "8 GB" reports a little less.
constexpr std::uint64_t kSmallVram = 8 * kGiB + kGiB / 2, kTightVram = 11 * kGiB + kGiB / 2;

int Even(int v) { return v & ~1; }

std::string Num(std::uint64_t v) { return std::to_string(v); }
std::string Gib(std::uint64_t bytes) { return Num((bytes + kGiB / 2) / kGiB); }

}  // namespace

// ---- Where the pictures go ---------------------------------------------------------------
split::Rect VirtualDesktop(const std::vector<MonitorRow>& monitors) {
    if (monitors.empty()) return {};
    int l = monitors[0].x, t = monitors[0].y, r = l + monitors[0].w, b = t + monitors[0].h;
    for (const MonitorRow& m : monitors) {
        l = std::min(l, m.x);
        t = std::min(t, m.y);
        r = std::max(r, m.x + m.w);
        b = std::max(b, m.y + m.h);
    }
    return {l, t, r - l, b - t};
}

split::Rect SplitPicture(const split::Rect& cell) {
    int w = Even(cell.w), h = Even(cell.h);
    if (w <= 0 || h <= 0) return {cell.x, cell.y, 0, 0};
    if (w * 9 < h * 16) h = Even(w * 9 / 16);       // too narrow for the game: black above and below
    else if (w * 3 > h * 7) w = Even(h * 7 / 3);    // too wide: black left and right
    return {cell.x + (cell.w - w) / 2, cell.y + (cell.h - h) / 2, w, h};
}

namespace {

// The size the game draws for a window: one of its own heights with the window's shape, checked with ds.exe's own boot check. Low takes
// the smallest height, the player's own settings the first one that is not smaller than the window.
bool RenderFor(const split::Rect& pane, SplitQuality quality, const split::Rect& desktop, SplitPane& out) {
    std::vector<int> heights = {720, 900, 1080, 1440, 2160, 4320};
    if (quality == SplitQuality::own) {
        std::vector<int> below;
        while (heights.size() > 1 && heights.front() < pane.h) {
            below.insert(below.begin(), heights.front());   // (only when none of the larger ones fits)
            heights.erase(heights.begin());
        }
        heights.insert(heights.end(), below.begin(), below.end());
    }
    for (int h : heights) {
        const int shape = Even(static_cast<int>((static_cast<long long>(h) * pane.w + pane.h / 2) / pane.h));
        for (int step = 0; step <= 8; ++step) {
            for (int sign : {1, -1}) {
                const split::Size render{shape + sign * step, h};
                if (render.w % 2) continue;
                const split::Rect window = split::SettingsWindow(pane, render, desktop);
                if (!split::BootAccepts(render, window, {desktop.w, desktop.h})) continue;
                out = {pane, render, window};
                return true;
            }
        }
    }
    return false;
}

}  // namespace

SplitPlan PlanSplit(const std::vector<MonitorRow>& monitors, SplitLayoutKind layout, const std::string& monitor, SplitQuality quality) {
    SplitPlan plan;
    const MonitorRow* first = nullptr;
    for (const MonitorRow& m : monitors)
        if (m.id == monitor) first = &m;
    for (const MonitorRow& m : monitors)
        if (!first && m.primary) first = &m;
    if (!first && !monitors.empty()) first = &monitors[0];
    if (!first) {
        plan.error = "No screen was found.";
        return plan;
    }
    std::vector<split::Rect> cells;
    plan.screens.push_back(*first);
    if (layout == SplitLayoutKind::two_monitors) {
        const MonitorRow* second = nullptr;
        for (const MonitorRow& m : monitors)
            if (&m != first && (!second || (m.primary && !second->primary))) second = &m;
        if (!second) {
            plan.screens.clear();
            plan.error = "Two monitors needs a second screen. Pick Side by side.";
            return plan;
        }
        plan.screens.push_back(*second);
        cells = {{first->x, first->y, first->w, first->h}, {second->x, second->y, second->w, second->h}};
    } else if (layout == SplitLayoutKind::stacked) {
        cells = {{first->x, first->y, first->w, first->h / 2}, {first->x, first->y + first->h / 2, first->w, first->h / 2}};
    } else {
        cells = {{first->x, first->y, first->w / 2, first->h}, {first->x + first->w / 2, first->y, first->w / 2, first->h}};
    }
    const split::Rect desktop = VirtualDesktop(monitors);
    for (std::size_t i = 0; i < cells.size(); ++i) {
        split::Rect rect = SplitPicture(cells[i]);
        // The two pictures touch in the middle of the screen.
        if (layout == SplitLayoutKind::side) rect.x = i == 0 ? cells[i].x + cells[i].w - rect.w : cells[i].x;
        if (layout == SplitLayoutKind::stacked) rect.y = i == 0 ? cells[i].y + cells[i].h - rect.h : cells[i].y;
        SplitPane pane;
        if (!split::RectOk(rect) || !RenderFor(rect, quality, desktop, pane)) {
            plan.pane.clear();
            plan.error = "This screen is too small for this layout. DEATH STRANDING needs a screen larger than 1280 x 720.";
            return plan;
        }
        plan.pane.push_back(pane);
    }
    return plan;
}

SplitPlan PlanFromRects(const std::vector<MonitorRow>& monitors, const split::Rect& first, const split::Rect& second, SplitQuality quality) {
    SplitPlan plan;
    const split::Rect desktop = VirtualDesktop(monitors);
    for (const split::Rect& r : {first, second}) {
        SplitPane pane;
        if (!split::RectOk(r) || !RenderFor(r, quality, desktop, pane)) {
            plan.pane.clear();
            plan.error = "The screens have changed.";
            return plan;
        }
        plan.pane.push_back(pane);
    }
    for (const MonitorRow& m : monitors) {
        const auto on = [&](const split::Rect& r) { return r.x < m.x + m.w && m.x < r.x + r.w && r.y < m.y + m.h && m.y < r.y + r.h; };
        if (on(first) || on(second)) plan.screens.push_back(m);
    }
    return plan;
}

std::vector<SplitScreen> SplitScreens(const std::vector<MonitorRow>& monitors) {
    std::vector<SplitScreen> out;
    for (std::size_t i = 0; i < monitors.size(); ++i)
        out.push_back({monitors[i].id, "Screen " + Num(i + 1) + " (" + std::to_string(monitors[i].w) + " x " + std::to_string(monitors[i].h) +
                                           (monitors[i].primary ? ", main)" : ")")});
    return out;
}

// ---- Graphics --------------------------------------------------------------------------------
std::string SplitSettingsCfg(const std::string& own, const SplitPane& pane, SplitQuality quality, int fps) {
    using st::sandbox::LowGraphicsSettingsCfg;
    using st::sandbox::MergeGameSettings;
    const auto line = [](const char* key, int value) { return "\"" + std::string(key) + "\" \"" + std::to_string(value) + "\"\r\n"; };
    std::string text = quality == SplitQuality::own ? MergeGameSettings(LowGraphicsSettingsCfg(), own) : MergeGameSettings(own, LowGraphicsSettingsCfg());
    std::string set = line("rendering_width", pane.render.w) + line("rendering_height", pane.render.h) + line("window_left", pane.window.x) +
                      line("window_top", pane.window.y) + line("window_right", pane.window.x + pane.window.w) +
                      line("window_bottom", pane.window.y + pane.window.h) + line("window_mode", 1) +   // (1: a window)
                      line("fps", static_cast<int>(st::sandbox::ClampGameFps(static_cast<unsigned>(fps)))) +
                      line("limit_fps", static_cast<int>(st::sandbox::ClampGameFps(static_cast<unsigned>(fps)))) + line("hdr", 0);
    if (quality == SplitQuality::low) set += line("streaming_memory_mb", kSplitStreamingMb);
    if (pane.render.h < 1080)   // nothing to win at these sizes, and each needs memory of its own
        for (const char* key : {"amd_fsr", "amd_fsr2", "nvidia_nis", "nvidia_dlss", "intel_xess"}) set += line(key, 0);
    return MergeGameSettings(text, set);
}

// ---- The stored choices ------------------------------------------------------------------------
bool IsSplitDevice(const std::string& id) {
    split::Pad pad;
    return id == "kbm" || (split::ParsePad(id, &pad) && pad.kind != split::PadKind::none);
}

std::string SplitDeviceLabel(const std::string& id) {
    split::Pad pad;
    if (id == "kbm") return "Keyboard and mouse";
    if (!split::ParsePad(id, &pad) || pad.kind == split::PadKind::none) return id;
    return std::string(pad.kind == split::PadKind::ps ? "PlayStation controller " : "Xbox controller ") + std::to_string(pad.index + 1);
}

SplitOptions SplitDefaults(const std::vector<PadRow>& pads, const MemoryRow& memory) {
    SplitOptions o;
    o.fps = memory.vram && memory.vram < kSmallVram ? 30 : 60;
    o.player[0] = {kHostCharacter, "kbm", 100};
    o.player[1] = {kGuestCharacter, pads.empty() ? std::string("xinput:0") : pads[0].id, 60};
    return o;
}

SplitOptions ClampSplitOptions(SplitOptions o, const SplitOptions& d) {
    if (o.layout != SplitLayoutKind::side && o.layout != SplitLayoutKind::stacked && o.layout != SplitLayoutKind::two_monitors) o.layout = d.layout;
    if (o.quality != SplitQuality::low && o.quality != SplitQuality::own) o.quality = d.quality;
    if (o.fps != 30 && o.fps != 60 && o.fps != 120) o.fps = d.fps;
    for (int i = 0; i < kSplitPlayers; ++i) {
        SplitPlayer& p = o.player[i];
        p.character = CharacterPickOrDefault(p.character, d.player[i].character);
        if (!IsSplitDevice(p.device)) p.device = d.player[i].device;
        p.volume = std::clamp(p.volume, 0, 100);
        if (!p.audio.empty() && !split::AudioIdOk(p.audio)) p.audio.clear();   // (a device that is only not there now stays)
    }
    if (o.player[0].device == o.player[1].device) {
        // (a hand-edited file: player 1 keeps it)
        for (const std::string id : {d.player[1].device, d.player[0].device, std::string("kbm")})
            if (o.player[1].device == o.player[0].device) o.player[1].device = id;
    }
    return o;
}

namespace {
const char* LayoutName(SplitLayoutKind k) { return k == SplitLayoutKind::stacked ? "stacked" : k == SplitLayoutKind::two_monitors ? "two_monitors" : "side"; }
const char* QualityName(SplitQuality q) { return q == SplitQuality::own ? "own" : "low"; }
}  // namespace

SplitOptions SplitOptionsFromSettings(const json::Value& settings, const SplitOptions& d) {
    SplitOptions o = d;
    const json::Value* s = settings.Find("split");
    if (!s || !s->is_object()) return ClampSplitOptions(o, d);
    const auto whole = [](const json::Value& v, const char* key, int fallback) {
        const json::Value* n = v.Find(key);
        const double x = n && n->is_number() ? n->AsDouble(fallback) : fallback;
        return x >= 0 && x <= 1000 ? static_cast<int>(x) : fallback;
    };
    const std::string layout = s->Str("layout"), quality = s->Str("quality");
    for (SplitLayoutKind k : {SplitLayoutKind::side, SplitLayoutKind::stacked, SplitLayoutKind::two_monitors})
        if (layout == LayoutName(k)) o.layout = k;
    for (SplitQuality q : {SplitQuality::low, SplitQuality::own})
        if (quality == QualityName(q)) o.quality = q;
    o.monitor = s->Str("monitor");
    o.fps = whole(*s, "fps", d.fps);
    if (const json::Value* players = s->Find("players"); players && players->is_array()) {
        for (std::size_t i = 0; i < players->size() && i < static_cast<std::size_t>(kSplitPlayers); ++i) {
            const json::Value& p = players->Elements()[i];
            if (!p.is_object()) continue;
            o.player[i].character = p.Str("character", d.player[i].character);
            o.player[i].device = p.Str("device", d.player[i].device);
            o.player[i].volume = whole(p, "volume", d.player[i].volume);
            o.player[i].audio = p.Str("audio", d.player[i].audio);
        }
    }
    return ClampSplitOptions(o, d);
}

void SplitOptionsToSettings(const SplitOptions& o, const SplitOptions& defaults, json::Value& settings) {
    if (o == defaults) {
        settings.Remove("split");
        return;
    }
    json::Value s = json::Value::Object();
    s["layout"] = LayoutName(o.layout);
    s["monitor"] = o.monitor;
    s["quality"] = QualityName(o.quality);
    s["fps"] = o.fps;
    json::Value players = json::Value::Array();
    for (const SplitPlayer& p : o.player) {
        json::Value v = json::Value::Object();
        v["character"] = p.character;
        v["device"] = p.device;
        v["volume"] = p.volume;
        if (!p.audio.empty()) v["audio"] = p.audio;
        players.Push(v);
    }
    s["players"] = players;
    settings["split"] = s;
}

SplitOptions ChangeSplitOptions(const SplitOptions& now, SplitOptions want) {
    if (want.player[0].device == want.player[1].device) {
        const int changed = want.player[0].device != now.player[0].device ? 0 : 1;   // who took it
        want.player[1 - changed].device = now.player[changed].device;
    }
    return want;
}

std::vector<SplitDevice> SplitDevices(const std::vector<PadRow>& pads, const SplitOptions& options) {
    std::vector<SplitDevice> out;
    out.push_back({"kbm", SplitDeviceLabel("kbm"), true, false});
    for (const PadRow& p : pads)
        if (IsSplitDevice(p.id)) out.push_back({p.id, SplitDeviceLabel(p.id), true, p.active});
    for (const SplitPlayer& p : options.player) {
        const bool there = std::any_of(out.begin(), out.end(), [&](const SplitDevice& d) { return d.id == p.device; });
        if (!there) out.push_back({p.device, SplitDeviceLabel(p.device) + " (not connected)", false, false});
    }
    return out;
}

split::SplitPlayerCmd SplitCmd(const SplitPlayer& player) {
    split::Live live;
    live.input = player.device == "kbm" ? split::Input::kbm : split::Input::pad;
    if (live.input == split::Input::pad) split::ParsePad(player.device, &live.pad);
    live.volume = player.volume;
    return split::ToCmd(live);
}

bool SplitPlayerFollows(SplitPlayer& player, const split::Live& live) {
    const std::string device = live.input == split::Input::kbm ? "kbm" : split::PadName(live.pad);
    if (!IsSplitDevice(device) || live.volume < 0 || live.volume > 100) return false;
    player.device = device;
    player.volume = live.volume;
    return true;
}

// ---- The two session.ini ------------------------------------------------------------------------
void MakeSplitInis(const SplitIniParts& p, SessionIni& host, SessionIni& guest) {
    host = SessionIni{};
    ApplyDebugOptions(p.debug, host);
    host.role = "host";
    host.name = p.name;
    host.my_character = PickCharacter(p.options.player[0].character, kHostCharacter);
    host.secret = p.secret.empty() ? NewSecret() : p.secret;
    host.transport = "udp";
    host.udp_peer = "127.0.0.1";
    host.udp_port_local = kSplitPortHost;
    host.udp_port_peer = kSplitPortGuest;
    host.host_save = true;   // player 2 has no save: she always plays the host's, whatever the Debug option for online play says
    host.world_sync = p.debug.share_world;
    host.textures_dir = p.textures_dir;
    host.boots_look = p.boots_look;
    host.room_outfit = p.room_outfit;
    host.textures_defaults = p.textures_defaults;
    host.frame_cap = p.options.fps;
    host.fun = FunIni(p.fun, 2);
    host.split_control = p.control;
    guest = host;
    host.split_settings = true;   // his real settings.cfg stays as it is

    guest.role = "guest";
    guest.name = "Player 2";
    guest.my_character = PickCharacter(p.options.player[1].character, kGuestCharacter);
    guest.udp_port_local = kSplitPortGuest;
    guest.udp_port_peer = kSplitPortHost;
    guest.sandbox_saves = kSplitGuestSandbox;
    guest.sandbox_foreign_saves = true;
    guest.appdir_settings = true;
    guest.second_instance = true;
    guest.story_guest_lock = p.debug.guest_orders_lock ? 3 : 0;   // these three as the online Join writes them
    guest.strip_order_cargo = p.debug.strip_order_cargo ? 1 : 0;
    guest.guest_kit = p.debug.guest_kit ? 1 : 0;
    guest.friendly_fire = false;   // the host's rule: her game follows his
    guest.fun_expected = FunMask(host.fun);
    guest.fun.clear();
    guest.guest_stats = false;     // both games are signed in to the same Steam account: his achievements stay his

    SessionIni* const ini[kSplitPlayers] = {&host, &guest};
    for (int i = 0; i < kSplitPlayers; ++i) {
        const split::Rect r = i < static_cast<int>(p.plan.pane.size()) ? p.plan.pane[i].rect : split::Rect{};
        const SplitPlayer& player = p.options.player[i];
        ini[i]->split_player = i + 1;
        ini[i]->split_rect = std::to_string(r.x) + "," + std::to_string(r.y) + "," + std::to_string(r.w) + "," + std::to_string(r.h);
        ini[i]->split_input = player.device == "kbm" ? "kbm" : "pad";
        ini[i]->split_pad = player.device == "kbm" ? "none" : player.device;
        ini[i]->split_volume = player.volume;
        ini[i]->split_audio = player.audio;
        ini[i]->split_audio_peer = p.options.player[1 - i].audio;
        ini[i]->mouse_lock = player.device == "kbm";   // the mouse stays in the window of the player who has it
    }
}

// ---- The checks before the start ------------------------------------------------------------------
std::vector<SplitCheck> SplitPreflight(const SplitFacts& f) {
    using Tone = SplitCheck::Tone;
    std::vector<SplitCheck> out;
    const auto stop = [&](const char* id, const std::string& text) { out.push_back({id, text, Tone::bad, true}); };
    const auto warn = [&](const char* id, const std::string& text) { out.push_back({id, text, Tone::warn, false}); };
    const auto info = [&](const char* id, const std::string& text) { out.push_back({id, text, Tone::info, false}); };
    if (!f.not_ready.empty()) stop("ready", f.not_ready);
    if (f.game_running) stop("game", "DEATH STRANDING is already running. Close it first.");
    if (!f.steam) stop("steam", "Start Steam and log in first.");
    else if (!f.steam_note.empty()) warn("steam_note", f.steam_note);
    if (f.busy_port && !f.game_running) stop("ports", "Another program uses network port " + std::to_string(f.busy_port) + ". Close it first.");
    if (!f.save_found) stop("save", "No save was found for your Steam account. Start the game once on its own first.");
    if (!f.plan.ok()) stop("screen", f.plan.error);
    if (f.options.player[0].device == f.options.player[1].device) stop("same", "Give each player their own controller.");
    for (int i = 0; i < kSplitPlayers; ++i)
        for (const SplitDevice& d : f.devices)
            if (d.id == f.options.player[i].device && !d.connected)
                warn("device", "Player " + std::to_string(i + 1) + "'s controller is not connected.");
    if ((f.memory.ram_total && f.memory.ram_total < 15 * kGiB) || (f.memory.ram_free && f.memory.ram_free < 10 * kGiB))
        warn("ram", "Two games need about 10 GB of free memory. " + (f.memory.ram_free ? Gib(f.memory.ram_free) + " GB are free now. " : std::string()) +
                        "Close other programs.");
    if (f.memory.vram && f.memory.vram < kSmallVram)
        warn("vram", (f.memory.vram < kGiB ? std::string("Your graphics card has very little memory of its own.")
                                           : "Your graphics card has " + Gib(f.memory.vram) + " GB of memory.") +
                         " Two games use 9 to 10 GB, so they may stutter or stop. Low picture and 30 frames per second help.");
    else if (f.memory.vram && f.memory.vram < kTightVram)
        info("vram", "Your graphics card has " + Gib(f.memory.vram) + " GB of memory. Two games use 9 to 10 GB, so stay with the Low picture.");
    if (f.plan.ok() && f.plan.pane[0].rect.h < 540) info("small", "The two pictures will be small on this screen.");
    if (f.disk_free && f.disk_free < 2 * kGiB) warn("disk", "There is little free space on the game's drive. The backup of your save needs some.");
    if (f.test_save_on) info("test_save", "Split screen plays your real save. The test save from the Debug page is not used here.");
    return out;
}

// ---- While it runs --------------------------------------------------------------------------------
SplitAct SplitAdvance(SplitRun& run, const SplitNow& now, std::int64_t t) {
    using State = SplitView::State;
    if (run.state == State::idle || run.state == State::ended) return SplitAct::none;
    if (now.host_alive) {
        if (!run.host_seen_ms) run.host_seen_ms = t;
        run.host_gone_ms = 0;
    } else if (run.host_seen_ms && !run.host_gone_ms) {
        run.host_gone_ms = t;
    }
    if (now.guest_alive) run.guest_seen = true;
    const bool host_lost = run.host_gone_ms && t - run.host_gone_ms >= kSplitHostSettleMs;

    // Everything is gone, or never came.
    if (!now.host_alive && !now.guest_alive) {
        if (!run.all_gone_ms) run.all_gone_ms = t;
        const bool never = !run.host_seen_ms && (run.closing || now.session_over);
        if (never || (host_lost && t - run.all_gone_ms >= kSplitGoneMs)) {
            run.state = State::ended;
            return SplitAct::finish;
        }
    } else {
        run.all_gone_ms = 0;
    }

    if (run.closing || host_lost) {
        run.reconnect = run.rejoining = false;
        run.state = run.closing ? State::closing : State::host_lost;
        // Player 2 first: her game has nothing to save, and it would only wait for the host.
        const bool guest_due = run.closing || t - run.host_gone_ms >= kSplitGuestAloneMs;
        // A game of hers without a window holds player 1's close up only for a while.
        const bool guest_stuck = run.guest_asked_ms && t - run.guest_asked_ms >= kSplitStuckMs && run.closing && now.host_alive && !run.host_close_ms;
        if (now.guest_alive && !run.guest_close_ms && !guest_stuck) return guest_due && t >= run.next_close_ms ? SplitAct::close_guest : SplitAct::none;
        if (run.closing && now.host_alive && !run.host_close_ms && t >= run.next_close_ms) return SplitAct::close_host;
        return SplitAct::none;
    }
    if (!now.host_alive) return SplitAct::none;   // Steam is starting it, or it is starting itself again

    if (!run.guest_started_ms) {
        run.state = State::starting_host;
        return now.host_placed || t - run.host_seen_ms >= kSplitGuestAfterMs ? SplitAct::start_guest : SplitAct::none;
    }
    if (run.reconnect) {
        run.state = State::reconnecting;
        if (now.guest_alive) {
            run.guest_gone_ms = 0;
            if (t < run.next_close_ms) return SplitAct::none;
            if (SplitCanEndGuest(run, now, t)) return SplitAct::kill_guest;
            return run.guest_close_ms ? SplitAct::none : SplitAct::close_guest;
        }
        if (!run.guest_gone_ms) run.guest_gone_ms = t;
        return !now.guest_port_busy || t - run.guest_gone_ms >= kSplitPortWaitMs ? SplitAct::start_guest : SplitAct::none;
    }
    if (run.guest_failed || (run.guest_seen && !now.guest_alive)) {
        run.rejoining = false;
        run.state = State::guest_lost;
        return SplitAct::none;
    }
    if (now.linked) {
        run.state = State::playing;
        run.rejoining = false;
    } else if (run.state != State::playing) run.state = State::starting_guest;   // (a short break of the link is not a new start)
    if (!run.shown && ((now.host_placed && now.guest_placed) || now.linked)) return SplitAct::show;
    return SplitAct::none;
}

void SplitDid(SplitRun& run, SplitAct act, bool ok, std::int64_t t) {
    switch (act) {
    case SplitAct::start_guest:
        run.state = ok ? SplitView::State::starting_guest : SplitView::State::guest_lost;
        run.guest_started_ms = t;
        run.guest_seen = ok;
        run.guest_failed = !ok;
        run.guest_close_ms = run.guest_asked_ms = 0;
        run.rejoining = ok && run.reconnect;
        run.reconnect = false;
        break;
    case SplitAct::close_guest:
        if (!run.guest_asked_ms) run.guest_asked_ms = t;
        if (ok) run.guest_close_ms = t;
        else run.next_close_ms = t + 1000;   // no window yet: again in a second
        break;
    case SplitAct::close_host:
        if (ok) run.host_close_ms = t;
        else run.next_close_ms = t + 1000;
        break;
    case SplitAct::kill_guest: run.next_close_ms = t + 1000; break;   // (still there then: once more)
    case SplitAct::show: run.shown = true; break;
    case SplitAct::finish:
    case SplitAct::none: break;
    }
}

bool SplitCanRestartGuest(const SplitRun& run, const SplitNow& now) {
    return run.state == SplitView::State::guest_lost && now.host_alive && !now.guest_alive && !run.closing;
}

bool SplitCanEndGuest(const SplitRun& run, const SplitNow& now, std::int64_t t) {
    const std::int64_t since = run.guest_close_ms ? run.guest_close_ms : run.guest_asked_ms;
    return now.guest_alive && since && t - since >= kSplitStuckMs;
}

bool SplitCanReconnectGuest(const SplitRun& run, const SplitNow& now) {
    using State = SplitView::State;
    return (run.state == State::starting_guest || run.state == State::playing) && now.host_alive && now.guest_alive && !run.closing && !run.reconnect;
}

void SplitReconnectGuest(SplitRun& run) {
    run.reconnect = true;
    run.rejoining = false;
    run.state = SplitView::State::reconnecting;
    run.guest_close_ms = run.guest_asked_ms = run.next_close_ms = run.guest_gone_ms = 0;
}

void SplitTexts(SplitView& v, const SplitRun& run, const SplitNow& s, std::int64_t now, const std::string& guest_why) {
    using State = SplitView::State;
    const auto say = [&](const std::string& headline, const std::string& detail, SplitView::Tone tone = SplitView::Tone::neutral) {
        v.headline = headline;
        v.detail = detail;
        v.tone = tone;
    };
    switch (run.state) {
    case State::starting_host:
        if (run.host_seen_ms) say("Player 1's game is starting", "Player 2's game starts a few seconds later.");
        else if (now - run.started_ms >= kSplitSteamSlowMs)
            say("Steam has not started the game yet",
                "Look at the Steam window: it may be updating the game or waiting for an answer. Close both games stops the waiting.", SplitView::Tone::warn);
        else say("Starting player 1's game...", "Steam is starting DEATH STRANDING. This can take a minute. Player 2's game follows by itself.");
        break;
    case State::starting_guest:
        if (run.rejoining)
            say("Player 2's game is starting again",
                "Player 1 plays on. Player 2 joins the running game by itself and loads player 1's last save. If player 2's game says that it cannot "
                "reach the game server: press OK.");
        else say("Both games are starting", "Player 1: choose Continue. Player 2 waits for you and then joins your game by itself. Player 2's game may first "
                                       "say that it cannot reach the game server: press OK.");
        break;
    case State::playing:
        if (s.linked) say("Both games are linked", "Only player 1's game saves. Save there before you stop.", SplitView::Tone::good);
        else say("The two games lost each other", "They look for each other again by themselves.", SplitView::Tone::warn);
        break;
    case State::guest_lost:
        say(run.guest_failed ? "Player 2's game could not be started" : "Player 2's game has closed",
            (guest_why.empty() ? std::string() : guest_why + " ") + "Player 1 can play on. Restart player 2 brings them back.", SplitView::Tone::warn);
        break;
    case State::reconnecting:
        if (v.can_end_guest)
            say("Player 2's game does not close", "The launcher ends it. Player 2 has no save, so nothing is lost.", SplitView::Tone::warn);
        else if (s.guest_alive) say("Player 2's game is closing", "Player 1 plays on. Player 2's game starts again by itself.");
        else say("Player 2's game is starting again", "Player 1 plays on.");
        break;
    case State::host_lost:
        if (v.can_end_guest)
            say("Player 2's game does not close", "You can end it from here. Player 2 has no save, so nothing is lost.", SplitView::Tone::warn);
        else say("Player 1's game has closed", "Player 2's game cannot go on alone and closes now.", SplitView::Tone::warn);
        break;
    case State::closing:
        if (v.can_end_guest)
            say("Player 2's game does not close", "You can end it from here. Player 2 has no save, so nothing is lost.", SplitView::Tone::warn);
        else if (s.host_alive && run.host_close_ms && now - run.host_close_ms >= kSplitStuckMs)
            say("Player 1's game is still closing", "Look at its window: it may still be saving or ask you something. The launcher never ends it by force.",
                SplitView::Tone::warn);
        else say("Closing both games...", "Player 2 first, then player 1.");
        break;
    case State::idle:
    case State::ended: break;
    }
}

// ---- record.json ----------------------------------------------------------------------------------
std::string SplitRecordText(const SplitRecord& r) {
    json::Value v = json::Value::Object();
    v["v"] = 1;
    v["product"] = "stranded-together-split";
    v["session_id"] = r.session_id;
    v["control"] = r.control;
    v["started_ms"] = r.started_ms;
    json::Value games = json::Value::Array();
    for (const auto& [pid, start] : {std::pair<std::uint32_t, std::int64_t>{r.host_pid, r.host_start_ms}, {r.guest_pid, r.guest_start_ms}}) {
        json::Value g = json::Value::Object();
        g["pid"] = static_cast<std::int64_t>(pid);
        g["start_ms"] = start;
        games.Push(g);
    }
    v["games"] = games;
    return json::Dump(v) + "\n";
}

bool ParseSplitRecord(const std::string& text, SplitRecord& out) {
    json::Value v;
    if (!json::Parse(text, v) || !v.is_object() || v.Int("v", 0) != 1 || v.Str("product") != "stranded-together-split") return false;
    SplitRecord r;
    r.session_id = v.Str("session_id");
    r.control = v.Str("control");
    r.started_ms = v.Int("started_ms", 0);
    if (!split::ControlOk(r.control)) return false;
    const json::Value* games = v.Find("games");
    if (!games || !games->is_array() || games->size() != static_cast<std::size_t>(kSplitPlayers)) return false;
    for (int i = 0; i < kSplitPlayers; ++i) {
        const json::Value& g = games->Elements()[i];
        const std::int64_t pid = g.Int("pid", -1);
        if (pid < 0 || pid > 0xFFFFFFFFll) return false;
        (i == 0 ? r.host_pid : r.guest_pid) = static_cast<std::uint32_t>(pid);
        (i == 0 ? r.host_start_ms : r.guest_start_ms) = g.Int("start_ms", 0);
    }
    out = r;
    return true;
}

}  // namespace st::core
