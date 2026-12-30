// Stranded Together: Play > Split screen, two players on this PC (see launcher_app.hpp; split_view.hpp is what it shows).
#include <algorithm>
#include <cmath>

#include "core/core_text.hpp"   // the characters' names
#include "launcher_app.hpp"
#include "launcher_parts.hpp"
#include "launcher_theme.hpp"
#include "split_view.hpp"

namespace st {
namespace {
using namespace theme;
using namespace parts;
using State = SplitView::State;

// The two players' colours, on their tiles and in the drawing of the screen.
constexpr ImU32 kPlayerColor[kSplitPlayers] = {col::kAccent, col::kCool};
constexpr ImU32 kPlayerSoft[kSplitPlayers] = {col::kAccentSoft, col::kCoolSoft};
constexpr ImU32 kPlayerBorder[kSplitPlayers] = {col::kAccentBorder, col::kCoolBorder};

ImU32 SplitToneColor(SplitView::Tone tone) {
    switch (tone) {
    case SplitView::Tone::good: return col::kGood;
    case SplitView::Tone::warn: return col::kWarn;
    case SplitView::Tone::bad: return col::kBad;
    case SplitView::Tone::neutral: break;
    }
    return col::kCool;
}

ImU32 SplitToneBorder(SplitView::Tone tone) {
    switch (tone) {
    case SplitView::Tone::good: return col::kGoodBorder;
    case SplitView::Tone::warn: return col::kWarnBorder;
    case SplitView::Tone::bad: return col::kBadBorder;
    case SplitView::Tone::neutral: break;
    }
    return col::kBorder;
}

// "1" or "2" on a round badge in the player's colour.
void PlayerBadge(int player) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float s = Px(30.0f);
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddCircleFilled(ImVec2(p.x + s * 0.5f, p.y + s * 0.5f), s * 0.5f, kPlayerSoft[player]);
    const char text[2] = {static_cast<char>('1' + player), '\0'};
    {
        const Font f(GetFonts().semibold, 17.0f);
        const ImVec2 ts = ImGui::CalcTextSize(text);
        d->AddText(ImVec2(std::floor(p.x + (s - ts.x) * 0.5f), std::floor(p.y + (s - ts.y) * 0.5f)), kPlayerColor[player], text);
    }
    ImGui::Dummy(ImVec2(s, s));
}

std::string Sentence(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

// The screen (or both screens) with the two pictures in it, to scale. Without a layout that fits: an empty screen.
void DrawScreens(const SplitView& v, float logical_width, float logical_height) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 room = Px(logical_width, logical_height);
    ImGui::Dummy(room);
    ImDrawList* d = ImGui::GetWindowDrawList();
    std::vector<SplitView::Area> areas = v.areas;
    if (areas.empty()) areas.push_back({0, 0, 1920, 1080});
    int l = areas[0].x, t = areas[0].y, r = l + areas[0].w, b = t + areas[0].h;
    for (const SplitView::Area& a : areas) {
        l = std::min(l, a.x);
        t = std::min(t, a.y);
        r = std::max(r, a.x + a.w);
        b = std::max(b, a.y + a.h);
    }
    if (r <= l || b <= t) return;
    const float scale = std::min(room.x / static_cast<float>(r - l), room.y / static_cast<float>(b - t));
    const ImVec2 origin(at.x + (room.x - static_cast<float>(r - l) * scale) * 0.5f, at.y + (room.y - static_cast<float>(b - t) * scale) * 0.5f);
    const auto point = [&](int x, int y) {
        return ImVec2(std::floor(origin.x + static_cast<float>(x - l) * scale) + 0.5f, std::floor(origin.y + static_cast<float>(y - t) * scale) + 0.5f);
    };
    const float line = std::fmax(1.0f, Px(1.0f));
    for (const SplitView::Area& a : areas) {
        const ImVec2 p = point(a.x, a.y), q = point(a.x + a.w, a.y + a.h);
        d->AddRectFilled(p, q, col::Rgb(0, 0, 0), Px(3.0f));
        d->AddRect(p, q, col::kBorderStrong, Px(3.0f), 0, line);
    }
    if (v.panes.empty()) {
        const Font f(GetFonts().regular, kSmall);
        const char* text = "Does not fit";
        const ImVec2 ts = ImGui::CalcTextSize(text), p = point(l, t), q = point(r, b);
        d->AddText(ImVec2(std::floor((p.x + q.x - ts.x) * 0.5f), std::floor((p.y + q.y - ts.y) * 0.5f)), col::kTextFaint, text);
        return;
    }
    for (int i = 0; i < static_cast<int>(v.panes.size()) && i < kSplitPlayers; ++i) {
        const SplitView::Pane& pane = v.panes[static_cast<std::size_t>(i)];
        const float gap = Px(1.5f);
        ImVec2 p = point(pane.x, pane.y), q = point(pane.x + pane.w, pane.y + pane.h);
        p = ImVec2(p.x + gap, p.y + gap);
        q = ImVec2(q.x - gap, q.y - gap);
        d->AddRectFilled(p, q, kPlayerSoft[i], Px(2.0f));
        d->AddRect(p, q, kPlayerBorder[i], Px(2.0f), 0, line);
        const Font f(GetFonts().semibold, kHeading);
        const char text[2] = {static_cast<char>('1' + i), '\0'};
        const ImVec2 ts = ImGui::CalcTextSize(text);
        d->AddText(ImVec2(std::floor((p.x + q.x - ts.x) * 0.5f), std::floor((p.y + q.y - ts.y) * 0.5f)), kPlayerColor[i], text);
    }
}

}  // namespace

