// Stranded Together: the Fun page, one card per mode of native/mod/fun_table.cpp (see launcher_app.hpp). A new mode or option in that
// table shows up here by itself; only a mode's icon is chosen here, and one without an icon gets the spark.
#include <algorithm>
#include <cmath>

#include "core/core_model.hpp"   // SwitchFun, FunTitles
#include "../mod/fun_table.hpp"   // the modes
#include "launcher_app.hpp"
#include "launcher_parts.hpp"
#include "launcher_theme.hpp"

namespace st {
namespace {
using namespace theme;
using namespace parts;

struct ModeLook {
    Icon icon;
    ImU32 color, soft;
};
ModeLook LookOf(const fun::Mode& m) {
    switch (m.bit) {
    case fun::kBitTether: return {Icon::cable, col::kAccent, col::kAccentSoft};
    case fun::kBitBonk: return {Icon::bonk, col::kWarn, col::kWarnSoft};
    case fun::kBitSpeed: return {Icon::gauge, col::kGood, col::kGoodSoft};
    case fun::kBitPain: return {Icon::heart, col::kBad, col::kBadSoft};
    case fun::kBitMoon: return {Icon::moon, col::kText, col::Rgb(0x9A, 0xA6, 0xB1, 0x22)};
    default: return {Icon::spark, col::kAccent, col::kAccentSoft};
    }
}

std::string Upper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return s;
}

std::string Join(const std::vector<std::string>& parts) {
    std::string out;
    for (const std::string& p : parts) out += (out.empty() ? "" : ", ") + p;
    return out;
}

// ---- The picture on the large card: two porters on a ridge, tied together --------------------
constexpr ImU32 kFigure = col::Rgb(0xC4, 0xCE, 0xD7), kFigureDark = col::Rgb(0x7D, 0x8A, 0x96);

// A porter with a stack of cargo on the back. `foot`: the point between the feet; `side`: 1 looks right, -1 left; `lean`: the body's angle
// to the front in radians (negative: leans back); `stride`: how far the feet stand apart. Units are logical pixels, times kPorterSize.
// Returns the hands, where the rope is.
constexpr float kPorterSize = 1.45f;
ImVec2 DrawPorter(ImDrawList* d, ImVec2 foot, float side, float lean, float stride, ImU32 lamp) {
    const auto at = [&](ImVec2 from, float along, float up) { return ImVec2(from.x + Px(along * kPorterSize) * side, from.y - Px(up * kPorterSize)); };
    const auto limb = [&](ImVec2 a, ImVec2 b, float width, ImU32 color) {
        const float w = Px(width * kPorterSize);
        d->AddLine(a, b, color, w);
        d->AddCircleFilled(a, w * 0.5f, color);
        d->AddCircleFilled(b, w * 0.5f, color);
    };
    // The body's own axes: up along the back, forward in front of it.
    const float s = std::sin(lean), c = std::cos(lean);
    const auto body = [&](ImVec2 hip, float forward, float up) { return at(hip, forward * c + up * s, up * c - forward * s); };
    const ImVec2 hip = at(foot, -lean * 14.0f, 21.0f);
    // Legs, the far one darker.
    const ImVec2 front = at(foot, stride, 0.0f), back = at(foot, -stride, 0.0f);
    const auto knee = [&](ImVec2 f) { return ImVec2((hip.x + f.x) * 0.5f + Px(2.5f * kPorterSize) * side, (hip.y + f.y) * 0.5f); };
    limb(hip, knee(back), 4.6f, kFigureDark);
    limb(knee(back), back, 4.0f, kFigureDark);
    limb(back, at(back, 4.0f, 0.0f), 3.4f, kFigureDark);
    limb(hip, knee(front), 5.0f, kFigure);
    limb(knee(front), front, 4.4f, kFigure);
    limb(front, at(front, 4.0f, 0.0f), 3.6f, kFigure);
    // The cargo: boxes on the back, the top one a little askew.
    const struct {
        float back, up, w, h;
        ImU32 color;
    } kBoxes[] = {{-9.5f, 2.0f, 9.0f, 8.0f, col::Rgb(0x4A, 0x58, 0x64)},
                  {-10.0f, 10.8f, 10.5f, 7.5f, col::Rgb(0x5E, 0x6D, 0x7A)},
                  {-9.0f, 19.1f, 8.5f, 7.0f, col::Rgb(0x4A, 0x58, 0x64)},
                  {-10.0f, 26.9f, 9.5f, 6.0f, col::Rgb(0x6C, 0x7B, 0x88)}};
    for (const auto& b : kBoxes) {
        const float l = b.back - b.w * 0.5f * side, r = b.back + b.w * 0.5f * side;   // (clockwise on the screen either way: smooth edges)
        const ImVec2 q[4] = {body(hip, l, b.up + b.h), body(hip, r, b.up + b.h), body(hip, r, b.up), body(hip, l, b.up)};
        d->AddConvexPolyFilled(q, 4, b.color);
    }
    // Body, head, and both hands on the rope in front of the waist.
    limb(body(hip, 0.0f, 0.5f), body(hip, 0.5f, 15.0f), 8.6f, kFigure);
    d->AddCircleFilled(body(hip, 2.2f, 25.5f), Px(5.0f * kPorterSize), kFigure);
    limb(body(hip, 1.0f, 15.0f), body(hip, 6.5f, 8.0f), 3.4f, kFigureDark);
    limb(body(hip, 6.5f, 8.0f), body(hip, 13.0f, 7.0f), 3.2f, kFigureDark);
    // The pod's light on the chest, as in the emblem.
    const ImVec2 light = body(hip, 4.6f, 13.0f);
    d->AddCircleFilled(light, Px(6.5f), (lamp & 0x00FFFFFFu) | 0x30000000u);
    d->AddCircleFilled(light, Px(2.6f), lamp);
    return body(hip, 13.0f, 7.0f);
}

// `on`: the rope glows amber; off, it is grey and the picture a little darker.
void DrawRopePicture(ImDrawList* d, ImVec2 p, ImVec2 q, bool on) {
    const float r = Px(9.0f), w = q.x - p.x, cx = (p.x + q.x) * 0.5f;
    const auto y = [&](float logical) { return p.y + Px(logical); };
    d->PushClipRect(p, q, true);
    d->AddRectFilled(p, q, col::Rgb(0x0E, 0x16, 0x1E), r, ImDrawFlags_RoundCornersTop);
    // A cold light low in the sky (stacked faint discs, as behind the emblem).
    for (int i = 0; i < 40; ++i)
        d->AddCircleFilled(ImVec2(cx + Px(24.0f), y(118.0f)), Px(260.0f - 6.0f * static_cast<float>(i)), col::Rgb(0x7F, 0xC4, 0xF0, 0x03), 96);
    // Two rows of mountains, then the ridge they walk on.
    const auto ground = [&](std::initializer_list<ImVec2> points, ImU32 color) {
        // x in parts of the width, y in logical pixels; one quad per piece, so no concave shape is needed
        const ImVec2* a = points.begin();
        for (const ImVec2* b = a + 1; b != points.end(); a = b++) {
            const ImVec2 quad[4] = {ImVec2(p.x + a->x * w, y(a->y)), ImVec2(p.x + b->x * w, y(b->y)), ImVec2(p.x + b->x * w, q.y), ImVec2(p.x + a->x * w, q.y)};
            d->AddConvexPolyFilled(quad, 4, color);
        }
        for (const ImVec2& v : points) d->PathLineTo(ImVec2(p.x + v.x * w, y(v.y)));   // (the smooth edge)
        d->PathStroke(color, 0, std::fmax(1.5f, Px(1.5f)));
    };
    const ImDrawListFlags flags = d->Flags;
    d->Flags &= ~ImDrawListFlags_AntiAliasedFill;   // (no light seams between the pieces)
    ground({{0.0f, 92}, {0.09f, 66}, {0.15f, 76}, {0.27f, 38}, {0.36f, 68}, {0.45f, 56}, {0.58f, 84}, {0.70f, 48}, {0.80f, 74}, {0.90f, 52}, {1.0f, 82}},
           col::Rgb(0x15, 0x20, 0x2A));
    ground({{0.0f, 78}, {0.08f, 92}, {0.20f, 80}, {0.34f, 100}, {0.52f, 88}, {0.66f, 104}, {0.82f, 82}, {0.93f, 96}, {1.0f, 88}}, col::Rgb(0x1A, 0x27, 0x32));
    d->Flags = flags;
    // The ridge, fixed around the middle: high on the left, a dip, low on the right.
    const ImVec2 ridge[] = {ImVec2(p.x, y(116.0f)),         ImVec2(cx - Px(200.0f), y(110.0f)), ImVec2(cx - Px(92.0f), y(106.0f)), ImVec2(cx - Px(40.0f), y(126.0f)),
                            ImVec2(cx + Px(14.0f), y(138.0f)), ImVec2(cx + Px(70.0f), y(133.0f)), ImVec2(cx + Px(170.0f), y(127.0f)), ImVec2(q.x, y(132.0f))};
    d->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    for (int i = 0; i + 1 < IM_ARRAYSIZE(ridge); ++i) {
        const ImVec2 quad[4] = {ridge[i], ridge[i + 1], ImVec2(ridge[i + 1].x, q.y), ImVec2(ridge[i].x, q.y)};
        d->AddConvexPolyFilled(quad, 4, col::Rgb(0x0B, 0x11, 0x17));
    }
    d->Flags = flags;
    d->AddPolyline(ridge, IM_ARRAYSIZE(ridge), col::Rgb(0x3C, 0x4E, 0x5D), 0, std::fmax(1.0f, Px(1.4f)));
    // The left one braces and pulls, the right one climbs up after him.
    const ImVec2 a = DrawPorter(d, ImVec2(cx - Px(112.0f), y(104.5f)), 1.0f, -0.30f, 9.0f, col::kAccent);
    const ImVec2 b = DrawPorter(d, ImVec2(cx + Px(112.0f), y(128.5f)), -1.0f, 0.34f, 8.0f, col::kCool);
    // The rope: a hanging curve from one to the other, with the marks of its strands.
    const ImVec2 c1(a.x + (b.x - a.x) * 0.33f, a.y + (b.y - a.y) * 0.33f + Px(18.0f)), c2(a.x + (b.x - a.x) * 0.67f, a.y + (b.y - a.y) * 0.67f + Px(18.0f));
    const ImU32 rope = on ? col::kAccent : col::Rgb(0x8B, 0x98, 0xA4);
    if (on) d->AddBezierCubic(a, c1, c2, b, col::Rgb(0xE8, 0xA3, 0x3A, 0x28), Px(8.0f));
    d->AddBezierCubic(a, c1, c2, b, col::Rgb(0x0B, 0x11, 0x17), Px(4.6f));
    d->AddBezierCubic(a, c1, c2, b, rope, Px(2.8f));
    const auto on_rope = [&](float t) {
        const float u = 1.0f - t, k0 = u * u * u, k1 = 3.0f * u * u * t, k2 = 3.0f * u * t * t, k3 = t * t * t;
        return ImVec2(k0 * a.x + k1 * c1.x + k2 * c2.x + k3 * b.x, k0 * a.y + k1 * c1.y + k2 * c2.y + k3 * b.y);
    };
    const int marks = std::max(8, static_cast<int>((b.x - a.x) / Px(6.0f)));
    for (int i = 1; i < marks; ++i) {
        const ImVec2 m = on_rope(static_cast<float>(i) / static_cast<float>(marks));
        d->AddLine(ImVec2(m.x - Px(1.2f), m.y + Px(1.3f)), ImVec2(m.x + Px(1.2f), m.y - Px(1.3f)), col::Rgb(0x0B, 0x11, 0x17, 0xA0), std::fmax(1.0f, Px(0.9f)));
    }
    for (const ImVec2& knot : {a, b}) d->AddCircleFilled(knot, Px(2.8f), rope);
    if (!on) d->AddRectFilled(p, q, col::Rgb(0x11, 0x15, 0x1A, 0x38), r, ImDrawFlags_RoundCornersTop);
    d->AddLine(ImVec2(p.x, q.y - 0.5f), ImVec2(q.x, q.y - 0.5f), col::kBorder);
    d->PopClipRect();
}
constexpr float kPictureHeight = 150.0f;

}  // namespace

