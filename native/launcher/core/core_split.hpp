// Stranded Together launcher core: split screen (two players on this PC), the part without Windows calls: where the two windows
// go and what the two session.ini files say. Tested in tests/launcher_core_tests.cpp.
#pragma once
#include <vector>

namespace st::core {

// One player's window on the virtual desktop, physical pixels.
struct SplitPane {
    int x = 0, y = 0, w = 0, h = 0;
};
struct SplitMonitor {
    int x = 0, y = 0, w = 0, h = 0;
    bool primary = false;
};
// The players' windows on these monitors; empty: no layout fits.
std::vector<SplitPane> SplitPanes(const std::vector<SplitMonitor>& monitors);

// core_split_win.cpp: this PC's monitors.
std::vector<SplitMonitor> SplitMonitors();

}  // namespace st::core