void LauncherUi::SplitTab() {
    const SplitView v = model_.split();
    animating_ = true;   // the lights of the controllers and the games' states, ten times a second
    if (v.running) {
        SplitStatusCard(v);
        Gap(2.0f);
        SplitPlayers(v);
        Gap(2.0f);
        FunLine(kSplitPlayers);
        Message(Icon::info, col::kTextFaint, "Characters, sound output, layout and picture can be changed after both games are closed.");
        Message(Icon::warning, col::kBad, play_error_);
        return;
    }
    split_confirm_close_ = split_confirm_reconnect_ = false;
    if (v.state == State::ended && !v.headline.empty()) {
        const bool bad = v.tone == SplitView::Tone::bad;
        BeginCard("##splitended", 0.0f, col::kCard, bad ? col::kBadBorder : col::kGoodBorder);
        IconBadge(bad ? Icon::warning : Icon::check, bad ? col::kBad : col::kGood, bad ? col::kBadSoft : col::kGoodSoft, 28.0f);
        ImGui::SameLine(0.0f, Px(12.0f));
        ImGui::BeginGroup();
        Text(v.headline.c_str(), col::kText, kBody, GetFonts().semibold, -1.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(6.0f));
        Text(v.detail.c_str(), col::kTextDim, kSmall, nullptr, 0.0f);
        ImGui::EndGroup();
        EndCard();
        Gap(2.0f);
    }
    BeginCard("##splitinfo");
    IconBadge(Icon::split, col::kAccent, col::kAccentSoft, 36.0f);
    ImGui::SameLine(0.0f, Px(12.0f));
    ImGui::BeginGroup();
    Text("Two players on this PC", col::kText, kBody, GetFonts().semibold, -1.0f);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(6.0f));
    Text("Each player gets a part of the screen and a controller, or keyboard and mouse. Your partner needs no copy of the game and no "
         "Steam account.",
         col::kTextDim, kSmall, nullptr, 0.0f);
    Gap(2.0f);
    Message(Icon::info, col::kCool,
            v.backup ? "Player 1 plays your real save, and it keeps the progress. A backup of your saves is made first "
                       "(stranded_together\\backups, the newest 5 kept). Player 2 is a guest in that world and has no save."
                     : "Player 1 plays your real save, and it keeps the progress. No backup is made (Debug page). Player 2 is a guest in "
                       "that world and has no save.",
            kSmall, 0.0f, col::kTextDim);
    if (!model_.debug_options().real_partner_body) Message(Icon::warning, col::kWarn, kHologramNote, kSmall, 0.0f, col::kTextDim);
    ImGui::EndGroup();
    EndCard();
    Gap(2.0f);
    SplitPlayers(v);
    Gap(2.0f);
    ScrollHere("screen");
    SplitScreenCard(v);
    Gap(2.0f);
    {
        DebugOptions o = model_.debug_options();
        if (Checkbox("Friendly fire##splitff", &o.friendly_fire, true)) model_.set_debug_options(o);
        Text(o.friendly_fire ? "You can hurt each other with gunfire and fists, full damage." : "Your attacks never hurt each other.", col::kTextFaint,
             kSmall, nullptr, 0.0f);
    }
    Gap(2.0f);
    FunLine(kSplitPlayers);
    ScrollHere("checks");
    for (const SplitCheck& c : v.checks) {
        const bool info = c.tone == SplitCheck::Tone::info || c.tone == SplitCheck::Tone::good;
        const ImU32 color = c.tone == SplitCheck::Tone::bad ? col::kBad : info ? col::kCool : col::kWarn;
        Message(info ? Icon::info : Icon::warning, color, c.text, kSmall, 0.0f, col::kText);
    }
    Gap(4.0f);
    if (Button("Start split screen", ButtonKind::primary, ImVec2(210.0f, 46.0f), v.can_start, Icon::play, true)) {
        CommitFields();
        std::string error;
        if (model_.start_split(error)) play_error_.clear();
        else play_error_ = error;
    }
    ImGui::SameLine(0.0f, Px(14.0f));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + Px(16.0f));
    Message(Icon::steam, col::kCool, "Steam starts player 1's game. Player 2's game follows by itself.", kSmall, 0.0f, col::kTextDim);
    Message(Icon::warning, col::kBad, play_error_);
}

