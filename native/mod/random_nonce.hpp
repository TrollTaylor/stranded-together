// A number that names this game process to the others for its whole life: the structures' requests and the ledger's spends are
// numbered 1, 2, 3 in every game, and the host keeps them apart by it. Random, so that two guests' numbers never fall together: the
// tick count and the process id did when two games were started side by side on one PC.
#pragma once
#include <windows.h>
#include <bcrypt.h>

#include <cstdint>

namespace st {

inline std::uint32_t RandomNonce() noexcept {
    std::uint32_t v = 0;
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&v), sizeof(v), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        LARGE_INTEGER q{};
        QueryPerformanceCounter(&q);
        v = static_cast<std::uint32_t>((GetTickCount64() ^ static_cast<std::uint64_t>(q.QuadPart)) * 2654435761ull) ^ (GetCurrentProcessId() << 12);
    }
    return v ? v : 1u;  // 0 means "no nonce"
}

}  // namespace st
