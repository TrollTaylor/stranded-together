// Stranded Together: the pieces the launcher's pages share (see launcher_parts.hpp).
#include "launcher_parts.hpp"

#include <algorithm>
#include <cfloat>

#include "core/core_text.hpp"   // the character list (native/mod/body_table.cpp's offered bodies)
#include "imgui_internal.h"     // a combo opened from code, a tile's measured contents

namespace st::parts {
using namespace theme;

void Gap(float logical) { ImGui::Dummy(ImVec2(0.0f, Px(logical))); }

void IconBadge(Icon icon, ImU32 color, ImU32 background, float logical_size) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float s = Px(logical_size);
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 c(p.x + s * 0.5f, p.y + s * 0.5f);
    d->AddCircleFilled(c, s * 0.5f, background);
    DrawIcon(d, icon, c, s * 0.5f, color);
    ImGui::Dummy(ImVec2(s, s));
}

void Message(Icon icon, ImU32 color, const std::string& text, float size, float wrap_width, ImU32 text_color) {
    if (text.empty()) return;
    const Font f(GetFonts().regular, size);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float start_x = ImGui::GetCursorPosX();
    const float line = ImGui::GetTextLineHeight();
    DrawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(p.x + Px(7.0f), p.y + line * 0.5f), Px(14.0f), color);
    ImGui::SetCursorScreenPos(ImVec2(p.x + Px(20.0f), p.y));
    ImGui::PushStyleColor(ImGuiCol_Text, text_color ? text_color : color);
    ImGui::PushTextWrapPos(wrap_width > 0.0f ? start_x + wrap_width : 0.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

bool SliderIntField(const char* id, const char* label, int* value, int lo, int hi, const char* format, float logical_width) {
    ImGui::BeginGroup();
    SectionLabel(label);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - Px(4.0f));
    const Font f(GetFonts().mono, kSmall + 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Px(10.0f, 7.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, Px(12.0f));
    ImGui::SetNextItemWidth(Px(logical_width));
    const bool changed = ImGui::SliderInt(id, value, lo, hi, format, ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopStyleVar(2);
    ImGui::EndGroup();
    return changed;
}

namespace {
// The look of every drop-down list. The open list: roomier rows, and room above and below them (the page's WindowPadding is 0,
// so the first and last rows would touch the rounded border; BeginCombo sets only x).
struct ComboStyle {
    ComboStyle() : font(GetFonts().regular, kSmall + 1.0f) {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Px(10.0f, 8.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, Px(8.0f, 8.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Px(10.0f, 8.0f));
    }
    ~ComboStyle() { ImGui::PopStyleVar(3); }
    ComboStyle(const ComboStyle&) = delete;
    ComboStyle& operator=(const ComboStyle&) = delete;
    Font font;
};
}  // namespace

bool ChoiceCombo(const char* id, const std::vector<std::string>& labels, int* index, float logical_width, bool enabled, const char* shown) {
    const bool known = *index >= 0 && *index < static_cast<int>(labels.size());
    const char* current = shown ? shown : known ? labels[static_cast<std::size_t>(*index)].c_str() : "";
    bool picked = false;
    const ComboStyle style;
    ImGui::SetNextItemWidth(Px(logical_width));
    if (!enabled) ImGui::BeginDisabled();
    if (ImGui::BeginCombo(id, current, ImGuiComboFlags_HeightLargest)) {
        for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
            const bool selected = i == *index;
            ImGui::PushID(i);
            if (ImGui::Selectable(labels[static_cast<std::size_t>(i)].c_str(), selected) && !selected) {
                *index = i;
                picked = true;
            }
            ImGui::PopID();
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    if (!enabled) ImGui::EndDisabled();
    return picked;
}

// core::CharacterChoices, by their labels, in two sections: "Recommended" (Sam, Fragile (porter suit), Porter) and "All characters
// (experimental)" (every other offered body of native/mod/body_table.cpp, sorted by label; 2026-12-08, the user's decision: no
// Debug gate).
bool CharacterCombo(const char* id, std::string* key, float logical_width, bool enabled, bool open) {
    const std::vector<core::CharacterChoice> choices = core::CharacterChoices();
    const std::string current = core::CharacterLabel(*key);
    bool picked = false;
    const ComboStyle style;
    ImGui::SetNextItemWidth(Px(logical_width));
    // About 80 bodies: the open list is capped at about 14 rows and scrolls (screenshot scene 38-play-join-characters).
    if (open) ImGui::OpenPopupEx(ImHashStr("##ComboPopup", 0, ImGui::GetID(id)));   // BeginCombo's own popup id
    if (!enabled) ImGui::BeginDisabled();
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, Px(14.0f * 33.0f)));
    if (ImGui::BeginCombo(id, current.c_str(), ImGuiComboFlags_None)) {
        bool any_top = false, rest_shown = false;
        for (const core::CharacterChoice& c : choices) {
            if (c.recommended && !any_top) {
                ImGui::SeparatorText("Recommended");
                any_top = true;
            } else if (!c.recommended && !rest_shown) {
                ImGui::SeparatorText("All characters (experimental)");
                rest_shown = true;
            }
            const bool selected = c.key == *key;
            if (ImGui::Selectable(c.label.c_str(), selected) && !selected) {
                *key = c.key;
                picked = true;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    if (!enabled) ImGui::EndDisabled();
    return picked;
}

// ---- Tiles -------------------------------------------------------------------
namespace {
constexpr float kTilePadX = 16.0f, kTilePadY = 14.0f;
}

float TileHeight(std::initializer_list<const char*> ids, float at_least) {
    float h = at_least;
    for (const char* id : ids)
        if (id) h = std::max(h, ImGui::GetStateStorage()->GetFloat(ImGui::GetID(id), 0.0f));
    return h;
}

void BeginTile(const char* id, float logical_width, float logical_height, ImU32 border) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, col::kCard);
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, Px(10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Px(kTilePadX, kTilePadY));
    ImGui::BeginChild(id, Px(logical_width, logical_height), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, Px(8.0f, 8.0f));
}

void EndTile(const char* id) {
    const ::ImGuiWindow* w = ImGui::GetCurrentWindow();
    const float need = (w->DC.CursorMaxPos.y - w->Pos.y + w->Scroll.y) / Scale() + kTilePadY;
    ImGui::PopStyleVar();
    ImGui::EndChild();
    ImGui::GetStateStorage()->SetFloat(ImGui::GetID(id), need);   // (the page's: read by TileHeight in the next frame)
}

}  // namespace st::parts