// The two games as they are now, and what can be done with them.
void LauncherUi::SplitStatusCard(const SplitView& v) {
    const bool busy = v.state == State::starting_host || v.state == State::starting_guest || v.state == State::reconnecting || v.state == State::closing;
    BeginCard("##splitstatus", 0.0f, col::kCard, SplitToneBorder(v.tone));
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 c(p.x + Px(17.0f), p.y + Px(17.0f));
        if (busy && v.tone == SplitView::Tone::neutral) Spinner(c, 10.0f, col::kAccent, time_);
        else StatusDot(c, 6.5f, SplitToneColor(v.tone));
        ImGui::Dummy(Px(34.0f, 34.0f));
    }
    ImGui::SameLine(0.0f, Px(12.0f));
    ImGui::BeginGroup();
    Text(v.headline.c_str(), col::kText, kHeading, GetFonts().semibold, -1.0f);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(4.0f));
    Text(v.detail.c_str(), col::kTextDim, kBody, nullptr, 0.0f);
    Message(Icon::warning, col::kWarn, v.features_off, kSmall, 0.0f, col::kText);
    if (v.state == State::playing && !v.live)
        Message(Icon::warning, col::kWarn, "The games do not answer the launcher: changes to controllers and volume wait until they do.", kSmall, 0.0f,
                col::kText);
    if (v.state == State::playing)
        Message(Icon::info, col::kCool,
                "Leave this launcher open, minimised is fine: it keeps both pictures in front of the taskbar. Alt+Tab brings you back here.", kSmall, 0.0f,
                col::kTextDim);
    Gap(2.0f);
    const bool closing = v.state == State::closing || v.state == State::host_lost;
    // Player 1's game may hold progress that is not saved yet: ask once. Before his game exists there is nothing to lose.
    if (closing) split_confirm_close_ = false;
    if (!v.can_reconnect_guest) split_confirm_reconnect_ = false;
    if (split_confirm_reconnect_) {
        Message(Icon::warning, col::kWarn,
                "Use this when player 2 is stuck. Player 2's game restarts and loads player 1's last save. If you can, let player 1 leave the "
                "cutscene and save first.",
                kSmall, 0.0f, col::kText);
        if (Button("Yes, reconnect##splitreconnectyes", ButtonKind::primary, ImVec2(170.0f, 36.0f), true, Icon::check, true)) {
            std::string error;
            if (model_.reconnect_split_guest(error)) play_error_.clear();
            else play_error_ = error;
            split_confirm_reconnect_ = false;
        }
        ImGui::SameLine(0.0f, Px(8.0f));
        if (Button("Keep playing##splitreconnectno", ButtonKind::secondary, ImVec2(140.0f, 36.0f))) split_confirm_reconnect_ = false;
    } else if (split_confirm_close_) {
        Message(Icon::warning, col::kWarn, "Save in player 1's game first: everything since the last save is lost.", kSmall, 0.0f, col::kText);
        if (Button("Yes, close both##splitcloseyes", ButtonKind::danger, ImVec2(170.0f, 36.0f), true, Icon::check, true)) {
            model_.close_split();
            split_confirm_close_ = false;
        }
        ImGui::SameLine(0.0f, Px(8.0f));
        if (Button("Keep playing##splitcloseno", ButtonKind::secondary, ImVec2(140.0f, 36.0f))) split_confirm_close_ = false;
    } else {
        bool any = false;
        if (v.can_restart_guest) {
            if (Button("Restart player 2", ButtonKind::primary, ImVec2(170.0f, 36.0f), true, Icon::play, true)) {
                std::string error;
                if (model_.restart_split_guest(error)) play_error_.clear();
                else play_error_ = error;
            }
            any = true;
        }
        if (v.can_end_guest) {
            if (any) ImGui::SameLine(0.0f, Px(8.0f));
            if (Button("End player 2's game", ButtonKind::danger, ImVec2(190.0f, 36.0f), true, Icon::stop, true)) {
                std::string error;
                if (model_.end_split_guest(error)) play_error_.clear();
                else play_error_ = error;
            }
            any = true;
        }
        if (v.can_reconnect_guest) {
            if (any) ImGui::SameLine(0.0f, Px(8.0f));
            if (Button("Reconnect player 2", ButtonKind::secondary, ImVec2(190.0f, 36.0f), true, Icon::play, true)) {
                play_error_.clear();
                split_confirm_reconnect_ = true;
            }
            any = true;
        }
        if (!closing) {
            if (any) ImGui::SameLine(0.0f, Px(8.0f));
            if (Button("Close both games", ButtonKind::secondary, ImVec2(170.0f, 36.0f), true, Icon::stop, true)) {
                play_error_.clear();
                if (v.game[0].pid) split_confirm_close_ = true;
                else model_.close_split();
            }
        }
    }
    ImGui::EndGroup();
    EndCard();
}

