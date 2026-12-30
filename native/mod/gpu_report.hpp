// What is logged when the graphics device is lost (GitHub issue #38: DXGI_ERROR_DEVICE_HUNG on one AMD PC, cause not found).
//
// The game answers a lost device in its fatal HRESULT handler (0x1418F7CE0), which ends in a null write on purpose
// (ds.exe+0x18F7D85): the crash address says nothing about the GPU. This adds, once per run: the device's removed reason, the
// overlay's last submissions (the mod's only own D3D12 work in a frame), when a texture of ours was last made, bound or freed,
// and, when the game was started with its own option -enable_dred, the command lists the GPU had not finished (D3D12's DRED
// breadcrumbs; the overlay's list is named "StrandedTogether overlay") and the page fault address.
// It only reads: nothing is switched on, nothing runs until the device is lost or the game crashes.
#pragma once

#include <atomic>
#include <cstdint>

struct ID3D12Device;

namespace st::gpureport {

enum class Tex : int { made, bound, freed };
inline std::atomic<std::uint64_t> g_tex_ms[3];  // GetTickCount64 of the last one
inline void Note(Tex t, std::uint64_t now_ms) noexcept { g_tex_ms[static_cast<int>(t)].store(now_ms, std::memory_order_relaxed); }

// The overlay's Present saw DEVICE_REMOVED / DEVICE_RESET (no lock of ours held). `device`: the swapchain's.
void OnDeviceLost(ID3D12Device* device, long hr) noexcept;
// crash_dump's writer thread, after the dump: `address` is the crash's. Logs only when the device is lost or the crash is the
// game's fatal HRESULT handler.
void OnCrash(const void* address) noexcept;

}  // namespace st::gpureport
