// st_testenv_tests: checks of the hidden test environment without the game.
//
//   st_testenv_tests [--scenarios <dir>]
//       pure checks: the mod's automation command parser, the scenario language
//       (and every scenario file in <dir>), session.ini text, save manifests, and
//       backup/restore of a scratch "game folder"
//   st_testenv_tests --e2e --supervisor <exe> --fakegame <exe> --mod <winhttp.dll>
//                    --scenario <file> --work <dir>
//       end to end on a private desktop: a scratch game folder with the fake game
//       as ds.exe, the real mod, the real supervisor; checks screenshots (decoded),
//       the virtual pad reaching the "game", quit, and that the folder was restored.
//       Exit 77 (skipped) when a ds.exe is already running.
#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "automation.hpp"
#include "sandbox.hpp"
#include "quickstart.hpp"
#include "testenv_core.hpp"

namespace te = st::testenv;
namespace au = st::automation;

namespace {

int g_fail = 0, g_pass = 0;
void Check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s  %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  -- ", detail.c_str());
    std::fflush(stdout);
    (ok ? g_pass : g_fail)++;
}

bool Parse(const char* line, au::Command* c = nullptr) {
    au::Command tmp;
    std::string err;
    return au::ParseCommand(line, c ? c : &tmp, &err);
}

void CommandParser() {
    au::Command c;
    Check(Parse("wait 1500", &c) && c.kind == au::Kind::wait && c.ms == 1500, "wait <ms>");
    Check(!Parse("wait -5") && !Parse("wait") && !Parse("wait 9999999"), "wait rejects bad times");
    Check(Parse("screenshot 01-title_a.b", &c) && c.kind == au::Kind::screenshot && c.text == "01-title_a.b", "screenshot <name>");
    Check(!Parse("screenshot ../x") && !Parse("screenshot .hidden") && !Parse("screenshot a/b"), "screenshot names cannot leave out\\");
    Check(Parse("pad A+START 250 lx=-32768 ry=32767 rt=255", &c) && c.kind == au::Kind::pad &&
              c.buttons == (au::kPadA | au::kPadStart) && c.ms == 250 && c.lx == -32768 && c.ry == 32767 && c.rt == 255,
          "pad buttons, hold, axes");
    Check(Parse("pad none 100", &c) && c.buttons == 0 && Parse("PAD dpad_down 50", &c) && c.buttons == au::kPadDown, "pad none / case");
    Check(!Parse("pad Q 100") && !Parse("pad A") && !Parse("pad A 100 lx=40000") && !Parse("pad A 100 lt=-1") && !Parse("pad A 100 zz=1"),
          "pad rejects unknown buttons / bad axes");
    Check(Parse("pad none 0 ly=32767 keep", &c) && c.keep && c.ly == 32767 && Parse("pad none 100", &c) && !c.keep && !Parse("pad none 100 keep ly=1"),
          "pad keep (last word only)");
    Check(Parse("key F9 100", &c) && c.vk == 0x78 && Parse("key esc 10", &c) && c.vk == 0x1B && Parse("key w 10", &c) && c.vk == 'W' &&
              Parse("key 0x41 10", &c) && c.vk == 0x41,
          "key names");
    Check(!Parse("key F13 10") && !Parse("key nope 10"), "key rejects unknown keys");
    Check(Parse("menu open", &c) && c.text == "open" && !Parse("menu maybe"), "menu open|close|toggle");
    Check(Parse("action teleport 1 2.5 -3", &c) && c.kind == au::Kind::action && c.text == "teleport" && c.numbers.size() == 3 &&
              c.numbers[1] == 2.5,
          "action with numbers");
    Check(!Parse("action teleport x") && !Parse("action t 1 2 3 4"), "action rejects non-numbers / too many");
    Check(Parse("action story_area 600 b01", &c) && c.numbers.size() == 2 && c.numbers[0] == 600 && c.numbers[1] == 1 &&
              Parse("action story_area 600 B01", &c) && c.numbers.size() == 2 && c.numbers[1] == 1 && Parse("action story_area 600", &c) &&
              c.numbers.size() == 1 && Parse("action story_area 600 none", &c) && c.numbers.size() == 2 && c.numbers[1] == 0 &&
              Parse("action story_area 600 0", &c) && c.numbers.size() == 2 && c.numbers[1] == 0 && !Parse("action story_area 600 b02") &&
              !Parse("action story_area b01") && !Parse("action teleport 1 b01") && !Parse("action teleport 1 none"),
          "round 35: story_area's second number may name an arrival preset (b01 = 1), no other action's");
    Check(Parse("waitplayer 120", &c) && c.ms == 120000 && Parse("waitlog 30 [sync] local player", &c) &&
              c.text == "[sync] local player" && c.ms == 30000,
          "waitplayer / waitlog keep the text with spaces");
    Check(Parse("log hello world", &c) && c.text == "hello world" && Parse("quit", &c) && c.kind == au::Kind::quit &&
              Parse("snapshot", &c) && Parse("padoff", &c),
          "log / quit / snapshot / padoff");
    Check(Parse("quit pad", &c) && c.kind == au::Kind::quit && c.text == "pad" && Parse("quit", &c) && c.text.empty() && !Parse("quit now") &&
              !Parse("quit pad 1"),
          "quit pad: the game's own menu quits");
    std::string err;
    Check(!au::ParseCommand("   # comment", &c, &err) && err.empty() && !au::ParseCommand("", &c, &err) && err.empty(),
          "blank and comment lines are not errors");
    Check(!au::ParseCommand("frobnicate", &c, &err) && !err.empty(), "unknown command is an error", err);
    Check(au::NormalizeActionName("Respawn partner") == "respawn_partner" && au::NormalizeActionName("LOG-status ") == "log_status" &&
              au::NormalizeActionName("Teleport to partner") == "teleport_to_partner",
          "action names: label <-> snake case");
    // session.ini saved as "UTF-8 with BOM": its first key reads as itself in every reader (DllMain's EarlyInit, Init).
    Check(au::detail::StripBom("\xEF\xBB\xBFrole=guest") == "role=guest" && au::detail::StripBom("role=guest") == "role=guest" &&
              au::detail::StripBom("\xEF\xBB") == "\xEF\xBB" && au::detail::StripBom("\xEFrole") == "\xEFrole",
          "session.ini: a UTF-8 BOM is stripped from the first line only when it is all three bytes");
}

void ScenarioParser(const std::wstring& dir) {
    te::Scenario s;
    std::string err;
    const char* good =
        "# smoke\nrole echo\ntimeout 300\nwaitready 60\nwaitlog 90 \\[sync\\] first tick\n"
        "until 200 3000 local player entity 0+ -> 0*[1-9A-F] => pad A 150\n?screenshot x\nsleep 500\nnote hi there\nquit\n";
    Check(te::ParseScenario(good, &s, &err) && s.role == "echo" && s.timeout_s == 300 && s.steps.size() == 7, "scenario parses", err);
    if (s.steps.size() == 7) {
        Check(s.steps[0].kind == te::StepKind::waitready && s.steps[0].seconds == 60, "waitready step");
        Check(s.steps[1].kind == te::StepKind::waitlog && s.steps[1].text == "\\[sync\\] first tick", "waitlog keeps the regex");
        Check(s.steps[2].kind == te::StepKind::until && s.steps[2].ms == 3000 && s.steps[2].command == "pad A 150" &&
                  s.steps[2].text == "local player entity 0+ -> 0*[1-9A-F]",
              "until: regex and command split at =>");
        Check(!s.steps[2].fresh, "until: the whole log");
        Check(s.steps[3].optional && s.steps[3].kind == te::StepKind::mod, "? marks a step optional");
        Check(s.steps[6].kind == te::StepKind::mod && s.steps[6].text == "quit", "mod commands pass through");
    }
    Check(te::ParseScenario("timeout 999\nquit\n", &s, &err) && s.timeout_s == 999, "timeout up to 1200 s parses (a long trip)", err);
    Check(!te::ParseScenario("timeout 1201\nquit\n", &s, &err), "timeout above 1200 s refused", err);
    Check(!te::ParseScenario("timeout 29\nquit\n", &s, &err), "timeout below 30 s refused", err);
    Check(te::ParseScenario("quit\n", &s, &err) && s.timeout_s == te::kDefaultRunSeconds, "no timeout line: 360 s", err);
    // The game's lifetime cap follows the limit: 360 s for every run up to 360 s (unchanged), the limit itself above.
    Check(te::RunLifetimeSeconds(360) == 360 && te::StepsSeconds(360) == 315, "360 s: lifetime 360, steps 315 (as before)");
    Check(te::RunLifetimeSeconds(150) == 360 && te::StepsSeconds(150) == 150, "150 s: lifetime 360, steps 150 (as before)");
    Check(te::RunLifetimeSeconds(390) == 390 && te::StepsSeconds(390) == 345, "390 s: lifetime 390, steps 345");
    Check(te::RunLifetimeSeconds(900) == 900 && te::StepsSeconds(900) == 855, "900 s: lifetime 900, steps 855");
    Check(te::RunLifetimeSeconds(1200) == 1200 && te::StepsSeconds(1200) == 1155, "1200 s: lifetime 1200, steps 1155");
    Check(te::RunLifetimeSeconds(5000) == 1200 && te::StepsSeconds(5000) == 1155, "above 1200 s: capped at 1200");
    Check(te::ParseScenario("role host\nnolog back to the real body\n@guest nolog x\nquit\n", &s, &err) && s.steps.size() == 3 &&
              s.steps[0].kind == te::StepKind::nolog && s.steps[0].text == "back to the real body" && s.steps[1].target == 1 &&
              s.steps[1].kind == te::StepKind::nolog,
          "nolog parses (also for the guest)", err);
    Check(!te::ParseScenario("nolog\nquit\n", &s, &err) && !te::ParseScenario("nolog (\nquit\n", &s, &err) &&
              !te::ParseScenario("role host\n@both nolog x\nquit\n", &s, &err),
          "nolog needs a valid regex and no @both", err);
    Check(te::ParseScenario("ini partner_body=real\nini echo_delay_s = 2.0\nquit\n", &s, &err) && s.ini.size() == 2 &&
              s.ini[0] == "partner_body=real" && s.ini[1] == "echo_delay_s=2.0",
          "ini lines parse", err);
    Check(!te::ParseScenario("ini automation_save_root=C:\\x\nquit\n", &s, &err), "ini refuses keys outside the allow-list", err);
    Check(!te::ParseScenario("ini partner_body\nquit\n", &s, &err), "ini needs key=value", err);
    Check(te::ParseScenario("role host\nini partner_body=real\n@host ini my_character=sam\n@guest ini my_character=fragile\n"
                            "@guest INI partner_body=holo\n@guest quit\nquit\n",
                            &s, &err) &&
              s.ini.size() == 1 && s.host_ini.size() == 1 && s.host_ini[0] == "my_character=sam" && s.guest_ini.size() == 2 &&
              s.guest_ini[0] == "my_character=fragile" && s.guest_ini[1] == "partner_body=holo" && s.steps.size() == 2,
          "@host ini / @guest ini go to one game", err);
    Check(!te::ParseScenario("@guest ini my_character=fragile\nquit\n", &s, &err), "@guest ini needs role host", err);
    Check(!te::ParseScenario("role host\n@both ini partner_body=real\nquit\n", &s, &err), "@both ini refused (plain ini is both)", err);
    Check(!te::ParseScenario("role host\n@guest ini automation=1\nquit\n", &s, &err), "@guest ini keeps the allow-list", err);
    Check(!te::ParseScenario("role host\n?@guest ini my_character=fragile\nquit\n", &s, &err), "ini cannot be optional", err);
    {
        te::SessionOptions so;
        so.role = "echo";
        so.extra = {"partner_body=real"};
        Check(te::SessionIniText(so).find("\npartner_body=real\n") != std::string::npos, "ini lines end up in session.ini", "");
    }
    {
        // frame_cap from a scenario: written after the supervisor's own (graphics low: 30), and the mod
        // keeps a key's last value, so the scenario's wins; smooth_pose is a scenario key too.
        Check(te::ParseScenario("role host\ngraphics low\nini frame_cap=60\nini smooth_pose=0\nquit\n", &s, &err) && s.ini.size() == 2 &&
                  s.ini[0] == "frame_cap=60" && s.ini[1] == "smooth_pose=0",
              "ini frame_cap / smooth_pose allowed", err);
        te::SessionOptions so;
        so.role = "host";
        so.frame_cap = 30;
        so.extra = {"frame_cap=60"};
        const std::string t = te::SessionIniText(so);
        Check(t.find("frame_cap=30\n") != std::string::npos && t.find("frame_cap=60\n") != std::string::npos &&
                  t.find("frame_cap=60\n") > t.find("frame_cap=30\n"),
              "a scenario frame_cap comes after the supervisor's", "");
    }
    Check(!te::ParseScenario("waitlog 10 ([\nquit\n", &s, &err), "bad regex refused", err);
    Check(!te::ParseScenario("until 10 1000 x => quit\n", &s, &err), "until cannot repeat quit", err);
    Check(!te::ParseScenario("pad Q 10\n", &s, &err), "bad mod command refused at parse time", err);
    Check(!te::ParseScenario("# nothing\n", &s, &err), "empty scenario refused");
    Check(te::AckTimeoutSeconds("wait 60000") == 75 && te::AckTimeoutSeconds("screenshot a") == 40 &&
              te::AckTimeoutSeconds("waitplayer 100") == 115,
          "ack timeouts follow the command");
    int files = 0;
    // the named places next to the scenarios (tools\testenv\places.txt), as Start-TestRun.ps1 hands them to the supervisor
    std::vector<te::Place> places;
    if (!dir.empty()) {
        std::string ptext, perr;
        const bool pok = te::ReadFileBytes(dir + L"\\..\\places.txt", &ptext) && te::ParsePlaces(ptext, &places, &perr);
        Check(pok && places.size() >= 4, "tools\\testenv\\places.txt parses", pok ? std::to_string(places.size()) + " places" : perr);
    }
    for (const std::wstring& rel : te::ListFiles(dir, false)) {
        if (rel.size() < 4 || rel.substr(rel.size() - 4) != L".txt") continue;
        std::string text;
        ++files;
        const bool ok = te::ReadFileBytes(dir + L"\\" + rel, &text) && te::ParseScenario(text, &s, &err, &places);
        Check(ok, ("scenario file " + te::Narrow(rel)).c_str(), ok ? std::to_string(s.steps.size()) + " steps" : err);
    }
    if (!dir.empty()) Check(files > 0, "scenario folder has scenarios", te::Narrow(dir));
}

