// Round 48 (M14 G126, docs/coop-session.md "Difficulty between the two games"): the game difficulty compared between the two
// games. Each game reads its own difficulty (the player profile's GameDifficulty byte and the game's forced value, read only and
// byte-checked) and sends it as SETS (SCN1 type 14) to a partner whose scene CAPS say kCap2Settings; each compares what the two
// play by and, when they differ, posts one line in the game's own info log (no banner: the native-UI rule) and logs it.
// difficulty_follow=1 (opt-in, default 0: the user's choice) makes a sandboxed guest's profile follow the host's difficulty (her
// sandbox only; never the host, never a real save). The pure part is settings_rules.hpp (tests/settings_rules_tests.cpp).
// session.ini settings_match (default 1), difficulty_follow (default 0); the launcher writes neither. Debug action settings_match.
#pragma once
#include <cstddef>
#include <cstdint>

#include "config.hpp"
#include "game_api.hpp"
#include "scene_rules.hpp"

namespace st::setmatch {

// Bootstrap thread (dllmain): the role, the keys and the byte checks. Logged either way.
void Install(const Config& cfg) noexcept;
// Any thread: this game compares (scene_sync's CAPS say kCap2Settings only then).
bool Takes() noexcept;
// Round 18 (B3b): this game takes SETS kSetsLanguage (sub_lang>=1 with the compare on): CAPS3 kCap3SetsLang.
bool TakesLang() noexcept;
// Game thread (scene_sync's SCN1 drain): a SETS from the partner (its link generation).
void OnPartnerSets(const scenerules::SetsMsg& m, std::uint32_t gen, double now_ms) noexcept;
// Game thread, every tick (player_sync.cpp): our difficulty read and sent, the compare, the info-log line, the follow.
void Tick(game::Entity* local, bool local_ok, double now_ms) noexcept;
// Debug action settings_match (debug_actions.cpp; game thread): 0 the status; 1 <d> (test: hidden runs, or dev tools with this
// game's saves redirected) our profile difficulty set to d (0..4; -1 one that differs from the partner's, -2 the partner's, -3 back
// to the value before the first test); 2 <0|1> (the same gate) difficulty_follow off / on for this process.
bool Command(const double (&v)[3], char* msg, std::size_t cap) noexcept;
// GitHub issue #5 (newgame_together.cpp, the host's INVITE): this game's profile difficulty 0..4, read only; -1 when the byte checks
// failed or the byte is unreadable or out of range. It needs only the byte checks, not settings_match=1.
int ProfileDifficulty() noexcept;

}  // namespace st::setmatch
