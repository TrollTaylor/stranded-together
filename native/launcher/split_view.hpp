#pragma once
// Stranded Together: what the Split screen tab shows and sets, as plain data (the model fills it, launcher_split_page.cpp draws it).
// Split screen = two games on this PC, one window each: player 1 on the real save, player 2 as a guest who never has a save.
#include <cstdint>
#include <string>
#include <vector>

namespace st {

inline constexpr int kSplitPlayers = 2;

// One device a player can use: "kbm", "xinput:0", "ps:1" (session.ini split_input / split_pad use the same words).
struct SplitDevice {
    std::string id, label;
    bool connected = false;
    bool active = false;   // a button on it is held right now ("which one is mine?")
};

struct SplitPlayer {
    std::string character;   // an offered character's key
    std::string device;      // a SplitDevice id
    int volume = 100;        // 0..100
    std::string audio;       // a SplitAudioDevice id; "" = the Windows default. Applied when the games start
    bool operator==(const SplitPlayer& o) const { return character == o.character && device == o.device && volume == o.volume && audio == o.audio; }
};

// A Windows output device a game can play on.
struct SplitAudioDevice {
    std::string id, label;   // IMMDevice::GetId (split::AudioIdOk), the device's friendly name
};

// side: left and right halves (the automatic choice). stacked: top and bottom halves. two_monitors: one screen each.
enum class SplitLayoutKind { side, stacked, two_monitors };
// low: the launcher's low picture, drawn at the smallest size the game takes. own: the player's own graphics settings.
enum class SplitQuality { low, own };

// The tab's choices (launcher-settings.json "split").
struct SplitOptions {
    SplitLayoutKind layout = SplitLayoutKind::side;
    std::string monitor;   // the screen's id (SplitScreen::id); "" = the primary one
    SplitQuality quality = SplitQuality::low;
    int fps = 60;          // 30, 60 or 120
    SplitPlayer player[kSplitPlayers];
    bool operator==(const SplitOptions& o) const {
        return layout == o.layout && monitor == o.monitor && quality == o.quality && fps == o.fps && player[0] == o.player[0] && player[1] == o.player[1];
    }
};

struct SplitScreen {
    std::string id, label;   // "\\.\DISPLAY1", "Screen 1 (2560 x 1440, main)"
};

// One line before the start (only the ones that are not fine are shown). blocking: Start split screen is refused.
struct SplitCheck {
    enum class Tone { good, info, warn, bad };
    std::string id, text;
    Tone tone = Tone::good;
    bool blocking = false;
};

struct SplitView {
    // starting_host: Steam starts player 1's game. starting_guest: player 2's game starts. playing: both games are linked.
    // guest_lost: player 2's game is gone, player 1 plays on. host_lost: player 1's game is gone. closing: Close both games.
    // reconnecting: Reconnect player 2, until the new game of player 2 is started (starting_guest follows).
    enum class State { idle, starting_host, starting_guest, playing, guest_lost, reconnecting, host_lost, closing, ended };
    enum class Tone { neutral, good, warn, bad };
    bool running = false;
    State state = State::idle;
    std::string headline, detail;
    Tone tone = Tone::neutral;
    struct Game {
        std::uint32_t pid = 0;   // 0 = not running
        std::string state;       // "starting", "title screen or loading", "linked", "closed", "stopped unexpectedly"
    } game[kSplitPlayers];
    std::string features_off;        // what a running game reports off, one line per game ("" = nothing)
    bool can_restart_guest = false;  // restart_split_guest works now
    bool can_end_guest = false;      // player 2's game did not close by itself: end_split_guest works now
    bool can_reconnect_guest = false;   // both games run: reconnect_split_guest works now
    std::vector<SplitCheck> checks;  // idle only
    bool can_start = false;          // no blocking check
    std::vector<SplitDevice> devices;
    std::vector<SplitScreen> screens;
    std::vector<SplitAudioDevice> audio;   // the output devices there are now
    // Where the two pictures go (the drawing on the tab): in pixels of the desktop; empty when the layout does not fit.
    struct Pane { int x = 0, y = 0, w = 0, h = 0, render_w = 0, render_h = 0; };
    std::vector<Pane> panes;
    struct Area { int x = 0, y = 0, w = 0, h = 0; };
    std::vector<Area> areas;   // the screen (or two screens) the panes are on
    bool live = false;         // both games take controller and volume changes right now
    bool backup = true;        // a backup of the save is made first (the Debug page's option)
};

}  // namespace st