// round 4: start (quickstart), goto (named places / coordinates), waitnew, the places table
void QuickstartGoto() {
    te::Scenario s;
    std::string err;
    std::vector<te::Place> pl;
    Check(te::ParsePlaces("# places\nmknot 200 -1100.09 270.64 352.49  # Mountain Knot City\nground-test 200 10 20 0\n", &pl, &err) && pl.size() == 2 &&
              pl[0].name == "mknot" && pl[0].area == 200 && pl[0].x == -1100.09 && pl[0].note == "Mountain Knot City" && pl[1].z == 0,
          "places: name area x y z # note", err);
    Check(!te::ParsePlaces("Bad_Name 200 1 2 3\n", &pl, &err) && !te::ParsePlaces("a 200 1 2\n", &pl, &err) &&
              !te::ParsePlaces("a 200 1 2 3\na 200 1 2 3\n", &pl, &err) && !te::ParsePlaces("a 200 99999 2 3\n", &pl, &err),
          "places: bad names, missing numbers, duplicates and out-of-range places refused");
    te::ParsePlaces("mknot 200 -1100.09 270.64 352.49\nhill 200 5 6 0\n", &pl, &err);
    // start: default continue, expands where it stands to waitready 90 + waitworld 120
    Check(te::ParseScenario("timeout 200\nstart\nscreenshot a\nquit\n", &s, &err) && s.quickstart == "continue" && s.steps.size() == 4 &&
              s.steps[0].kind == te::StepKind::waitready && s.steps[0].seconds == 90 && s.steps[0].line == 2 && s.steps[1].kind == te::StepKind::mod &&
              s.steps[1].text == "waitworld 120" && s.steps[1].target == 0 && s.steps[2].text == "screenshot a",
          "start: continue, waitready 90 + waitworld 120", err);
    Check(te::ParseScenario("start story 12 control 60\nquit\n", &s, &err) && s.quickstart == "story 12" && s.steps[1].text == "waitworld 60", "start story n control s", err);
    Check(te::ParseScenario("start load 1 5\nquit\n", &s, &err) && s.quickstart == "load 1 5", "start load type index", err);
    // a two-game run: both games (the role line may come after start)
    Check(te::ParseScenario("start\nrole host\nquit\n", &s, &err) && s.steps[0].target == 2 && s.steps[1].target == 2, "start: both games in a two-game run",
          err);
    Check(!te::ParseScenario("start\nstart\nquit\n", &s, &err) && !te::ParseScenario("start load 1\nquit\n", &s, &err) &&
              !te::ParseScenario("start load 0 1\nquit\n", &s, &err) && !te::ParseScenario("start foo\nquit\n", &s, &err) &&
              !te::ParseScenario("?start\nquit\n", &s, &err) && !te::ParseScenario("role host\n@guest start\nquit\n", &s, &err) &&
              !te::ParseScenario("start control 5\nquit\n", &s, &err),
          "start: twice, bad specs, optional, prefixed and a short control refused");
    // the quickstart key reaches session.ini (ours and the launcher's) and is never an allowed scenario ini key
    te::SessionOptions o;
    o.quickstart = "continue";
    Check(te::SessionIniText(o).find("\nautomation_quickstart=continue\n") != std::string::npos && !te::ScenarioIniKeyAllowed("automation_quickstart"),
          "start: automation_quickstart= written by the supervisor only");
    std::string hidden;
    std::vector<std::string> swapped;
    Check(te::HiddenIniFromLauncher("# Generated by Stranded Together\nrole=host\nhost_save=1\nsandbox_saves=local-host\n", o, &hidden, &swapped, &err) &&
              hidden.find("\nautomation_quickstart=continue\n") != std::string::npos,
          "start: launcherini files get automation_quickstart= too", err);
    // Fragile's textures: the launcher's textures_dir (the player's Documents) never reaches a hidden game, and a scenario
    // cannot set it either.
    Check(te::HiddenIniFromLauncher("# Generated by Stranded Together\nrole=guest\n"
                                    "textures_dir=C:\\Users\\player\\Documents\\Stranded Together\\Textures\nhost_save=1\n",
                                    o, &hidden, &swapped, &err) &&
              hidden.find("textures_dir") == std::string::npos && swapped.size() == 1 && swapped[0].rfind("textures_dir=", 0) == 0 &&
              !te::ScenarioIniKeyAllowed("textures_dir"),
          "launcherini: textures_dir dropped (the player's folder is never used by a hidden run)", err);
    // goto: a named place or coordinates -> the dev_goto action + waitworld goto; @guest / @both
    Check(te::ParseScenario("goto mknot\ngoto 1.5 -2 \ngoto 3 4 5.25\nquit\n", &s, &err, &pl) && s.steps.size() == 7 &&
              s.steps[0].text == "action dev_goto -1100.09 270.64 352.49" && s.steps[1].text == "waitworld 45 goto" &&
              s.steps[2].text == "action dev_goto 1.5 -2 0" && s.steps[4].text == "action dev_goto 3 4 5.25",
          "goto: place and coordinates", err);
    Check(te::ParseScenario("role host\n@guest goto hill\n?@both goto mknot\nquit\n", &s, &err, &pl) && s.steps.size() == 5 && s.steps[0].target == 1 &&
              s.steps[1].target == 1 && s.steps[0].text == "action dev_goto 5 6 0" && s.steps[2].target == 2 && s.steps[3].optional,
          "goto: @guest / @both / optional", err);
    Check(!te::ParseScenario("goto nowhere\nquit\n", &s, &err, &pl) && !te::ParseScenario("goto mknot\nquit\n", &s, &err) &&
              !te::ParseScenario("goto 1 2 3 4\nquit\n", &s, &err, &pl) && !te::ParseScenario("goto 1e9 2\nquit\n", &s, &err, &pl),
          "goto: unknown place, no table, too many numbers, out of range refused");
    // untilnew: until over the lines written since the step started
    Check(te::ParseScenario("role host\nuntilnew 60 5000 \\[story\\] x free => action story_order_id 0 20615\n@guest untilnew 5 200 y => pad A 150\nquit\n", &s, &err) &&
              s.steps.size() == 3 && s.steps[0].kind == te::StepKind::until && s.steps[0].fresh && s.steps[0].ms == 5000 &&
              s.steps[0].command == "action story_order_id 0 20615" && s.steps[0].text == "\\[story\\] x free" && s.steps[1].target == 1 && s.steps[1].fresh,
          "untilnew: an until over new lines only", err);
    Check(!te::ParseScenario("untilnew 60 5000 x\nquit\n", &s, &err) && !te::ParseScenario("role host\n@both untilnew 5 200 y => pad A 150\nquit\n", &s, &err) &&
              !te::ParseScenario("untilnew 60 5000 x => quit\nquit\n", &s, &err),
          "untilnew: needs =>, no @both, no quit");
    // waitnew
    Check(te::ParseScenario("role host\nwaitnew 10 \\[dev\\] goto\n@guest waitnew 5 x\nquit\n", &s, &err) && s.steps[0].kind == te::StepKind::waitnew &&
              s.steps[0].seconds == 10 && s.steps[0].text == "\\[dev\\] goto" && s.steps[1].target == 1,
          "waitnew", err);
    Check(!te::ParseScenario("waitnew 10 ([\nquit\n", &s, &err) && !te::ParseScenario("role host\n@both waitnew 5 x\nquit\n", &s, &err),
          "waitnew: bad regex, @both refused");
    // waitworld (the mod command)
    au::Command c;
    Check(au::ParseCommand("waitworld 30", &c, &err) && c.kind == au::Kind::waitworld && c.ms == 30000 && c.text.empty() &&
              au::ParseCommand("waitworld 45 goto", &c, &err) && c.text == "goto" && !au::ParseCommand("waitworld 0", &c, &err) &&
              !au::ParseCommand("waitworld 5 x", &c, &err) && te::AckTimeoutSeconds("waitworld 120") == 135,
          "waitworld <s> [goto]", err);
    // the quickstart spec the mod reads (quickstart.hpp)
    st::quickstart::Spec q;
    Check(st::quickstart::ParseSpec("continue", &q) && q.mode == st::quickstart::Spec::continue_last && st::quickstart::ParseSpec("load 1 5", &q) &&
              q.mode == st::quickstart::Spec::load && q.type == 1 && q.index == 5 && st::quickstart::ParseSpec("story 12", &q) && q.type == 1 && q.index == 12 &&
              st::quickstart::ParseSpec("", &q) && q.mode == st::quickstart::Spec::none && !st::quickstart::ParseSpec("load 1", &q) &&
              !st::quickstart::ParseSpec("load 0 1", &q) && !st::quickstart::ParseSpec("story 12 3", &q) && !st::quickstart::ParseSpec("continue now", &q) &&
              !st::quickstart::ParseSpec("newgame", &q),
          "quickstart spec: continue, load, story");
}

void SessionIni() {
    const std::string t = te::SessionIniText("solo", true);
    Check(t.find("role=solo\n") != std::string::npos && t.find("automation=1\n") != std::string::npos &&
              t.find("one_shot=1\n") != std::string::npos && t.find("transport=udp\n") != std::string::npos &&
              t.find("udp_peer=127.0.0.1\n") != std::string::npos && t.find("debug_menu=1\n") != std::string::npos &&
              t.find("automation_mute=1\n") != std::string::npos && t.find("secret") == std::string::npos,
          "session.ini: solo, loopback udp, automation, one-shot, no secret");
    Check(t.find("automation_save_root") == std::string::npos &&
              te::SessionIniText("solo", true, true, L"D:\\x\\saves").find("automation_save_root=D:\\x\\saves\n") != std::string::npos,
          "session.ini: automation_save_root only when a test root is given");
    const std::string r = te::RedirectOnlyIniText();
    Check(r.find("automation=1\n") != std::string::npos && r.find("one_shot=1\n") != std::string::npos && r.find("role=") == std::string::npos &&
              r.find("debug_menu") == std::string::npos,
          "--no-mod session.ini: automation (save redirect) only, no role, no menu");
}

// ds.exe's file bytes at an RVA (section table of the PE on disk). False when absent.
bool ReadDsExeRva(const std::string& pe, std::uint32_t rva, std::uint8_t* out, std::uint32_t len) {
    if (pe.size() < 0x400 || pe[0] != 'M' || pe[1] != 'Z') return false;
    const std::uint32_t nt = *reinterpret_cast<const std::uint32_t*>(pe.data() + 0x3C);
    if (nt + sizeof(IMAGE_NT_HEADERS64) > pe.size()) return false;
    const auto* h = reinterpret_cast<const IMAGE_NT_HEADERS64*>(pe.data() + nt);
    const auto* sec = IMAGE_FIRST_SECTION(h);
    for (WORD i = 0; i < h->FileHeader.NumberOfSections; ++i) {
        const IMAGE_SECTION_HEADER& s = sec[i];
        if (rva >= s.VirtualAddress && rva + len <= s.VirtualAddress + s.SizeOfRawData) {
            const std::size_t off = s.PointerToRawData + (rva - s.VirtualAddress);
            if (off + len > pe.size()) return false;
            std::memcpy(out, pe.data() + off, len);
            return true;
        }
    }
    return false;
}

// The foreign-saves bypass (automation.hpp "foreign saves"): the gate, the supervisor's rule,
// the byte check, and the site table against the installed ds.exe when there is one.
void ForeignSaves() {
    namespace fs = au::foreign_saves;
    using D = fs::Decision;
    Check(fs::Decide(false, true, true, true) == D::off && fs::Decide(false, false, false, false) == D::off,
          "foreign saves: off unless automation_foreign_saves=1 (normal play never patches)");
    Check(fs::Decide(true, false, true, true) == D::refuse_no_automation && fs::Decide(true, true, false, true) == D::refuse_no_automation &&
              fs::Decide(true, false, false, false) == D::refuse_no_automation,
          "foreign saves: refused outside a supervised automation run");
    Check(fs::Decide(true, true, true, false) == D::refuse_no_redirect, "foreign saves: refused when the save redirect is not active");
    Check(fs::Decide(true, true, true, true) == D::install, "foreign saves: installed only with automation + supervised + redirect + key");
    Check(te::WantForeignSaves(L"C:\\seed", false) && !te::WantForeignSaves(L"", false) && !te::WantForeignSaves(L"C:\\seed", true),
          "supervisor: the key only with --seed-saves and the full mod");
    const std::string plain = te::SessionIniText("solo", true), seeded = te::SessionIniText("echo", true, true, {}, true);
    Check(plain.find("automation_foreign_saves") == std::string::npos && seeded.find("automation_foreign_saves=1\n") != std::string::npos &&
              te::RedirectOnlyIniText().find("foreign") == std::string::npos,
          "session.ini: automation_foreign_saves=1 only when asked for");
    // site table sanity: jne rel8 at patch_at, distinct, inside .text of ds.exe (VA 0x140001000..0x143B3A000)
    bool table = fs::kSiteCount == 3;
    for (const fs::Site& s : fs::kSites)
        table = table && s.patch_at + 1 < s.len && s.expect[s.patch_at] == fs::kJne8 && s.expect[s.patch_at - 2] == 0x84 &&
                s.expect[s.patch_at - 1] == 0xDB && s.rva >= 0x1000 && s.rva + s.len < 0x3B3A000 && s.expect[0] == 0x48 &&
                s.expect[1] == 0x8B && s.expect[2] == 0x05;
    Check(table, "site table: each window loads the owner string and ends in test bl,bl; jne rel8");
    // owner string operand: mov rax,[rip+disp32] must resolve to 0x144598268 in every window
    bool owner = true;
    for (const fs::Site& s : fs::kSites) {
        std::int32_t disp = 0;
        std::memcpy(&disp, s.expect + 3, 4);
        owner = owner && fs::kImageBase + s.rva + 7 + disp == 0x144598268ull;
    }
    Check(owner, "site table: every window reads the account-id string at 0x144598268");
    // CheckSites with a synthetic image: all match -> true; one byte off -> false + where; unreadable -> false
    std::vector<std::uint8_t> image(0x3B3A000, 0xCC);
    for (const fs::Site& s : fs::kSites) std::memcpy(image.data() + s.rva, s.expect, s.len);
    const auto reader = [&](std::uint32_t rva, std::uint8_t* out, std::uint32_t len) {
        if (static_cast<std::size_t>(rva) + len > image.size()) return false;
        std::memcpy(out, image.data() + rva, len);
        return true;
    };
    std::string why;
    Check(fs::CheckSites(reader, &why), "byte check: matching image accepted", why);
    image[fs::kSites[1].rva + 50] ^= 0x01;
    why.clear();
    Check(!fs::CheckSites(reader, &why) && why.find("bytes differ at 0x") != std::string::npos && why.find("sync read") != std::string::npos,
          "byte check: one differing byte refuses (and names the site)", why);
    image[fs::kSites[1].rva + 50] ^= 0x01;
    image[fs::kSites[2].rva + fs::kSites[2].patch_at] = fs::kJmp8;  // already patched by someone else: refused too
    why.clear();
    Check(!fs::CheckSites(reader, &why), "byte check: an already patched site refuses", why);
    why.clear();
    Check(!fs::CheckSites([](std::uint32_t, std::uint8_t*, std::uint32_t) { return false; }, &why) && why.rfind("not readable", 0) == 0,
          "byte check: an unreadable image refuses", why);
    // The installed game, when present: the table matches this ds.exe build byte for byte.
    const std::wstring ds = L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\DEATH STRANDING DIRECTORS CUT\\ds.exe";
    std::string pe;
    if (te::ReadFileBytes(ds, &pe, 256ull << 20)) {
        why.clear();
        Check(fs::CheckSites([&](std::uint32_t rva, std::uint8_t* out, std::uint32_t len) { return ReadDsExeRva(pe, rva, out, len); }, &why),
              "byte check: the installed ds.exe matches every site", why);
    } else {
        std::printf("info  installed ds.exe not found: site table not checked against the game\n");
    }
}

// The mod's save redirect: path mapping (automation.hpp, also what the hooks run).
void SaveRedirectMapping() {
    namespace sv = au::saves;
    const std::wstring root = L"C:\\Users\\player\\AppData\\Local\\KojimaProductions";
    const std::wstring scratch = L"D:\\Games\\DS\\stranded_together\\automation\\saves";
    std::wstring out, rel;
    Check(sv::Map(root + L"\\DeathStrandingDC\\12345678\\autosave3\\checkpoint.dat", root, scratch, &out, &rel) &&
              out == scratch + L"\\DeathStrandingDC\\12345678\\autosave3\\checkpoint.dat" &&
              rel == L"DeathStrandingDC\\12345678\\autosave3\\checkpoint.dat",
          "a checkpoint under the root maps into the scratch copy", te::Narrow(out));
    Check(sv::Map(L"c:/users/PLAYER/appdata/local/kojimaproductions/DeathStrandingDC/12345678/profile/profile.dat", root, scratch, &out) &&
              out == scratch + L"\\DeathStrandingDC\\12345678\\profile\\profile.dat",
          "case and '/' separators do not matter (the rest keeps its spelling)", te::Narrow(out));
    Check(sv::Map(L"\\\\?\\C:\\Users\\player\\AppData\\Local\\KojimaProductions\\DeathStrandingDC\\1\\x", root, scratch, &out) &&
              out == L"\\\\?\\" + scratch + L"\\DeathStrandingDC\\1\\x",
          "a \\\\?\\ path maps and keeps its prefix", te::Narrow(out));
    Check(sv::Map(L"C:\\Users\\player\\AppData\\Local\\\\KojimaProductions\\\\DeathStrandingDC\\.\\1\\..\\2\\*", root, scratch, &out) &&
              out == scratch + L"\\DeathStrandingDC\\2\\*",
          "doubled separators, '.' and '..' are resolved before matching", te::Narrow(out));
    Check(sv::Map(root, root, scratch, &out, &rel) && out == scratch && rel.empty() && sv::Map(root + L"\\", root, scratch, &out) && out == scratch,
          "the root itself maps to the scratch root");
    Check(!sv::Map(L"C:\\Users\\player\\AppData\\Local\\KojimaProductionsX\\a", root, scratch, &out) &&
              !sv::Map(L"C:\\Users\\player\\AppData\\Local\\Temp\\a", root, scratch, &out) &&
              !sv::Map(L"C:\\Users\\player\\AppData\\Local", root, scratch, &out) && !sv::Map(L"", root, scratch, &out) &&
              !sv::Map(L"profile.dat", root, scratch, &out),
          "siblings, parents, other folders and relative names are not mapped");
    Check(sv::Map(L"C:\\Users\\player\\AppData\\Local\\Temp\\..\\KojimaProductions\\DeathStrandingDC\\1\\a", root, scratch, &out) &&
              out == scratch + L"\\DeathStrandingDC\\1\\a",
          "a '..' detour into the root is caught");
    Check(!sv::Map(scratch + L"\\DeathStrandingDC\\1\\a", root, scratch, &out), "mapping is idempotent (the scratch copy is not remapped)");
    Check(sv::Map(L"\\\\.\\C:\\Users\\player\\AppData\\Local\\KojimaProductions\\DeathStrandingDC\\1\\x", root, scratch, &out) &&
              out == L"\\\\?\\" + scratch + L"\\DeathStrandingDC\\1\\x",
          "a \\\\.\\ device path maps too", te::Narrow(out));
    Check(sv::Map(L"C:\\Users\\player\\AppData\\Local\\KojimaProductions.\\DeathStrandingDC\\1\\x", root, scratch, &out) &&
              out == scratch + L"\\DeathStrandingDC\\1\\x" &&
              sv::Map(L"C:\\Users\\player\\AppData\\Local\\KojimaProductions \\DeathStrandingDC. \\1\\x", root, scratch, &out) &&
              out == scratch + L"\\DeathStrandingDC\\1\\x",
          "trailing dots and spaces of a component (Win32 drops them) do not hide the root", te::Narrow(out));
    Check(sv::Map(root + L":stream", root, scratch, &out, &rel) && out == scratch + L":stream" &&
              sv::Map(root + L"\\a.dat:s", root, scratch, &out) && out == scratch + L"\\a.dat:s",
          "alternate data streams of the root and below map", te::Narrow(out));
    {
        const auto lookup = [](const std::wstring& p, std::wstring* name) {
            if (p == L"C:\\Users\\PLAYER~1") return *name = L"player", true;
            if (p == L"C:\\Users\\player\\AppData\\Local\\KOJIMA~1") return *name = L"KojimaProductions", true;
            return false;
        };
        const std::wstring exp = sv::ExpandShortNames(L"C:\\Users\\PLAYER~1\\AppData\\Local\\KOJIMA~1\\DeathStrandingDC\\x", lookup);
        Check(exp == root + L"\\DeathStrandingDC\\x" && sv::Map(exp, root, scratch, &out),
              "8.3 short names are expanded (component by component) before matching", te::Narrow(exp));
        Check(sv::ExpandShortNames(L"C:\\NOPE~1\\PLAYER~1\\x", lookup) == L"C:\\NOPE~1\\PLAYER~1\\x" &&
                  sv::ExpandShortNames(L"C:\\a\\b", lookup) == L"C:\\a\\b" && sv::ExpandShortNames(L"\\\\srv\\X~1\\a", lookup) == L"\\\\srv\\X~1\\a",
              "short-name expansion stops at a missing component and leaves other paths alone");
    }
    Check(sv::LogPrefix(L"DeathStrandingDC\\12345678\\autosave3\\checkpoint.dat") == L"DeathStrandingDC\\12345678\\autosave3" &&
              sv::LogPrefix(L"DeathStrandingDC\\12345678\\profile\\a\\b\\c.dat") == L"DeathStrandingDC\\12345678\\profile" &&
              sv::LogPrefix(L".st-redirect-probe").empty() && sv::LogPrefix(L"DeathStrandingDC\\x") == L"DeathStrandingDC",
          "log prefix: parent folder, at most 3 levels");
}

