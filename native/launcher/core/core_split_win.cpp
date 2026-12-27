// Split screen's Windows calls (core_split.hpp, SplitWin). Nothing here opens a controller for itself except through XInput, which may be
// asked by several programs at once; PlayStation controllers are only counted in the list of input devices, because a second program that
// opens one can disturb the game's own access to it.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <dxgi.h>
#include <xinput.h>
#include <objbase.h>
#include <mmdeviceapi.h>
#include <initguid.h>   // PKEY_Device_FriendlyName is defined here, not only declared
#include <functiondiscoverykeys_devpkey.h>

#include "core_split.hpp"

#include <algorithm>
#include <map>

#include "core_util.hpp"

namespace st::core {
namespace {

constexpr wchar_t kBackdropClass[] = L"StrandedTogetherSplitBackdrop";
constexpr ULONGLONG kRescanMs = 2000;   // a controller slot without a controller takes a while to answer

LRESULT CALLBACK BackdropProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATEANDEAT;   // a click on the black leaves the keyboard with the game
    case WM_CLOSE: return 0;
    default: return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

BOOL CALLBACK AddMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM out) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(monitor, &info)) {
        MonitorRow row;
        row.id = Utf8(info.szDevice);
        row.x = info.rcMonitor.left;
        row.y = info.rcMonitor.top;
        row.w = info.rcMonitor.right - info.rcMonitor.left;
        row.h = info.rcMonitor.bottom - info.rcMonitor.top;
        row.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
        reinterpret_cast<std::vector<MonitorRow>*>(out)->push_back(row);
    }
    return TRUE;
}

DWORD PidOf(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid;
}

struct FindWindowArg {
    DWORD pid = 0;
    HWND best = nullptr;
    long long area = -1;
};
BOOL CALLBACK FindLargest(HWND hwnd, LPARAM param) {
    auto& arg = *reinterpret_cast<FindWindowArg*>(param);
    if (PidOf(hwnd) != arg.pid || !IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER)) return TRUE;
    wchar_t cls[64]{};
    GetClassNameW(hwnd, cls, 64);
    if (lstrcmpW(cls, kBackdropClass) == 0) return TRUE;
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    const long long area = static_cast<long long>(rc.right - rc.left) * (rc.bottom - rc.top);
    if (area > arg.area) arg.best = hwnd, arg.area = area;
    return TRUE;
}
// The program's own window (its largest one), nullptr while it has none.
HWND WindowOf(DWORD pid) {
    FindWindowArg arg;
    arg.pid = pid;
    if (pid) EnumWindows(FindLargest, reinterpret_cast<LPARAM>(&arg));
    return arg.best;
}

std::uint64_t LargestVram() {
    std::uint64_t best = 0;
    HMODULE dll = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) return 0;
    using CreateFn = HRESULT(WINAPI*)(REFIID, void**);
    const auto create = reinterpret_cast<CreateFn>(reinterpret_cast<void*>(GetProcAddress(dll, "CreateDXGIFactory1")));
    IDXGIFactory1* factory = nullptr;
    if (create && SUCCEEDED(create(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) && factory) {
        IDXGIAdapter1* adapter = nullptr;
        for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
                best = std::max<std::uint64_t>(best, desc.DedicatedVideoMemory);
            adapter->Release();
        }
        factory->Release();
    }
    FreeLibrary(dll);
    return best;
}

// Connected PlayStation controllers: input devices of Sony's that call themselves a gamepad.
int CountPlayStationPads() {
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || !count) return 0;
    std::vector<RAWINPUTDEVICELIST> list(count + 8);   // (one may be plugged in between the two calls)
    count = static_cast<UINT>(list.size());
    const UINT got = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
    if (got == static_cast<UINT>(-1)) return 0;
    int pads = 0;
    for (UINT i = 0; i < got; ++i) {
        if (list[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT size = sizeof(info);
        const UINT read = GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size);
        if (read == static_cast<UINT>(-1) || read == 0) continue;
        if (info.hid.dwVendorId == 0x054C && info.hid.usUsagePage == 1 && info.hid.usUsage == 5) ++pads;
    }
    return std::min(pads, 4);
}