FunSettings LauncherUi::FunShown() const { return fun_editing_ ? fun_edit_ : model_.fun_settings(); }

void LauncherUi::FunSwitch(const fun::Mode& mode, bool on) {
    std::vector<std::string> off;
    model_.set_fun_settings(core::SwitchFun(model_.fun_settings(), mode.key, on, &off));
    fun_note_ = off.empty() ? std::string() : Join(off) + (off.size() == 1 ? " is" : " are") + " off now: it does not work together with " + mode.title + ".";
    fun_editing_ = false;
}

void LauncherUi::FunPage(Phase phase) {
    PageHeader("Fun", "Silly ways to play together. The host decides, and everyone in the game gets them.");
    const bool session = ui::SessionActive(phase);
    const bool locked = session || model_.split_running() || model_.local_test().running;
    if (locked)
        Message(Icon::info, col::kCool,
                session && model_.session_role() == Role::join
                    ? "You are a guest in this game: its host decides. Your choices here are for the next game you host. Close the game to change them."
                    : "A game is running. Close it to change these: they count from the next game on.",
                kSmall, 0.0f, col::kTextDim);
    else
        Message(Icon::info, col::kTextFaint, "They count for Play > Host, Split screen and the Local test. Save your game before you try a new one.", kSmall);
    Gap(2.0f);
    std::size_t count = 0;
    const fun::Mode* modes = fun::Modes(&count);
    std::vector<const fun::Mode*> small;
    for (std::size_t i = 0; i < count; ++i) {
        if (modes[i].top) FunTopCard(modes[i], locked);
        else small.push_back(&modes[i]);
    }
    Gap(2.0f);
    ScrollHere("modes");
    const float gap = 12.0f;
    const float tile_w = std::floor((ImGui::GetContentRegionAvail().x / Scale() - gap) * 0.5f);
    for (std::size_t i = 0; i < small.size(); i += 2) {
        const fun::Mode* right = i + 1 < small.size() ? small[i + 1] : nullptr;
        const float h = TileHeight({small[i]->key, right ? right->key : nullptr}, 96.0f);
        FunTile(*small[i], tile_w, h, locked);
        if (right) {
            ImGui::SameLine(0.0f, Px(gap));
            FunTile(*right, tile_w, h, locked);
        }
        Gap(0.0f);
    }
    Message(Icon::info, col::kCool, fun_note_, kSmall, 0.0f, col::kText);
    const FunSettings set = model_.fun_settings();
    bool any = false;
    for (std::size_t i = 0; i < count; ++i) any = any || set.on(modes[i].key);
    if (any && Button("Turn all off##funoff", ButtonKind::quiet, ImVec2(0, 34.0f), !locked, Icon::cross, true)) {
        FunSettings none = set;   // the options keep their values
        for (std::size_t i = 0; i < count; ++i) none.values.erase(modes[i].key);
        model_.set_fun_settings(none);
        fun_editing_ = false;
        fun_note_.clear();
    }
}