bool Put(const std::wstring& p, const std::string& s);
std::string Get(const std::wstring& p);

// The supervisor's save guard: backup, seed, compare, restore.
void SavesGuard(const std::wstring& work) {
    const std::wstring base = work + L"\\savesguard";
    te::RemoveTree(base);
    const std::wstring real = base + L"\\real\\KojimaProductions", run = base + L"\\run", scratch = base + L"\\game\\automation\\saves";
    const std::wstring dc = real + L"\\DeathStrandingDC\\1";
    te::EnsureDir(dc + L"\\profile");
    te::EnsureDir(dc + L"\\autosave9");  // empty folder
    te::EnsureDir(dc + L"\\quicksave0");
    te::EnsureDir(dc + L"\\autosave0");
    te::EnsureDir(run);
    Put(dc + L"\\profile\\profile.dat", "profile");
    Put(dc + L"\\autosave0\\checkpoint.dat", "a0");
    Put(dc + L"\\quicksave0\\checkpoint.dat", "q0");
    Put(dc + L"\\steam_autocloud.vdf", "vdf");
    std::string err;
    Check(te::BackupSaves(real, run, &err), "saves backed up (manifest + verified copy)", err);
    Check(!te::BackupSaves(real, run, &err), "a run folder backs the saves up once");
    std::string before;
    te::ReadFileBytes(run + L"\\saves-before.txt", &before);
    Check(before.find("DeathStrandingDC\\1\\autosave9\\\tdir") != std::string::npos &&
              before.find("DeathStrandingDC\\1\\profile\\profile.dat\t7\t") != std::string::npos,
          "the manifest lists folders (also empty ones) and files with size + sha256");
    Check(te::SeedScratch(run, scratch, &err) && Get(scratch + L"\\DeathStrandingDC\\1\\profile\\profile.dat") == "profile" &&
              te::DirExists(scratch + L"\\DeathStrandingDC\\1\\autosave9") && te::FileExists(scratch + L"\\.st-redirect-probe"),
          "scratch copy seeded (files, empty folders, the redirect probe)", err);
    Check(!te::FileExists(real + L"\\.st-redirect-probe"), "the probe exists only in the scratch copy");
    {  // --seed-saves: another save in the scratch copy only
        const std::wstring seed = base + L"\\seed\\DeathStrandingDC";
        te::EnsureDir(seed + L"\\manualsave4");
        te::EnsureDir(seed + L"\\profile");
        Put(seed + L"\\manualsave4\\checkpoint.dat", "seed-m4");
        Put(seed + L"\\profile\\profile.dat", "seed-profile");
        Put(seed + L"\\notes.txt", "ignored");
        int accounts = 0;
        Check(te::ApplySeedSaves(scratch, base + L"\\seed", &accounts, &err) && accounts == 1, "seed saves applied to the account folder", err);
        const std::wstring sa = scratch + L"\\DeathStrandingDC\\1";
        Check(Get(sa + L"\\manualsave4\\checkpoint.dat") == "seed-m4" && Get(sa + L"\\profile\\profile.dat") == "profile" &&
                  !te::DirExists(sa + L"\\autosave0") && !te::DirExists(sa + L"\\quicksave0") && Get(sa + L"\\steam_autocloud.vdf") == "vdf" &&
                  !te::FileExists(sa + L"\\notes.txt"),
              "seed: slots replaced; the user's profile and other account files kept; non-slot files not copied");
        Check(Get(dc + L"\\autosave0\\checkpoint.dat") == "a0" && Get(dc + L"\\profile\\profile.dat") == "profile",
              "seed: the real saves are untouched");
        Check(!te::ApplySeedSaves(scratch, base + L"\\no-seed", &accounts, &err), "seed: a folder without DeathStrandingDC is refused");
        Check(te::ManifestWithoutProbe(scratch).find(".st-redirect-probe") == std::string::npos, "seed: manifest without the probe");
        // --guest-seed profile-only: the guest's scratch keeps the profile and settings, no slot at all.
        Put(sa + L"\\bindings.cfg", "binds");
        int slots = 0;
        Check(te::StripScratchSlots(scratch, &slots, &err) && slots == 1 && !te::DirExists(sa + L"\\manualsave4") &&
                  Get(sa + L"\\profile\\profile.dat") == "profile" && Get(sa + L"\\bindings.cfg") == "binds" &&
                  Get(sa + L"\\steam_autocloud.vdf") == "vdf",
              "guest seed profile-only: every slot removed, profile and settings kept", err);
        Check(!te::StripScratchSlots(real, &slots, &err) && te::DirExists(dc + L"\\autosave0"),
              "guest seed profile-only: never a folder without the redirect probe (the real tree)");
        te::RemoveTree(scratch);
        Check(te::SeedScratch(run, scratch, &err), "scratch re-seeded from the backup after the seed test", err);
    }
    te::SavesCheck c = te::CheckAndRestoreSaves(run);
    Check(c.ran && c.unchanged && c.ok && Get(run + L"\\saves-restored.txt").rfind("ok\nunchanged", 0) == 0, "untouched saves: unchanged");
    // What a run without the redirect could do:
    Put(dc + L"\\profile\\profile.dat", "changed");
    DeleteFileW((dc + L"\\quicksave0\\checkpoint.dat").c_str());
    RemoveDirectoryW((dc + L"\\quicksave0").c_str());
    te::EnsureDir(dc + L"\\autosave1");
    Put(dc + L"\\autosave1\\checkpoint.dat", "new");
    te::EnsureDir(dc + L"\\autosave2");
    RemoveDirectoryW((dc + L"\\autosave9").c_str());
    c = te::CheckAndRestoreSaves(run);
    std::string notes;
    for (const auto& n : c.notes) notes += n + "; ";
    Check(c.ran && !c.unchanged && c.changes.size() == 7 && c.ok, "changed saves are detected and restored", notes);
    Check(Get(dc + L"\\profile\\profile.dat") == "profile" && Get(dc + L"\\quicksave0\\checkpoint.dat") == "q0" &&
              te::DirExists(dc + L"\\autosave9") && !te::DirExists(dc + L"\\autosave1") && !te::DirExists(dc + L"\\autosave2"),
          "changed/removed files and folders back, new ones gone from the save tree");
    Check(Get(run + L"\\saves-added\\DeathStrandingDC\\1\\autosave1\\checkpoint.dat") == "new", "a new file is moved to saves-added, not deleted");
    Check(te::DiffManifests(before, te::HashManifest(real)).empty() && Get(run + L"\\saves-restored.txt").rfind("ok\nrestored", 0) == 0,
          "after the restore the tree matches the manifest again");
    c = te::CheckAndRestoreSaves(run);
    Check(c.unchanged && c.ok, "a second check finds nothing to do");
    te::SavesCheck none = te::CheckAndRestoreSaves(base + L"\\no-such-run");
    Check(!none.ran && none.ok, "no saves-restore.txt: nothing to check");
    // Steam's cloud log
    const std::string cloud =
        "[2026-11-16 11:32:05] [AppID 1850570]\tSkipping un-modified file KojimaProductions/DeathStrandingDC/1/profile/profile.dat\r\n"
        "[2026-11-16 11:32:05] [AppID 1850570] AutoCloud complete\n"
        "[2026-11-16 11:32:06] [AppID 999] Need to upload file x\n"
        "[2026-11-16 08:04:40] [AppID 1850570] Need to upload file KojimaProductions/DeathStrandingDC/1/profile/profile.dat\n"
        "[2026-11-16 08:04:41] [AppID 1850570] Upload OK for file KojimaProductions/DeathStrandingDC/1/profile/profile.dat\n";
    const auto lines = te::CloudLogLines(cloud, "1850570");
    const auto ups = te::CloudUploads(lines);
    Check(lines.size() == 4 && ups.size() == 2 && lines[0].back() != '\r', "Steam cloud_log: app lines and upload lines");
    // the online gate's lines (docs/world-sync.md): write requests, and the largest dropped total
    const std::string gate_log =
        "[  1.0] [gate] OTGC request (read): getQpidObjects (first of its kind)\r\n"
        "[  2.0] [gate] counts: dropped register 1, drain 0, telemetry 2, upload 0 (total 3); passed register 0\r\n"
        "[  3.0] [gate] OTGC WRITE request: createObject\r\n"
        "[  4.0] [gate] counts: dropped register 4, drain 0, telemetry 2, upload 1 (total 7); passed register 0\n"
        "[  5.0] [world] something (total 99)\n";
    const auto writes = te::GameServerWrites(gate_log);
    Check(writes.size() == 1 && writes[0] == "createObject", "the gate's OTGC WRITE lines");
    Check(te::OnlineBlocked(gate_log) == 7, "the gate's dropped total (the largest of its count lines, [gate] lines only)");
    Check(te::GameServerWrites("[gate] OTGC request (read): x\n").empty() && te::OnlineBlocked("") == 0, "no gate lines");
    // round 36 (M1): a hidden run's "would be sent in real use" line counts as a write (name only); dropped writes are listed
    const std::string m1_log =
        "[ 1.0] [gate] OTGC write built: urn:otgc_set_mission_progress (first of its kind; the send decides)\r\n"
        "[ 2.0] [gate] OTGC WRITE request: urn:otgc_set_mission_progress would be sent in real use (host); dropped: hidden run\r\n"
        "[ 3.0] [gate] dropped OTGC write: urn:otgc_put_ranking_records (failed locally; hidden run)\r\n"
        "[ 4.0] [gate] dropped OTGC write: urn:otgc_put_ranking_records (failed locally; hidden run)\n"
        "[ 5.0] [gate] dropped OTGC write: urn:otgc_send_like (other send path: its task never completes)\n";
    const auto m1_w = te::GameServerWrites(m1_log);
    Check(m1_w.size() == 1 && m1_w[0] == "urn:otgc_set_mission_progress", "M1: a would-send line is a write, name only; built lines are not");
    const auto m1_b = te::GameServerWritesBlocked(m1_log);
    Check(m1_b.size() == 2 && m1_b[0] == "urn:otgc_put_ranking_records x2" && m1_b[1] == "urn:otgc_send_like", "M1: the blocked writes, once each with a count");
    Check(te::GameServerWritesBlocked(gate_log).empty(), "M1: no blocked writes in an old log");
    Check(te::GameServerWritesUnresolved(m1_log).empty(), "M1: a built write seen at a send is resolved");
    const auto m1_u = te::GameServerWritesUnresolved(
        "[ 1.0] [gate] OTGC write built: urn:otgc_road_upload (first of its kind; the send decides)\r\n"
        "[ 1.0] [gate] OTGC write built: urn:otgc_road (first of its kind; the send decides)\r\n"
        "[ 2.0] [gate] dropped OTGC write: urn:otgc_road (failed locally; hidden run)\r\n");
    Check(m1_u.size() == 1 && m1_u[0] == "urn:otgc_road_upload (built, never seen at a send)", "M1: a built write never seen at a send (no prefix match)");
    // M1 G03: the Steam stats guard must be in
    Check(te::StatsGuardState("[ 9.0] [stats] guard ON: ISteamUserStats012 ...\r\n") == "on", "M1: the stats guard's ON line");
    Check(te::StatsGuardState("[ 9.0] [stats] guard OFF: MinHook init failed (the game's ...)\r\n") == "off: MinHook init failed (the game's ...)", "M1: the stats guard's OFF line");
    Check(te::StatsGuardState("[ 9.0] [stats] guard not installed: host (real use)\n") == "not installed: host (real use)", "M1: the stats guard not installed");
    Check(te::StatsGuardState("[ 9.0] [stats] guard armed (block): hooks go in ...\r\n").empty(), "M1: armed only is not in");
    // round 5: the gate must be in for the writes check to mean anything
    Check(te::GateState("[ 1.0] [gate] online gate ON (host, hidden run): ...\r\n") == "on", "the gate's ON line");
    Check(te::GateState("[ 1.0] [world] byte check FAILED: x\r\n[ 1.0] [gate] OFF: this game build differs (x)\r\n") == "off: this game build differs (x)",
          "the gate's OFF line and its reason");
    Check(te::GateState("[ 1.0] [mod] started\n").empty(), "no gate line at all");
    Check(te::GateState("[ 1.0] [mod] this ds.exe build is not supported (functions not found): co-op disabled\n").rfind("inactive", 0) == 0,
          "the mod stopped at start-up: inactive");
    te::RemoveTree(base);
}

bool Put(const std::wstring& p, const std::string& s) { return te::WriteFileAtomic(p, s); }
std::string Get(const std::wstring& p) {
    std::string s;
    return te::ReadFileBytes(p, &s) ? s : std::string("<missing>");
}

void BackupRestore(const std::wstring& work) {
    const std::wstring root = work + L"\\guard";
    te::RemoveTree(root);
    const std::wstring game = root + L"\\game", mod = game + L"\\stranded_together", run = root + L"\\run";
    te::EnsureDir(mod);
    te::EnsureDir(run);
    Put(game + L"\\ds.exe", "exe");
    Put(game + L"\\winhttp.dll", "original dll");
    Put(mod + L"\\session.ini", "role=echo\n");
    Put(mod + L"\\positions.txt", "1 2 3 home\n");
    Put(mod + L"\\stranded_together.log", "old log\n");
    std::string err;
    Check(te::BackupGameFolder(game, run, &err), "backup of a game folder", err);
    Check(!te::BackupGameFolder(game, run, &err), "a run folder is used once (restore.txt kept)");
    // What a hidden run does to the folder:
    Put(game + L"\\winhttp.dll", "our dll");
    Put(mod + L"\\session.ini", "automation=1\n");
    MoveFileExW((mod + L"\\session.ini").c_str(), (mod + L"\\session.last.ini").c_str(), MOVEFILE_REPLACE_EXISTING);
    Put(mod + L"\\stranded_together.log", "new log\n");
    Put(mod + L"\\link-status.json", "{}");
    Put(mod + L"\\something-new.txt", "new");
    Put(game + L"\\error.txt", "crash");
    te::EnsureDir(mod + L"\\automation\\out");
    Put(mod + L"\\automation\\out\\a.png", "png");
    const te::GuardResult r = te::RestoreGameFolder(run);
    std::string notes;
    for (const auto& n : r.notes) notes += n + "; ";
    Check(r.ok, "restore reports success", notes);
    Check(Get(game + L"\\winhttp.dll") == "original dll", "winhttp.dll restored");
    Check(Get(mod + L"\\session.ini") == "role=echo\n", "session.ini restored");
    Check(!te::FileExists(mod + L"\\session.last.ini") && !te::FileExists(mod + L"\\link-status.json"),
          "files that did not exist before are removed");
    Check(Get(mod + L"\\stranded_together.log") == "old log\n" && Get(mod + L"\\positions.txt") == "1 2 3 home\n",
          "log restored, untouched files kept");
    Check(!te::FileExists(game + L"\\error.txt"), "a new error.txt is removed (the supervisor copies it first)");
    Check(!te::DirExists(mod + L"\\automation"), "the automation folder is removed");
    Check(Get(run + L"\\game-new\\something-new.txt") == "new" && !te::FileExists(mod + L"\\something-new.txt"),
          "a new file in stranded_together is moved to <run>\\game-new");
    Check(te::FileExists(run + L"\\restored.txt"), "restored.txt written");
    const te::GuardResult again = te::RestoreGameFolder(run);
    Check(again.ok && Get(game + L"\\winhttp.dll") == "original dll", "restore is idempotent");

    // A folder without stranded_together and without winhttp.dll.
    const std::wstring game2 = root + L"\\game2", run2 = root + L"\\run2";
    te::EnsureDir(game2);
    te::EnsureDir(run2);
    Put(game2 + L"\\ds.exe", "exe");
    err.clear();
    Check(te::BackupGameFolder(game2, run2, &err), "backup of a clean folder", err);
    te::EnsureDir(game2 + L"\\stranded_together\\automation\\in");
    Put(game2 + L"\\winhttp.dll", "our dll");
    Put(game2 + L"\\stranded_together\\session.last.ini", "x");
    Put(game2 + L"\\stranded_together\\stranded_together.log", "x");
    const te::GuardResult r2 = te::RestoreGameFolder(run2);
    Check(r2.ok && !te::FileExists(game2 + L"\\winhttp.dll") && !te::DirExists(game2 + L"\\stranded_together") &&
              te::FileExists(game2 + L"\\ds.exe"),
          "clean folder: our dll and our stranded_together folder removed, ds.exe kept");

    // A tampered manifest never reaches outside the game folder.
    const std::wstring outside = root + L"\\outside.txt", run3 = root + L"\\run3";
    Put(outside, "keep me");
    te::EnsureDir(run3);
    Put(run3 + L"\\restore.txt", "game\t" + te::Narrow(game) + "\nfile\t0\t" + te::Narrow(outside) + "\t-\t-\ntree\t" + te::Narrow(root) + "\n");
    te::RestoreGameFolder(run3);
    Check(Get(outside) == "keep me" && te::DirExists(game), "restore ignores paths outside the game folder");

    // Save manifests
    const std::wstring saves = root + L"\\saves";
    te::EnsureDir(saves + L"\\autosave0");
    Put(saves + L"\\autosave0\\checkpoint.dat", "a");
    Put(saves + L"\\profile.dat", "p");
    const std::string m1 = te::HashManifest(saves);
    Put(saves + L"\\profile.dat", "p2");
    Put(saves + L"\\autosave1.dat", "n");
    DeleteFileW((saves + L"\\autosave0\\checkpoint.dat").c_str());
    const auto diff = te::DiffManifests(m1, te::HashManifest(saves));
    std::string d;
    for (const auto& x : diff) d += x + "; ";
    Check(diff.size() == 3 && d.find("changed profile.dat") != std::string::npos && d.find("added autosave1.dat") != std::string::npos &&
              d.find("removed autosave0\\checkpoint.dat") != std::string::npos,
          "save manifest diff: changed / added / removed", d);
    te::RemoveTree(root);
}