// Both players, side by side as they sit in front of the screen.
void LauncherUi::SplitPlayers(const SplitView& v) {
    SplitOptions o = model_.split_options();
    bool changed = false;
    const bool closing = v.state == State::closing || v.state == State::host_lost;
    const bool can_control = !closing;            // controllers and volume: also while the games run
    const bool can_pick = !v.running && model_.debug_options().real_partner_body;
    std::vector<std::string> labels;
    for (const SplitDevice& d : v.devices) labels.push_back(d.label);
    std::vector<std::string> sounds = {"Windows default"};
    for (const SplitAudioDevice& d : v.audio) sounds.push_back(d.label);
    // (both tiles or neither, so their rows stay level)
    const bool pick_sound = v.audio.size() > 1 || !o.player[0].audio.empty() || !o.player[1].audio.empty();
    static const char* const kIds[kSplitPlayers] = {"##splitp1", "##splitp2"};
    const float gap = 12.0f;
    const float tile_w = std::floor((ImGui::GetContentRegionAvail().x / Scale() - gap) * 0.5f);
    const float field_w = tile_w - 32.0f;
    const float tile_h = TileHeight({kIds[0], kIds[1]}, 200.0f);
    for (int i = 0; i < kSplitPlayers; ++i) {
        SplitPlayer& p = o.player[i];
        if (i) ImGui::SameLine(0.0f, Px(gap));
        const ui::DeviceView device = ui::SplitDeviceView(v.devices, p.device, v.running);
        BeginTile(kIds[i], tile_w, tile_h, device.tone == ui::Tone::good ? col::kGoodBorder : col::kBorder);
        PlayerBadge(i);
        ImGui::SameLine(0.0f, Px(10.0f));
        ImGui::BeginGroup();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(2.0f));
        Text(i == 0 ? "Player 1" : "Player 2", col::kText, kBody + 1.0f, GetFonts().semibold, -1.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(9.0f));
        if (v.running) {
            const std::string state = Sentence(v.game[i].state);
            Text(state.c_str(), v.game[i].state == "linked" ? col::kGood : col::kTextDim, kSmall, nullptr, -1.0f);
        } else {
            Text(i == 0 ? "Plays your real save" : "Guest, has no save", col::kTextDim, kSmall, nullptr, -1.0f);
        }
        ImGui::EndGroup();
        SectionLabel("CHARACTER");
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(4.0f));
        changed |= CharacterCombo("##splitcharacter", &p.character, field_w, can_pick);
        SectionLabel("CONTROLS");
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(4.0f));
        int index = -1;
        for (int k = 0; k < static_cast<int>(v.devices.size()); ++k)
            if (v.devices[static_cast<std::size_t>(k)].id == p.device) index = k;
        if (ChoiceCombo("##splitdevice", labels, &index, field_w, can_control, device.label.c_str())) {
            p.device = v.devices[static_cast<std::size_t>(index)].id;   // (the other player's: the model swaps the two)
            changed = true;
        }
        {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const ImU32 color = device.tone == ui::Tone::good ? col::kGood : device.tone == ui::Tone::warn ? col::kWarn : col::kTextFaint;
            const Font f(GetFonts().regular, kSmall);
            const float line = ImGui::GetTextLineHeight();
            ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(at.x + Px(5.0f), at.y + line * 0.5f), Px(3.5f), color);
            ImGui::SetCursorScreenPos(ImVec2(at.x + Px(16.0f), at.y));
            Text(device.text.c_str(), color, kSmall, nullptr, -1.0f);
        }
        if (pick_sound) {
            SectionLabel("SOUND OUTPUT");
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(4.0f));
            int sound = p.audio.empty() ? 0 : -1;
            for (std::size_t k = 0; k < v.audio.size(); ++k)
                if (v.audio[k].id == p.audio) sound = static_cast<int>(k) + 1;
            // The game takes it when it starts: greyed out while the games run.
            if (ChoiceCombo("##splitaudio", sounds, &sound, field_w, !v.running, sound < 0 ? "Not connected (Windows default is used)" : nullptr)) {
                p.audio = sound > 0 ? v.audio[static_cast<std::size_t>(sound) - 1].id : std::string();
                changed = true;
            }
        }
        // Saved (and sent to the running games) when the slider is released.
        int volume = split_volume_edit_ == i ? split_volume_ : p.volume;
        if (!can_control) ImGui::BeginDisabled();
        const std::string volume_label = "VOLUME   " + std::to_string(volume) + " %";   // (the knob would stand on it at 60 %)
        if (SliderIntField("##splitvolume", volume_label.c_str(), &volume, 0, 100, "", field_w)) {
            split_volume_edit_ = i;
            split_volume_ = volume;
        }
        if (ImGui::IsItemDeactivatedAfterEdit() && split_volume_edit_ == i) {
            p.volume = split_volume_;
            split_volume_edit_ = -1;
            changed = true;
        }
        if (!can_control) ImGui::EndDisabled();
        EndTile(kIds[i]);
    }
    if (Button("Swap controllers", ButtonKind::quiet, ImVec2(0, 32.0f), can_control, Icon::share, true)) {
        std::swap(o.player[0].device, o.player[1].device);
        changed = true;
    }
    ImGui::SameLine(0.0f, Px(10.0f));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + Px(9.0f));
    if (model_.debug_options().real_partner_body) Text("Cutscenes always show Sam.", col::kTextFaint, kSmall, nullptr, 0.0f);
    else Text(kPickNeedsRealNote, col::kWarn, kSmall, nullptr, 0.0f);
    if (changed) model_.set_split_options(o);
}