// The mode the page is about: a picture over the whole width, its title large.
void LauncherUi::FunTopCard(const fun::Mode& m, bool locked) {
    const bool on = model_.fun_settings().on(m.key);
    const float w = ImGui::GetContentRegionAvail().x / Scale();
    BeginTile(m.key, w, TileHeight({m.key}, kPictureHeight + 80.0f), on ? col::kAccentBorder : col::kBorder);
    const ImVec2 p = ImGui::GetWindowPos();
    const float edge = std::fmax(1.0f, Px(1.0f));   // (the card's border stays visible)
    DrawRopePicture(ImGui::GetWindowDrawList(), ImVec2(p.x + edge, p.y + edge), ImVec2(p.x + ImGui::GetWindowWidth() - edge, p.y + Px(kPictureHeight)), on);
    ImGui::SetCursorPosY(Px(kPictureHeight + 12.0f));
    const ImVec2 row = ImGui::GetCursorPos();
    const float inner = w - 32.0f, switch_h = 28.0f, switch_w = switch_h * 1.8f;
    ImGui::SetCursorPos(ImVec2(row.x + Px(inner - switch_w), row.y + Px(2.0f)));
    bool value = on;
    if (Switch("##switch", &value, !locked, switch_h)) FunSwitch(m, value);
    ImGui::SetCursorPos(row);
    Text(m.title, on ? col::kAccent : col::kText, 23.0f, GetFonts().display, inner > switch_w ? Px(inner - switch_w - 12.0f) : 0.0f);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(4.0f));
    Text(m.line, col::kTextDim, kBody, nullptr, 0.0f);
    if (m.how) Message(Icon::info, col::kCool, m.how, kSmall, inner > 0.0f ? Px(inner) : 0.0f, col::kTextDim);
    if (const std::string who = ui::ModePlayersText(m.min_players, m.max_players); !who.empty()) {
        const int players = model_.debug_options().host_players;
        if (players > m.max_players)
            Message(Icon::warning, col::kWarn, who + ". You host for " + std::to_string(players) + ", so it stays off online. Split screen can use it.", kSmall,
                    0.0f, on ? col::kText : col::kTextDim);
        else
            Message(Icon::person, col::kTextFaint, who + ", online or split screen.", kSmall);
    }
    if (on) {
        Gap(2.0f);
        FunOptions(m, inner, 2, locked);
    }
    EndTile(m.key);
}