// ------------------------------------------------------------------ e2e
bool DecodePng(const std::wstring& path, std::vector<unsigned char>& bgra, UINT& w, UINT& h) {
    IWICImagingFactory* f = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapSource* conv = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
              SUCCEEDED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
              SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, frame, &conv)) &&
              SUCCEEDED(conv->GetSize(&w, &h));
    if (ok) {
        bgra.resize(static_cast<std::size_t>(w) * h * 4);
        ok = SUCCEEDED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(bgra.size()), bgra.data()));
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    if (f) f->Release();
    return ok;
}

bool CenterIs(const std::wstring& png, int r, int g, int b, std::string* got) {
    std::vector<unsigned char> px;
    UINT w = 0, h = 0;
    if (!DecodePng(png, px, w, h) || !w || !h) {
        *got = "not decodable";
        return false;
    }
    const unsigned char* p = &px[(static_cast<std::size_t>(h / 2) * w + w / 2) * 4];
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%ux%u centre (%d,%d,%d) want (%d,%d,%d)", w, h, p[2], p[1], p[0], r, g, b);
    *got = buf;
    return std::abs(p[2] - r) <= 2 && std::abs(p[1] - g) <= 2 && std::abs(p[0] - b) <= 2;
}

// Starts the fake game without the supervisor, on a private desktop in a kill-on-close job (never on the user's desktop), waits for
// its end and gives its exit code. False: the desktop or the job could not be made.
bool RunOnPrivateDesktop(const std::wstring& game, const wchar_t* what, DWORD wait_ms, DWORD* code) {
    *code = 0;
    wchar_t name[64];
    std::swprintf(name, 64, L"StTestEnv%s_%lu", what, GetCurrentProcessId());
    HDESK desk = CreateDesktopW(name, nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    const bool setup = desk && job && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof(lim));
    if (setup) {
        std::wstring desktop = std::wstring(L"WinSta0\\") + name;
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.lpDesktop = desktop.data();
        PROCESS_INFORMATION pi{};
        std::wstring exe = game + L"\\ds.exe", cmd = L"\"" + exe + L"\"";
        if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, game.c_str(), &si, &pi)) {
            if (AssignProcessToJobObject(job, pi.hProcess)) {
                ResumeThread(pi.hThread);
                if (WaitForSingleObject(pi.hProcess, wait_ms) != WAIT_OBJECT_0) TerminateJobObject(job, 1);
                WaitForSingleObject(pi.hProcess, 5000);
                GetExitCodeProcess(pi.hProcess, code);
            } else {
                TerminateProcess(pi.hProcess, 1);
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    if (job) CloseHandle(job);
    if (desk) CloseDesktop(desk);
    return setup;
}

// automation=1 left behind (an interrupted run) and the game started by something else
// than the supervisor (Steam): the mod must end it in DllMain, before it runs. The fake
// game is started on a private desktop in a kill-on-close job, never on the user's.
void RefusedOutsideSupervisor(const std::wstring& game, const std::wstring& mod) {
    const std::wstring mod_dir = game + L"\\stranded_together";
    Check(CopyFileW(mod.c_str(), (game + L"\\winhttp.dll").c_str(), FALSE) != FALSE, "refusal: mod deployed into the fake game folder");
    te::EnsureDir(mod_dir + L"\\automation\\saves");
    Put(mod_dir + L"\\automation\\saves\\.st-redirect-probe", "probe");  // a seeded scratch copy is there too
    // A stale --seed-saves session.ini (interrupted run): refused before the foreign-saves bypass too.
    Put(mod_dir + L"\\session.ini", "one_shot=1\nautomation=1\nautomation_foreign_saves=1\n");
    SetEnvironmentVariableW(au::saves::kSupervisedEnv, nullptr);
    DWORD code = 0;
    Check(RunOnPrivateDesktop(game, L"Refusal", 15000, &code), "refusal: private desktop and job");
    const std::string refused = Get(mod_dir + L"\\automation\\" + au::saves::kRefusedFile);
    char hex[32];
    std::snprintf(hex, sizeof(hex), "0x%08lX", code);
    Check(code == au::saves::kRefusedExitCode && refused.find("not started by st_testenv_supervisor") != std::string::npos,
          "automation=1 in a ds.exe the supervisor did not start is refused in DllMain", std::string(hex) + " " + refused);
    Check(!te::FileExists(mod_dir + L"\\fakegame.log"), "refusal: the fake game's own code never ran");
    Check(!te::FileExists(mod_dir + L"\\automation\\" + au::saves::kActiveFile),
          "refusal: no redirect and no foreign-saves bypass (stale automation_foreign_saves=1 ignored)");
    te::RemoveTree(mod_dir + L"\\automation");
    DeleteFileW((mod_dir + L"\\session.ini").c_str());
    Put(game + L"\\winhttp.dll", "original winhttp.dll (not a DLL)");
}

// Split screen's player 1 on the real save (split_settings=1; sandbox.hpp Mode::settings_only): the game's own settings.cfg goes to
// the split file, through a read, a temporary name and a rename, and nothing else does: a save written in the same start is the real one.
void SplitSettingsOnly(const std::wstring& game, const std::wstring& mod, const std::wstring& saves) {
    const std::wstring mod_dir = game + L"\\stranded_together", split = mod_dir + L"\\split\\host-settings.cfg", own = game + L"\\settings.cfg";
    Check(CopyFileW(mod.c_str(), (game + L"\\winhttp.dll").c_str(), FALSE) != FALSE, "split settings: mod deployed into the fake game folder");
    te::EnsureDir(mod_dir + L"\\split");
    const std::string ini =
        "one_shot=1\nrole=host\nsplit_player=1\nsplit_rect=0,0,960,540\nsplit_input=kbm\nsplit_settings=1\n";
    SetEnvironmentVariableW(au::saves::kSupervisedEnv, nullptr);
    SetEnvironmentVariableW(L"ST_FAKEGAME_SAVE_ROOT", saves.c_str());
    SetEnvironmentVariableW(L"ST_FAKEGAME_SETTINGS", L"1");
    Put(own, "the player's own settings");
    Put(split, "the split settings");
    Put(mod_dir + L"\\session.ini", ini);
    const std::wstring a1 = saves + L"\\DeathStrandingDC\\1\\autosave1\\checkpoint.dat";
    DWORD code = 1;
    Check(RunOnPrivateDesktop(game, L"Split", 30000, &code) && code == 0, "split settings: the fake game ran and ended by itself", std::to_string(code));
    const std::string fake = Get(mod_dir + L"\\fakegame.log"), log = Get(mod_dir + L"\\stranded_together.log");
    Check(fake.find("settings.cfg read: 'the split settings'") != std::string::npos, "split settings: the game read the split file as its settings.cfg");
    Check(fake.find("settings.cfg read again: 'written by the game'") != std::string::npos && Get(split) == "written by the game",
          "split settings: its write (a temporary name, then a rename) landed in the split file");
    Check(Get(own) == "the player's own settings" && !te::FileExists(own + L"temp"), "split settings: the player's own settings.cfg is untouched, no temporary file next to it");
    Check(Get(a1) == "fake checkpoint" && fake.find("save read profile.dat: 'seed-profile'") != std::string::npos,
          "split settings: the saves are the real ones, read and written where the game asked");
    Check(log.find("saves redirected: no, this game plays the real save") != std::string::npos && log.find("[split] settings: ") != std::string::npos &&
              log.find("saves=redirected") == std::string::npos,
          "split settings: the mod's log says what is redirected and what is not", log.substr(0, 400));
    Check(!te::FileExists(mod_dir + L"\\sandbox-refused.txt") && !te::FileExists(mod_dir + L"\\sandbox-active.txt"),
          "split settings: neither a refusal nor a test-save marker");
    // Without the launcher's file the game must not start: it would open on the player's own fullscreen settings.
    DeleteFileW(split.c_str());
    DeleteFileW((mod_dir + L"\\fakegame.log").c_str());
    Put(mod_dir + L"\\session.ini", ini);
    Check(RunOnPrivateDesktop(game, L"SplitNoFile", 15000, &code) && code == st::sandbox::kRefusedExitCode &&
              Get(mod_dir + L"\\sandbox-refused.txt").find("host-settings.cfg") != std::string::npos && !te::FileExists(mod_dir + L"\\fakegame.log"),
          "split settings: no split file: refused in DllMain with the reason", std::to_string(code));
    Check(Get(own) == "the player's own settings", "split settings: the refusal left the player's settings.cfg as it was");
    SetEnvironmentVariableW(L"ST_FAKEGAME_SETTINGS", nullptr);
    te::RemoveTree(mod_dir + L"\\split");
    DeleteFileW((mod_dir + L"\\sandbox-refused.txt").c_str());
    DeleteFileW((mod_dir + L"\\session.ini").c_str());
    DeleteFileW(own.c_str());
    Put(game + L"\\winhttp.dll", "original winhttp.dll (not a DLL)");
}

int EndToEnd(const std::wstring& supervisor, const std::wstring& fakegame, const std::wstring& mod, const std::wstring& scenario,
             const std::wstring& work_in) {
    if (!te::FindProcesses(L"ds.exe").empty()) {
        std::printf("SKIP  a ds.exe is running: the supervisor refuses to start (by design)\n");
        return 77;
    }
    const std::wstring work = te::FullPath(work_in) + L"\\e2e";
    te::RemoveTree(work);
    const std::wstring game = work + L"\\game", run = work + L"\\run";
    te::EnsureDir(game + L"\\stranded_together");
    Check(CopyFileW(fakegame.c_str(), (game + L"\\ds.exe").c_str(), FALSE) != FALSE, "fake game copied as ds.exe");
    Put(game + L"\\winhttp.dll", "original winhttp.dll (not a DLL)");
    Put(game + L"\\stranded_together\\session.ini", "# original session\nrole=echo\n");
    // A scratch "real" save root: the fake game uses it at start-up like ds.exe's user:
    // device; the mod must redirect all of it into the seeded scratch copy.
    const std::wstring saves = work + L"\\realsaves\\KojimaProductions";
    te::EnsureDir(saves + L"\\DeathStrandingDC\\1\\profile");
    te::EnsureDir(saves + L"\\DeathStrandingDC\\1\\quicksave0");
    Put(saves + L"\\DeathStrandingDC\\1\\profile\\profile.dat", "seed-profile");
    Put(saves + L"\\DeathStrandingDC\\1\\quicksave0\\checkpoint.dat", "q0");
    const std::string saves_before = te::HashManifest(saves);
    // --seed-saves: the supervisor seeds this slot and asks for the foreign-saves bypass; on the
    // fake game the byte check must refuse (no ds.exe code there) and the run go on unpatched.
    const std::wstring seed = work + L"\\seed";
    te::EnsureDir(seed + L"\\DeathStrandingDC\\quicksave0");
    Put(seed + L"\\DeathStrandingDC\\quicksave0\\checkpoint.dat", "seed-q0");
    SetEnvironmentVariableW(L"ST_FAKEGAME_SAVE_ROOT", saves.c_str());  // inherited by the supervisor and the fake game
    std::wstring cmd = L"\"" + supervisor + L"\" --game-dir \"" + game + L"\" --mod \"" + mod + L"\" --scenario \"" + scenario +
                       L"\" --run-dir \"" + run + L"\" --saves \"" + saves + L"\" --seed-saves \"" + seed +
                       L"\" --no-steam-check --timeout-s 150";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const ULONGLONG t0 = GetTickCount64();
    if (!CreateProcessW(supervisor.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, work.c_str(), &si, &pi)) {
        Check(false, "supervisor started", std::to_string(GetLastError()));
        return 1;
    }
    const DWORD waited = WaitForSingleObject(pi.hProcess, 240000);
    DWORD code = 99;
    if (waited != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 99);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::printf("info  supervisor exit %lu after %.1f s; run folder %s\n", code, static_cast<double>(GetTickCount64() - t0) / 1000.0,
                te::Narrow(run).c_str());
    if (code == 2) {  // refused: a game or another hidden run (e.g. another build folder's ctest) is active
        const std::string log = Get(run + L"\\supervisor.log");
        if (log.find("is already running") != std::string::npos || log.find("another st_testenv_supervisor") != std::string::npos) {
            std::printf("SKIP  the supervisor refused to start (another run or a ds.exe is active)\n");
            return 77;
        }
    }
    std::string summary = Get(run + L"\\summary.json");
    Check(code == 0 && summary.find("\"result\":\"pass\"") != std::string::npos, "supervisor run passed",
          summary.substr(0, 300));
    Check(summary.find("\"violation\":false") != std::string::npos, "no window on the user's desktop, input desktop unchanged");
    std::string got;
    Check(CenterIs(run + L"\\automation\\fake-01-before.png", 26, 77, 102, &got), "screenshot before A: the fake game's colour 0", got);
    Check(CenterIs(run + L"\\automation\\fake-02-after-a.png", 204, 51, 26, &got), "screenshot after virtual A: colour 1", got);
    std::vector<unsigned char> px;
    UINT w = 0, h = 0;
    Check(DecodePng(run + L"\\automation\\fake-03-menu.png", px, w, h) && w == 960 && h == 540, "screenshot with the debug menu open");
    const std::string fake = Get(run + L"\\game-new\\fakegame.log");
    Check(fake.find("A pressed") != std::string::npos, "the virtual pad reached the game's own XInputGetState call");
    Check(fake.find("self-deactivation before the first frame: app active=0") != std::string::npos &&
              fake.find("WM_ACTIVATEAPP wParam=1: app active=1") != std::string::npos,
          "the mod posted WM_ACTIVATEAPP(TRUE) to the hidden window (ds.exe ignores pads while not active)");
    Check(fake.find("self-deactivation at frame 60: app active=1") != std::string::npos,
          "a later WM_ACTIVATEAPP(FALSE) reached the game as TRUE");
    Check(fake.find("left stick up (ly=32767") != std::string::npos, "the virtual pad's left stick reached the game");
    Check(fake.find("XInputSetState(0, motors off) -> 0") != std::string::npos, "XInputSetState for the virtual pad answers success");
    Check(fake.find("GetForegroundWindow()==window: yes") != std::string::npos, "GetForegroundWindow answers the hidden game window");
    Check(fake.find("WM_CLOSE: exiting") != std::string::npos, "quit closed the game through WM_CLOSE");
    const std::string modlog = Get(run + L"\\game\\stranded_together.log");
    Check(modlog.find("[auto] channel ready") != std::string::npos && modlog.find("AUTOMATION") != std::string::npos,
          "mod log: automation channel and overlay automation mode");
    Check(modlog.find("XInputSetState(0) vibration 0/0 kept from the real pads") != std::string::npos,
          "the game's XInputSetState was answered by the mod (rumble never reaches a real pad)");
    Check(Get(game + L"\\winhttp.dll") == "original winhttp.dll (not a DLL)", "winhttp.dll restored after the run");
    Check(Get(game + L"\\stranded_together\\session.ini") == "# original session\nrole=echo\n" &&
              !te::FileExists(game + L"\\stranded_together\\session.last.ini") && !te::DirExists(game + L"\\stranded_together\\automation"),
          "session.ini restored, session.last.ini and automation removed");
    Check(te::FindProcesses(L"ds.exe").empty(), "no ds.exe left running");
    // saves
    Check(summary.find("\"saves_redirected\":true") != std::string::npos && summary.find("\"saves_unchanged\":true") != std::string::npos,
          "summary: saves redirected (confirmed before the steps) and unchanged");
    Check(modlog.find("[auto] saves=redirected") != std::string::npos &&
              modlog.find("[auto] saves: write DeathStrandingDC\\1\\autosave0 -> scratch") != std::string::npos,
          "mod log: saves=redirected and one line per redirected place");
    Check(fake.find("save read profile.dat: 'seed-profile'") != std::string::npos &&
              fake.find("save read with '/' separators: 'seed-profile'") != std::string::npos,
          "the game read the seeded profile through the redirect");
    Check(fake.find("save exercise: 12/12 ok") != std::string::npos, "every save operation of the fake game succeeded (in the scratch copy)");
    {
        const std::wstring a0 = run + L"\\saves-scratch-changed\\DeathStrandingDC\\1\\autosave0\\";
        Check(Get(a0 + L"device.dat") == "d" && Get(a0 + L"trailing-dot.dat") == "t" && Get(a0 + L"relative.dat") == "r" &&
                  Get(a0 + L"short.dat") == "s",
              "\\\\.\\, trailing-dot, relative and 8.3 spellings of the save folder were redirected too");
    }
    Check(te::HashManifest(saves) == saves_before && !te::FileExists(saves + L"\\.st-redirect-probe"),
          "the 'real' save tree is byte for byte unchanged");
    Check(Get(run + L"\\saves-scratch-changed\\DeathStrandingDC\\1\\autosave0\\checkpoint.dat") == "fake checkpoint" &&
              Get(run + L"\\saves-scratch-changed\\DeathStrandingDC\\1\\autosave1\\checkpoint.dat") == "fake checkpoint" &&
              Get(run + L"\\saves-scratch-changed\\DeathStrandingDC\\1\\manual.dat") == "m",
          "the writes landed in the scratch copy (collected to saves-scratch-changed)");
    Check(summary.find("removed DeathStrandingDC\\\\1\\\\quicksave0\\\\checkpoint.dat") != std::string::npos,
          "the delete hit the scratch copy (scratch_changes)");
    Check(Get(run + L"\\game\\saves-redirect.txt").rfind("saves=redirected", 0) == 0, "DllMain marker collected");
    Check(summary.find("\"foreign_saves\":true") != std::string::npos &&
              summary.find("[auto] foreign saves: NOT bypassed (nothing patched)") != std::string::npos &&
              modlog.find("check bypassed") == std::string::npos &&
              Get(run + L"\\game\\saves-redirect.txt").find("foreign_saves=refused\n") != std::string::npos,
          "--seed-saves: automation_foreign_saves=1 sent; the byte check refused on a non-ds.exe image (nothing patched)");
    Check(Get(game + L"\\stranded_together\\session.ini").find("foreign") == std::string::npos, "restored session.ini has no foreign-saves key");
    RefusedOutsideSupervisor(game, mod);
    SplitSettingsOnly(game, mod, saves);  // last: it writes the scratch "real" saves on purpose
    return g_fail ? 1 : 0;
}

}  // namespace

