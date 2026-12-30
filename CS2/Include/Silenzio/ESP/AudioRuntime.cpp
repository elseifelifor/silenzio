// Silenzio - ESP/AudioRuntime.cpp : snd_mute_losefocus passthrough while the GUI is open.
//
// Uses the same tier0.dll VEngineCvar007 ConVar list layout as ViewRuntime and
// VisualsRuntime. The ConVar value is stored as a float at ConVarData + 0x58.
// Every read/write is validated, and the original value is restored when the
// menu closes or the runtime shuts down.

#include "AudioRuntime.h"

#include "Silenzio/Memory/Memory.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

namespace Silenzio {
namespace AudioRuntime {
namespace {

constexpr const char* kCvarInterface = "VEngineCvar007";
constexpr uintptr_t kCvarList        = 0x50; // entries array (ConVarData*, links)
constexpr uintptr_t kCvarCount       = 0x48; // uint16, entries in use
constexpr size_t kCvarEntrySize      = 0x10;
constexpr size_t kCvarMaxEntries     = 0x4000;
constexpr uintptr_t kCvarValue       = 0x58; // float value
constexpr const char* kMuteCvarName  = "snd_mute_losefocus";
constexpr auto kSearchRetry          = std::chrono::seconds(5);

struct State {
    bool initialized = false;
    const Memory::Process* proc = nullptr; // only used from Shutdown() to restore
    DWORD pid = 0;

    uintptr_t cvar = 0;
    bool originalValid = false;
    float original = 0.f;
    bool overridden = false;

    std::chrono::steady_clock::time_point nextSearch{};
    bool searchedOnce = false;
    bool resolveFailedLogged = false;
};

State g_state;

bool PlausiblePtr(uintptr_t p) {
    return p >= 0x10000 && p < 0x00007FFFFFFFFFFFULL;
}

uintptr_t FindConVar(const Memory::Process& proc, const char* name) {
    if (!name || !*name) return 0;
    const uintptr_t cvar = proc.FindInterface("tier0.dll", kCvarInterface);
    if (!cvar) return 0;

    uint16_t count = 0;
    uintptr_t list = 0;
    if (!proc.Read(cvar + kCvarCount, count) || !proc.Read(cvar + kCvarList, list))
        return 0;
    if (!count || !PlausiblePtr(list)) return 0;

    const size_t n = (std::min)(static_cast<size_t>(count), kCvarMaxEntries);
    std::vector<uint8_t> entries(n * kCvarEntrySize);
    if (entries.empty() || !proc.Read(list, entries.data(), entries.size())) return 0;

    for (size_t i = 0; i < n; ++i) {
        uintptr_t data = 0;
        std::memcpy(&data, entries.data() + i * kCvarEntrySize, sizeof(data));
        if (!PlausiblePtr(data)) continue;

        uintptr_t namePtr = 0;
        if (!proc.Read(data, namePtr) || !PlausiblePtr(namePtr)) continue;

        char buf[64]{};
        if (!proc.Read(namePtr, buf, sizeof(buf) - 1)) continue;
        buf[sizeof(buf) - 1] = '\0';
        if (std::strcmp(buf, name) == 0) return data;
    }
    return 0;
}

void RestoreValue(const Memory::Process& proc) {
    if (!g_state.cvar || !g_state.originalValid || !g_state.overridden) return;
    float current = 0.f;
    if (!proc.Read(g_state.cvar + kCvarValue, current) || !std::isfinite(current))
        return;
    // Only undo our own 0 override; if the player changed it meanwhile leave it.
    if (std::fabs(current) <= 1e-6f)
        proc.Write(g_state.cvar + kCvarValue, g_state.original);
    g_state.overridden = false;
}

} // namespace

void Init(const Memory::Process& proc, uintptr_t /*clientBase*/) {
    if (g_state.initialized && g_state.proc && g_state.pid == proc.Pid()) return;
    g_state = State{};
    g_state.initialized = true;
    g_state.proc = &proc;
    g_state.pid = proc.Pid();
}

void Update(const Memory::Process& proc, bool menuOpen) {
    if (!g_state.initialized) return;
    if (g_state.proc && g_state.pid != proc.Pid()) {
        // Process changed without Shutdown(): drop stale handles.
        g_state = State{};
        g_state.initialized = true;
        g_state.proc = &proc;
        g_state.pid = proc.Pid();
    }

    if (!menuOpen) {
        RestoreValue(proc);
        g_state.originalValid = false;
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (!g_state.cvar) {
        if (g_state.searchedOnce && now < g_state.nextSearch) return;
        g_state.searchedOnce = true;
        g_state.nextSearch = now + kSearchRetry;
        g_state.cvar = FindConVar(proc, kMuteCvarName);
        if (!g_state.cvar) return;
    }

    float current = 0.f;
    if (!proc.Read(g_state.cvar + kCvarValue, current) || !std::isfinite(current) ||
        current < -0.5f || current > 4.f) {
        // Stale/implausible: forget the address and retry later.
        g_state.cvar = 0;
        g_state.originalValid = false;
        g_state.overridden = false;
        g_state.nextSearch = now + kSearchRetry;
        return;
    }

    if (!g_state.originalValid) {
        g_state.original = current;
        g_state.originalValid = true;
    }

    if (std::fabs(current) > 1e-6f) {
        if (proc.Write(g_state.cvar + kCvarValue, 0.f))
            g_state.overridden = true;
    }
}

void Shutdown() {
    if (g_state.initialized && g_state.proc && g_state.cvar && g_state.originalValid)
        RestoreValue(*g_state.proc);
    g_state = State{};
}

bool Available() {
    return g_state.initialized && g_state.cvar != 0;
}

bool MenuPassthroughActive() {
    return g_state.initialized && g_state.cvar != 0 && g_state.originalValid;
}

std::string Status() {
    if (!g_state.initialized) return "not initialized";
    if (!g_state.cvar)
        return g_state.searchedOnce ? "snd_mute_losefocus ConVar not found" : "waiting for menu";
    if (!g_state.originalValid) return "snd_mute_losefocus resolved";
    return g_state.overridden ? "audio passthrough active (menu open)"
                              : "audio passthrough ready";
}

} // namespace AudioRuntime
} // namespace Silenzio
