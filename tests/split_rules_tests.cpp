// Split screen's pure rules (native/mod/split_rules.hpp): every session.ini value's parser and the whole set checked together, the
// picture sizes ds.exe takes at start-up, and the launcher's control block (stcoop/split_control.hpp). No game.
#include <cstdio>
#include <cstring>
#include <memory>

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
}  // namespace

int main() {
    TestInt();
    TestRect();
    TestPad();
    TestCheck();
    TestSizes();
    TestSettingsWindow();
    TestControl();
    TestKeyboardWindow();
    std::printf("split_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