void LauncherUi::FunTile(const fun::Mode& m, float width, float height, bool locked) {
    const bool on = model_.fun_settings().on(m.key);
    const ModeLook look = LookOf(m);
    BeginTile(m.key, width, height, on ? col::kAccentBorder : col::kBorder);
    const ImVec2 row = ImGui::GetCursorPos();
    const float inner = width - 32.0f, switch_w = 22.0f * 1.8f;
    ImGui::SetCursorPos(ImVec2(row.x + Px(inner - switch_w), row.y + Px(4.0f)));
    bool value = on;
    if (Switch("##switch", &value, !locked)) FunSwitch(m, value);
    ImGui::SetCursorPos(row);
    IconBadge(look.icon, look.color, look.soft, 30.0f);
    // The title beside the badge, in the middle of it; a long one takes two lines.
    const float title_x = 40.0f, title_w = inner - title_x - switch_w - 8.0f;
    float title_h = 0.0f;
    {
        const Font f(GetFonts().semibold, kBody);
        title_h = ImGui::CalcTextSize(m.title, nullptr, false, Px(title_w)).y;
    }
    ImGui::SetCursorPos(ImVec2(row.x + Px(title_x), row.y + std::fmax(0.0f, (Px(30.0f) - title_h) * 0.5f)));
    Text(m.title, on ? col::kAccent : col::kText, kBody, GetFonts().semibold, Px(title_w));
    ImGui::SetCursorPos(ImVec2(row.x, row.y + std::fmax(Px(30.0f), title_h) + Px(8.0f)));
    Text(m.line, col::kTextDim, kSmall, nullptr, 0.0f);
    if (m.how) Message(Icon::info, col::kCool, m.how, kSmall, 0.0f, col::kTextDim);
    if (const std::string who = ui::ModePlayersText(m.min_players, m.max_players); !who.empty()) Message(Icon::person, col::kTextFaint, who + ".", kSmall);
    if (on && m.option_count) FunOptions(m, inner, 1, locked);
    EndTile(m.key);
}