// Test saves and two games on one PC (native/mod/sandbox.hpp, docs/sandbox-and-local-test.md).
void SandboxRules() {
    namespace sb = st::sandbox;
    Check(sb::ValidSandboxName("test") && sb::ValidSandboxName("local-guest") && sb::ValidSandboxName("testenv-1234") &&
              !sb::ValidSandboxName("") && !sb::ValidSandboxName("..") && !sb::ValidSandboxName("a\\b") && !sb::ValidSandboxName("a/b") &&
              !sb::ValidSandboxName(std::string(41, 'a')),
          "sandbox names: letters, digits, '_' and '-' only (never a path)");
    std::wstring rel;
    Check(sb::ValidInstanceDir(L"instances\\guest", &rel) && rel == L"instances\\guest" && sb::ValidInstanceDir(L"automation/guest", &rel) &&
              rel == L"automation\\guest" && !sb::ValidInstanceDir(L"..\\x") && !sb::ValidInstanceDir(L"\\abs") && !sb::ValidInstanceDir(L"C:\\x") &&
              !sb::ValidInstanceDir(L"a\\\\b") && !sb::ValidInstanceDir(L"a\\b\\c\\d") && !sb::ValidInstanceDir(L""),
          "ST_INSTANCE_DIR: 1..3 plain components below stranded_together");
    bool used = true;
    Check(sb::ModDirFor(L"C:\\G", L"", &used) == L"C:\\G\\stranded_together" && !used &&
              sb::ModDirFor(L"C:\\G", L"instances\\host", &used) == L"C:\\G\\stranded_together\\instances\\host" && used &&
              sb::ModDirFor(L"C:\\G", L"..\\..\\Windows", &used) == L"C:\\G\\stranded_together" && !used,
          "the instance mod folder (an invalid ST_INSTANCE_DIR falls back to the default)");
    Check(sb::RenamedMutex("DeathStrandingDCAppMutex") == "DeathStrandingDCAppMutex-StrandedTogether-2" &&
              sb::RenamedMutex("Local\\DeathStrandingDCAppMutex") == "Local\\DeathStrandingDCAppMutex-StrandedTogether-2" &&
              sb::RenamedMutex("DeathStrandingDCAppMutex2").empty() && sb::RenamedMutex("Other").empty() && sb::RenamedMutex(nullptr).empty() &&
              sb::RenamedMutexW(L"DeathStrandingDCAppMutex") == L"DeathStrandingDCAppMutex-StrandedTogether-2",
          "second instance: only ds.exe's single-instance mutex is renamed");
    Check(sb::RenamedMutex("DeathStrandingDCAppMutex", 3) == "DeathStrandingDCAppMutex-StrandedTogether-3" &&
              sb::RenamedMutexW(L"Global\\DeathStrandingDCAppMutex", 3) == L"Global\\DeathStrandingDCAppMutex-StrandedTogether-3" &&
              sb::RenamedMutex("DeathStrandingDCAppMutex", 7) == "DeathStrandingDCAppMutex-StrandedTogether-2" && sb::ClampInstance(0) == 2,
          "more than two players: the third game (instance_number=3) has a mutex name of its own; anything else is instance 2");
    sb::Request r;
    Check(sb::Decide(r) == sb::Mode::none, "no keys: nothing installed (every normal launch)");
    r.sandbox = "test";
    Check(sb::Decide(r) == sb::Mode::sandbox, "sandbox_saves=test: the visible-play redirect");
    r.automation = true;
    Check(sb::Decide(r) == sb::Mode::automation, "automation=1 wins (hidden runs keep their own rules)");
    r = sb::Request{};
    r.sandbox = "..\\real";
    Check(sb::Decide(r) == sb::Mode::refuse_bad_name, "a sandbox name that is a path: refused");
    for (int k = 0; k < 3; ++k) {
        r = sb::Request{};
        (k == 0 ? r.second_instance : k == 1 ? r.appdir_settings : r.sandbox_foreign) = true;
        Check(sb::Decide(r) == sb::Mode::refuse_orphan, "second_instance / appdir_settings / sandbox_foreign_saves without a redirect: refused");
    }
    r = sb::Request{};
    r.instance_env = true;
    Check(sb::Decide(r) == sb::Mode::refuse_instance, "ST_INSTANCE_DIR without a test save / hidden run: refused (never the real saves)");
    r.sandbox = "local-guest";
    Check(sb::Decide(r) == sb::Mode::sandbox, "ST_INSTANCE_DIR with sandbox_saves: the local test's redirect");
    r = sb::Request{};
    r.instance_env = true;
    r.automation = true;
    Check(sb::Decide(r) == sb::Mode::automation, "ST_INSTANCE_DIR with automation=1: a hidden two-game run's guest");
    // The guest never has a save (role=guest, whatever host_save says): only on a redirect, never on the real saves.
    r = sb::Request{};
    r.guest = true;
    Check(sb::Decide(r) == sb::Mode::refuse_host_save, "role=guest without a redirect: refused (exit 0x53540006)");
    r.sandbox = sb::kCoopGuestSandbox;
    Check(sb::Decide(r) == sb::Mode::sandbox, "role=guest with sandbox_saves=coop-guest: the redirect");
    r.sandbox = "local-guest";
    Check(sb::Decide(r) == sb::Mode::sandbox, "role=guest host_save=0 on the local test's redirect: allowed (the old mode)");
    r.sandbox.clear();
    r.automation = true;
    Check(sb::Decide(r) == sb::Mode::automation, "role=guest in a hidden run: the automation redirect");
    r = sb::Request{};
    r.guest = true;
    r.sandbox = "..\\x";
    Check(sb::Decide(r) == sb::Mode::refuse_bad_name, "role=guest with a bad sandbox name: refused");
    r = sb::Request{};
    r.guest = true;
    r.instance_env = true;
    r.second_instance = true;
    Check(sb::Decide(r) == sb::Mode::refuse_host_save, "a guest's refusal comes first (one reason)");
    r = sb::Request{};
    r.guest = true;
    r.appdir_settings = true;
    Check(sb::Decide(r) == sb::Mode::refuse_host_save, "role=guest host_save=0 with appdir_settings but no redirect: refused as a guest");
    // Split screen's player 1 on the real save: only a plain host; every redirect wins and every refusal stays a refusal.
    r = sb::Request{};
    r.host = r.split_settings = true;
    Check(sb::Decide(r) == sb::Mode::settings_only, "role=host split_settings=1: the graphics file alone");
    r.sandbox = "local-host";
    Check(sb::Decide(r) == sb::Mode::sandbox, "split_settings with a test save: the test save's redirect (it has settings.cfg already)");
    r.sandbox.clear();
    r.automation = true;
    Check(sb::Decide(r) == sb::Mode::automation, "split_settings in a hidden run: the hidden run's redirect");
    r = sb::Request{};
    r.split_settings = true;
    Check(sb::Decide(r) == sb::Mode::none, "split_settings without role=host: nothing");
    r.guest = true;
    Check(sb::Decide(r) == sb::Mode::refuse_host_save, "split_settings never lets a guest on the real saves");
    r = sb::Request{};
    r.host = r.split_settings = r.second_instance = true;
    Check(sb::Decide(r) == sb::Mode::refuse_orphan, "split_settings never lets a second game on the real saves");
    r = sb::Request{};
    r.host = r.split_settings = r.instance_env = true;
    Check(sb::Decide(r) == sb::Mode::refuse_instance, "split_settings with an instance folder: refused");
    r = sb::Request{};
    r.host = r.split_settings = r.appdir_settings = true;
    Check(sb::Decide(r) == sb::Mode::refuse_orphan, "split_settings with appdir_settings but no redirect: refused");
    // A guest ini without host_save is a host-held save guest; the host's default stays off; an explicit key wins.
    Check(sb::EffectiveHostSave(true, false, false) && !sb::EffectiveHostSave(false, false, false),
          "host_save absent: on for role=guest, off for every other role");
    Check(!sb::EffectiveHostSave(true, true, false) && sb::EffectiveHostSave(true, true, true) && sb::EffectiveHostSave(false, true, true) &&
              !sb::EffectiveHostSave(false, true, false),
          "host_save present: the ini's value for every role");
    // The guest's own game saves are refused only on a host-held save guest with guest_save_refuse on.
    Check(sb::GuestSaveRefused(true, true, true), "host-save guest, guest_save_refuse=1: the game's saves refused");
    Check(!sb::GuestSaveRefused(true, true, false) && !sb::GuestSaveRefused(true, false, true) && !sb::GuestSaveRefused(false, true, true) &&
              !sb::GuestSaveRefused(false, false, true),
          "guest_save_refuse=0, a host_save=0 guest, a host or a solo game: the game saves as before");
    Check(sb::SandboxForeignAllowed(true, true) && !sb::SandboxForeignAllowed(true, false) && !sb::SandboxForeignAllowed(false, true),
          "test-save foreign-save bypass: only requested and after the redirect self-test");
    Check(sb::ParseLocalInput("host") == sb::LocalInput::host && sb::ParseLocalInput("guest") == sb::LocalInput::guest &&
              sb::ParseLocalInput("host_pad") == sb::LocalInput::host_pad && sb::ParseLocalInput("x") == sb::LocalInput::off,
          "local_input values");
    const std::string merged = sb::MergeGameSettings("\"GameDifficulty\" \"4\"\r\n\"WindowMode\" \"0\"\r\n", "\"WindowMode\" \"1\"\r\n\"GraphicQuality\" \"0\"\r\n");
    Check(merged == "\"GameDifficulty\" \"4\"\r\n\"WindowMode\" \"1\"\r\n\"GraphicQuality\" \"0\"\r\n", "game_settings.cfg merge: replace + append, CRLF kept", merged);
    {
        const std::string low = sb::LowGraphicsSettingsCfg();
        bool lines_ok = !low.empty();
        std::size_t at = 0;
        while (lines_ok && at < low.size()) {
            const std::size_t nl = low.find("\r\n", at);
            const std::string line = low.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            lines_ok = std::count(line.begin(), line.end(), '"') == 4 && line.front() == '"' && line.back() == '"';
            at = nl == std::string::npos ? low.size() : nl + 2;
        }
        Check(lines_ok, "the low graphics settings.cfg text is \"key\" \"value\" lines (the game's own format)");
        // "graphics low <fps>" replaces these two lines (supervisor.cpp)
        Check(low.find("\"fps\" \"30\"") != std::string::npos && low.find("\"limit_fps\" \"30\"") != std::string::npos,
              "the low preset carries the fps / limit_fps lines graphics low <fps> replaces");
        te::Scenario g;
        std::string gerr;
        Check(te::ParseScenario("role host\ngraphics low 120\nquit\n", &g, &gerr) && g.low_graphics && g.low_graphics_fps == 120, "graphics low 120", gerr);
        Check(te::ParseScenario("role host\ngraphics low\nquit\n", &g, &gerr) && g.low_graphics_fps == 30, "graphics low: 30 fps", gerr);
        Check(!g.low_graphics_fps_set, "graphics low: no rate named");
        Check(te::ParseScenario("role host\ngraphics low 60\nquit\n", &g, &gerr) && g.low_graphics_fps_set && g.low_graphics_fps == 60, "graphics low 60: named", gerr);
        // v0.23: launcherini runs take the launcher's Local test rate from its host.ini frame_cap (0 / none = its maximum)
        Check(te::LauncherIniGameFps("role=host\r\nframe_cap=60\r\n") == 60 && te::LauncherIniGameFps("role=host\nframe_cap=120\n") == 120 &&
                  te::LauncherIniGameFps("role=host\n") == 240 && te::LauncherIniGameFps("frame_cap=0\n") == 240 && te::LauncherIniGameFps("frame_cap=30\n") == 30,
              "launcherini: the launcher's frame rate");
        Check(st::sandbox::LowGraphicsSettingsCfgAt(60).find("\"fps\" \"60\"\r\n\"limit_fps\" \"60\"\r\n") != std::string::npos &&
                  st::sandbox::LowGraphicsSettingsCfgAt(60).size() == std::string(st::sandbox::LowGraphicsSettingsCfg()).size(),
              "LowGraphicsSettingsCfgAt: only the two rate lines change");
        Check(!te::ParseScenario("role host\ngraphics low 20\nquit\n", &g, &gerr) && !te::ParseScenario("role host\ngraphics low 12x\nquit\n", &g, &gerr),
              "graphics low <fps>: 30..240 digits only");
    }

    // the two-game session.ini files
    te::SessionOptions o;
    o.role = "host";
    o.appdir_settings = true;
    o.frame_cap = 30;
    o.local_window = "left";
    const std::string host = te::SessionIniText(o);
    o.role = "guest";
    o.port_local = 27556;
    o.port_peer = 27555;
    o.second_instance = true;
    o.local_window = "right";
    const std::string guest = te::SessionIniText(o);
    Check(host.find("role=host\n") != std::string::npos && host.find("udp_port_local=27555\n") != std::string::npos &&
              host.find("second_instance") == std::string::npos && host.find("frame_cap=30\n") != std::string::npos &&
              host.find("appdir_settings=1\n") != std::string::npos && host.find("local_window=left\n") != std::string::npos,
          "two-game run: the host's session.ini");
    Check(guest.find("role=guest\n") != std::string::npos && guest.find("udp_port_local=27556\nudp_port_peer=27555\n") != std::string::npos &&
              guest.find("second_instance=1\n") != std::string::npos && guest.find("automation=1\n") != std::string::npos,
          "two-game run: the guest's session.ini");
    // Round 33: a guest ini without host_save is a host-held save guest in the mod; a hidden run's guest keeps the old default
    // (host_save=0 written) unless the scenario sets host_save; the host's file never gets the line.
    Check(guest.find("\nhost_save=0\n") != std::string::npos && host.find("host_save") == std::string::npos,
          "two-game run: the guest's file says host_save=0 (the old default), the host's has no host_save line");
    o.extra = {"host_save=1", "partner_body=real"};
    const std::string hs_guest = te::SessionIniText(o);
    Check(hs_guest.find("host_save=0") == std::string::npos && hs_guest.find("\nhost_save=1\n") != std::string::npos,
          "two-game run: a scenario's host_save=1 on the guest is the only host_save line");
    o.extra.clear();
    Check(te::GuestNeedsHostSaveDefault("guest", {}) && te::GuestNeedsHostSaveDefault("guest", {"partner_body=real", "host_saves=1"}) &&
              !te::GuestNeedsHostSaveDefault("guest", {" host_save = 0"}) && !te::GuestNeedsHostSaveDefault("host", {}) &&
              !te::GuestNeedsHostSaveDefault("solo", {}),
          "the hidden guest's host_save default: only role guest, only without a host_save line");
    Check(te::ScenarioIniKeyAllowed("guest_save_refuse"), "scenario ini: guest_save_refuse allowed (the ride-save tests' guest saves)");
    Check(host.rfind("# Generated by Stranded Together", 0) != 0, "testenv files never carry the launcher's header (an open launcher would delete them)");
    const std::string sbs = te::SandboxSessionIniText("testenv-1", true);
    Check(sbs.find("sandbox_saves=testenv-1\n") != std::string::npos && sbs.find("sandbox_foreign_saves=1\n") != std::string::npos &&
              sbs.find("automation") == std::string::npos,
          "--sandbox-session: the launcher-style test-save session.ini (no automation=1)");

    // scenarios: @guest / @both need role host
    te::Scenario sc;
    std::string err;
    Check(te::ParseScenario("role host\ngraphics low\n@guest pad A 100\n@both screenshot x\n?@guest waitlog 5 abc\nquit\n", &sc, &err) &&
              sc.steps.size() == 4 && sc.steps[0].target == 1 && sc.steps[1].target == 2 && sc.steps[2].target == 1 && sc.steps[2].optional &&
              sc.steps[3].target == 0 && sc.low_graphics,
          "scenario: @guest / @both steps", err);
    Check(!te::ParseScenario("role solo\n@guest pad A 100\n", &sc, &err), "scenario: @guest without role host is refused");
    Check(!te::ParseScenario("role host\n@both waitlog 5 x\n", &sc, &err), "scenario: @both only for mod commands and waitready");
    Check(!te::ParseScenario("role host\n@guest @guest quit\n", &sc, &err), "scenario: one @ prefix per step");
    // guest unredirected (guest-refuse-unredirected): role host only, no @guest step / ini, the guest's file has no redirect
    Check(te::ParseScenario("role host\nguest unredirected\nini host_save=1\nwaitready 5\nquit\n", &sc, &err) && sc.guest_unredirected,
          "scenario: guest unredirected", err);
    Check(!te::ParseScenario("role solo\nguest unredirected\nquit\n", &sc, &err), "scenario: guest unredirected needs role host");
    Check(!te::ParseScenario("role host\nguest unredirected\n@guest pad A 100\nquit\n", &sc, &err), "scenario: guest unredirected refuses @guest steps");
    Check(!te::ParseScenario("role host\nguest unredirected\n@guest ini name=x\nquit\n", &sc, &err), "scenario: guest unredirected refuses @guest ini");
    Check(!te::ParseScenario("role host\n?guest unredirected\nquit\n", &sc, &err), "scenario: guest unredirected cannot be optional");
    Check(te::ScenarioIniKeyAllowed("host_save") && te::ScenarioIniKeyAllowed("coop_test_build") && !te::ScenarioIniKeyAllowed("sandbox_saves"),
          "scenario ini: host_save and coop_test_build allowed, sandbox_saves not");
    Check(te::ScenarioIniKeyAllowed("cutscene_pause_sync") && te::ScenarioIniKeyAllowed("cutscene_guest_skip") &&
              te::ScenarioIniKeyAllowed("cutscene_sync") && te::ScenarioIniKeyAllowed("cutscene_hold") && te::ScenarioIniKeyAllowed("cutscene_hold_max_s") && !te::ScenarioIniKeyAllowed("cutscene"),
          "scenario ini: the round 32 cutscene keys");
    Check(te::ScenarioIniKeyAllowed("story_follow") && te::ScenarioIniKeyAllowed("story_follow_wait_s") &&
              te::ScenarioIniKeyAllowed("story_guest_lock") && te::ScenarioIniKeyAllowed("story_warn") && !te::ScenarioIniKeyAllowed("story"),
          "scenario ini: the round 32 D story follow keys");
    Check(te::ScenarioIniKeyAllowed("story_follow_quicksave") && !te::ScenarioIniKeyAllowed("story_follow_quick"),
          "scenario ini: story_follow_quicksave allowed (round 39 G42, the host's follow save)");
    Check(te::ScenarioIniKeyAllowed("section_follow") && te::ScenarioIniKeyAllowed("section_hold") && !te::ScenarioIniKeyAllowed("section"),
          "scenario ini: the round 32 E section keys");
    Check(te::ScenarioIniKeyAllowed("section_follow_area"), "scenario ini: section_follow_area allowed (round 33 S2 area follow)");
    Check(te::ScenarioIniKeyAllowed("cut_follow"), "scenario ini: cut_follow allowed (round 33 S3 cut follow)");
    Check(te::ScenarioIniKeyAllowed("fun_tether") && te::ScenarioIniKeyAllowed("fun_moon_gravity") && te::ScenarioIniKeyAllowed("fun_expected") &&
              te::LauncherIniOverrideAllowed("fun_tether_length") && te::LauncherIniOverrideAllowed("fun_dev_tune") && !te::ScenarioIniKeyAllowed("fun_hey") &&
              !te::LauncherIniOverrideAllowed("fun_"),
          "scenario ini: the Fun modes' keys, as fun_table.cpp has them");
    Check(te::ScenarioIniKeyAllowed("split_player") && te::LauncherIniOverrideAllowed("split_rect") && !te::LauncherIniOverrideAllowed("split_settings"),
          "scenario ini: split screen's keys, but split_settings (it redirects the real save's settings.cfg)");
    Check(te::ScenarioIniKeyAllowed("cut_pull") && te::ScenarioIniKeyAllowed("cut_pull_fire_s") && te::ScenarioIniKeyAllowed("cut_pull_lead_m") &&
              te::ScenarioIniKeyAllowed("cut_pull_max_m") && te::ScenarioIniKeyAllowed("cut_follow_stream_s") && te::LauncherIniOverrideAllowed("cut_pull") &&
              te::LauncherIniOverrideAllowed("cut_pull_fire_s") && te::LauncherIniOverrideAllowed("cut_follow_stream_s") && !te::ScenarioIniKeyAllowed("cut_pull_x"),
          "scenario ini: the issue #2 pull keys allowed, over the launcher ini too");
    Check(te::ScenarioIniKeyAllowed("cut_rows") && te::LauncherIniOverrideAllowed("cut_rows") && !te::ScenarioIniKeyAllowed("cut_row"),
          "scenario ini: cut_rows allowed, over the launcher ini too (issue #2 stage 2)");
    Check(te::ScenarioIniKeyAllowed("cut_pull_kind1") && te::ScenarioIniKeyAllowed("cut_pull_root_ms") && te::LauncherIniOverrideAllowed("cut_pull_kind1") &&
              te::LauncherIniOverrideAllowed("cut_pull_root_ms") && !te::ScenarioIniKeyAllowed("cut_pull_kind"),
          "scenario ini: cut_pull_kind1 and cut_pull_root_ms allowed, over the launcher ini too (issue #2 stage 3)");
    Check(te::ScenarioIniKeyAllowed("cut_active_gate") && te::ScenarioIniKeyAllowed("cut_follow_back") && te::LauncherIniOverrideAllowed("cut_active_gate") &&
              te::LauncherIniOverrideAllowed("cut_follow_back") && !te::ScenarioIniKeyAllowed("cut_active"),
          "scenario ini: cut_active_gate and cut_follow_back allowed, over the launcher ini too (issue #2 r5 stage 2)");
    Check(te::ScenarioIniKeyAllowed("cut_resync") && te::ScenarioIniKeyAllowed("cut_resync_lock_s") && te::ScenarioIniKeyAllowed("cut_resync_stuck_s") &&
              te::ScenarioIniKeyAllowed("cut_resync_all") && te::ScenarioIniKeyAllowed("cut_skip_relay_test") && te::LauncherIniOverrideAllowed("cut_resync") &&
              te::LauncherIniOverrideAllowed("cut_resync_all") && te::LauncherIniOverrideAllowed("cut_skip_relay_test") && !te::ScenarioIniKeyAllowed("cut_resync_x"),
          "scenario ini: the cut resync keys allowed, over the launcher ini too (issue #2 r5 stage 3)");
    Check(te::ScenarioIniKeyAllowed("cut_mirror") && te::ScenarioIniKeyAllowed("cut_mirror_hz") && te::ScenarioIniKeyAllowed("cut_mirror_flags") &&
              te::ScenarioIniKeyAllowed("cut_mirror_int") && te::ScenarioIniKeyAllowed("cut_mirror_success") && te::LauncherIniOverrideAllowed("cut_mirror") &&
              te::LauncherIniOverrideAllowed("cut_mirror_success") && !te::ScenarioIniKeyAllowed("cut_mirror_x"),
          "scenario ini: the fact mirror keys allowed, over the launcher ini too (issue #2 r5 stage 4)");
    Check(te::ScenarioIniKeyAllowed("cut_force") && te::LauncherIniOverrideAllowed("cut_force") && !te::ScenarioIniKeyAllowed("cut_forced"),
          "scenario ini: cut_force allowed, over the launcher ini too (issue #2 r5 stage 5)");
    Check(te::ScenarioIniKeyAllowed("cut_follow_area_s") && te::LauncherIniOverrideAllowed("cut_follow_area_s") && !te::ScenarioIniKeyAllowed("cut_follow_area"),
          "scenario ini: cut_follow_area_s allowed, over the launcher ini too (issue #2 r5 stage 6)");
    Check(te::ScenarioIniKeyAllowed("cut_follow_area_early") && te::LauncherIniOverrideAllowed("cut_follow_area_early"),
          "scenario ini: cut_follow_area_early allowed, over the launcher ini too (r5 review finding 7)");
    Check(te::ScenarioIniKeyAllowed("cut_arm_script") && te::ScenarioIniKeyAllowed("cut_relay_script_s") && te::LauncherIniOverrideAllowed("cut_arm_script") &&
              te::LauncherIniOverrideAllowed("cut_relay_script_s") && !te::ScenarioIniKeyAllowed("cut_arm"),
          "scenario ini: cut_arm_script / cut_relay_script_s allowed, over the launcher ini too (issue #2 r5 stage 7)");
    Check(te::ScenarioIniKeyAllowed("cut_pull_beats") && te::LauncherIniOverrideAllowed("cut_pull_beats") && !te::ScenarioIniKeyAllowed("cut_pull_beat"),
          "scenario ini: cut_pull_beats allowed, over the launcher ini too (issue #2 extra D4)");
    Check(te::ScenarioIniKeyAllowed("cut_arm_beats") && te::LauncherIniOverrideAllowed("cut_arm_beats") && !te::ScenarioIniKeyAllowed("cut_arm_beat"),
          "scenario ini: cut_arm_beats allowed, over the launcher ini too (issue #2 extra D4 review fix)");
    Check(!te::ScenarioIniKeyAllowed("cut_room_together") && !te::ScenarioIniKeyAllowed("cut_room_return") && !te::ScenarioIniKeyAllowed("cut_room_exit"),
          "scenario ini: the removed private room together keys are refused (issue #2 extra D1 removed for issue #27)");
    Check(te::ScenarioIniKeyAllowed("cut_short_s") && te::LauncherIniOverrideAllowed("cut_short_s") && te::ScenarioIniKeyAllowed("move_room_guard") &&
              te::LauncherIniOverrideAllowed("move_room_guard") && te::ScenarioIniKeyAllowed("story_follow_near_m") &&
              te::LauncherIniOverrideAllowed("story_follow_near_m") && te::ScenarioIniKeyAllowed("move_fade") && te::LauncherIniOverrideAllowed("move_fade") &&
              !te::ScenarioIniKeyAllowed("cut_short"),
          "scenario ini: cut_short_s / move_room_guard / story_follow_near_m / move_fade allowed, over the launcher ini too (issue #27)");
    Check(te::ScenarioIniKeyAllowed("cut_room_own") && te::LauncherIniOverrideAllowed("cut_room_own") && te::ScenarioIniKeyAllowed("cut_void_back") &&
              te::LauncherIniOverrideAllowed("cut_void_back") && te::ScenarioIniKeyAllowed("cut_plan_late") && te::LauncherIniOverrideAllowed("cut_plan_late"),
          "scenario ini: cut_room_own / cut_void_back / cut_plan_late allowed, over the launcher ini too (v1.5.3)");
    Check(te::ScenarioIniKeyAllowed("cut_movie_follow") && te::LauncherIniOverrideAllowed("cut_movie_follow") && !te::ScenarioIniKeyAllowed("cut_movie"),
          "scenario ini: cut_movie_follow allowed, over the launcher ini too (issue #2 extra D3)");
    Check(te::ScenarioIniKeyAllowed("story_guest_order_mirror") && te::LauncherIniOverrideAllowed("story_guest_order_mirror") &&
              !te::ScenarioIniKeyAllowed("story_guest_order"),
          "scenario ini: story_guest_order_mirror allowed, over the launcher ini too (issue #2 extra D2)");
    Check(te::LauncherIniOverrideAllowed("story_follow_quicksave") && !te::LauncherIniOverrideAllowed("story_follow"),
          "launcher ini: story_follow_quicksave may be overridden (issue #2 extra D2's run), story_follow not");
    Check(te::LauncherIniOverrideAllowed("friendly_fire") && te::LauncherIniOverrideAllowed("ff_melee") && !te::LauncherIniOverrideAllowed("friendly"),
          "launcher ini: friendly_fire / ff_melee may be overridden (the friendly-fire runs)");
    Check(te::ScenarioIniKeyAllowed("friendly_fire") && te::ScenarioIniKeyAllowed("ff_melee"), "scenario ini: friendly_fire / ff_melee allowed");
    Check(te::ScenarioIniKeyAllowed("cargo_follow") && te::LauncherIniOverrideAllowed("cargo_follow") && !te::ScenarioIniKeyAllowed("cargo_follo"),
          "cargo_follow (GitHub issue #31) is a scenario ini key and a launcher ini test switch");
    Check(te::ScenarioIniKeyAllowed("cargo_spawn") && te::LauncherIniOverrideAllowed("cargo_spawn") && !te::ScenarioIniKeyAllowed("cargo_spaw"),
          "cargo_spawn (the v1.0.6 Local test cargo report) is a scenario ini key and a launcher ini test switch");
    for (const char* k : {"cargo_give", "order_cargo_once", "follow_keep_pack", "follow_skip_order_start"})
        Check(te::ScenarioIniKeyAllowed(k) && te::LauncherIniOverrideAllowed(k), "GitHub issues #36 / #37: the cargo keys are scenario ini keys and launcher ini test switches");
    Check(te::LauncherIniOverrideAllowed("carrier_ride") && te::ScenarioIniKeyAllowed("carrier_ride") && !te::LauncherIniOverrideAllowed("carrier_rid"),
          "carrier_ride may be set on the launcher's files and in a scenario ini (the carrier ride runs)");
    Check(te::LauncherIniOverrideAllowed("carrier_guard") && te::ScenarioIniKeyAllowed("carrier_guard") && te::LauncherIniOverrideAllowed("carrier_copy") &&
              te::ScenarioIniKeyAllowed("carrier_copy") && te::LauncherIniOverrideAllowed("carrier_spares") && te::ScenarioIniKeyAllowed("carrier_spares"),
          "round 50: carrier_guard / carrier_copy / carrier_spares may be set on the launcher's files and in a scenario ini (the carrier runs)");
    for (const char* k : {"delivery_likes_show", "delivery_likes_credit", "lost_take", "deliverable_notice"})
        Check(te::LauncherIniOverrideAllowed(k) && te::ScenarioIniKeyAllowed(k), "round 50: the likes / lost-cargo / prepper keys may be set on the launcher's files and in a scenario ini");
    for (const char* k : {"cargo_drop", "cargo_story_lock", "guest_pack_clean", "cargo_gone_delete"})
        Check(te::LauncherIniOverrideAllowed(k) && te::ScenarioIniKeyAllowed(k), "r15 (B2): the cargo ledger keys may be set on the launcher's files and in a scenario ini");
    Check(!te::ScenarioIniKeyAllowed("cargo_dro") && !te::LauncherIniOverrideAllowed("cargo_story"), "r15 (B2): only the exact cargo ledger keys");
    for (const char* k : {"delivery_group", "delivery_lost", "story_guest_order_mirror"})
        Check(te::LauncherIniOverrideAllowed(k) && te::ScenarioIniKeyAllowed(k), "r15 (B3): the guest delivery keys may be set on the launcher's files and in a scenario ini");
    Check(!te::ScenarioIniKeyAllowed("delivery_grou") && !te::LauncherIniOverrideAllowed("delivery_los"), "r15 (B3): only the exact guest delivery keys");
    Check(te::LauncherIniOverrideAllowed("body_ui_hold") && te::ScenarioIniKeyAllowed("body_ui_hold") && !te::ScenarioIniKeyAllowed("body_ui") &&
              !te::LauncherIniOverrideAllowed("body_ui_hol"),
          "r17 (B1): body_ui_hold (exactly) may be set on the launcher's files and in a scenario ini");
    Check(te::LauncherIniOverrideAllowed("enemy_menu_keep") && te::ScenarioIniKeyAllowed("enemy_menu_keep") && !te::ScenarioIniKeyAllowed("enemy_menu") &&
              !te::LauncherIniOverrideAllowed("enemy_menu_kee"),
          "r17 (B3): enemy_menu_keep (exactly) may be set on the launcher's files and in a scenario ini");
    for (const char* k : {"cut_dead_escape", "cut_dead_test"})
        Check(te::LauncherIniOverrideAllowed(k) && te::ScenarioIniKeyAllowed(k), "r18 (B1): the dead-copy escape keys may be set on the launcher's files and in a scenario ini");
    Check(!te::ScenarioIniKeyAllowed("cut_dead") && !te::LauncherIniOverrideAllowed("cut_dead_tes"), "r18 (B1): only the exact dead-copy escape keys");
    for (const char* k : {"cut_black_lift", "cut_black_test"})
        Check(te::LauncherIniOverrideAllowed(k) && te::ScenarioIniKeyAllowed(k), "r18 (B2c): the black-screen lift keys may be set on the launcher's files and in a scenario ini");
    Check(!te::ScenarioIniKeyAllowed("cut_black") && !te::LauncherIniOverrideAllowed("cut_black_tes"), "r18 (B2c): only the exact black-screen lift keys");
    Check(te::LauncherIniOverrideAllowed("bag_edit_gate") && te::ScenarioIniKeyAllowed("bag_edit_gate"),
          "r19 (B1): bag_edit_gate may be set on the launcher's files and in a scenario ini");
    Check(!te::ScenarioIniKeyAllowed("bag_edit") && !te::LauncherIniOverrideAllowed("bag_edit_gat"), "r19 (B1): only the exact baggage-edit gate key");
    Check(te::LauncherIniOverrideAllowed("cut_stall_rescue") && te::ScenarioIniKeyAllowed("cut_stall_rescue"),
          "r19 (B2): cut_stall_rescue may be set on the launcher's files and in a scenario ini");
    Check(!te::ScenarioIniKeyAllowed("cut_stall") && !te::LauncherIniOverrideAllowed("cut_stall_rescu"), "r19 (B2): only the exact stall rescue key");
    Check(te::LauncherIniOverrideAllowed("sub_stall_show") && te::ScenarioIniKeyAllowed("sub_stall_show"),
          "r19 (B3): sub_stall_show may be set on the launcher's files and in a scenario ini");
    Check(!te::ScenarioIniKeyAllowed("sub_stall") && !te::LauncherIniOverrideAllowed("sub_stall_sho"), "r19 (B3): only the exact subtitle stall key");
    Check(te::LauncherIniOverrideAllowed("cut_follow") && !te::LauncherIniOverrideAllowed("cut_follo"),
          "r19 (B3): cut_follow (exactly) may be set on the launcher's files (two-games-sub-relay-stall: the guest held behind a host cut)");
    for (const char* k : {"sub_lang", "sub_lang_test"})
        Check(te::LauncherIniOverrideAllowed(k) && te::ScenarioIniKeyAllowed(k), "r18 (B3b): the subtitle language keys may be set on the launcher's files and in a scenario ini");
    Check(!te::ScenarioIniKeyAllowed("sub_lan") && !te::LauncherIniOverrideAllowed("sub_lang_tes"), "r18 (B3b): only the exact subtitle language keys");
    for (const char* k : {"perf_log", "perf_alone", "actor_index"})
        Check(te::LauncherIniOverrideAllowed(k) && te::ScenarioIniKeyAllowed(k), "r17 (B2): the cost line / alone gates / actor index keys may be set on the launcher's files and in a scenario ini");
    Check(!te::ScenarioIniKeyAllowed("perf") && !te::LauncherIniOverrideAllowed("actor_inde") && !te::ScenarioIniKeyAllowed("perf_alon"),
          "r17 (B2): only the exact perf keys");
    for (const char* k : {"cargo_hold_keep", "follow_tp_beside"})
        Check(te::LauncherIniOverrideAllowed(k) && te::ScenarioIniKeyAllowed(k), "r16 (B1): the keep / side teleport keys may be set on the launcher's files and in a scenario ini");
    Check(!te::ScenarioIniKeyAllowed("cargo_hold") && !te::LauncherIniOverrideAllowed("follow_tp"), "r16 (B1): only the exact keep / side teleport keys");
    Check(te::LauncherIniOverrideAllowed("cargo_menu_ground") && te::ScenarioIniKeyAllowed("cargo_menu_ground") && !te::ScenarioIniKeyAllowed("cargo_menu") &&
              !te::LauncherIniOverrideAllowed("cargo_menu_groun"),
          "r16 (B2): cargo_menu_ground (exactly) may be set on the launcher's files and in a scenario ini");
    Check(te::LauncherIniOverrideAllowed("cargo_hold_menu") && te::ScenarioIniKeyAllowed("cargo_hold_menu") && !te::ScenarioIniKeyAllowed("cargo_hold_men") &&
              !te::LauncherIniOverrideAllowed("cargo_hold_menus"),
          "r20 (B1): cargo_hold_menu (exactly) may be set on the launcher's files and in a scenario ini");
    for (const char* k : {"bt_damage", "bt_kill_near", "catcher_end"})
        Check(te::LauncherIniOverrideAllowed(k) && te::ScenarioIniKeyAllowed(k), "r20 (B2): the gazer damage keys may be set on the launcher's files and in a scenario ini");
    Check(!te::LauncherIniOverrideAllowed("bt_damag") && !te::ScenarioIniKeyAllowed("bt_kill_nea"), "r20 (B2): exact names only");
    for (const char* k : {"vehicle_cargo_seat", "ride_pass_pack", "ride_cargo_guard", "odradek_scan_watch"})
        Check(te::LauncherIniOverrideAllowed(k) && te::ScenarioIniKeyAllowed(k), "round 50: the vehpack / odradek keys may be set on the launcher's files and in a scenario ini");
    Check(te::ScenarioIniKeyAllowed("cut_relay") && te::LauncherIniOverrideAllowed("cut_relay") && !te::LauncherIniOverrideAllowed("cut_relay_wait"),
          "scenario ini: cut_relay allowed over the launcher ini too (issue #2 extra D4's run)");
    Check(te::ScenarioIniKeyAllowed("mission_watch") && te::ScenarioIniKeyAllowed("mission_hold") && te::LauncherIniOverrideAllowed("mission_hold") &&
              !te::ScenarioIniKeyAllowed("mission"),
          "scenario ini: mission_watch / mission_hold allowed (round 39 G45), over the launcher ini too");
    Check(te::ScenarioIniKeyAllowed("timer_hold") && te::LauncherIniOverrideAllowed("timer_hold") && te::ScenarioIniKeyAllowed("timer_sync") &&
              te::LauncherIniOverrideAllowed("timer_sync"),
          "scenario ini: timer_hold / timer_sync allowed (round 39 G46), over the launcher ini too");
    Check(te::ScenarioIniKeyAllowed("mule_theft") && te::LauncherIniOverrideAllowed("mule_theft") && te::ScenarioIniKeyAllowed("mule_guard") &&
              te::LauncherIniOverrideAllowed("mule_guard") && !te::ScenarioIniKeyAllowed("mule"),
          "scenario ini: mule_theft (opt-in since the round 43 G73 review fix) / mule_guard allowed, over the launcher ini too");
    {
        te::Scenario mt;
        Check(te::ParseScenario("role host\ngraphics low\nlauncherini local-test\nini mule_theft=1\nquit\n", &mt, &err) && mt.ini.size() == 1 &&
                  mt.ini[0] == "mule_theft=1" && mt.guest_ini.empty(),
              "scenario ini: 'ini mule_theft=1' on top of launcherini (both games)", err);
    }
    Check(te::ScenarioIniKeyAllowed("boss_puppet_classes") && te::LauncherIniOverrideAllowed("boss_puppet_classes") &&
              !te::ScenarioIniKeyAllowed("boss_puppet"),
          "scenario ini: boss_puppet_classes allowed (round 35 puppet phase 2), over the launcher ini too");
    Check(te::ScenarioIniKeyAllowed("boss_puppet_hits") && te::LauncherIniOverrideAllowed("boss_puppet_hits"),
          "scenario ini: boss_puppet_hits allowed (round 35 puppet phase 3), over the launcher ini too");
    Check(te::ScenarioIniKeyAllowed("coop_test_title_off") && te::ScenarioIniKeyAllowed("guest_skip_logos"),
          "scenario ini: coop_test_title_off and guest_skip_logos allowed");
    Check(te::ScenarioIniKeyAllowed("guest_title_early") && te::LauncherIniOverrideAllowed("guest_title_early"),
          "guest_title_early (GitHub issue #35) is a scenario ini key and a launcher ini test switch");
    Check(te::ScenarioIniKeyAllowed("enemy_take_know") && te::ScenarioIniKeyAllowed("enemy_take_know_secs") && te::ScenarioIniKeyAllowed("enemy_take_camp") &&
              te::ScenarioIniKeyAllowed("enemy_ticket_return") && te::ScenarioIniKeyAllowed("enemy_single_hold_vehicle") &&
              te::ScenarioIniKeyAllowed("enemy_single_rule") && te::LauncherIniOverrideAllowed("enemy_take_know") && !te::ScenarioIniKeyAllowed("enemy_take"),
          "scenario ini: the round-25 single-take lever keys allowed");
    Check(te::ScenarioIniKeyAllowed("enemy_take_role") && te::ScenarioIniKeyAllowed("enemy_take_face") &&
              te::LauncherIniOverrideAllowed("enemy_take_role") && te::LauncherIniOverrideAllowed("enemy_take_face"),
          "scenario ini: the round-25 e lever keys (R2 role, F1 face) allowed");
    // round 26 (docs/enemy-sync.md 14.19): the round-25 keys default on; a baseline pins them off on top of the launcher's files
    // with plain ini lines (both games) and an arm turns its own key on in the guest (written after, so it wins)
    {
        te::Scenario pin;
        Check(te::ParseScenario("role host\ngraphics low\nlauncherini local-test\nini enemy_take_know=0\nini enemy_take_face=0\nini enemy_m2_probes=0\n"
                                "@guest ini enemy_take_know=2\nquit\n",
                                &pin, &err) &&
                  pin.ini.size() == 3 && pin.ini[0] == "enemy_take_know=0" && pin.guest_ini.size() == 1 && pin.guest_ini[0] == "enemy_take_know=2",
              "scenario ini: round-26 pins of the round-25 keys on top of launcherini, the guest's arm after", err);
        for (const char* k : {"enemy_m2_probes", "enemy_take_know", "enemy_take_know_secs", "enemy_take_camp", "enemy_ticket_return",
                              "enemy_single_hold_vehicle", "enemy_single_rule", "enemy_take_role", "enemy_take_face"})
            Check(te::ScenarioIniKeyAllowed(k) && te::LauncherIniOverrideAllowed(k), "scenario ini: a round-25 key can be pinned (also on top of launcherini)", k);
    }
    Check(te::ScenarioIniKeyAllowed("test_net_latency_ms") && te::ScenarioIniKeyAllowed("test_net_burst"), "scenario ini: the test_net_* impairment allowed");
    for (const char* k : {"test_net_latency_ms", "test_net_jitter_ms", "test_net_loss_permille", "test_net_burst"})
        Check(te::LauncherIniOverrideAllowed(k), "scenario ini: the test_net_* impairment on top of launcherini (round 49 -net scenarios)", k);
    Check(te::ScenarioIniKeyAllowed("held_items") && te::LauncherIniOverrideAllowed("held_items"),
          "scenario ini: held_items allowed (also on top of launcherini)");
    // round 11: the room outfit and the hood keys, in scenarios and on top of the launcher's ini; exo_carrier only in scenarios
    for (const char* k : {"room_outfit", "fragile_hood", "hood_hair"})
        Check(te::ScenarioIniKeyAllowed(k) && te::LauncherIniOverrideAllowed(k), "scenario ini: a round 11 key allowed (also on top of launcherini)", k);
    Check(te::ScenarioIniKeyAllowed("exo_carrier") && !te::LauncherIniOverrideAllowed("exo_carrier"),
          "scenario ini: exo_carrier allowed in scenarios, not on top of launcherini");
    // (my_character / self_character may be: the character choice's picks, below)
    Check(!te::LauncherIniOverrideAllowed("host_save") && !te::LauncherIniOverrideAllowed("partner_body") && !te::LauncherIniOverrideAllowed(""),
          "launcherini: the launcher's own keys are not overridden");
    // launcherini (the launcher's own Local test files): role host, graphics low, no ini lines
    Check(te::ParseScenario("role host\ngraphics low\nlauncherini local-test\nwaitready 5\nquit\n", &sc, &err) && sc.launcher_ini == "local-test",
          "scenario: launcherini local-test", err);
    Check(!te::ParseScenario("role solo\ngraphics low\nlauncherini local-test\nquit\n", &sc, &err), "scenario: launcherini needs role host");
    Check(!te::ParseScenario("role host\ngraphics low\nlauncherini local-test\nini host_save=1\nquit\n", &sc, &err),
          "scenario: launcherini refuses ini lines (the launcher's file exactly)");
    Check(!te::ParseScenario("role host\ngraphics low\nlauncherini local-test\n@guest ini partner_collision=0\nquit\n", &sc, &err),
          "scenario: launcherini refuses @guest ini");
    Check(!te::ParseScenario("role host\nlauncherini local-test\nquit\n", &sc, &err), "scenario: launcherini needs graphics low");
    // more than two players, stage 0: "players 3" (a third game on the launcher's guest2.ini) and "@guest2 <step>"
    Check(te::ParseScenario("role host\ngraphics low\nlauncherini local-test\nplayers 3\n@guest2 waitready 60\n@guest2 waitlog 30 \\[link\\] CONNECTED\nquit\n",
                            &sc, &err) && sc.players == 3 && sc.steps.size() == 3 && sc.steps[0].target == 3 && sc.steps[1].target == 3 &&
              sc.steps[1].kind == te::StepKind::waitlog,
          "scenario: players 3 + @guest2 steps", err);
    Check(te::ParseScenario("role host\ngraphics low\nlauncherini local-test\nquit\n", &sc, &err) && sc.players == 2, "scenario: two players by default");
    Check(!te::ParseScenario("role host\ngraphics low\nlauncherini local-test\n@guest2 waitready 60\nquit\n", &sc, &err),
          "scenario: @guest2 needs players 3");
    Check(!te::ParseScenario("role host\ngraphics low\nplayers 3\nquit\n", &sc, &err), "scenario: players 3 needs launcherini local-test");
    Check(!te::ParseScenario("role solo\nplayers 3\nquit\n", &sc, &err), "scenario: players 3 needs role host");
    Check(!te::ParseScenario("role host\ngraphics low\nlauncherini local-test\nplayers 4\nquit\n", &sc, &err), "scenario: more than three players need fakes");
    // v1.5.0: "players <n>" with "fakes <k>": the last k are st_fakepeer's
    const std::string two = "role host\ngraphics low\nlauncherini local-test\n";
    Check(te::ParseScenario(two + "players 8\nfakes 6 --radius 6 --path walk --name \"A porter\"\nstart story 12\n@fakes waitlog 60 6 of 6\n@fakes @2 hide 5\n@guest snapshot\nquit\n", &sc, &err) &&
              sc.players == 8 && sc.fakes == 6 && sc.RealGames() == 2 && sc.fakes_args.size() == 6 && sc.fakes_args[5] == "A porter",
          "scenario: players 8 with 6 fakes", err);
    Check(sc.steps.size() == 7 && sc.steps[1].target == 2 && sc.steps[2].kind == te::StepKind::fakes_start && sc.steps[2].count == 0 && sc.steps[3].target == 4 &&
              sc.steps[3].kind == te::StepKind::waitlog && sc.steps[3].seconds == 60 && sc.steps[4].kind == te::StepKind::fakes_do && sc.steps[4].count == 2 && sc.steps[4].text == "@2 hide 5",
          "scenario: the fakes start after the start line, and take steps");
    Check(te::ParseScenario(two + "players 8\nfakes 6\nstart\nfakes start 2\nfakes start 4\nfakes stop\nquit\n", &sc, &err) && sc.steps.size() == 6 && sc.steps[2].count == 2 &&
              sc.steps[3].count == 4 && sc.steps[4].kind == te::StepKind::fakes_stop,
          "scenario: fakes in two lots", err);
    Check(te::ParseScenario(two + "players 2\nfakes 1\nstart\nquit\n", &sc, &err) && sc.RealGames() == 1 && sc.steps[0].target == 0 && sc.steps[1].target == 0,
          "scenario: one real game and a fake", err);
    Check(te::ParseScenario(two + "players 5\nfakes 2\n@guest2 waitready 60\nquit\n", &sc, &err) && sc.RealGames() == 3, "scenario: three real games and two fakes", err);
    for (const char* bad : {"players 8\nfakes 4\nquit\n", "players 3\nfakes 3\nquit\n", "players 9\nfakes 7\nquit\n", "fakes 0\nquit\n", "fakes 2\nquit\n", "players 3\nfakes 1\nfakes 1\nquit\n",
                            "players 3\nfakes 1 --what\nquit\n", "players 3\nfakes 1 --secret ABC\nquit\n", "players 3\nfakes 1 --count 2\nquit\n", "players 3\nfakes 1 --name \"a\nquit\n",
                            "players 3\nfakes 1\n@fakes dance\nquit\n", "players 3\nfakes 1\n@fakes quit\nquit\n", "players 3\nfakes 1\nfakes start 2\nquit\n", "players 3\n@fakes leave\nquit\n",
                            "players 3\nfakes start\nquit\n", "players 2\nfakes 1\n@guest snapshot\nquit\n", "players 3\nfakes 1\n@guest2 snapshot\nquit\n", "players 3\nfakes 1\n@fakes waitlog x\nquit\n"})
        Check(!te::ParseScenario(two + bad, &sc, &err), "scenario: a bad fakes / players line refused", bad);
    Check(!te::ParseScenario("role host\ngraphics low\nplayers 3\nfakes 1\nquit\n", &sc, &err), "scenario: fakes need launcherini local-test");
    {   // a held session's steps are checked against the run that is on
        te::Scenario on, more;
        Check(te::ParseScenario(two + "players 4\nfakes 2\nstart\nquit\n", &on, &err), "scenario: a run with two fakes", err);
        Check(te::ParseScenario("@fakes leave\n@guest snapshot\nfakes start 1\n", &more, &err, nullptr, &on) && more.steps.size() == 3 && !more.fakes_line, "held steps: the run's fakes and guest", err);
        Check(!te::ParseScenario("@guest2 snapshot\n", &more, &err, nullptr, &on) && !te::ParseScenario("fakes 1\n@fakes leave\n", &more, &err, nullptr, &on), "held steps: no third game, no new fakes line");
    }
    // round 6 T2: launcherini may add the test switches of Fragile's textures / the v0.23 tint, nothing else
    Check(te::ParseScenario("role host\ngraphics low\nlauncherini local-test\nini fragile_suit_colour=1\n@guest ini textures_send=0\nquit\n", &sc, &err) &&
              sc.ini.size() == 1 && sc.guest_ini.size() == 1,
          "scenario: launcherini takes the textures / tint test switches", err);
    Check(!te::ScenarioIniKeyAllowed("textures_dir") && !te::LauncherIniOverrideAllowed("textures_dir") && !te::LauncherIniOverrideAllowed("host_save"),
          "scenario: textures_dir is the supervisor's alone");
    // the character choice: either game's pick (Sam or Fragile) on the launcher's own files
    Check(te::LauncherIniOverrideAllowed("my_character") && te::LauncherIniOverrideAllowed("self_character") && te::ScenarioIniKeyAllowed("my_character") &&
              te::ScenarioIniKeyAllowed("self_character"),
          "scenario: my_character / self_character allowed in both lists");
    Check(te::ParseScenario("role host\ngraphics low\nlauncherini local-test\n@host ini my_character=fragile_suit\n@host ini self_character=1\n"
                            "@guest ini my_character=sam\nquit\n",
                            &sc, &err) &&
              sc.host_ini.size() == 2 && sc.guest_ini.size() == 1 && sc.guest_ini[0] == "my_character=sam",
          "scenario: launcherini takes a Fragile host and a Sam guest", err);
    Check(te::ScenarioIniKeyAllowed("section_intro_link") && te::LauncherIniOverrideAllowed("section_intro_link"),
          "scenario ini: section_intro_link can be pinned (also on top of launcherini)");
    Check(te::ScenarioIniKeyAllowed("section_rescue") && te::LauncherIniOverrideAllowed("section_rescue"),
          "scenario ini: section_rescue can be pinned (also on top of launcherini)");
    Check(te::ScenarioIniKeyAllowed("down_rejoin") && te::LauncherIniOverrideAllowed("down_rejoin"),
          "scenario ini: down_rejoin can be pinned (also on top of launcherini)");
    for (const char* k : {"boss_end_follow", "down_story_seam"})
        Check(te::ScenarioIniKeyAllowed(k) && te::LauncherIniOverrideAllowed(k), "r24: the boss end and scripted Seam keys can be pinned (also on top of launcherini)");
    Check(te::ScenarioIniKeyAllowed("story_follow_quick_s") && te::LauncherIniOverrideAllowed("story_follow_quick_s"),
          "r25: the quick save fallback can be pinned (also on top of launcherini)");
    Check(!te::ScenarioIniKeyAllowed("boss_end") && !te::LauncherIniOverrideAllowed("down_story_sea"), "r24: only the exact keys");
    {
        te::SessionOptions so2;
        so2.role = "host";
        so2.extra = {"fragile_suit_colour=1", "textures_dir=C:\\runs\\r1\\textures"};
        std::string out;
        Check(te::HiddenIniFromLauncher("# Generated by Stranded Together\nrole=host\ntextures_dir=C:\\Users\\player\\Documents\\T\n", so2, &out, nullptr, &err) &&
                  out.find("textures_dir=C:\\runs\\r1\\textures\n") != std::string::npos && out.find("player") == std::string::npos &&
                  out.find("fragile_suit_colour=1\n") != std::string::npos,
              "launcherini: the run's own textures folder and the scenario's switches appended, the player's folder dropped", err);
    }
    // round 50 (r14): "@guest relaunch": the guest's cold start (only with the @guest prefix, no arguments)
    Check(te::ParseScenario("role host\nstart\n@guest quit\n@guest relaunch\n@guest waitready 120\nquit\n", &sc, &err) &&
              std::count_if(sc.steps.begin(), sc.steps.end(), [](const te::Step& s) { return s.kind == te::StepKind::relaunch && s.target == 1; }) == 1,
          "scenario: @guest relaunch parses (a guest step)", err);
    Check(!te::ParseScenario("role host\nstart\nrelaunch\nquit\n", &sc, &err) && !te::ParseScenario("role host\nstart\n@both relaunch\nquit\n", &sc, &err) &&
              !te::ParseScenario("role host\nstart\n@guest relaunch now\nquit\n", &sc, &err) && !te::ParseScenario("role host\nstart\n@host relaunch\nquit\n", &sc, &err),
          "scenario: relaunch only as '@guest relaunch' without arguments", err);
    // textures: before start = prepared before the games; after = a step
    Check(te::ParseScenario("textures extract\ntextures pattern checker 16 Gold\nstart\ntextures pattern stripes 09 Mustard\nquit\n", &sc, &err) &&
              sc.textures && sc.textures_pre.size() == 2 && sc.textures_pre[1] == "pattern checker 16 Gold" && !sc.steps.empty() &&
              std::any_of(sc.steps.begin(), sc.steps.end(), [](const te::Step& s) { return s.kind == te::StepKind::textures && s.text == "pattern stripes 09 Mustard"; }),
          "scenario: textures extract / pattern (before start: setup; after: a step)", err);
    Check(!te::ParseScenario("textures pattern checker ..\\x\nquit\n", &sc, &err) && !te::ParseScenario("textures pattern plaid 16 Gold\nquit\n", &sc, &err) &&
              !te::ParseScenario("textures pattern checker Gold\nquit\n", &sc, &err) && !te::ParseScenario("textures copy\nquit\n", &sc, &err),
          "scenario: textures refuses other folders, names and commands");
    // round 8: "ao" paints only a suit colour folder's Ambient occlusion picture
    Check(te::ParseScenario("textures extract\ntextures pattern ao 05 Light grey\nquit\n", &sc, &err) && sc.textures_pre.size() == 2 &&
              sc.textures_pre[1] == "pattern ao 05 Light grey" && !te::ParseScenario("textures pattern ao 09 Chiral boots\nquit\n", &sc, &err),
          "scenario: textures pattern ao (a suit colour folder only)", err);
    // round 7: a picture file copied under a name the mod reads (a JPEG named .png), before start or as a step
    Check(te::ParseScenario("textures extract\ntextures copy 16 Gold\\Suit - Colour.png from D:\\pics\\gold (grok).jpg\nstart\n"
                            "textures copy 09 Chiral boots\\Worn\\Boots - Colour.png from C:\\a b\\c.webp\nquit\n",
                            &sc, &err) &&
              sc.textures_pre.size() == 2 && sc.textures_pre[1] == "copy 16 Gold\\Suit - Colour.png from D:\\pics\\gold (grok).jpg" &&
              std::any_of(sc.steps.begin(), sc.steps.end(),
                          [](const te::Step& s) { return s.kind == te::StepKind::textures && s.text == "copy 09 Chiral boots\\Worn\\Boots - Colour.png from C:\\a b\\c.webp"; }),
          "scenario: textures copy <folder>\\<picture> from <file>", err);
    Check(!te::ParseScenario("textures copy 16 Gold\\Suit - Colour.png from pics\\x.jpg\nquit\n", &sc, &err) &&
              !te::ParseScenario("textures copy 16 Gold\\..\\x.png from C:\\x.jpg\nquit\n", &sc, &err) &&
              !te::ParseScenario("textures copy 16 Gold\\notes.png from C:\\x.jpg\nquit\n", &sc, &err) &&
              !te::ParseScenario("textures copy Gold\\Suit - Colour.png from C:\\x.jpg\nquit\n", &sc, &err) &&
              !te::ParseScenario("textures copy 16 Gold\\Suit - Colour.jpg from C:\\x.jpg\nquit\n", &sc, &err) &&
              !te::ParseScenario("textures copy 16 Gold\\Worn\\Suit - Colour.png from C:\\x.jpg\nquit\n", &sc, &err),
          "scenario: textures copy refuses other names, folders and relative sources");
    // round 8: the v0.24 folder and a colour folder's Suit pictures deleted (the ready-made colours)
    Check(te::ParseScenario("textures extract\ntextures v024\nstart\ntextures reset 09 Mustard\nquit\n", &sc, &err) && sc.textures_pre.size() == 2 &&
              sc.textures_pre[1] == "v024" &&
              std::any_of(sc.steps.begin(), sc.steps.end(), [](const te::Step& s) { return s.kind == te::StepKind::textures && s.text == "reset 09 Mustard"; }),
          "scenario: textures v024 / reset <colour folder>", err);
    Check(!te::ParseScenario("textures reset 09 Chiral boots\nquit\n", &sc, &err) && !te::ParseScenario("textures reset ..\\x\nquit\n", &sc, &err) &&
              !te::ParseScenario("textures reset 09 Mustard\\Worn\nquit\n", &sc, &err) && !te::ParseScenario("textures v024 now\nquit\n", &sc, &err),
          "scenario: textures reset refuses boots folders and paths");
    // round 9: a round-8 folder's gold and silver (generator 1), before the start or while the game runs; an extraction
    // while the game runs (the launcher's background extraction finishing after the game started)
    Check(te::ParseScenario("textures extract\ntextures gen1\nstart\ntextures gen1\ntextures extract\nquit\n", &sc, &err) && sc.textures_pre.size() == 2 &&
              sc.textures_pre[1] == "gen1" && sc.textures &&
              std::count_if(sc.steps.begin(), sc.steps.end(), [](const te::Step& s) { return s.kind == te::StepKind::textures; }) == 2 &&
              !te::ParseScenario("textures gen1 now\nquit\n", &sc, &err),
          "scenario: textures gen1 / extract while the game runs", err);
    // round 9 review: the extraction in the background (steps run meanwhile), then waited for; never before the start
    Check(te::ParseScenario("start\ntextures extract-start\nwait 100\ntextures extract-wait\nquit\n", &sc, &err) && sc.textures &&
              sc.textures_pre.empty() &&
              std::count_if(sc.steps.begin(), sc.steps.end(), [](const te::Step& s) { return s.kind == te::StepKind::textures; }) == 2 &&
              !te::ParseScenario("textures extract-start\nstart\nquit\n", &sc, &err) && err.find("after start") != std::string::npos,
          "scenario: textures extract-start / extract-wait", err);
    Check(te::ScenarioIniKeyAllowed("textures_defaults") && te::LauncherIniOverrideAllowed("textures_defaults"), "scenario: textures_defaults is a test switch");
    // a boots folder's Worn / Gold / Silver subfolder (round 6 T3), nothing deeper or elsewhere
    Check(te::ParseScenario("textures extract\ntextures pattern stripes 09 Chiral boots\\Worn\nquit\n", &sc, &err) && sc.textures_pre.size() == 2 &&
              sc.textures_pre[1] == "pattern stripes 09 Chiral boots\\Worn",
          "scenario: textures pattern in a boots folder's Worn subfolder", err);
    Check(!te::ParseScenario("textures pattern checker 16 Gold\\Worn\nquit\n", &sc, &err) &&
              !te::ParseScenario("textures pattern checker 09 Chiral boots\\Other\nquit\n", &sc, &err) &&
              !te::ParseScenario("textures pattern checker 09 Chiral boots\\..\\x\nquit\n", &sc, &err) &&
              !te::ParseScenario("textures pattern checker 09 Chiral boots\\Worn\\x\nquit\n", &sc, &err),
          "scenario: textures refuses other subfolders");
    Check(te::ParseScenario("textures none\nquit\n", &sc, &err) && !sc.textures, "scenario: textures none");
    Check(!te::ParseScenario("role host\ngraphics low\nlauncherini online\nquit\n", &sc, &err), "scenario: launcherini local-test only");
    {
        const std::string launcher =
            "# Generated by Stranded Together. The mod renames it to session.last.ini once read; without this file the game runs unmodded.\n"
            "role=guest\ntransport=udp\nsecret=K7RD3WQ9MP2XVB6TZHN4\nudp_peer=127.0.0.1\nudp_port_local=27556\nudp_port_peer=27555\n"
            "verbose=0\ndebug_menu=1\none_shot=1\nsandbox_saves=local-guest\nsandbox_foreign_saves=1\nappdir_settings=1\nsecond_instance=1\n"
            "host_save=1\nlocal_input=guest\nframe_cap=30\nlocal_window=right\nmy_character=fragile_suit\npartner_body=real\nself_character=1\n";
        te::SessionOptions go;
        go.role = "guest";
        go.foreign_saves = true;
        std::string out, lerr;
        std::vector<std::string> swapped;
        Check(te::HiddenIniFromLauncher(launcher, go, &out, &swapped, &lerr) && swapped.size() == 2, "launcherini: the launcher's guest file", lerr);
        Check(out.rfind("# Generated by Stranded Together", 0) != 0 && out.find("sandbox_saves") == std::string::npos &&
                  out.find("sandbox_foreign_saves") == std::string::npos && out.find("automation=1\n") != std::string::npos &&
                  out.find("automation_foreign_saves=1\n") != std::string::npos && out.find("automation_mute=1\n") != std::string::npos,
              "launcherini: the save location swapped for the run's redirect, the launcher's header gone");
        for (const char* kept : {"role=guest\n", "host_save=1\n", "second_instance=1\n", "appdir_settings=1\n", "local_input=guest\n",
                                 "frame_cap=30\n", "my_character=fragile_suit\n", "self_character=1\n", "verbose=0\n", "secret=K7RD3WQ9MP2XVB6TZHN4\n"})
            Check(out.find(kept) != std::string::npos, "launcherini: the launcher's key is kept", kept);
        go.foreign_saves = false;
        Check(te::HiddenIniFromLauncher(launcher, go, &out, &swapped, &lerr) && out.find("automation_foreign_saves") == std::string::npos,
              "launcherini: automation_foreign_saves only with a seed");
        Check(!te::HiddenIniFromLauncher("role=guest\nhost_save=1\n", go, &out, &swapped, &lerr), "launcherini: not the launcher's file: refused");
        Check(!te::HiddenIniFromLauncher(launcher + "automation=1\n", go, &out, &swapped, &lerr), "launcherini: a file with automation keys: refused");
    }
    const std::string ug = te::UnredirectedGuestIniText(27556, 27555);
    Check(ug.find("role=guest\n") != std::string::npos && ug.find("host_save=1\n") != std::string::npos && ug.find("automation") == std::string::npos &&
              ug.find("sandbox_saves") == std::string::npos && ug.find("udp_port_local=27556\n") != std::string::npos &&
              ug.rfind("# Generated by Stranded Together", 0) != 0,
          "guest unredirected: role=guest host_save=1, no automation or sandbox key");
}

