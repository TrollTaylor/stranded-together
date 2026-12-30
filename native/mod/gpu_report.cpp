#include "gpu_report.hpp"

#include <windows.h>
#include <d3d12.h>

#include <cstdio>

#include "log.hpp"
#include "overlay/overlay.hpp"
#include "partner_source.hpp"

namespace st::gpureport {
namespace {

namespace mem = partner::mem;

constexpr std::uintptr_t kRenderer = 0x4F6D430;     // the game's renderer (pointer)
constexpr std::uintptr_t kDirectQueue = 0x5BA298;   // its only DIRECT queue: the one it presents on (init 0x1419A53F0)
constexpr std::uintptr_t kFatalHr = 0x18F7CE0, kFatalHrEnd = 0x18F7DB0;  // the fatal HRESULT handler

std::atomic<bool> g_done{false};

// The game's DIRECT queue, or null: only an object whose vtable lies in a loaded module and that answers as a command queue.
ID3D12CommandQueue* GameQueue() noexcept {
    std::uintptr_t r = 0, q = 0, vt = 0;
    const std::uintptr_t base = mem::Base();
    if (!base || !mem::Read(base + kRenderer, &r, 8) || !r || !mem::Read(r + kDirectQueue, &q, 8) || !q || !mem::Read(q, &vt, 8)) return nullptr;
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(vt), &m))
        return nullptr;
    ID3D12CommandQueue* out = nullptr;
    if (FAILED(reinterpret_cast<IUnknown*>(q)->QueryInterface(IID_PPV_ARGS(&out)))) return nullptr;
    return out;  // AddRef'd; never released: the process ends
}

void Name(char* out, std::size_t cap, const char* a, const wchar_t* w) noexcept {
    if (w && *w) std::snprintf(out, cap, "%.60ls", w);
    else if (a && *a) std::snprintf(out, cap, "%.60s", a);
    else std::snprintf(out, cap, "(no name)");
}

void Ago(char* out, std::size_t cap, std::uint64_t at, std::uint64_t now) noexcept {
    if (!at) std::snprintf(out, cap, "never");
    else std::snprintf(out, cap, "%.1f s ago", static_cast<double>(now - at) / 1000.0);
}

void Dred(ID3D12Device* dev) noexcept {
    ID3D12DeviceRemovedExtendedData* dred = nullptr;
    if (FAILED(dev->QueryInterface(IID_PPV_ARGS(&dred))) || !dred) {
        Log("[gpu] DRED: not offered by this Windows");
        return;
    }
    D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT bc{};
    const HRESULT hb = dred->GetAutoBreadcrumbsOutput(&bc);
    if (FAILED(hb)) {
        Log("[gpu] DRED: no breadcrumbs (0x%08lX): they are recorded only when the game is started with -enable_dred", static_cast<unsigned long>(hb));
    } else {
        int seen = 0, open = 0;
        for (const D3D12_AUTO_BREADCRUMB_NODE* n = bc.pHeadAutoBreadcrumbNode; n && seen < 8192; n = n->pNext, ++seen) {
            const UINT at = n->pLastBreadcrumbValue ? *n->pLastBreadcrumbValue : 0;
            if (at >= n->BreadcrumbCount) continue;
            // 0: not started by the GPU, or still being recorded; the ones in between are what it was working on
            if (at == 0 || ++open > 12) continue;
            char list[64], queue[64];
            Name(list, sizeof(list), n->pCommandListDebugNameA, n->pCommandListDebugNameW);
            Name(queue, sizeof(queue), n->pCommandQueueDebugNameA, n->pCommandQueueDebugNameW);
            Log("[gpu] DRED: unfinished list '%s' on queue '%s': %u of %u operations done, last done op %d, next op %d", list, queue, at,
                n->BreadcrumbCount, n->pCommandHistory ? static_cast<int>(n->pCommandHistory[(at - 1) % 65536u]) : -1,
                n->pCommandHistory ? static_cast<int>(n->pCommandHistory[at % 65536u]) : -1);
        }
        Log("[gpu] DRED: %d command list(s) recorded, %d begun and not finished", seen, open);
    }
    D3D12_DRED_PAGE_FAULT_OUTPUT pf{};
    if (SUCCEEDED(dred->GetPageFaultAllocationOutput(&pf))) {
        Log("[gpu] DRED: page fault address 0x%llX", static_cast<unsigned long long>(pf.PageFaultVA));
        int k = 0;
        for (const D3D12_DRED_ALLOCATION_NODE* n = pf.pHeadRecentFreedAllocationNode; n && k < 4; n = n->pNext, ++k) {
            char name[64];
            Name(name, sizeof(name), n->ObjectNameA, n->ObjectNameW);
            Log("[gpu] DRED: freed shortly before at that address: '%s' (type %d)", name, static_cast<int>(n->AllocationType));
        }
    }
}

void Report(ID3D12Device* dev, ID3D12CommandQueue* game, const char* from) noexcept {
    const std::uint64_t now = GetTickCount64();
    if (dev) Log("[gpu] device lost, seen by %s: removed reason 0x%08lX", from, static_cast<unsigned long>(dev->GetDeviceRemovedReason()));
    else Log("[gpu] the game's fatal graphics error, seen by %s; its device could not be read", from);
    const overlay::GpuWork w = overlay::GetGpuWork();
    char t[4][32];
    Ago(t[0], sizeof(t[0]), w.last_ms, now);
    for (int i = 0; i < 3; ++i) Ago(t[i + 1], sizeof(t[i + 1]), g_tex_ms[i].load(std::memory_order_relaxed), now);
    Log("[gpu] overlay: %llu draw(s) this run, last submitted %s (number %llu on this renderer, %llu finished when it was submitted), renderer %s, "
        "its queue %s",
        static_cast<unsigned long long>(w.draws), t[0], static_cast<unsigned long long>(w.submitted), static_cast<unsigned long long>(w.completed),
        w.ready ? "up" : "not up", !w.queue ? "none" : !game ? "not compared" : w.queue == game ? "is the game's" : "is NOT the game's");
    Log("[gpu] textures of ours: last made %s, last bound to a body %s, last freed %s", t[1], t[2], t[3]);
    if (dev) Dred(dev);
}

void OnCrashBody(const void* address) noexcept {
    const std::uintptr_t rva = reinterpret_cast<std::uintptr_t>(address) - mem::Base();
    const bool fatal = rva >= kFatalHr && rva < kFatalHrEnd;
    ID3D12CommandQueue* q = GameQueue();
    ID3D12Device* dev = nullptr;
    if (q && FAILED(q->GetDevice(IID_PPV_ARGS(&dev)))) dev = nullptr;
    if (!fatal && (!dev || SUCCEEDED(dev->GetDeviceRemovedReason()))) return;
    if (g_done.exchange(true)) return;
    Report(dev, q, fatal ? "the game's fatal error handler" : "the crash report");
}

}  // namespace

void OnDeviceLost(ID3D12Device* device, long hr) noexcept {
    if (g_done.exchange(true)) return;
    __try {
        Log("[gpu] Present failed: 0x%08lX", static_cast<unsigned long>(hr));
        Report(device, GameQueue(), "the overlay's Present");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("[gpu] the report faulted");
    }
}

void OnCrash(const void* address) noexcept {
    __try {
        OnCrashBody(address);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("[gpu] the report faulted");
    }
}

}  // namespace st::gpureport
