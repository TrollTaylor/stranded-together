#pragma once
// Stranded Together: the small pieces the launcher's pages share (launcher_app.cpp, launcher_split_page.cpp,
// launcher_fun_page.cpp): messages, badges, the pickers and the tiles that stand side by side. launcher_theme.hpp has the look
// and the plain widgets; what is here knows the launcher's own lists and texts. Sizes are logical (96-DPI) pixels.
#include <initializer_list>
#include <string>
#include <vector>

#include "imgui.h"
#include "launcher_theme.hpp"

namespace st::parts {

// Debug > Partner body = Hologram: shown next to every "you appear as" choice, because a hologram
// game sends no joint frames and so never shows its character to the partner.
inline constexpr const char* kHologramNote = "Partner body is Hologram (Debug page): your partner sees you as a hologram.";

// The line under every character pick: whatever either player picked, the game's cutscenes show Sam (the mod's rule).
inline constexpr const char* kCutscenesSamNote = "Cutscenes always show Sam on both screens.";
// The note beside a greyed-out pick: partner_body=holo installs no pose hook, so the game sends no character and has no
// self view (docs/real-partner-body.md section 5).
inline constexpr const char* kPickNeedsRealNote = "Needs Real partner body (Debug).";

void Gap(float logical);
// An icon on a soft round badge.
void IconBadge(theme::Icon icon, ImU32 color, ImU32 background, float logical_size);
// A message with a leading icon in a tone colour, wrapped to `wrap_width` (in real pixels, from the current cursor; 0 = the
// rest of the region).
void Message(theme::Icon icon, ImU32 color, const std::string& text, float size = theme::kSmall, float wrap_width = 0.0f, ImU32 text_color = 0);
// A labelled whole-number slider; returns true while it changes the value.
bool SliderIntField(const char* id, const char* label, int* value, int lo, int hi, const char* format, float logical_width);

// The launcher's drop-down list. Returns true when another entry was picked (*index is set to it). `shown`: the text of the closed
// list when it is not the picked entry's own.
bool ChoiceCombo(const char* id, const std::vector<std::string>& labels, int* index, float logical_width, bool enabled, const char* shown = nullptr);
// The character list (Host, Join, split screen, both local-test games). Returns true when another character was picked (*key is
// set to its key). open: open the list now (the screenshot scene that shows it).
bool CharacterCombo(const char* id, std::string* key, float logical_width, bool enabled, bool open = false);

// Tiles: cards of a given width that stand side by side with the same height. A tile measures what it holds, and TileHeight gives
// a row the height of its tallest one; a change shows from the next frame on. EndTile right after what the tile holds.
//   const float h = TileHeight({"##a", "##b"}, 100.0f);
//   BeginTile("##a", w, h, border); ...; EndTile("##a"); SameLine; BeginTile("##b", ...)
float TileHeight(std::initializer_list<const char*> ids, float at_least);
void BeginTile(const char* id, float logical_width, float logical_height, ImU32 border = theme::col::kBorder);
void EndTile(const char* id);

}  // namespace st::parts