// The active output devices as Windows lists them. Anything that fails: the list is shorter or empty.
void ReadAudioOutputs(std::vector<SplitAudioDevice>& out) {
    IMMDeviceEnumerator* devices = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&devices)))) return;
    IMMDeviceCollection* list = nullptr;
    UINT count = 0;
    if (SUCCEEDED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &list)) && SUCCEEDED(list->GetCount(&count))) {
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* device = nullptr;
            if (FAILED(list->Item(i, &device))) continue;
            LPWSTR id = nullptr;
            IPropertyStore* properties = nullptr;
            if (SUCCEEDED(device->GetId(&id)) && SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))) {
                PROPVARIANT name;
                PropVariantInit(&name);
                const std::string narrow = Utf8(id);
                if (split::AudioIdOk(narrow) && SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &name)) && name.vt == VT_LPWSTR && name.pwszVal)
                    out.push_back({narrow, Utf8(name.pwszVal)});
                PropVariantClear(&name);
            }
            if (properties) properties->Release();
            if (id) CoTaskMemFree(id);
            device->Release();
        }
    }
    if (list) list->Release();
    devices->Release();
}

}  // namespace

struct SplitWin::State {
    HMODULE xinput = nullptr;
    DWORD(WINAPI* get_state)(DWORD, XINPUT_STATE*) = nullptr;
    bool xinput_tried = false;
    ULONGLONG slot_retry[4] = {};   // a slot that was empty: not asked again before this
    int ps_pads = 0;
    ULONGLONG ps_retry = 0;
    std::uint64_t vram = 0;
    bool vram_known = false;
    std::map<void*, HANDLE> maps;
    std::vector<HWND> backdrops;
    enum class Order { none, front, back } order = Order::none;
    std::vector<HWND> ordered;      // the windows that order was given to
};

SplitWin::SplitWin() : state_(std::make_unique<State>()) {}

SplitWin::~SplitWin() {
    Backdrop({});
    while (!state_->maps.empty()) UnmapBlock(state_->maps.begin()->first);
    if (state_->xinput) FreeLibrary(state_->xinput);
}

std::vector<MonitorRow> SplitWin::Monitors() {
    std::vector<MonitorRow> out;
    EnumDisplayMonitors(nullptr, nullptr, AddMonitor, reinterpret_cast<LPARAM>(&out));
    std::sort(out.begin(), out.end(), [](const MonitorRow& a, const MonitorRow& b) { return a.id < b.id; });
    return out;
}

std::vector<SplitAudioDevice> SplitWin::AudioOutputs() {
    std::vector<SplitAudioDevice> out;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) return out;   // (changed mode: COM is there, in the other mode)
    ReadAudioOutputs(out);
    if (SUCCEEDED(init)) CoUninitialize();
    return out;
}

std::vector<PadRow> SplitWin::Pads() {
    State& s = *state_;
    if (!s.xinput_tried) {
        s.xinput_tried = true;
        s.xinput = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (s.xinput)
            s.get_state = reinterpret_cast<DWORD(WINAPI*)(DWORD, XINPUT_STATE*)>(reinterpret_cast<void*>(GetProcAddress(s.xinput, "XInputGetState")));
    }
    const ULONGLONG now = GetTickCount64();
    std::vector<PadRow> out;
    for (DWORD i = 0; i < 4 && s.get_state; ++i) {
        if (now < s.slot_retry[i]) continue;
        XINPUT_STATE state{};
        if (s.get_state(i, &state) != ERROR_SUCCESS) {
            s.slot_retry[i] = now + kRescanMs;
            continue;
        }
        s.slot_retry[i] = 0;
        PadRow row;
        row.id = "xinput:" + std::to_string(i);
        row.active = state.Gamepad.wButtons || state.Gamepad.bLeftTrigger > 60 || state.Gamepad.bRightTrigger > 60;
        out.push_back(row);
    }
    if (now >= s.ps_retry) {
        s.ps_retry = now + kRescanMs;
        s.ps_pads = CountPlayStationPads();
    }
    for (int i = 0; i < s.ps_pads; ++i) out.push_back({"ps:" + std::to_string(i), false});
    return out;
}

MemoryRow SplitWin::Memory() {
    MemoryRow row;
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    if (GlobalMemoryStatusEx(&m)) row.ram_total = m.ullTotalPhys, row.ram_free = m.ullAvailPhys;
    if (!state_->vram_known) {
        state_->vram_known = true;   // (it does not change while the launcher runs)
        state_->vram = LargestVram();
    }
    row.vram = state_->vram;
    return row;
}

bool SplitWin::UdpPortFree(int port) {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return true;   // no answer is no reason to refuse
    bool free_port = true;
    const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s != INVALID_SOCKET) {
        const BOOL alone = TRUE;
        setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&alone), sizeof(alone));
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_port = htons(static_cast<u_short>(port));
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        free_port = bind(s, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) == 0;
        closesocket(s);
    }
    WSACleanup();
    return free_port;
}

