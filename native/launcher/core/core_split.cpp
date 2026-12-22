// Split screen without Windows calls (core_split.hpp).
#include "core_split.hpp"

namespace st::core {

std::vector<SplitPane> SplitPanes(const std::vector<SplitMonitor>&) { return {}; }

}  // namespace st::core
