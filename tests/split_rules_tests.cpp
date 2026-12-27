// Split screen's pure rules (native/mod/split_rules.hpp): every session.ini value's parser and the whole set checked together, the
// picture sizes ds.exe takes at start-up, the launcher's control block (stcoop/split_control.hpp), what the mod takes out of a pad's
// state (split_pad_rules.hpp) and the volume (split_gain.hpp). No game.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

#include "split_gain.hpp"
#include "split_pad_rules.hpp"
#include "split_rules.hpp"

using namespace st::split;

namespace {
int g_checks = 0, g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        ++g_checks;                                                  \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

void TestInt() {
    int v = 7;
    CHECK(ParseInt("0", 0, 100, &v) && v == 0);
    CHECK(ParseInt("-12", -20, 20, &v) && v == -12);
    CHECK(ParseInt("100", 0, 100, &v) && v == 100);
    for (const char* bad : {"", "-", "1 ", " 1", "+1", "1.5", "0x10", "101", "12345678", "a"}) {
        v = 7;
        CHECK(!ParseInt(bad, 0, 100, &v) && v == 7);
    }
}
void TestRect() {
    Rect r;
    CHECK(ParseRect("0,0,960,540", &r) && (r == Rect{0, 0, 960, 540}));
    CHECK(ParseRect("-1920,-200,1280,720", &r) && (r == Rect{-1920, -200, 1280, 720}));
    CHECK(ParseRect("0,0,640,360", &r) && ParseRect("0,0,16384,8640", &r));
    for (const char* bad : {"", "0,0,960", "0,0,960,540,", "0,0,960,540,1", "0,0,639,540", "0,0,960,359", "0,0,16385,540", "0,0,960,8641", "0,0,-960,540", "0, 0,960,540",
                            "0;0;960;540", ",,,", "70000,0,960,540"}) {
        r = Rect{1, 2, 3, 4};
        CHECK(!ParseRect(bad, &r) && (r == Rect{1, 2, 3, 4}));
    }
}
void TestPad() {
    Pad p;
    CHECK(ParsePad("none", &p) && p.kind == PadKind::none && PadName(p) == "none");
    CHECK(ParsePad("xinput:0", &p) && p.kind == PadKind::xinput && p.index == 0 && PadName(p) == "xinput:0");
    CHECK(ParsePad("ps:3", &p) && p.kind == PadKind::ps && p.index == 3 && PadName(p) == "ps:3");
    static_assert(static_cast<int>(PadKind::ps) == 1 && static_cast<int>(PadKind::xinput) == 3, "ds.exe's device numbers");
    for (const char* bad : {"", "xinput", "xinput:", "xinput:4", "xinput:00", "ps:-1", "PS:1", "kbm", "none:0"}) CHECK(!ParsePad(bad, &p));
    CHECK((Pad{PadKind::none, 0} == Pad{PadKind::none, 2}) && !(Pad{PadKind::ps, 0} == Pad{PadKind::ps, 2}));
    Input i;
    CHECK(ParseInput("kbm", &i) && i == Input::kbm && ParseInput("pad", &i) && i == Input::pad);
    CHECK(!ParseInput("", &i) && !ParseInput("mouse", &i));
    CHECK(ControlOk("1a2b3c4d") && !ControlOk("1A2b3c4d") && !ControlOk("1a2b3c4") && !ControlOk("1a2b3c4d5") && !ControlOk("1a2b3c4g") && !ControlOk(""));
}

Raw Host() {
    Raw r;
    r.player = 1, r.rect = "0,0,960,540", r.input = "kbm", r.pad = "none", r.control = "1a2b3c4d", r.host = true, r.settings = true;
    return r;
}
Raw Guest() {
    Raw r;
    r.player = 2, r.rect = "960,0,960,540", r.input = "pad", r.pad = "xinput:0", r.volume = 60, r.control = "1a2b3c4d", r.guest = true;
    r.sandbox = r.second_instance = true;
    return r;
}
bool Off(const Raw& r) {
    SplitConfig c;
    c.player = 9;
    const char* why = nullptr;
    return !Check(r, &c, &why) && why && c.player == 0 && !c.settings;
}
void TestAudioKeys() {
    constexpr const char* kId = "{0.0.0.00000000}.{01234567-89ab-cdef-ABCD-EF0123456789}";
    constexpr const char* kOther = "{0.0.0.00000000}.{ffffffff-0000-1111-2222-333333333333}";
    CHECK(AudioIdOk(kId) && AudioIdOk(kOther) && std::strlen(kId) == 55);
    CHECK(!AudioIdOk("") && !AudioIdOk("speakers") && !AudioIdOk("{0.0.1.00000000}.{01234567-89ab-cdef-abcd-ef0123456789}"));  // (0.0.1: a microphone)
    CHECK(!AudioIdOk("{0.0.0.00000000}.{01234567-89ab-cdef-abcd-ef012345678g}") && !AudioIdOk("{0.0.0.00000000}.{01234567-89ab-cdef-abcd-ef012345678}"));
    CHECK(!AudioIdOk("{0.0.0.00000000}.{0123456789abcdef-abcd-ef0123456789--}"));
    SplitConfig c;
    const char* why = nullptr;
    CHECK(Check(Guest(), &c, &why) && !why && !c.audio[0] && !c.audio_peer[0]);
    Raw r = Guest();
    r.audio = kId, r.audio_peer = kOther;
    CHECK(Check(r, &c, &why) && !why && !std::strcmp(c.audio, kId) && !std::strcmp(c.audio_peer, kOther) && c.audio[55] == 0 && c.audio_peer[55] == 0);
    r.audio = {};
    CHECK(Check(r, &c, &why) && !c.audio[0] && !std::strcmp(c.audio_peer, kOther));
    r.audio = "speakers";
    CHECK(Off(r));
    r = Host();
    r.audio_peer = "{0.0.0.00000000}";
    CHECK(Off(r));
}
void TestCheck() {
    SplitConfig c;
    const char* why = nullptr;
    CHECK(Check(Raw{}, &c, &why) && c.player == 0 && !why);  // no key: off, nothing to say
    CHECK(Check(Host(), &c, &why) && !why && c.player == 1 && c.rect.w == 960 && c.input == Input::kbm && c.volume == 100 && c.settings && !std::strcmp(c.control, "1a2b3c4d"));
    CHECK(Check(Guest(), &c, &why) && !why && c.player == 2 && c.rect.x == 960 && c.pad.kind == PadKind::xinput && c.volume == 60 && !c.settings);
    Raw r = Guest();
    r.pad = "", r.control = "";
    CHECK(Check(r, &c, &why) && !why && c.pad.kind == PadKind::none && !c.control[0]);  // a pad player whose pad is not on yet, no control block
    r = Host(), r.player = 5;
    CHECK(Off(r));
    r = Host(), r.player = -1;
    CHECK(Off(r));
    r = Host(), r.host = false;  // echo / solo / none
    CHECK(Off(r));
    r = Host(), r.rect = "";
    CHECK(Off(r));
    r = Host(), r.input = "";
    CHECK(Off(r));
    r = Host(), r.pad = "xinput:0";  // the keyboard player has no pad
    CHECK(Off(r));
    r = Guest(), r.volume = 101;
    CHECK(Off(r));
    r = Guest(), r.control = "nothex!!";
    CHECK(Off(r));
    // the redirected settings.cfg is for player 1 on the real save alone: anywhere else that key goes, the split session stays
    for (int i = 0; i < 4; ++i) {
        r = Host();
        if (i == 0) r.sandbox = true;
        if (i == 1) r.second_instance = true;
        if (i == 2) r.player = 2;
        if (i == 3) r.host = false, r.guest = true;
        CHECK(Check(r, &c, &why) && why && c.player != 0 && !c.settings);
    }
}

// ds.exe's size rule (0x1419A7020) and boot check (0x14262E760)
void TestSizes() {
    for (Size ok : {Size{1280, 720}, Size{1680, 720}, Size{1600, 900}, Size{1920, 1080}, Size{2520, 1080}, Size{2560, 1440}, Size{3360, 1440}, Size{3840, 2160}, Size{7680, 4320}})
        CHECK(RenderSizeOk(ok));
    for (Size bad : {Size{960, 540}, Size{1280, 1440}, Size{2560, 720}, Size{1720, 720}, Size{3440, 1440}, Size{1279, 720}, Size{1280, 800}, Size{0, 720}, Size{1280, 0}, Size{-1280, -720}})
        CHECK(!RenderSizeOk(bad));
    const Size hd{1920, 1080}, r720{1280, 720};
    // what broke the first design on every 1080p monitor: the pane itself as the window
    CHECK(!BootAccepts(r720, Rect{0, 0, 960, 540}, hd));
    CHECK(BootAccepts(r720, Rect{0, 0, 1280, 720}, hd));
    CHECK(!BootAccepts(r720, Rect{0, 0, 1280, 719}, hd) && !BootAccepts(r720, Rect{0, 0, 1279, 720}, hd));
    CHECK(!BootAccepts(hd, Rect{0, 0, 1920, 1080}, hd));                 // the whole desktop
    CHECK(BootAccepts(hd, Rect{0, 0, 1920, 1080}, Size{3840, 1080}));    // two monitors: not the whole desktop
    CHECK(!BootAccepts(Size{2560, 1440}, Rect{0, 0, 2560, 1440}, hd));   // larger than the desktop
    CHECK(!BootAccepts(r720, Rect{0, 0, 1921, 1080}, hd));
    CHECK(!BootAccepts(Size{960, 540}, Rect{0, 0, 960, 540}, hd));
    // -1 is "not set" in the file, whichever edge it is
    CHECK(!BootAccepts(r720, Rect{-1, 0, 1280, 720}, hd) && !BootAccepts(r720, Rect{0, -1, 1280, 720}, hd));
    CHECK(!BootAccepts(r720, Rect{-1281, 0, 1280, 720}, Size{3840, 1080}) && !BootAccepts(r720, Rect{0, -721, 1280, 720}, Size{1920, 2160}));
}
// The window in settings.cfg for the panes of every layout, on the monitors people have: the boot check takes each of them
void TestSettingsWindow() {
    struct Row {
        Rect desktop, pane;
        Size render;
    };
    const Row rows[] = {
        // side by side
        {{0, 0, 1920, 1080}, {0, 270, 960, 540}, {1280, 720}},
        {{0, 0, 1920, 1080}, {960, 270, 960, 540}, {1280, 720}},
        {{0, 0, 2560, 1440}, {0, 360, 1280, 720}, {1280, 720}},
        {{0, 0, 2560, 1440}, {1280, 360, 1280, 720}, {1280, 720}},
        {{0, 0, 2560, 1440}, {1280, 360, 1280, 720}, {1600, 900}},
        {{0, 0, 3440, 1440}, {0, 236, 1720, 966}, {1600, 900}},
        {{0, 0, 3440, 1440}, {1720, 236, 1720, 966}, {1920, 1080}},
        {{0, 0, 3840, 2160}, {1920, 540, 1920, 1080}, {1920, 1080}},
        {{0, 0, 5120, 1440}, {2560, 0, 2560, 1440}, {2560, 1440}},
        {{0, 0, 1366, 768}, {683, 192, 682, 384}, {1280, 720}},
        // top and bottom
        {{0, 0, 1920, 1080}, {330, 0, 1260, 540}, {1680, 720}},
        {{0, 0, 1920, 1080}, {330, 540, 1260, 540}, {1680, 720}},
        {{0, 0, 2560, 1440}, {440, 720, 1680, 720}, {1680, 720}},
        {{0, 0, 3440, 1440}, {880, 720, 1680, 720}, {1680, 720}},
        {{0, 0, 3840, 2160}, {660, 1080, 2520, 1080}, {2520, 1080}},
        // two monitors, the second one left of, right of and above the first
        {{-1920, 0, 3840, 1080}, {-1920, 0, 1920, 1080}, {1920, 1080}},
        {{0, 0, 3840, 1080}, {1920, 0, 1920, 1080}, {1920, 1080}},
        {{0, -1080, 1920, 2160}, {0, -1080, 1920, 1080}, {1920, 1080}},
        {{-1281, 0, 3841, 1440}, {-1281, 0, 1280, 720}, {1280, 720}},  // its right edge would be the -1 that means "not set"
    };
    for (const Row& r : rows) {
        const Rect w = SettingsWindow(r.pane, r.render, r.desktop);
        const bool ok = BootAccepts(r.render, w, Size{r.desktop.w, r.desktop.h});
        if (!ok) std::printf("pane %d,%d,%d,%d on %dx%d\n", r.pane.x, r.pane.y, r.pane.w, r.pane.h, r.desktop.w, r.desktop.h);
        CHECK(ok);
        CHECK(w.w == r.render.w && w.h == r.render.h);
        CHECK(w.x >= r.desktop.x && w.y >= r.desktop.y && w.x + w.w <= r.desktop.x + r.desktop.w + 1 && w.y + w.h <= r.desktop.y + r.desktop.h + 1);
        CHECK(RectOk(r.pane) || r.pane.w < kMinW);
    }
    CHECK((SettingsWindow({0, 360, 1280, 720}, {1280, 720}, {0, 0, 2560, 1440}) == Rect{0, 360, 1280, 720}));  // it fits: it stays where the pane is
    CHECK((SettingsWindow({960, 270, 960, 540}, {1280, 720}, {0, 0, 1920, 1080}) == Rect{640, 270, 1280, 720}));
}

SplitPlayerCmd Cmd(Input in, PadKind kind, int index, int volume, bool mute = false) {
    Live l;
    l.input = in, l.pad = Pad{kind, static_cast<std::uint8_t>(index)}, l.volume = volume, l.mute = mute;
    return ToCmd(l);
}
void TestControl() {
    CHECK(ControlName("1a2b3c4d") == "Local\\StrandedTogether.Split.1a2b3c4d");
    for (const char* bad : {"", "1a2b3c4", "1A2B3C4D", "1a2b3c4d5", "..\\..\\ab"}) CHECK(ControlName(bad).empty());
    const Live l = FromCmd(Cmd(Input::pad, PadKind::ps, 2, 35, true));
    CHECK(l.input == Input::pad && (l.pad == Pad{PadKind::ps, 2}) && l.volume == 35 && l.mute);
    CHECK((FromCmd(ToCmd(l)) == l));
    CHECK(FromCmd(Cmd(Input::kbm, PadKind::none, 0, 100)).input == Input::kbm);

    // one player's command
    SplitPlayerCmd c = Cmd(Input::pad, PadKind::xinput, 3, 100);
    CHECK(CmdOk(c));
    c.pad_kind = 2;  // Windows.Gaming.Input and Steam Input (4) are not offered
    CHECK(!CmdOk(c));
    c.pad_kind = 4;
    CHECK(!CmdOk(c));
    c = Cmd(Input::pad, PadKind::xinput, 0, 100), c.pad_index = 4;
    CHECK(!CmdOk(c));
    c = Cmd(Input::pad, PadKind::none, 0, 100), c.volume = 101;
    CHECK(!CmdOk(c));
    c = Cmd(Input::pad, PadKind::none, 0, 100), c.input = 2;
    CHECK(!CmdOk(c));
    c = Cmd(Input::kbm, PadKind::xinput, 0, 100);
    CHECK(!CmdOk(c));
    // both players'
    const SplitPlayerCmd kbm = Cmd(Input::kbm, PadKind::none, 0, 100), x0 = Cmd(Input::pad, PadKind::xinput, 0, 60), x1 = Cmd(Input::pad, PadKind::xinput, 1, 60),
                         ps0 = Cmd(Input::pad, PadKind::ps, 0, 60), none = Cmd(Input::pad, PadKind::none, 0, 60);
    const auto two = [](SplitPlayerCmd a, SplitPlayerCmd b) {
        const SplitPlayerCmd p[2] = {a, b};
        return CmdsOk(p, 2);
    };
    CHECK(two(kbm, x0) && two(x0, x1) && two(x0, ps0) && two(none, none));
    CHECK(!two(kbm, kbm) && !two(x0, x0) && !two(ps0, ps0));

    // the block
    auto b = std::make_unique<SplitBlock>();
    std::memset(static_cast<void*>(b.get()), 0, sizeof(SplitBlock));
    SplitPlayerCmd got[kSplitSlots] = {};
    std::uint32_t players = 0, seq = 0;
    CHECK(!BlockOk(b.get()) && !BlockOk(nullptr) && ReadAllCmds(b.get(), got, &players) == ReadCmds::invalid);
    const SplitPlayerCmd first[2] = {kbm, x0}, second[2] = {x1, x0}, wrong[2] = {x0, x0};
    const std::int32_t mon[4] = {0, 0, 1920, 1080};
    InitBlock(b.get(), 4242, 2, mon, first);
    CHECK(BlockOk(b.get()) && b->launcher_pid == 4242 && b->monitor[2] == 1920);
    CHECK(ReadAllCmds(b.get(), got, &players, &seq) == ReadCmds::ok && players == 2 && got[1].pad_kind == 3 && got[0].input == 0);
    const std::uint32_t seq0 = seq;
    CHECK(WriteCmds(b.get(), second) && ReadAllCmds(b.get(), got, &players, &seq) == ReadCmds::ok && got[0].pad_index == 1 && seq != seq0);
    CHECK(!WriteCmds(b.get(), wrong) && ReadAllCmds(b.get(), got, &players) == ReadCmds::ok && got[0].pad_index == 1);  // refused: nothing written
    // a launcher in the middle of a write, and one that died there: nothing is taken until the next whole write
    b->seq.fetch_add(1);
    got[0].pad_index = 9;
    CHECK(ReadAllCmds(b.get(), got, &players) == ReadCmds::busy && got[0].pad_index == 9);
    CHECK(WriteCmds(b.get(), first) && (b->seq.load() & 1u) == 0 && ReadAllCmds(b.get(), got, &players) == ReadCmds::ok && got[0].input == 0);
    // wild values: ignored, and the caller's copy stays as it was
    b->cmd[1].volume = 4000000000u;
    got[1].volume = 7;
    CHECK(ReadAllCmds(b.get(), got, &players) == ReadCmds::invalid && got[1].volume == 7);
    b->cmd[1].volume = 50;
    for (int i = 0; i < 4; ++i) {
        const std::uint32_t keep[4] = {b->magic, b->version, b->size, b->players};
        (i == 0 ? b->magic : i == 1 ? b->version : i == 2 ? b->size : b->players) = i == 3 ? 5u : 0x1234u;
        CHECK(!BlockOk(b.get()) && ReadAllCmds(b.get(), got, &players) == ReadCmds::invalid && !WriteCmds(b.get(), first));
        b->magic = keep[0], b->version = keep[1], b->size = keep[2], b->players = keep[3];
    }
    // reports: each game writes its own
    SplitReport r{}, back{};
    CHECK(!ReadReport(b.get(), 2, &back));  // no game yet
    r.pid = 77, r.state = kRepPlaced | kRepPadHook, r.ps_active = 2, r.rect[2] = 960;
    WriteReport(b.get(), 2, r);
    CHECK(ReadReport(b.get(), 2, &back) && back.pid == 77 && back.state == (kRepPlaced | kRepPadHook) && back.ps_active == 2 && back.rect[2] == 960);
    CHECK(!ReadReport(b.get(), 1, &back) && !ReadReport(b.get(), 0, &back) && !ReadReport(b.get(), 5, &back));
    WriteReport(b.get(), 0, r), WriteReport(b.get(), 5, r);
    CHECK(b->cmd[3].input == 0 && b->reserved[0] == 0);
}
void TestKeyboardWindow() {
    CHECK(NeverActivate(Input::pad, true));
    CHECK(!NeverActivate(Input::pad, false) && !NeverActivate(Input::kbm, false) && !NeverActivate(Input::kbm, true));
}
void TestPadState() {
    using namespace st::splitpads;
    std::uint8_t s[kPadStateSize] = {};
    CHECK(PadRead(s) == 0 && PadButtonsOf(s) == 0);
    // one button at a time: every XInput bit comes from one place
    std::uint16_t all = 0;
    for (const PadButton& b : kPadButtons) {
        std::memset(s, 0, sizeof(s));
        s[b.at] = 0xFF;
        CHECK(PadButtonsOf(s) == b.bit && (all & b.bit) == 0);
        all = static_cast<std::uint16_t>(all | b.bit);
    }
    CHECK(all == 0xF3FF);  // all of XInput's buttons
    // no pad: nothing left of what was read, and "take this state" (0 would leave a held stick in the game)
    std::memset(s, 0x5A, sizeof(s));
    CHECK(SayNoPad(s) == 1);
    CHECK(PadRead(s) == 0 && PadButtonsOf(s) == 0 && s[0] == 0 && s[kPadStateSize - 1] == 0);
    // a PlayStation pad given to the other player is left once, a kept one never, and none (or an XInput pad) is no pad to stop
    CHECK(LeftPsPad(0, 1) == 0 && LeftPsPad(2, -1) == 2 && LeftPsPad(1, 1) == -1 && LeftPsPad(-1, 0) == -1 && LeftPsPad(-1, -1) == -1);
    s[kPsLT] = 200;        // the triggers are travel, not buttons
    std::memset(s, 0, sizeof(s));
    s[kPsLT] = s[kPsRT] = 200;
    CHECK(PadButtonsOf(s) == 0);

    const auto fill = [&]() {
        const float sticks[4] = {0.5f, -0.25f, 0.75f, 1.0f};
        std::memset(s, 0, sizeof(s));
        std::memcpy(s, sticks, sizeof(sticks));
        for (std::size_t i = 0x10; i < kPsButtonsEnd; ++i) s[i] = 0xFF;
        const float gyro = 3.0f;
        std::memcpy(s + 0x30, &gyro, 4);
        const std::int32_t fingers = 2, read = 1;
        std::memcpy(s + kPsTouches, &fingers, 4);
        std::memcpy(s + kPsRead, &read, 4);
        s[0xA8] = 9;
    };
    const auto stick = [&](int i) {
        float v;
        std::memcpy(&v, s + i * 4, 4);
        return v;
    };
    fill();
    std::uint8_t before[kPadStateSize];
    std::memcpy(before, s, sizeof(s));
    ApplyVerdict(s, {});
    CHECK(std::memcmp(before, s, sizeof(s)) == 0);  // nothing in the way: untouched
    ApplyVerdict(s, {PadKeep::nothing, 0});         // the menu: a pad that lies on the table
    CHECK(PadButtonsOf(s) == 0 && stick(0) == 0 && stick(1) == 0 && stick(2) == 0 && stick(3) == 0 && !s[kPsLT] && !s[kPsRT] && !s[kPsBack2] && !s[kPsTouches] && !s[0x32]);
    CHECK(PadRead(s) == 1 && s[0xA8] == 9);  // still connected
    fill();
    ApplyVerdict(s, {PadKeep::nothing, kBtnA});  // the waiting screen: A only
    CHECK(PadButtonsOf(s) == kBtnA && s[kPsA] == 0xFF && stick(2) == 0);
    fill();
    s[kPsA] = 0;
    ApplyVerdict(s, {PadKeep::nothing, kBtnA});  // a kept button that is not down stays up
    CHECK(PadButtonsOf(s) == 0);
    fill();
    ApplyVerdict(s, {PadKeep::look, 0});  // a passenger: he looks round
    CHECK(PadButtonsOf(s) == 0 && stick(0) == 0 && stick(1) == 0 && stick(2) == 0.75f && stick(3) == 1.0f && !s[kPsLT] && !s[kPsRT] && !s[kPsBack2]);
    fill();
    ApplyVerdict(s, {PadKeep::look, kBtnStart});  // the tap of Start that opens the menu
    CHECK(PadButtonsOf(s) == kBtnStart && stick(2) == 0.75f);
}

void TestGain() {
    using namespace st::splitaudio;
    CHECK(FormatOf(3, 0, 32, 2, 8).sample == Sample::f32 && FormatOf(1, 0, 16, 2, 4).sample == Sample::s16 && FormatOf(1, 0, 24, 6, 18).sample == Sample::s24);
    CHECK(FormatOf(0xFFFE, 3, 32, 8, 32).sample == Sample::f32 && FormatOf(0xFFFE, 1, 32, 2, 8).sample == Sample::s32 && FormatOf(0xFFFE, 1, 16, 2, 4).channels == 2);
    for (const Format& f : {FormatOf(3, 0, 64, 2, 16), FormatOf(1, 0, 8, 2, 2), FormatOf(0x92, 0, 16, 2, 4), FormatOf(0xFFFE, 0x92, 16, 2, 4), FormatOf(1, 0, 16, 0, 0),
                            FormatOf(1, 0, 16, 2, 5), FormatOf(1, 0, 16, 33, 66)})
        CHECK(f == Format{});  // AC-3 and the like, odd sizes: never touched
    const Format f8 = FormatOf(0xFFFE, 3, 32, 8, 32);
    CHECK(UnpackFormat(PackFormat(f8)) == f8 && UnpackFormat(0) == Format{});
    // one screen: silent only on one device
    CHECK(GainNow(100, false, true, false) == 0.0f && GainNow(100, false, true, true) == 1.0f && GainNow(100, false, false, false) == 1.0f);
    CHECK(GainNow(60, true, true, true) == 0.0f && GainNow(0, false, false, true) == 0.0f && std::fabs(GainNow(60, false, true, true) - 0.6f) < 1e-6f);
    CHECK(GainOf(100, false) == 1.0f && GainOf(0, false) == 0.0f && GainOf(60, true) == 0.0f && std::fabs(GainOf(60, false) - 0.6f) < 1e-6f && GainOf(300, false) == 1.0f);

    float f32[8] = {1, -1, 1, -1, 1, -1, 1, -1};
    CHECK(Scale(reinterpret_cast<std::uint8_t*>(f32), 4, FormatOf(3, 0, 32, 2, 8), 1.0f, 1.0f) && f32[0] == 1.0f);
    CHECK(Scale(reinterpret_cast<std::uint8_t*>(f32), 4, FormatOf(3, 0, 32, 2, 8), 0.5f, 0.5f) && f32[0] == 0.5f && f32[7] == -0.5f);
    float ramp[4] = {1, 1, 1, 1};
    CHECK(Scale(reinterpret_cast<std::uint8_t*>(ramp), 4, FormatOf(3, 0, 32, 1, 4), 1.0f, 0.0f));
    CHECK(ramp[0] == 0.75f && ramp[1] == 0.5f && ramp[2] == 0.25f && ramp[3] == 0.0f);  // ends where the next buffer begins
    std::int16_t s16[2] = {-32768, 32767};
    CHECK(Scale(reinterpret_cast<std::uint8_t*>(s16), 1, FormatOf(1, 0, 16, 2, 4), 0.5f, 0.5f) && s16[0] == -16384 && s16[1] == 16383);
    std::uint8_t s24[6] = {0x00, 0x00, 0x80, 0xFE, 0xFF, 0x7F};  // the lowest value, and 8388606
    CHECK(Scale(s24, 1, FormatOf(1, 0, 24, 2, 6), 0.5f, 0.5f));
    CHECK(s24[0] == 0 && s24[1] == 0 && s24[2] == 0xC0 && s24[3] == 0xFF && s24[4] == 0xFF && s24[5] == 0x3F);
    std::int32_t s32[1] = {-2147483647 - 1};
    CHECK(Scale(reinterpret_cast<std::uint8_t*>(s32), 1, FormatOf(1, 0, 32, 1, 4), 0.25f, 0.25f) && s32[0] == -536870912);
    CHECK(!Scale(reinterpret_cast<std::uint8_t*>(s32), 1, Format{}, 0.5f, 0.5f) && s32[0] == -536870912);
    CHECK(!Scale(nullptr, 1, FormatOf(1, 0, 32, 1, 4), 0.5f, 0.5f));
}
// A small clock for the one screen rule: both words stand for `ms`, stepped every 50 ms.
struct OneRun {
    OneState s;
    OneIn in;
    int changes = 0;
    OneRun() { in.now = 1000, in.block = in.peer = true; }
    bool For(std::uint32_t p1, std::uint32_t p2, int ms) {
        in.p1 = p1, in.p2 = p2;
        for (int at = 0; at < ms; at += 50) {
            in.now += 50;
            if (OneStep(&s, in)) ++changes;
        }
        return s.on;
    }
};
void TestOneScreen() {
    constexpr std::uint32_t kUp = kSceneKnown | kSceneLink, kPlay = kUp | kScenePlaying, kStory = kUp | kSceneIn | kSceneStory, kOther = kUp | kSceneIn,
                            kLinked = kStory | kSceneShared, kLoad = kUp | kSceneLoading, kFade = kUp | kSceneBlack;
    const auto why = [](const OneRun& r, const char* w) { return std::string_view(r.s.why).find(w) != std::string_view::npos; };
    // both in it, and out together
    {
        OneRun r;
        CHECK(!r.For(kPlay, kPlay, 5000) && !r.For(kLinked, kLinked, 100) && r.For(kLinked, kLinked, 300) && r.changes == 1);
        CHECK(r.For(kLinked, kLinked, 600000) && r.changes == 1);  // as long as it lasts
        CHECK(!r.For(kPlay, kLinked, 50) && why(r, "control"));    // his control: at once, whatever hers does
        CHECK(!r.For(kPlay, kPlay, 60000) && r.changes == 2);
    }
    // a state of one frame (or a few) moves nothing
    {
        OneRun r;
        for (int i = 0; i < 20; ++i) r.For(kLinked, kLinked, 100), r.For(kPlay, kPlay, 50);
        CHECK(!r.s.on && r.changes == 0);
        CHECK(r.For(kLinked, kLinked, 300));
        for (int i = 0; i < 20; ++i) r.For(kLinked, kPlay, 100), r.For(kLinked, kLinked, 50);  // her word flickers: she has not left
        CHECK(r.s.on && r.changes == 1);
    }
    // player 2 is late, on the way, held, loading, dead: still one screen
    for (const std::uint32_t p2 : {kUp | kSceneComing, kUp | kSceneComing | kSceneLoading, kUp | kSceneHeld, kLoad, kFade, kUp, kUp | kSceneIn | kSceneDeath, kOther}) {
        OneRun r;
        CHECK(r.For(kStory, p2, 1000));
        CHECK(r.For(kStory, p2, 30000) && r.changes == 1);
    }
    {
        OneRun r;  // she stands in the open, dead, in a game that says she plays: player 1's game knows it better
        CHECK(!r.For(kStory, kPlay, 5000) && r.For(kStory | kScenePartnerDown, kPlay, 1000));
    }
    // only player 1 is in it and player 2 plays: his cutscene alone, no matter how long; then she comes
    {
        OneRun r;
        CHECK(!r.For(kStory, kPlay, 60000) && !r.For(kLinked, kPlay, 60000));
        CHECK(r.For(kLinked, kUp | kSceneComing, 1000));
    }
    // only player 2 is in it: nothing until player 1 is in it too
    {
        OneRun r;
        CHECK(!r.For(kPlay, kStory, 60000) && !r.For(kUp | kSceneComing, kStory, 3000) && !r.For(kLoad, kStory, 3000) && r.For(kStory, kStory, 1000));
    }
    // what is one player's own never takes the other half
    for (const std::uint32_t own : {kOther | kSceneOwn, kOther | kSceneDeath, kOther | kSceneRoom, kOther | kSceneOwn | kSceneShared, kOther | kSceneDeath | kSceneShared}) {
        OneRun r;
        CHECK(!r.For(own, kPlay, 20000) && !r.For(own, kLoad, 20000) && !r.For(own, kOther, 20000));
    }
    {
        OneRun r;  // the other way round: she is at a terminal or alone in her room while his story cutscene plays unlinked
        CHECK(!r.For(kStory, kOther | kSceneOwn, 20000) && !r.For(kStory, kOther | kSceneRoom, 20000));
        CHECK(r.For(kOther | kSceneRoom | kSceneShared, kOther | kSceneRoom | kSceneShared, 1000));  // the private room with both in it
    }
    // a cutscene no table knows: one screen only with a reason to take it for a shared one
    {
        OneRun r;
        CHECK(!r.For(kOther, kOther, 10000) && !r.For(kOther, kLoad, 10000));
        CHECK(r.For(kOther, kOther | kSceneShared, 1000));
        CHECK(r.For(kOther, kOther, 10000));  // the rest of the chain
    }
    // chained cutscenes: a short gap, a black fade, a load
    {
        OneRun r;
        CHECK(r.For(kLinked, kLinked, 5000) && r.For(kUp, kUp, 900) && r.For(kStory, kLinked, 5000));
        CHECK(r.For(kFade, kFade, 3500) && r.For(kStory, kLinked, 5000));
        CHECK(r.For(kFade, kUp, 1000) && r.For(kLoad, kLoad, 30000) && r.For(kUp, kUp, 800) && r.For(kFade, kUp, 1500) && r.For(kStory, kLinked, 5000));
        CHECK(r.changes == 1);
        CHECK(!r.For(kUp, kUp, 1200) && why(r, "over"));  // nothing comes
    }
    {
        OneRun r;  // a load that ends in play: out with his control, not before
        CHECK(r.For(kLinked, kLinked, 1000) && r.For(kLoad, kLoad, 20000) && !r.For(kPlay, kLoad, 50));
    }
    {
        OneRun r;  // neither a load nor a change of causes keeps it for ever
        CHECK(r.For(kLinked, kLinked, 1000) && !r.For(kLoad, kLoad, 46000));
        CHECK(r.For(kLinked, kLinked, 1000));
        for (int i = 0; i < 200; ++i) r.For(kUp, kUp, 300), r.For(kFade, kUp, 300);
        CHECK(!r.s.on);
    }
    // she plays on (Keep playing, a refused follow): her half comes back after a second; so it does for a moment of his own
    {
        OneRun r;
        CHECK(r.For(kStory, kUp | kSceneHeld, 5000) && r.For(kStory, kPlay, 900) && !r.For(kStory, kPlay, 200) && why(r, "player 2"));
        CHECK(!r.For(kStory, kPlay, 60000) && r.changes == 2);
        OneRun q;
        CHECK(q.For(kLinked, kLinked, 1000) && !q.For(kOther | kSceneOwn, kUp, 1200) && why(q, "alone"));
        OneRun g;  // also in a gap: his load must not keep her half
        CHECK(g.For(kLinked, kLinked, 1000) && !g.For(kLoad, kPlay, 1200));
    }
    // the link, the block, the other game, a game that does not know: at once, and back only after three quiet seconds
    for (int i = 0; i < 5; ++i) {
        OneRun r;
        CHECK(r.For(kLinked, kLinked, 1000));
        std::uint32_t p1 = kLinked, p2 = kLinked;
        if (i == 0) r.in.block = false;
        else if (i == 1) r.in.peer = false;
        else if (i == 2) p1 &= ~kSceneLink;
        else if (i == 3) p2 &= ~kSceneLink;
        else p2 = 0;
        CHECK(!r.For(p1, p2, 50) && !r.For(p1, p2, 20000) && r.changes == 2);
        r.in.block = r.in.peer = true;
        CHECK(!r.For(kLinked, kLinked, 2900) && r.For(kLinked, kLinked, 500) && r.changes == 3);
    }
    {
        OneRun r;  // reports that come and go do not make the picture jump
        CHECK(r.For(kLinked, kLinked, 1000));
        for (int i = 0; i < 20; ++i) r.in.peer = (i & 1) != 0, r.For(kLinked, kLinked, 1000);
        CHECK(!r.s.on && r.changes == 2);
    }
    // the place
    const Size hd{1280, 720};
    CHECK((OneRect({0, 270, 960, 540}, {0, 0, 1920, 1080}, hd) == Rect{0, 0, 1920, 1080}));    // side by side
    CHECK((OneRect({480, 0, 960, 540}, {0, 0, 1920, 1080}, hd) == Rect{0, 0, 1920, 1080}));    // one above the other
    CHECK((OneRect({-2560, 0, 1280, 720}, {-2560, 0, 2560, 1440}, hd) == Rect{-2560, 0, 2560, 1440}));
    CHECK((OneRect({0, 180, 1280, 720}, {0, 0, 2560, 1080}, hd) == Rect{320, 0, 1920, 1080}));  // 21:9 monitor, 16:9 picture: black beside it
    CHECK((OneRect({0, 0, 1920, 600}, {0, 0, 1920, 1200}, hd) == Rect{0, 60, 1920, 1080}));     // 16:10
    CHECK((OneRect({0, 0, 683, 384}, {0, 0, 1366, 768}, hd) == Rect{0, 0, 1366, 768}));
    CHECK((OneRect({480, 0, 960, 405}, {0, 0, 1920, 1080}, {2560, 1080}) == Rect{0, 135, 1920, 810}));       // a wide picture on a 16:9 monitor
    CHECK((OneRect({0, 0, 1920, 1080}, {0, 0, 1920, 1080}, hd) == Rect{0, 0, 1920, 1080}));     // his own monitor: nothing changes
    CHECK((OneRect({5, 6, 960, 540}, {0, 0, 1920, 1080}, {}) == Rect{5, 6, 960, 540}));         // the picture's size is not known
    CHECK((UnderRect({960, 270, 960, 540}, {0, 0, 1920, 1080}) == Rect{960, 270, 960, 540}));
    CHECK((UnderRect({1280, 180, 1280, 720}, {320, 0, 1920, 1080}) == Rect{1280, 180, 960, 720}));
    CHECK((UnderRect({1920, 0, 1920, 1080}, {0, 0, 1920, 1080}) == Rect{1920, 0, 1920, 1080}));  // another monitor
    // the words in the block
    auto b = std::make_unique<SplitBlock>();
    std::memset(static_cast<void*>(b.get()), 0, sizeof(SplitBlock));
    WriteScene(b.get(), 1, 5);
    CHECK(b->scene[0] == 0);  // no block yet: nothing is written
    const SplitPlayerCmd two[2] = {Cmd(Input::kbm, PadKind::none, 0, 100), Cmd(Input::pad, PadKind::xinput, 0, 100)};
    InitBlock(b.get(), 1, 2, nullptr, two);
    CHECK(ReadScene(b.get(), 1) == 0 && ReadScene(b.get(), 2) == 0);
    WriteScene(b.get(), 1, kSceneOne | 1u), WriteScene(b.get(), 2, 7), WriteScene(b.get(), 0, 9), WriteScene(b.get(), 5, 9);
    CHECK(ReadScene(b.get(), 1) == (kSceneOne | 1u) && ReadScene(b.get(), 2) == 7 && ReadScene(b.get(), 3) == 0 && ReadScene(b.get(), 0) == 0 && ReadScene(b.get(), 5) == 0);
    CHECK(b->reserved[0] == 0 && b->report[1].pid == 0);
}
}  // namespace

int main() {
    TestInt();
    TestRect();
    TestPad();
    TestCheck();
    TestAudioKeys();
    TestSizes();
    TestSettingsWindow();
    TestControl();
    TestKeyboardWindow();
    TestPadState();
    TestGain();
    TestOneScreen();
    std::printf("split_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