void* SplitWin::MapBlock(const std::string& name, std::size_t size, bool create) {
    const std::wstring wide = Wide(name);
    HANDLE map = create ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, static_cast<DWORD>(size), wide.c_str())
                        : OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, wide.c_str());
    if (!map) return nullptr;
    // A fresh block is ours alone: a name that is there already belongs to somebody else.
    const bool existed = create && GetLastError() == ERROR_ALREADY_EXISTS;
    void* view = existed ? nullptr : MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, size);
    if (!view) {
        CloseHandle(map);
        return nullptr;
    }
    state_->maps[view] = map;
    return view;
}

void SplitWin::UnmapBlock(void* block) {
    const auto at = state_->maps.find(block);
    if (at == state_->maps.end()) return;
    UnmapViewOfFile(at->first);
    CloseHandle(at->second);
    state_->maps.erase(at);
}

void SplitWin::Backdrop(const std::vector<MonitorRow>& screens) {
    State& s = *state_;
    for (HWND w : s.backdrops) DestroyWindow(w);
    s.backdrops.clear();
    s.order = State::Order::none;
    if (screens.empty()) return;
    const HINSTANCE self = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = BackdropProc;
    wc.hInstance = self;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kBackdropClass;
    RegisterClassExW(&wc);   // (a second time: fails, and the class is there)
    for (const MonitorRow& m : screens) {
        HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kBackdropClass, L"Stranded Together split screen", WS_POPUP, m.x, m.y, m.w, m.h,
                                 nullptr, nullptr, self, nullptr);
        if (!w) continue;
        // At the bottom until ZOrder puts it behind the games: it must never cover them.
        SetWindowPos(w, HWND_BOTTOM, m.x, m.y, m.w, m.h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        s.backdrops.push_back(w);
    }
}

void SplitWin::ZOrder(const std::vector<std::uint32_t>& pids, bool release) {
    State& s = *state_;
    std::vector<HWND> windows = s.backdrops;   // the backdrop first: each window goes above the one before it
    const HWND front = GetForegroundWindow();
    const DWORD front_pid = front ? PidOf(front) : 0;
    bool ours = std::find(windows.begin(), windows.end(), front) != windows.end();
    for (std::uint32_t pid : pids) {
        if (!pid) continue;
        if (HWND w = WindowOf(pid)) windows.push_back(w);
        ours = ours || pid == front_pid;
    }
    if (release && s.order == State::Order::none) return;
    if (!front && !release) return;   // between two programs: wait for the next one
    const State::Order want = ours && !release ? State::Order::front : State::Order::back;
    if (want == s.order && windows == s.ordered) return;
    // Another program is in front: right behind it (that also ends "always on top"). It is always on top itself (the taskbar): below those.
    HWND after = HWND_TOPMOST;
    if (want == State::Order::back) {
        const bool plain = front && !(GetWindowLongPtrW(front, GWL_EXSTYLE) & WS_EX_TOPMOST);
        after = plain && std::find(windows.begin(), windows.end(), front) == windows.end() ? front : HWND_NOTOPMOST;
    }
    // Asynchronous: a game that is busy loading must not stop the launcher.
    for (HWND w : windows) SetWindowPos(w, after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    s.order = release ? State::Order::none : want;
    s.ordered = windows;
}

bool SplitWin::PostCloseTo(std::uint32_t pid) {
    const HWND w = WindowOf(pid);
    return w && PostMessageW(w, WM_CLOSE, 0, 0);
}

bool SplitWin::EndProcess(std::uint32_t pid, std::int64_t start_ms) {
    if (!pid || !start_ms || pid == GetCurrentProcessId()) return false;
    HANDLE h = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    FILETIME created{}, exited{}, kernel{}, user{};
    bool ok = GetProcessTimes(h, &created, &exited, &kernel, &user) != 0;
    if (ok) {
        // The number may belong to another program by now: only the process that was started then.
        const std::int64_t ms = static_cast<std::int64_t>(((static_cast<std::uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime) / 10000) - 11644473600000ll;
        ok = ms - start_ms < 1000 && start_ms - ms < 1000 && TerminateProcess(h, 1);
    }
    CloseHandle(h);
    return ok;
}

void SplitWin::MinimiseSelf() {
    if (HWND w = WindowOf(GetCurrentProcessId())) ShowWindow(w, SW_SHOWMINNOACTIVE);
}

}  // namespace st::core