int wmain(int argc, wchar_t** argv) {
    std::wstring scenarios, supervisor, fakegame, mod, scenario, work = L".";
    bool e2e = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        const auto next = [&]() { return i + 1 < argc ? std::wstring(argv[++i]) : std::wstring(); };
        if (a == L"--scenarios") scenarios = next();
        else if (a == L"--e2e") e2e = true;
        else if (a == L"--supervisor") supervisor = next();
        else if (a == L"--fakegame") fakegame = next();
        else if (a == L"--mod") mod = next();
        else if (a == L"--scenario") scenario = next();
        else if (a == L"--work") work = next();
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (e2e) {
        const int rc = EndToEnd(te::FullPath(supervisor), te::FullPath(fakegame), te::FullPath(mod), te::FullPath(scenario), work);
        if (rc == 77) return rc;
        std::printf("%s: %d passed, %d failed\n", g_fail ? "FAILED" : "PASSED", g_pass, g_fail);
        return g_fail ? 1 : 0;
    }
    CommandParser();
    ScenarioParser(scenarios.empty() ? L"" : te::FullPath(scenarios));
    QuickstartGoto();
    SessionIni();
    ForeignSaves();
    SandboxRules();
    SaveRedirectMapping();
    BackupRestore(te::FullPath(work));
    SavesGuard(te::FullPath(work));
    std::printf("%s: %d passed, %d failed\n", g_fail ? "FAILED" : "PASSED", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