// A mode's options, straight from the table: a slider, a row of names or a box to tick. Sliders are saved when they are released.
void LauncherUi::FunOptions(const fun::Mode& m, float width, int columns, bool locked) {
    FunSettings set = FunShown();
    bool committed = false;
    const float gap = 20.0f;
    const float col_w = columns > 1 ? std::floor((width - gap) * 0.5f) : width;
    const ImVec2 start = ImGui::GetCursorPos();
    float y = start.y, row_bottom = start.y;
    int column = 0;
    if (locked) ImGui::BeginDisabled();
    for (int i = 0; i < m.option_count; ++i) {
        const fun::Option& o = m.options[i];
        const bool box = o.type == fun::OptType::toggle;
        if (box && column) {   // a box has a long text: a row of its own
            column = 0;
            y = row_bottom;
        }
        ImGui::SetCursorPos(ImVec2(start.x + Px((col_w + gap) * static_cast<float>(column)), y));
        ImGui::PushID(o.key);
        int v = set.option(o.key, o.def);
        ImGui::BeginGroup();
        switch (o.type) {
        case fun::OptType::slider: {
            // The value stands in the label: inside the slider the knob would cover it.
            const std::string label = Upper(o.label) + "   " + std::to_string(v) + (*o.unit ? std::string(" ") + o.unit : std::string());
            if (SliderIntField("##value", label.c_str(), &v, o.min, o.max, "", col_w) && !locked) {
                set.values[o.key] = fun::ClampOption(o, v);
                fun_edit_ = set;
                fun_editing_ = true;
            }
            committed = committed || ImGui::IsItemDeactivatedAfterEdit();
            break;
        }
        case fun::OptType::choice:
            SectionLabel(Upper(o.label).c_str());
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(4.0f));
            if (Segmented("##value", o.choices, o.max + 1, &v, col_w, !locked)) {
                set.values[o.key] = v;
                fun_edit_ = set;
                fun_editing_ = committed = true;
            }
            break;
        case fun::OptType::toggle: {
            bool tick = v != 0;
            if (Checkbox(o.label, &tick, !locked)) {
                set.values[o.key] = tick ? 1 : 0;
                fun_edit_ = set;
                fun_editing_ = committed = true;
            }
            break;
        }
        }
        ImGui::EndGroup();
        ImGui::PopID();
        row_bottom = std::max(row_bottom, ImGui::GetCursorPosY());
        if (box || ++column >= columns) {
            column = 0;
            y = row_bottom;
        }
    }
    if (locked) ImGui::EndDisabled();
    ImGui::SetCursorPos(ImVec2(start.x, row_bottom));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));   // (ImGui: a moved cursor alone does not make the card larger)
    if (committed && fun_editing_) {
        model_.set_fun_settings(fun_edit_);
        fun_editing_ = false;
    }
}

// Host and Split screen: a mode that is on is easy to forget, so say it where the game is started.
void LauncherUi::FunLine(int players) {
    const FunSettings set = model_.fun_settings();
    const std::string on = Join(core::FunTitles(set, players)), out = Join(core::FunTitles(set, players, false));
    if (on.empty() && out.empty()) return;
    const float avail = ImGui::GetContentRegionAvail().x, button_w = 92.0f;
    const ImVec2 start = ImGui::GetCursorPos();
    if (!on.empty()) Message(Icon::spark, col::kAccent, "Fun: " + on, kSmall, avail - Px(button_w + 12.0f), col::kText);
    if (!out.empty())
        Message(Icon::spark, col::kTextFaint, "Off with " + std::to_string(players) + " players: " + out, kSmall, avail - Px(button_w + 12.0f), col::kTextDim);
    const ImVec2 after = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(start.x + avail - Px(button_w), start.y - Px(6.0f)));
    if (Button("Change##fun", ButtonKind::quiet, ImVec2(button_w, 28.0f), true, Icon::sliders, true)) Navigate(ui::Page::fun);
    ImGui::SetCursorPos(ImVec2(start.x, std::fmax(after.y, start.y + Px(28.0f))));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

}  // namespace st
