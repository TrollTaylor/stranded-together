#pragma once
// Stranded Together: what the Split screen tab shows and sets, as plain data (the model fills it, launcher_split_page.cpp draws it).
#include <string>
#include <vector>

namespace st {

// One device a player can use: "kbm", "xinput:0", "ps:1".
struct SplitDevice {
    std::string id, label;
    bool connected = false, active = false;
};
struct SplitView {
    bool running = false;
    std::vector<SplitDevice> devices;
};

}  // namespace st
