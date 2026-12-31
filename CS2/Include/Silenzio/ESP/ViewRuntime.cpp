// Silenzio — ViewRuntime.cpp | self-contained FOV / third-person / viewmodel runtime.
//
// Ported from the reference project's View feature:
//   - View.cpp / View.hpp
//   - Dumper.cpp ResolveThirdPerson (thirdperson callback displacements + sv_cheats jump)
//   - Offsets.hpp (camera services offsets, m_bIsScoped, ConVarData layout, signatures)
//
// No dependency on the -insecure gate. Missing signatures/offsets leave the affected
// feature off and are reported by Status(). Every read/write is validated.

#include "ViewRuntime.h"

#include "Silenzio/Memory/Memory.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace Silenzio {
namespace ViewRuntime {
namespace {

// ---------------------------------------------------------------------------
// Fixed offsets from the reference Offsets.hpp
// ---------------------------------------------------------------------------
constexpr uintptr_t kOffIsScoped       = 0x1EA0; // bool,   C_CSPlayerPawn
constexpr uintptr_t kOffCameraServices = 0x1328; // ptr,    C_BasePlayerPawn -> CPlayer_CameraServices
constexpr uintptr_t kOffCameraFov      = 0x298;  // uint32, CCSPlayerBase_CameraServices::m_iFOV

// ---------------------------------------------------------------------------
// FOV
// ---------------------------------------------------------------------------
// CS2 locks everyone to this FOV, so writing it back is the same as the game default.
constexpr uint32_t kDefaultFov = 90;
constexpr int kFovMin = 60;
constexpr int kFovMax = 140;
constexpr uint32_t kMaxPlausibleFov = 1024; // sanity bound for m_iFOV reads

// ---------------------------------------------------------------------------
// Third person
// ---------------------------------------------------------------------------
constexpr float kThirdPersonStartDistance = 30.f; // same as the game, it eases out from there
constexpr uint8_t kJneShort = 0x75;
constexpr uint8_t kJmpShort = 0xEB;
constexpr size_t kCheatsCheckJumpAt = 40; // "jne" at +40 in the camera update signature
constexpr int kThirdPersonToggle = 0;
constexpr int kThirdPersonHold = 1;
constexpr int kThirdPersonAlways = 2;

// Callback of the "thirdperson" command: mov r8, [CSGOInput] ... cmp byte ptr
// [r8 + m_bInThirdPerson], 0 (reference offsets::signatures::thirdPerson).
constexpr const char* kSigThirdPerson =
    "4C 8B 05 ?? ?? ?? ?? 41 8B 80 ?? ?? ?? ?? 85 C0 74 ?? FF C8 48 63 C8 49 8B 80 ?? ?? ?? ?? "
    "48 69 D1 ?? ?? ?? ?? 48 05 ?? ?? ?? ?? 48 03 C2 EB ?? 49 8D 80 ?? ?? ?? ?? 41 80 B8 ?? ?? ?? ?? 00";

// Camera update: if (in third person && !sv_cheats) back to first person. The "jne" is at +40
// (reference offsets::signatures::thirdPersonCheats).
constexpr const char* kSigThirdPersonCheats =
    "44 38 B4 3E ?? ?? ?? ?? 0F 84 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 ?? 8B 41 ?? "
    "48 0F BA E0 0A 72 ?? 44 38 71 ?? ?? 44 88 B4 3E";

// ---------------------------------------------------------------------------
// Viewmodel ConVars (CreateInterface("VEngineCvar007") of tier0.dll)
// ---------------------------------------------------------------------------
constexpr const char* kCvarInterface = "VEngineCvar007";
constexpr uintptr_t kCvarList        = 0x50; // entries array (ConVarData*, links)
constexpr uintptr_t kCvarCount       = 0x48; // uint16, entries in use
constexpr size_t kCvarEntrySize      = 0x10;
constexpr size_t kCvarMaxEntries     = 0x4000;

// ConVarData: name pointer first, then the float value & its limits.
constexpr uintptr_t kCvarValue = 0x58;
constexpr uintptr_t kCvarMin   = 0x60;
constexpr uintptr_t kCvarMax   = 0x68;

constexpr float kViewmodelFovMin = 40.f;
constexpr float kViewmodelFovMax = 120.f;
constexpr float kViewmodelOffsetLimit = 20.f; // wider than the game's 2 / 2.5
constexpr auto kViewmodelSearchRetry = std::chrono::seconds(5);

// ---------------------------------------------------------------------------
// Viewmodel clamp scan constants (float limits as they are in the game code)
// ---------------------------------------------------------------------------
constexpr uint32_t kClampFovMax    = 0x42880000u; // 68.0f
constexpr uint32_t kClampFovMin    = 0x42700000u; // 60.0f
constexpr uint32_t kClampOffsetXMax = 0x40200000u; // 2.5f
constexpr uint32_t kClampOffsetMax = 0x40000000u; // 2.0f
constexpr uint32_t kClampOffsetMin = 0xC0000000u; // -2.0f
constexpr size_t kClampLookBack = 0xA0; // offset limits are clamped right before the fov
constexpr size_t kClampChunk = 0x10000;
constexpr size_t kClampOverlap = 0x100;

// ---------------------------------------------------------------------------
// Runtime state
// ---------------------------------------------------------------------------
struct ConVarSlot {
    const char* name = nullptr;
    uintptr_t data = 0;   // ConVarData in the game
    float min = 0.f;      // original limits as found
    float max = 0.f;
    float original = 0.f; // value the player had before our first change
    bool captured = false;
};

struct ClampPatch {
    uintptr_t address = 0; // of the imm32
    uint32_t original = 0;
    uint32_t widened = 0;
};

struct State {
    bool initialized = false;
    const Memory::Process* proc = nullptr; // only used from Shutdown() to restore
    DWORD pid = 0;
    uintptr_t clientBase = 0;
    size_t clientSize = 0;

