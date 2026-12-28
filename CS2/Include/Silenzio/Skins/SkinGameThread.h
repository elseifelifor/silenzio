#pragma once
// Silenzio - Skins/SkinGameThread.h
//
// Runs a small code blob on the main thread of CS2 by hooking the CCSGOInput
// vtable (same technique as the reference GameThread). Game functions must be
// called from the game's main thread; calling them from our overlay thread
// races with rendering/physics and crashes the game.
//
// If the hook cannot be installed (e.g. -insecure / signature changed), Call()
// falls back to Memory::Process::CallRemote() like the reference does.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>
#include <windows.h>

#include "Silenzio/Memory/Memory.h"

namespace Silenzio {
namespace Skins {

class SkinGameThread {
public:
    SkinGameThread() = default;
    ~SkinGameThread() = default;
    SkinGameThread(const SkinGameThread&) = delete;
    SkinGameThread& operator=(const SkinGameThread&) = delete;

    // Stores the process/client info, installs (or retries installing) the
    // CCSGOInput vtable hook. csgoInputRva is 0 when the thirdperson signature
    // was not resolved; Ensure then returns false and Call falls back.
    static bool Ensure(const Memory::Process& proc,
                       uintptr_t clientBase,
                       size_t clientSize,
                       uintptr_t csgoInputRva);

    static bool IsAvailable();

    // Runs `function` (no arguments, ends with ret) on the game's main thread
    // and waits for it. Returns false when it did not run in time; the call is
    // then cancelled (it either already runs or never will) and its code must
    // not be overwritten because the game may still be inside it.
    static bool Call(uintptr_t function, DWORD timeoutMs = 2000);

    // Drops all state without touching the process (use after disconnect).
    static void Reset();

    // Puts the real vtable back and drops state (use on shutdown/detach).
    static void Shutdown(const Memory::Process& proc);

private:
    static SkinGameThread& Instance();

    bool EnsureImpl(const Memory::Process& proc,
                    uintptr_t clientBase,
                    size_t clientSize,
                    uintptr_t csgoInputRva);
    bool CallImpl(uintptr_t function, DWORD timeoutMs);
    void InitLocked();
    void RetryInstallLocked();
    uintptr_t FindLeftoverVtableLocked(uintptr_t copy, uintptr_t client, size_t imageSize) const;
    bool WaitIdleLocked(DWORD timeoutMs);
    uint32_t FindMainThread() const;

    std::mutex mtx_;
    const Memory::Process* proc_ = nullptr;
    DWORD pid_ = 0;
    uintptr_t clientBase_ = 0;
    size_t clientSize_ = 0;
    uintptr_t csgoInputRva_ = 0;

    uintptr_t page_ = 0;
    uintptr_t object_ = 0;
    uintptr_t vtable_ = 0;
    uintptr_t copy_ = 0;
    std::vector<uintptr_t> entries_;
    bool installed_ = false;
    std::chrono::steady_clock::time_point nextInstall_{};
};

} // namespace Skins
} // namespace Silenzio
