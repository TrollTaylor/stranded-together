// Split screen's session.ini keys (native/mod/split_rules.hpp): every value's parser, and the whole set checked together. No game.
#include <cstdio>
#include <cstring>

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
}  // namespace

int main() {
    TestInt();
    TestRect();
    TestPad();
    TestCheck();
    std::printf("split_rules_tests: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