    // third person offsets resolved at Init
    uintptr_t dwCSGOInput = 0;     // RVA in client.dll (0 when not found)
    int32_t offViewAngles = 0;     // QAngle in CCSGOInput
    int32_t offInThirdPerson = 0;  // bool in CCSGOInput
    int32_t offCameraOffset = 0;   // pitch, yaw, distance in CCSGOInput
    uintptr_t cheatsCheckJump = 0; // RVA in client.dll (0 when not found)

    // diagnostic notes
    std::string tpSigNote;
    std::string cheatsNote;
    std::string viewmodelNote;
    std::string clampNote;

    // FOV runtime state
    uintptr_t lastPawn = 0;
    bool fovApplied = false; // our FOV was written, write it back when turned off

    // third person runtime state
    bool thirdPersonApplied = false;
    bool thirdPersonToggled = false;
    bool thirdPersonKeyWasDown = false;
    bool cheatsCheckPatched = false;

    // viewmodel runtime state
    ConVarSlot vars[4] = {
        { "viewmodel_fov",      0, 0.f, 0.f, 0.f, false },
        { "viewmodel_offset_x", 0, 0.f, 0.f, 0.f, false },
        { "viewmodel_offset_y", 0, 0.f, 0.f, 0.f, false },
        { "viewmodel_offset_z", 0, 0.f, 0.f, 0.f, false },
    };
    bool viewmodelFound = false;
    bool clampsSearched = false;
    bool clampsFound = false;
    bool clampsPatched = false;
    std::vector<ClampPatch> clampPatches;
    std::chrono::steady_clock::time_point nextViewmodelSearch{};
};

State g_state;

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
bool PlausiblePtr(uintptr_t p) {
    // Non-null, canonical user-mode address, at least 8-byte aligned.
    return p >= 0x10000 && p < 0x00007FFFFFFFFFFFULL && (p & 0x7) == 0;
}

uint32_t FloatBits(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

uint32_t ReadU32(const std::vector<uint8_t>& buffer, size_t at) {
    uint32_t value = 0;
    std::memcpy(&value, buffer.data() + at, sizeof(value));
    return value;
}

// ---------------------------------------------------------------------------
// Pattern scanning (chunked over the client.dll module image via proc.Read;
// falls back to Memory::Process::FindSignature when the module size is unknown)
// ---------------------------------------------------------------------------
struct Pattern {
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask; // 1 = literal, 0 = wildcard
};

Pattern MakePattern(const char* text) {
    Pattern p;
    if (!text) return p;
    std::istringstream in(text);
    std::string tok;
    while (in >> tok) {
        if (tok == "?" || tok == "??") {
            p.bytes.push_back(0);
            p.mask.push_back(0);
            continue;
        }
        if (tok.size() != 2) return Pattern{};
        uint32_t value = 0;
        for (char c : tok) {
            value <<= 4;
            if (c >= '0' && c <= '9') value |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<uint32_t>(c - 'A' + 10);
            else return Pattern{};
        }
        p.bytes.push_back(static_cast<uint8_t>(value & 0xFF));
        p.mask.push_back(1);
    }
    return p;
}

uintptr_t FindPattern(const Memory::Process& proc, uintptr_t base, size_t size, const Pattern& pat) {
    const size_t plen = pat.bytes.size();
    if (plen == 0) return 0;

    if (base && size && plen <= size) {
        const size_t overlap = plen - 1;
        std::vector<uint8_t> buffer(kClampChunk + overlap);
        for (uintptr_t offset = 0; offset < size; offset += kClampChunk) {
            const size_t remaining = size - static_cast<size_t>(offset);
            const size_t want = std::min<size_t>(kClampChunk + overlap, remaining);
            if (want < plen) break;
            if (!proc.Read(base + offset, buffer.data(), want)) continue;
            const size_t starts = std::min<size_t>(kClampChunk, want);
            for (size_t i = 0; i < starts && i + plen <= want; ++i) {
                bool ok = true;
                for (size_t j = 0; j < plen; ++j) {
                    if (pat.mask[j] && buffer[i + j] != pat.bytes[j]) {
                        ok = false;
                        break;
                    }
                }
                if (ok) return base + offset + i;
            }
        }
        return 0;
    }

    // Module size unavailable: use Memory::Process::FindSignature, whose convention is
    // 0x00 for wildcard bytes.
    std::vector<uint8_t> bytes = pat.bytes;
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (!pat.mask[i]) bytes[i] = 0;
    }
    return proc.FindSignature(bytes, "client.dll");
}

// ---------------------------------------------------------------------------
// Third person resolution
// ---------------------------------------------------------------------------
bool ResolveThirdPerson(const Memory::Process& proc, State& st) {
    const Pattern pat = MakePattern(kSigThirdPerson);
    const uintptr_t hit = FindPattern(proc, st.clientBase, st.clientSize, pat);
    if (!hit) {
        st.tpSigNote = "thirdperson signature not found";
        return false;
    }

    uint8_t code[128]{};
    if (!proc.Read(hit, code, sizeof(code))) {
        st.tpSigNote = "thirdperson match unreadable";
        return false;
    }

    // Displacement of the instruction at "at", if it starts with the expected opcode.
    auto displacement = [&](size_t at, std::initializer_list<uint8_t> opcode, int32_t& out) {
        size_t i = 0;
        for (uint8_t b : opcode) {
            if (code[at + i] != b) return false;
            ++i;
        }
        std::memcpy(&out, code + at + opcode.size(), sizeof(out));
        return true;
    };

    int32_t global = 0, viewAngles = 0, thirdPerson = 0, camera = 0;
    const bool found =
        displacement(0, { 0x4C, 0x8B, 0x05 }, global) &&                    // mov r8, [CSGOInput]
        displacement(48, { 0x49, 0x8D, 0x80 }, viewAngles) &&              // lea rax, [r8 + view angles]
        displacement(55, { 0x41, 0x80, 0xB8 }, thirdPerson) &&             // cmp byte ptr [r8 + third person], 0
        displacement(104, { 0xF3, 0x41, 0x0F, 0x11, 0x88 }, camera);       // movss [r8 + camera pitch], xmm1
    if (!found) {
        st.tpSigNote = "thirdperson match layout unexpected";
        return false;
    }

    if (viewAngles <= 0 || thirdPerson <= 0 || camera <= 0 ||
        viewAngles > 0x100000 || thirdPerson > 0x100000 || camera > 0x100000) {
        st.tpSigNote = "thirdperson field displacements implausible";
        return false;
    }

    const int64_t rva = static_cast<int64_t>(hit - st.clientBase) + global + 7;
    if (rva <= 0 || (st.clientSize && static_cast<uint64_t>(rva) >= st.clientSize)) {
        st.tpSigNote = "dwCSGOInput RVA out of range";
        return false;
    }

    st.dwCSGOInput = static_cast<uintptr_t>(rva);
    st.offViewAngles = viewAngles;
    st.offInThirdPerson = thirdPerson;
    st.offCameraOffset = camera;
    st.tpSigNote = "thirdperson resolved";
    return true;
}

void ResolveCheatsCheck(const Memory::Process& proc, State& st) {
    const Pattern pat = MakePattern(kSigThirdPersonCheats);
    const uintptr_t hit = FindPattern(proc, st.clientBase, st.clientSize, pat);
    if (!hit) {
        st.cheatsNote = "sv_cheats check signature not found (third person needs sv_cheats 1)";
        return;
    }

    const uintptr_t address = hit + kCheatsCheckJumpAt;
    uint8_t current = 0;
    if (!proc.Read(address, current)) {
        st.cheatsNote = "sv_cheats check unreadable";
        return;
    }

    bool restoredLeftover = false;
    if (current == kJmpShort) {
        // Still ours from an earlier run that was closed without putting it back.
        const uint8_t jne = kJneShort;
        if (!proc.PatchCode(address, &jne, sizeof(jne))) {
            st.cheatsNote = "sv_cheats check leftover restore failed";
            return;
        }
        restoredLeftover = true;
        current = kJneShort;
    }
    if (current != kJneShort) {
        st.cheatsNote = "sv_cheats check byte unexpected";
        return;
    }

    const int64_t rva = static_cast<int64_t>(address - st.clientBase);
    if (rva <= 0 || (st.clientSize && static_cast<uint64_t>(rva) >= st.clientSize)) {
        st.cheatsNote = "sv_cheats check RVA out of range";
        return;
    }

    st.cheatsCheckJump = static_cast<uintptr_t>(rva);
    st.cheatsNote = restoredLeftover ? "sv_cheats check resolved (restored leftover patch)"
                                     : "sv_cheats check resolved";
}

// ---------------------------------------------------------------------------
// FOV
// ---------------------------------------------------------------------------
void UpdateFov(const Memory::Process& proc, uintptr_t pawn, const Config& cfg) {
    if (!pawn) return;

    // A new pawn comes with a fresh camera.
    if (pawn != g_state.lastPawn) {
        g_state.lastPawn = pawn;
        g_state.fovApplied = false;
    }

    // Scoped weapons zoom through the same FOV, leave it to the game.
    if (IsScoped(proc, pawn)) return;

    uintptr_t camera = 0;
    if (!proc.Read(pawn + kOffCameraServices, camera) || !PlausiblePtr(camera)) return;
    uint32_t current = 0;
    if (!proc.Read(camera + kOffCameraFov, current) || current > kMaxPlausibleFov) return;

    if (cfg.fovEnabled) {
        const uint32_t fov = static_cast<uint32_t>(std::clamp(cfg.fov, kFovMin, kFovMax));
        if (current != fov && !proc.Write(camera + kOffCameraFov, fov)) return;
        g_state.fovApplied = true;
        return;
    }

    // Turned off: back to the default the same way, the game keeps our last value otherwise.
    // Done once the game holds its own value again (0 means default).
    if (!g_state.fovApplied) return;
    if (current == 0 || current == kDefaultFov) {
        g_state.fovApplied = current != 0;
    } else {
        proc.Write(camera + kOffCameraFov, kDefaultFov);
    }
}

void RestoreFov(const Memory::Process& proc) {
    if (!g_state.fovApplied || !g_state.lastPawn) return;
    uintptr_t camera = 0;
    if (!proc.Read(g_state.lastPawn + kOffCameraServices, camera) || !PlausiblePtr(camera)) return;
    uint32_t current = 0;
    if (!proc.Read(camera + kOffCameraFov, current) || current > kMaxPlausibleFov) return;
    if (current != 0 && current != kDefaultFov)
        proc.Write(camera + kOffCameraFov, kDefaultFov);
    g_state.fovApplied = false;
}

// ---------------------------------------------------------------------------
// Third person
// ---------------------------------------------------------------------------
void PatchCheatsCheck(const Memory::Process& proc, bool patched) {
    if (!g_state.cheatsCheckJump || g_state.cheatsCheckPatched == patched) return;

    const uintptr_t address = g_state.clientBase + g_state.cheatsCheckJump;
    const uint8_t want = patched ? kJmpShort : kJneShort;
    const uint8_t other = patched ? kJneShort : kJmpShort;

    uint8_t current = 0;
    if (!proc.Read(address, current)) return;
    if (current == want) {
        g_state.cheatsCheckPatched = patched;
        return;
    }
    if (current != other) return; // unexpected byte: never overwrite code we do not know

    // jne -> jmp, same jump offset, so the check never turns third person off.
    if (proc.PatchCode(address, &want, sizeof(want)))
        g_state.cheatsCheckPatched = patched;
}

bool KeyUsable(const Memory::Process& proc, int key) {
    if (key <= 0 || key >= 256) return false;
    // Only while the game is the foreground window.
    DWORD fgPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
    return fgPid != 0 && proc.Pid() != 0 && fgPid == proc.Pid();
}

void UpdateThirdPerson(const Memory::Process& proc, uintptr_t pawn, const Config& cfg) {
    if (!g_state.dwCSGOInput) return;

    uintptr_t input = 0;
    if (!proc.Read(g_state.clientBase + g_state.dwCSGOInput, input) || !PlausiblePtr(input))
        return;

    // Key, only while playing.
    const bool keyDown = KeyUsable(proc, cfg.thirdPersonKey) &&
                         (GetAsyncKeyState(cfg.thirdPersonKey) & 0x8000) != 0;
    if (keyDown && !g_state.thirdPersonKeyWasDown)
        g_state.thirdPersonToggled = !g_state.thirdPersonToggled;
    g_state.thirdPersonKeyWasDown = keyDown;

    bool wanted = false;
    switch (cfg.thirdPersonMode) {
    case kThirdPersonToggle: wanted = g_state.thirdPersonToggled; break;
    case kThirdPersonHold:   wanted = keyDown; break;
    case kThirdPersonAlways: wanted = true; break;
    default:                 wanted = false; break;
    }

    wanted = wanted && cfg.thirdPerson && pawn != 0;

    if (wanted && cfg.thirdPersonScopedOff && IsScoped(proc, pawn))
        wanted = false;

    if (!wanted) {
        // Back to first person, like the "firstperson" command does.
        if (g_state.thirdPersonApplied) {
            g_state.thirdPersonApplied = false;
            proc.Write<bool>(input + g_state.offInThirdPerson, false);
        }
        PatchCheatsCheck(proc, false);
        return;
    }

    // Without sv_cheats the camera code turns third person off every frame.
    PatchCheatsCheck(proc, true);

    // Same as the "thirdperson" command: the camera starts close behind us, the game then
    // moves it every frame, writing it ourselves would fight with that.
    uint8_t inThirdPerson = 0;
    if (!proc.Read(input + g_state.offInThirdPerson, inThirdPerson) || inThirdPerson > 1)
        return;
    if (inThirdPerson == 0) {
        float angles[3]{};
        if (!proc.Read(input + g_state.offViewAngles, angles, sizeof(angles))) return;
        if (!std::isfinite(angles[0]) || !std::isfinite(angles[1]) ||
            std::fabs(angles[0]) > 10000.f || std::fabs(angles[1]) > 10000.f)
            return;

        const float offset[3] = { angles[0], angles[1], kThirdPersonStartDistance };
        if (!proc.Write(input + g_state.offCameraOffset, offset, sizeof(offset))) return;
        if (!proc.Write<bool>(input + g_state.offInThirdPerson, true)) return;
    }
    g_state.thirdPersonApplied = true;
}

// ---------------------------------------------------------------------------
// Viewmodel ConVars
// ---------------------------------------------------------------------------
uintptr_t FindConVarList(const Memory::Process& proc, uintptr_t& count) {
    count = 0;
    const uintptr_t cvar = proc.FindInterface("tier0.dll", kCvarInterface);
    if (!cvar) return 0;

    uint16_t rawCount = 0;
    uintptr_t list = 0;
    if (!proc.Read(cvar + kCvarCount, rawCount) || !proc.Read(cvar + kCvarList, list))
        return 0;
    if (!rawCount || !PlausiblePtr(list)) return 0;

    count = std::min<size_t>(rawCount, kCvarMaxEntries);
    return list;
}

bool FindViewmodelVars(const Memory::Process& proc) {
    uintptr_t count = 0;
    const uintptr_t list = FindConVarList(proc, count);
    if (!list || !count) return false;

    // The whole list in one read, the names one by one.
    std::vector<uint8_t> entries(static_cast<size_t>(count) * kCvarEntrySize);
    if (!proc.Read(list, entries.data(), entries.size())) return false;

    int found = 0;
    for (uintptr_t i = 0; i < count && found < 4; ++i) {
        uintptr_t data = 0;
        std::memcpy(&data, entries.data() + i * kCvarEntrySize, sizeof(data));
        if (!PlausiblePtr(data)) continue;

        uintptr_t namePtr = 0;
        // ConVar objects are aligned, but their string literals need not be.
        if (!proc.Read(data, namePtr) || namePtr < 0x10000 || namePtr >= 0x0000800000000000ULL)
            continue;

        char name[24]{};
        if (!proc.Read(namePtr, name, sizeof(name) - 1)) continue;
        name[sizeof(name) - 1] = '\0';
        if (std::strncmp(name, "viewmodel_", 10) != 0) continue;

        for (auto& var : g_state.vars) {
            if (var.data || std::strcmp(name, var.name) != 0) continue;

            float vmin = 0.f, vmax = 0.f;
            if (!proc.Read(data + kCvarMin, vmin) || !proc.Read(data + kCvarMax, vmax)) break;
            if (!std::isfinite(vmin) || !std::isfinite(vmax)) break;

            var.data = data;
            var.min = vmin;
            var.max = vmax;
            ++found;
            break;
        }
    }

    if (found != 4) {
        for (auto& var : g_state.vars) {
            var.data = 0;
            var.min = 0.f;
            var.max = 0.f;
            var.captured = false;
        }
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Viewmodel clamp scan + patch
// ---------------------------------------------------------------------------
bool IsMovImm(const uint8_t* at) {
    // An imm32 of "mov dword ptr [rsp + x], imm" (C7 44 24 x) or "[rbp + x]" (C7 45 x)
    return at[-4] == 0xC7 || at[-3] == 0xC7;
}

bool FindViewmodelClamps(const Memory::Process& proc) {
    const uintptr_t base = g_state.clientBase;
    const size_t moduleSize = g_state.clientSize;
    if (!base || !moduleSize) {
        g_state.clampNote = "client.dll size unavailable, clamps skipped";
        return false;
    }

    const uint32_t fovMaxWide = FloatBits(kViewmodelFovMax);
    const uint32_t fovMinWide = FloatBits(kViewmodelFovMin);
    const uint32_t offsetWide = FloatBits(kViewmodelOffsetLimit);
    const uint32_t offsetMinWide = FloatBits(-kViewmodelOffsetLimit);

    std::vector<uint8_t> buffer(kClampChunk + kClampOverlap);
    std::vector<ClampPatch> found;

    for (size_t offset = 0x1000; offset < moduleSize; offset += kClampChunk) {
        const size_t size = std::min<size_t>(kClampChunk + kClampOverlap, moduleSize - offset);
        if (size < kClampLookBack + 4 + 16) continue;
        if (!proc.Read(base + offset, buffer.data(), size)) continue;

        for (size_t i = kClampLookBack + 4; i + 16 <= size && i < kClampChunk + kClampLookBack + 4; ++i) {
            // Our values when an earlier run was closed before it could put the game's back.
            const uint32_t fovMax = ReadU32(buffer, i);
            if ((fovMax != kClampFovMax && fovMax != fovMaxWide) || !IsMovImm(buffer.data() + i))
                continue;

            // The min a few bytes later, in a mov to the stack as well.
            size_t minAt = 0;
            for (size_t j = i + 4; j < i + 16 && j + 4 <= size; ++j) {
                const uint32_t fovMin = ReadU32(buffer, j);
                if ((fovMin == kClampFovMin || fovMin == fovMinWide) && IsMovImm(buffer.data() + j)) {
                    minAt = j;
                    break;
                }
            }
            if (!minAt) continue;

            std::vector<ClampPatch> block = {
                { base + offset + i, kClampFovMax, fovMaxWide },
                { base + offset + minAt, kClampFovMin, fovMinWide },
            };

            // The offset limits before it, each an imm32 of a mov to the stack. Always x (2.5)
            // first, then y & z (2): the order tells what a max of ours was.
            bool firstMax = true;
            for (size_t k = i - kClampLookBack; k < i; ++k) {
                const uint32_t value = ReadU32(buffer, k);
                if (!IsMovImm(buffer.data() + k)) continue;

                if (value == kClampOffsetXMax || value == kClampOffsetMax || value == offsetWide) {
                    const uint32_t original =
                        value == offsetWide ? (firstMax ? kClampOffsetXMax : kClampOffsetMax) : value;
                    block.push_back({ base + offset + k, original, offsetWide });
                    firstMax = false;
                } else if (value == kClampOffsetMin || value == offsetMinWide) {
                    block.push_back({ base + offset + k, kClampOffsetMin, offsetMinWide });
                }
            }

            // x, y & z: a max & a min each.
            if (block.size() == 8)
                found.insert(found.end(), block.begin(), block.end());
        }
    }

    if (found.empty()) {
        g_state.clampNote = "viewmodel clamps not found in client.dll";
        return false;
    }

    // Still widened by an earlier run: known as patched, so turning the viewmodel off puts
    // the game's limits back.
    const uint32_t current = proc.Read<uint32_t>(found.front().address);
    const bool leftover = current == found.front().widened;

    g_state.clampPatches = std::move(found);
    g_state.clampsFound = true;
    g_state.clampsPatched = leftover;
    g_state.clampNote = leftover ? "viewmodel clamps found (still widened by an earlier run)"
                                 : "viewmodel clamps found";
    return true;
}

void PatchViewmodelClamps(const Memory::Process& proc, bool patched) {
    if (g_state.clampsPatched == patched || g_state.clampPatches.empty()) return;

    bool allOk = true;
    for (const auto& patch : g_state.clampPatches) {
        const uint32_t value = patched ? patch.widened : patch.original;
        if (!proc.PatchCode(patch.address, &value, sizeof(value)))
            allOk = false;
    }
    if (allOk)
        g_state.clampsPatched = patched;
}

void RestoreViewmodel(const Memory::Process& proc) {
    PatchViewmodelClamps(proc, false);

    for (auto& var : g_state.vars) {
        if (!var.data || !var.captured) continue;
        // Value & limits of the game, it saves them to the config of the player.
        proc.Write(var.data + kCvarValue, var.original);
        proc.Write(var.data + kCvarMin, var.min);
        proc.Write(var.data + kCvarMax, var.max);
        var.captured = false;
    }
}

void UpdateViewmodel(const Memory::Process& proc, const Config& cfg) {
    if (!g_state.viewmodelFound) {
        if (!cfg.viewmodelEnabled) return;
        const auto now = std::chrono::steady_clock::now();
        if (now < g_state.nextViewmodelSearch) return;

        g_state.nextViewmodelSearch = now + kViewmodelSearchRetry;
        if (!FindViewmodelVars(proc)) {
            g_state.viewmodelNote = "viewmodel ConVars not found (tier0 VEngineCvar007)";
            return;
        }
        g_state.viewmodelFound = true;
        g_state.viewmodelNote = "viewmodel ConVars resolved";
    }

    if (!cfg.viewmodelEnabled) {
        RestoreViewmodel(proc);
        return;
    }

    if (!g_state.clampsSearched) {
        g_state.clampsSearched = true;
        FindViewmodelClamps(proc);
    }
    PatchViewmodelClamps(proc, true);

    const float wanted[4] = { cfg.viewmodelFov, cfg.viewmodelX, cfg.viewmodelY, cfg.viewmodelZ };

    for (int i = 0; i < 4; ++i) {
        auto& var = g_state.vars[i];
        if (!var.data) continue;

        float current = 0.f;
        if (!proc.Read(var.data + kCvarValue, current) || !std::isfinite(current)) continue;

        // What the player had, before the first change.
        if (!var.captured) {
            var.original = current;
            var.captured = true;
        }

        // Past the limits of the game: they are widened, the game would clamp it back otherwise.
        const float low = i == 0 ? kViewmodelFovMin : -kViewmodelOffsetLimit;
        const float high = i == 0 ? kViewmodelFovMax : kViewmodelOffsetLimit;
        const float want = std::isfinite(wanted[i]) ? wanted[i] : (i == 0 ? 68.f : 0.f);
        const float value = std::clamp(want, low, high);

        float curMin = 0.f;
        if (proc.Read(var.data + kCvarMin, curMin)) {
            const float newMin = std::min(low, var.min);
            if (curMin != newMin) proc.Write(var.data + kCvarMin, newMin);
        }
        float curMax = 0.f;
        if (proc.Read(var.data + kCvarMax, curMax)) {
            const float newMax = std::max(high, var.max);
            if (curMax != newMax) proc.Write(var.data + kCvarMax, newMax);
        }
        if (current != value)
            proc.Write(var.data + kCvarValue, value);
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
bool Init(const Memory::Process& proc, uintptr_t clientBase) {
    if (!proc.IsAttached() || !clientBase) {
        if (g_state.initialized) Shutdown();
        g_state = State{};
        g_state.tpSigNote = !proc.IsAttached() ? "process not attached" : "client.dll base unavailable";
        return false;
    }

    if (g_state.initialized && g_state.clientBase == clientBase &&
        g_state.pid == proc.Pid()) {
        g_state.proc = &proc; // same process, refreshed wrapper
        return true;
    }

    if (g_state.initialized) Shutdown();

    g_state = State{};
    g_state.proc = &proc;
    g_state.pid = proc.Pid();
    g_state.clientBase = clientBase;
    g_state.clientSize = proc.ModuleSize(L"client.dll");

    if (g_state.clientSize == 0)
        g_state.clampNote = "client.dll size unavailable, clamps skipped";

    if (ResolveThirdPerson(proc, g_state))
        ResolveCheatsCheck(proc, g_state);
    else
        g_state.cheatsNote = "skipped (thirdperson signature missing)";

    g_state.initialized = true;
    return true;
}

void Update(const Memory::Process& proc, uintptr_t clientBase, uintptr_t localPawn, const Config& cfg) {
    if (!proc.IsAttached()) return;

    if (!g_state.initialized || g_state.clientBase != clientBase ||
        g_state.pid != proc.Pid()) {
        if (!Init(proc, clientBase)) return;
    } else {
        g_state.proc = &proc;
    }

    UpdateFov(proc, localPawn, cfg);
    UpdateThirdPerson(proc, localPawn, cfg);
    UpdateViewmodel(proc, cfg);
}

void Shutdown() {
    const Memory::Process* proc = g_state.proc;
    if (proc && proc->IsAttached() && proc->Pid() == g_state.pid) {
        // Leave the game the way we found it.
        if (g_state.thirdPersonApplied && g_state.dwCSGOInput) {
            uintptr_t input = 0;
            if (proc->Read(g_state.clientBase + g_state.dwCSGOInput, input) && PlausiblePtr(input))
                proc->Write<bool>(input + g_state.offInThirdPerson, false);
        }
        g_state.thirdPersonApplied = false;
        PatchCheatsCheck(*proc, false);
        RestoreFov(*proc);
        if (g_state.viewmodelFound)
            RestoreViewmodel(*proc);
    }

    g_state = State{};
}

bool Available() {
    return g_state.initialized;
}

std::string Status() {
    std::ostringstream o;
    if (!g_state.initialized) {
        o << "view: not initialized";
        if (!g_state.tpSigNote.empty()) o << " [" << g_state.tpSigNote << "]";
        return o.str();
    }

    o << "view: client=0x" << std::hex << g_state.clientBase << std::dec
      << " size=" << g_state.clientSize;
    o << " fov=" << (g_state.fovApplied ? "armed" : "idle");

    o << " thirdperson=" << (g_state.dwCSGOInput ? "ready" : "unavailable");
    if (g_state.dwCSGOInput) {
        o << " (input=0x" << std::hex << g_state.dwCSGOInput
          << " angles=0x" << static_cast<uint32_t>(g_state.offViewAngles)
          << " tp=0x" << static_cast<uint32_t>(g_state.offInThirdPerson)
          << " cam=0x" << static_cast<uint32_t>(g_state.offCameraOffset)
          << std::dec << ", " << (g_state.thirdPersonApplied ? "on" : "off") << ")";
    } else if (!g_state.tpSigNote.empty()) {
        o << " [" << g_state.tpSigNote << "]";
    }

    o << " cheatsCheck=" << (g_state.cheatsCheckJump ? "resolved" : "missing");
    if (!g_state.cheatsNote.empty()) o << " [" << g_state.cheatsNote << "]";

    o << " viewmodel=" << (g_state.viewmodelFound ? "resolved" : "missing");
    if (!g_state.viewmodelNote.empty()) o << " [" << g_state.viewmodelNote << "]";
    if (g_state.clampsFound)
        o << " clamps=" << g_state.clampPatches.size()
          << (g_state.clampsPatched ? " (widened)" : " (stock)");
    else
        o << " clamps=missing";
    if (!g_state.clampNote.empty()) o << " [" << g_state.clampNote << "]";

    return o.str();
}

bool ThirdPersonOn() {
    return g_state.thirdPersonApplied;
}

bool IsScoped(const Memory::Process& proc, uintptr_t pawn) {
    if (!pawn) return false;
    uint8_t scoped = 0;
    if (!proc.Read(pawn + kOffIsScoped, scoped)) return false;
    if (scoped > 1) return false; // implausible read: unknown
    return scoped != 0;
}

} // namespace ViewRuntime
} // namespace Silenzio