// Where the two pictures go, and how they look.
void LauncherUi::SplitScreenCard(const SplitView& v) {
    SplitOptions o = model_.split_options();
    bool changed = false;
    BeginCard("##splitscreen");
    SectionLabel("SCREEN");
    const float avail = ImGui::GetContentRegionAvail().x / Scale();
    // Two monitors only where there are two (or where it was chosen before: the check below then says what is wrong).
    static const char* const kLayouts[3] = {"Side by side", "Top and bottom", "Two monitors"};
    const int layouts = v.screens.size() > 1 || o.layout == SplitLayoutKind::two_monitors ? 3 : 2;
    int layout = static_cast<int>(o.layout);
    if (Segmented("##splitlayout", kLayouts, layouts, &layout, std::min(avail, 145.0f * static_cast<float>(layouts)), true) &&
        layout != static_cast<int>(o.layout)) {
        o.layout = static_cast<SplitLayoutKind>(layout);
        changed = true;
    }
    Gap(2.0f);
    const float picture_w = 196.0f;
    const float right_w = avail - picture_w - 20.0f;
    ImGui::BeginGroup();
    DrawScreens(v, picture_w, 110.0f);
    for (const std::string& size : {ui::SplitSizeText(v), ui::SplitRenderText(v)}) {
        if (size.empty()) continue;
        const Font f(GetFonts().regular, kSmall);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::fmax(0.0f, (Px(picture_w) - ImGui::CalcTextSize(size.c_str()).x) * 0.5f));
        Text(size.c_str(), col::kTextDim, kSmall, nullptr, -1.0f);
    }
    ImGui::EndGroup();
    ImGui::SameLine(0.0f, Px(20.0f));
    ImGui::BeginGroup();
    if (v.screens.size() > 1) {
        std::vector<std::string> labels;
        // Nothing picked, or a screen that is not there now: the main one, as core::PlanSplit takes it.
        int main = 0, picked = -1;
        for (std::size_t i = 0; i < v.screens.size(); ++i) {
            labels.push_back(v.screens[i].label);
            if (v.screens[i].id == o.monitor) picked = static_cast<int>(i);
            if (v.screens[i].label.find("main)") != std::string::npos) main = static_cast<int>(i);
        }
        int index = picked >= 0 ? picked : main;
        SectionLabel(o.layout == SplitLayoutKind::two_monitors ? "PLAYER 1'S MONITOR" : "MONITOR");
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(4.0f));
        if (ChoiceCombo("##splitmonitor", labels, &index, right_w, true)) {
            o.monitor = v.screens[static_cast<std::size_t>(index)].id;
            changed = true;
        }
    }
    const float fps_w = 108.0f;
    const ImVec2 row = ImGui::GetCursorPos();
    ImGui::BeginGroup();
    SectionLabel("PICTURE");
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(4.0f));
    int quality = o.quality == SplitQuality::own ? 1 : 0;
    if (ChoiceCombo("##splitquality", {"Low", "My settings"}, &quality, right_w - fps_w - 10.0f, true)) {
        o.quality = quality == 1 ? SplitQuality::own : SplitQuality::low;
        changed = true;
    }
    ImGui::EndGroup();
    ImGui::SetCursorPos(ImVec2(row.x + Px(right_w - fps_w), row.y));   // (not SameLine: that would move it to the list's text line)
    ImGui::BeginGroup();
    SectionLabel("FRAME RATE");
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(4.0f));
    int rate = o.fps == 30 ? 0 : o.fps == 120 ? 2 : 1;
    if (ChoiceCombo("##splitfps", {"30 fps", "60 fps", "120 fps"}, &rate, fps_w, true)) {
        o.fps = rate == 0 ? 30 : rate == 2 ? 120 : 60;
        changed = true;
    }
    ImGui::EndGroup();
    Text(o.quality == SplitQuality::own ? "The game runs twice with your own graphics settings: only for a strong PC."
                                        : "Low settings, because the game runs twice on this PC.",
         col::kTextFaint, kSmall, nullptr, 0.0f);
    ImGui::EndGroup();
    const std::string bands = ui::SplitBandsText(v);
    if (!bands.empty()) Text(bands.c_str(), col::kTextFaint, kSmall, nullptr, 0.0f);
    // What each game will play on: a chosen device that is not there now means the Windows default.
    const auto output = [&](int i) {
        for (const SplitAudioDevice& d : v.audio)
            if (d.id == o.player[i].audio) return d.id;
        return std::string();
    };
    Message(Icon::play, col::kCool, ui::SplitCutsceneText(o.layout, output(0) != output(1)), kSmall, 0.0f, col::kTextDim);
    EndCard();
    if (changed) model_.set_split_options(o);
}

}  // namespace st
