// Split screen: how a game opens the launcher's control block (stcoop/split_control.hpp).
//
// Windows forgets a block's name with the last open handle, not with the last view. The game therefore keeps its handle for good: a
// launcher that was closed and is opened again finds the block of the running games by that name.
#pragma once

#include <windows.h>

#include <string>

#include "stcoop/split_control.hpp"

namespace st::split {

struct BlockMap {
    HANDLE map = nullptr;  // never closed while the block is used
    SplitBlock* block = nullptr;
    DWORD error = 0;       // why there is no block
};
// Takes the handle over: closed when there is no view of it.
inline BlockMap ViewBlock(HANDLE map) noexcept {
    BlockMap m;
    m.map = map;
    m.block = static_cast<SplitBlock*>(MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(SplitBlock)));
    if (m.block) return m;
    m.error = GetLastError();
    CloseHandle(map);
    m.map = nullptr;
    return m;
}
inline BlockMap OpenBlockByName(const std::string& name) noexcept {
    if (HANDLE map = OpenFileMappingA(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name.c_str())) return ViewBlock(map);
    BlockMap m;
    m.error = GetLastError();
    return m;
}

}  // namespace st::split
