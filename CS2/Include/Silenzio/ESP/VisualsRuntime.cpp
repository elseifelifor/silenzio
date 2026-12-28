// Silenzio - ESP/VisualsRuntime.cpp
// Runtime removals (flash / smoke / scope), CGlowProperty outline glow and optional
// old chams (SetRenderColor tint + spawn-protection scene-updater glow).
//
// Ported from the reference cs2-external-esp project (Visuals.cpp/.hpp, Dumper.cpp,
// Offsets.hpp) and adapted to Silenzio's Memory::Process / validated read helpers.
// No external assets, C++17 only.

#include "Silenzio/ESP/VisualsRuntime.h"
#include "Silenzio/ESP/OffsetDumper.h"
#include "Silenzio/Config/BuildOffsets.h"
#include "Silenzio/Misc/GameState.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Silenzio {
namespace VisRuntime {
namespace {

using Clock = std::chrono::steady_clock;
using GameState::ReadChecked;

// ---------------------------------------------------------------------------
// Constants (reference schema / runtime signatures)
// ---------------------------------------------------------------------------
constexpr float kFlashFull = 255.f;
constexpr uintptr_t kM_flFlashMaxAlpha = 0x150C;
constexpr float kSmokeAge = 1000.f;
constexpr int kGlowThroughWalls = 3;

constexpr uintptr_t kIdentityEntity = 0x10;   // CEntityInstance::m_pEntity / identity->entity
constexpr uintptr_t kIdentityHandle = 0x10;   // CEntityIdentity::m_EntityHandle
constexpr uintptr_t kM_hOwnerEntity = 0x520;
constexpr uint32_t kInvalidHandle = 0xFFFFFFFFu;
constexpr uintptr_t kM_bSmokeEffectSpawned = 0x13AA;
constexpr uintptr_t kM_bExplodeEffectBegan = 0x12FC;
constexpr uintptr_t kM_nExplodeEffectTickBegin = 0x12D8;
constexpr uintptr_t kM_bGunGameImmunity = 0x3508;
constexpr uintptr_t kM_clrRender = 0xCA0;
constexpr uintptr_t kM_bIsLocalPlayerController = 0x790;

constexpr int kDefIndexC4 = 49;
constexpr int kChunkCount = 8;
constexpr int kChunkSize = 512;
constexpr size_t kIdentitySize = bo::entityList_entryStride;

constexpr size_t kGlowPageSize = 0x2000;
constexpr size_t kGlowOriginal = 0x00;
constexpr size_t kGlowMark = 0x08;
constexpr uint64_t kGlowMarkValue = 0x574F4C47534D4148ULL; // "HAMSGLOW"
constexpr size_t kGlowTable = 0x100;
constexpr size_t kGlowEntry = 0x30;
constexpr size_t kGlowMaxPawns = 64;
constexpr size_t kGlowCode = 0x1800;
constexpr size_t kUpdaterFunction = 0x08;
constexpr uint32_t kSpawnInvulnerability = 0x244EC9B0u;
constexpr uint32_t kInvulnerabilityColor = 0xB2CAF4DFu;
constexpr uintptr_t kAllocationGranularity = 0x10000;

constexpr size_t kTintPageSize = 0x1000;
constexpr size_t kTintDone = 0x00;      // uint32 set to 1 by our remote stub before returning
constexpr size_t kTintCode = 0x10;
constexpr size_t kTintColors = 0xC00;
constexpr size_t kTintMaxCalls = 32;

constexpr uint8_t kScopeCheckOn = 0x03;
constexpr uint8_t kScopeCheckOff = 0x00;
constexpr uint8_t kScopeLayerOn[3] = { 0x41, 0x38, 0x3E };
constexpr uint8_t kScopeLayerOff[3] = { 0x40, 0x38, 0xFF };
constexpr char kCvarInterface[] = "VEngineCvar007";
constexpr size_t kCvarList = 0x50;
constexpr size_t kCvarCount = 0x48;
constexpr size_t kCvarEntrySize = 0x10;
constexpr size_t kCvarMaxEntries = 0x4000;
constexpr size_t kCvarValue = 0x58;

constexpr char kSigChamsAttributes[] =
    "48 83 BF ?? ?? ?? ?? 00 75 13 48 8B 0D ?? ?? ?? ?? 48 8B D7 48 8B 01 FF 90 ?? ?? ?? ?? "
    "48 8B 8F ?? ?? ?? ?? 4C 8D 44 24 20 0F 57 C0 BA B0 C9 4E 24 66 0F 7F 44 24 20 E8";
constexpr char kSigChamsSceneNode[] =
    "48 89 5C 24 08 57 48 83 EC 40 48 8B B9 ?? ?? ?? ?? 48 8B D9 48 85 FF 0F 84";
constexpr char kSigChamsSceneList[] =
    "3B 51 ?? 7C 03 33 C0 C3 48 8B 41 ?? 48 8B 0D ?? ?? ?? ?? 48 63 D2 48 8B 14 D0 E9";
constexpr char kSigChamsSceneObject[] =
    "48 85 D2 75 03 33 C0 C3 48 8B 42 ?? C3";
constexpr char kSigChamsUpdater[] =
    "E8 ?? ?? ?? ?? 48 8B 8B ?? ?? ?? ?? 33 FF 48 85 C9 74 18 48 8B 93";
constexpr char kSigSetRenderColor[] =
    "40 53 48 83 EC 20 8B 02 48 8B D9 39 81 ?? ?? ?? ?? 74 06 89 81 ?? ?? ?? ?? "
    "48 8B 89 ?? ?? ?? ?? 0F B6 52 03 48 8B 01 FF 50 ?? 48 8B CB 48 83 C4 20 5B E9";
constexpr char kSigSmokeVolume[] =
    "66 C7 81 ?? ?? 00 00 00 01 48 81 C1 ?? ?? 00 00 E8";
constexpr char kSigSmokeStart[] =
    "48 8B 86 ?? ?? 00 00 BA FF FF FF FF F3 0F 11 B0 ?? ?? 00 00 48 8B 86 ?? ?? 00 00 C6 80";
constexpr char kSigScopeCheck[] =
    "F3 0F 10 09 0F 57 C0 0F 2F C8 77 ?? 80 79 04 00 75 ?? 32 C0 C3 B0 01 C3";
constexpr char kSigScopeLayer[] =
    "4C 8D 76 04 EB 04 4D 8D 6F 10 ?? 38 ?? 0F 84 ?? ?? ?? ?? 49 8B 0F 0F 57 C0 48 83 FB FF";

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------
float Clamp01(float v) {
    if (!std::isfinite(v)) return 0.f;
    return std::max(0.f, std::min(1.f, v));
}

uint32_t PackColor4(const float c[4]) {
    auto byte = [](float v) {
        return static_cast<uint32_t>(Clamp01(v) * 255.f + 0.5f);
    };
    return byte(c[0]) | (byte(c[1]) << 8) | (byte(c[2]) << 16) | (byte(c[3]) << 24);
}

int ClampLineWidth(int v) {
    return std::max(1, std::min(16, v));
}

std::vector<uint8_t> ParsePattern(const char* text) {
    std::vector<uint8_t> out;
    if (!text) return out;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(text);
    while (*p) {
        while (*p && std::isspace(*p)) ++p;
        if (!*p) break;
        const unsigned char* start = p;
        while (*p && !std::isspace(*p)) ++p;
        const size_t len = static_cast<size_t>(p - start);
        if ((len == 1 && start[0] == '?') || (len == 2 && start[0] == '?' && start[1] == '?')) {
            out.push_back(0);
            continue;
        }
        if (len == 0 || len > 2) return {};
        unsigned value = 0;
        for (size_t i = 0; i < len; ++i) {
            const unsigned char ch = start[i];
            int digit = -1;
            if (ch >= '0' && ch <= '9') digit = ch - '0';
            else if (ch >= 'a' && ch <= 'f') digit = ch - 'a' + 10;
            else if (ch >= 'A' && ch <= 'F') digit = ch - 'A' + 10;
            if (digit < 0) return {};
            value = (value << 4) | static_cast<unsigned>(digit);
        }
        out.push_back(static_cast<uint8_t>(value & 0xFF));
    }
    return out;
}

uintptr_t FindSig(const Memory::Process& proc, const char* pattern) {
    const std::vector<uint8_t> bytes = ParsePattern(pattern);
    if (bytes.empty()) return 0;
    return proc.FindSignature(bytes, nullptr);
}

bool IsLive(const Memory::Process& proc, uintptr_t entity) {
    if (!entity) return false;
    uintptr_t identity = 0;
    if (!ReadChecked(proc, entity + kIdentityEntity, identity) || !identity) return false;
    uintptr_t back = 0;
    return ReadChecked(proc, identity, back) && back == entity;
}

void Emit(std::vector<uint8_t>& code, std::initializer_list<uint8_t> bytes) {
    code.insert(code.end(), bytes.begin(), bytes.end());
}

void Emit32(std::vector<uint8_t>& code, uint32_t value) {
    for (int i = 0; i < 4; ++i)
        code.push_back(static_cast<uint8_t>(value >> (i * 8)));
}

void Emit64(std::vector<uint8_t>& code, uint64_t value) {
    for (int i = 0; i < 8; ++i)
        code.push_back(static_cast<uint8_t>(value >> (i * 8)));
}

void WriteRel32(std::vector<uint8_t>& code, size_t at, uint32_t value) {
    for (int i = 0; i < 4; ++i)
        code[at + i] = static_cast<uint8_t>(value >> (i * 8));
}

// ---------------------------------------------------------------------------
// Runtime state
// ---------------------------------------------------------------------------
struct HiddenSmoke {
    float volumeStart = 0.f;
    uintptr_t render = 0;
    float renderStart = 0.f;
};

struct TintState {
    uint32_t original = 0;
    uint32_t applied = 0;
    bool done = false;
};

struct GlowTarget {
    uintptr_t entity = 0;
    uint32_t color = 0;
};

struct ChamsTarget {
    uintptr_t pawn = 0;
    float color[4] = { 0.f, 0.f, 0.f, 1.f };
    bool tint = false;
    bool glow = false;
    float glowStrength = 0.5f;
};

enum Kind : uint8_t {
    kNone = 0,
    kSmoke = 1,
    kMolotov = 2,
    kFlash = 3,
    kHE = 4,
    kDecoy = 5,
    kFire = 6,
    kWeapon = 7,
    kKit = 8,
};

struct State {
    const Memory::Process* proc = nullptr;
    uintptr_t clientBase = 0;
    size_t clientSize = 0;
    bool initialized = false;
    bool active = false;

    // Signature / resolved fields
    bool sigScopeCheck = false;
    bool sigScopeLayer = false;
    bool bundleScopeChams_unused = false;
    bool sigSmokeVolume = false;
    bool sigSmokeStart = false;
    bool sigSetRenderColor = false;
    bool sigChamsAttributes = false;
    bool sigChamsSceneNode = false;
    bool sigChamsSceneList = false;
    bool sigChamsSceneObject = false;
    bool sigChamsUpdater = false;

    bool scopeOk = false;
    uintptr_t scopeCheckAddr = 0;
    uintptr_t scopeLayerAddr = 0;
    bool scopeHidden = false;
    int scopeLineWidth = 1;
    uintptr_t scopeWidthConvar = 0;
    Clock::time_point nextScopeWidth{};

    bool smokeOk = false;
    uintptr_t smokeVolume = 0;
    uintptr_t smokeVolumeStart = 0;
    uintptr_t smokeRenderObject = 0;
    uintptr_t smokeRenderStart = 0;

    bool setRenderColorOk = false;
    uintptr_t fnSetRenderColor = 0; // RVA

    bool modelGlowOk = false;
    uintptr_t m_pSceneObjectUpdater = 0;
    uintptr_t m_pSceneNode = 0;
    uintptr_t sceneNodeCount = 0;
    uintptr_t sceneNodeList = 0;
    uintptr_t sceneHandleObject = 0;
    uintptr_t sceneObjectAttributes = 0;
    uintptr_t dwSceneSystem = 0; // RVA
    uintptr_t sceneSystemAllocateAttributes = 0;
    uintptr_t fnSetAttributeFloat4 = 0; // RVA

    // Live runtime state
    bool flashWritten = false;
    uintptr_t lastLocalPawnRva = 0;
    std::unordered_map<uintptr_t, HiddenSmoke> hiddenSmokes;
    std::unordered_map<uintptr_t, uint32_t> glowing;
    std::unordered_map<uintptr_t, TintState> tinted;
    std::unordered_map<uintptr_t, uintptr_t> glowHooked;
    std::vector<uint8_t> glowTable;
    uintptr_t glowPage = 0;

    uintptr_t tintPage = 0;
    bool tintBusy = false;
    Clock::time_point tintBusySince{};
    Clock::time_point chamsRetry{};

    std::unordered_map<uintptr_t, uint8_t> nameKinds;
    uintptr_t lastEntityList = 0;

    size_t lastGlowTargets = 0;
    size_t lastSmokeCandidates = 0;
    size_t lastChamsTargets = 0;
    bool warnedUpdater = false;
};

State g;

// ---------------------------------------------------------------------------
// Entity classification
// ---------------------------------------------------------------------------
Kind ClassifyName(const char* name) {
    if (!name || !name[0]) return kNone;
    if (std::strcmp(name, "smokegrenade_projectile") == 0 || std::strcmp(name, "C_SmokeGrenadeProjectile") == 0)
        return kSmoke;
    if (std::strcmp(name, "molotov_projectile") == 0 || std::strcmp(name, "C_MolotovProjectile") == 0 ||
        std::strcmp(name, "incendiary_projectile") == 0 || std::strcmp(name, "C_IncendiaryProjectile") == 0)
        return kMolotov;
    if (std::strcmp(name, "flashbang_projectile") == 0 || std::strcmp(name, "C_FlashbangProjectile") == 0)
        return kFlash;
    if (std::strcmp(name, "hegrenade_projectile") == 0 || std::strcmp(name, "C_HEGrenadeProjectile") == 0)
        return kHE;
    if (std::strcmp(name, "decoy_projectile") == 0 || std::strcmp(name, "C_DecoyProjectile") == 0)
        return kDecoy;
    if (std::strcmp(name, "inferno") == 0 || std::strcmp(name, "C_Inferno") == 0)
        return kFire;
    if (std::strncmp(name, "weapon_", 7) == 0)
        return kWeapon;
    if (std::strcmp(name, "item_defuser") == 0 || std::strcmp(name, "item_cutters") == 0)
        return kKit;
    return kNone;
}

bool IsUtilityDefIndex(int def) {
    switch (def) {
    case 43: // flashbang
    case 44: // HE grenade
    case 45: // smoke grenade
    case 46: // molotov
    case 47: // decoy
    case 48: // incendiary
        return true;
    default:
        return false;
    }
}

Kind ClassifyEntity(const Memory::Process& proc, uintptr_t namePtr, uintptr_t classInfo) {
    const uintptr_t key = namePtr ? namePtr : classInfo;
    if (!key) return kNone;

    auto it = g.nameKinds.find(key);
    if (it != g.nameKinds.end()) return static_cast<Kind>(it->second);

    Kind result = kNone;
    char name[64]{};
    constexpr uintptr_t kClassInfoBinding = 0x08;
    constexpr uintptr_t kBindingName = 0x08;
    constexpr uintptr_t kIdentityClassInfo = 0x08;
    constexpr uintptr_t kIdentityDesignerName = 0x20;

    if (namePtr && GameState::PlausibleAddr(namePtr) && proc.Read(namePtr, name, sizeof(name) - 1)) {
        name[sizeof(name) - 1] = '\0';
        result = ClassifyName(name);
    }
    if (result == kNone && classInfo && GameState::PlausiblePtr(classInfo)) {
        uintptr_t binding = 0;
        uintptr_t classNamePtr = 0;
        if (ReadChecked(proc, classInfo + kClassInfoBinding, binding) &&
            GameState::PlausiblePtr(binding) &&
            ReadChecked(proc, binding + kBindingName, classNamePtr) &&
            GameState::PlausibleAddr(classNamePtr)) {
            char className[64]{};
            if (proc.Read(classNamePtr, className, sizeof(className) - 1)) {
                className[sizeof(className) - 1] = '\0';
                result = ClassifyName(className);
            }
        }
    }

    if (g.nameKinds.size() > 4096) g.nameKinds.clear();
    g.nameKinds.emplace(key, static_cast<uint8_t>(result));
    (void)kIdentityClassInfo;
    (void)kIdentityDesignerName;
    return result;
}

int ThrownSlot(Kind kind) {
    switch (kind) {
    case kSmoke: return 0;   // ThrownSmoke
    case kMolotov: return 1; // ThrownMolotov
    case kFlash: return 2;   // ThrownFlash
    case kHE: return 3;      // ThrownHE
    default: return 4;       // ThrownDecoy
    }
}

// ---------------------------------------------------------------------------
// Scope bytes / line width
// ---------------------------------------------------------------------------
bool SetScopeHidden(const Memory::Process& proc, bool hide) {
    if (!g.scopeOk) return false;

    uint8_t curCheck = 0;
    uint8_t curLayer[3]{};
    if (!ReadChecked(proc, g.scopeCheckAddr, curCheck)) return false;
    if (!proc.Read(g.scopeLayerAddr, curLayer, sizeof(curLayer))) return false;

    const uint8_t wantedCheck = hide ? kScopeCheckOff : kScopeCheckOn;
    const uint8_t* wantedLayer = hide ? kScopeLayerOff : kScopeLayerOn;
    if (curCheck == wantedCheck && std::memcmp(curLayer, wantedLayer, sizeof(curLayer)) == 0) {
        g.scopeHidden = hide;
        return true;
    }

    const bool layerPatched = proc.PatchCode(g.scopeLayerAddr, wantedLayer, 3);
    if (!layerPatched) return false;
    if (!proc.PatchCode(g.scopeCheckAddr, &wantedCheck, 1)) {
        proc.PatchCode(g.scopeLayerAddr, curLayer, sizeof(curLayer));
        return false;
    }
    (void)curCheck;
    g.scopeHidden = hide;
    return true;
}

int NormalizeConvarWidth(int raw) {
    int width = raw;
    if (raw < 1 || raw > 16) {
        float asFloat = 0.f;
        std::memcpy(&asFloat, &raw, sizeof(asFloat));
        if (std::isfinite(asFloat) && asFloat > 0.5f && asFloat < 16.5f)
            width = static_cast<int>(std::lround(asFloat));
    }
    return ClampLineWidth(width);
}

uintptr_t FindConVar(const Memory::Process& proc, const char* name) {
    const uintptr_t cvar = proc.FindInterface("tier0.dll", kCvarInterface);
    if (!cvar) return 0;
    uint16_t count = 0;
    if (!ReadChecked(proc, cvar + kCvarCount, count)) return 0;
    const size_t n = std::min<size_t>(static_cast<size_t>(count), kCvarMaxEntries);
    uintptr_t list = 0;
    if (!ReadChecked(proc, cvar + kCvarList, list) || !list) return 0;

    std::vector<uint8_t> entries(n * kCvarEntrySize);
    if (entries.empty() || !proc.Read(list, entries.data(), entries.size())) return 0;
    for (size_t i = 0; i < n; ++i) {
        uintptr_t data = 0;
        std::memcpy(&data, entries.data() + i * kCvarEntrySize, sizeof(data));
        if (!data) continue;
        uintptr_t namePtr = 0;
        if (!ReadChecked(proc, data, namePtr) || !namePtr) continue;
        char buf[64]{};
        if (proc.Read(namePtr, buf, sizeof(buf) - 1) && std::strcmp(buf, name) == 0)
            return data;
    }
    return 0;
}

void UpdateScope(const Memory::Process& proc, const Config& cfg) {
    const bool wanted = cfg.noScopeOverlay || cfg.noScopeBlur;
    if (g.scopeOk && wanted != g.scopeHidden)
        SetScopeHidden(proc, wanted);

    const int fallback = ClampLineWidth(cfg.scopeLineWidth);
    if (!g.scopeHidden) {
        g.scopeLineWidth = fallback;
        g.nextScopeWidth = Clock::time_point{};
        return;
    }

    const auto now = Clock::now();
    if (now < g.nextScopeWidth) return;
    g.nextScopeWidth = now + std::chrono::seconds(1);

    if (!g.scopeWidthConvar)
        g.scopeWidthConvar = FindConVar(proc, "cl_crosshair_sniper_width");

    int width = fallback;
    if (g.scopeWidthConvar) {
        int raw = 0;
        if (ReadChecked(proc, g.scopeWidthConvar + kCvarValue, raw))
            width = NormalizeConvarWidth(raw);
        else
            g.scopeWidthConvar = 0;
    }
    g.scopeLineWidth = ClampLineWidth(width);
}

// ---------------------------------------------------------------------------
// Signature resolution
// ---------------------------------------------------------------------------
bool InClientRange(uintptr_t addr) {
    return g.clientBase && addr >= g.clientBase &&
           (g.clientSize == 0 || addr < g.clientBase + g.clientSize);
}

void ResolveScope(const Memory::Process& proc) {
    const uintptr_t checkHit = FindSig(proc, kSigScopeCheck);
    if (checkHit) {
        const uintptr_t addr = checkHit + 17;
        uint8_t byte = 0;
        if (ReadChecked(proc, addr, byte) && (byte == kScopeCheckOn || byte == kScopeCheckOff)) {
            g.scopeCheckAddr = addr;
            g.sigScopeCheck = true;
        }
    }

    const uintptr_t layerHit = FindSig(proc, kSigScopeLayer);
    if (layerHit) {
        const uintptr_t addr = layerHit + 10;
        uint8_t bytes[3]{};
        if (proc.Read(addr, bytes, sizeof(bytes))) {
            const bool on = std::memcmp(bytes, kScopeLayerOn, sizeof(bytes)) == 0;
            const bool off = std::memcmp(bytes, kScopeLayerOff, sizeof(bytes)) == 0;
            if (on || off) {
                g.scopeLayerAddr = addr;
                g.sigScopeLayer = true;
            }
        }
    }

    if (!g.sigScopeCheck || !g.sigScopeLayer) return;

    uint8_t curCheck = 0;
    uint8_t curLayer[3]{};
    if (!ReadChecked(proc, g.scopeCheckAddr, curCheck) ||
        !proc.Read(g.scopeLayerAddr, curLayer, sizeof(curLayer)))
        return;

    const bool checkOn = curCheck == kScopeCheckOn;
    const bool checkOff = curCheck == kScopeCheckOff;
    const bool layerOn = std::memcmp(curLayer, kScopeLayerOn, sizeof(curLayer)) == 0;
    const bool layerOff = std::memcmp(curLayer, kScopeLayerOff, sizeof(curLayer)) == 0;
    if (!(checkOn || checkOff) || !(layerOn || layerOff)) return;

    if (checkOff || layerOff) {
        // Restore bytes an earlier run left patched off.
        if (!proc.PatchCode(g.scopeLayerAddr, kScopeLayerOn, 3)) return;
        if (!proc.PatchCode(g.scopeCheckAddr, &kScopeCheckOn, 1)) {
            proc.PatchCode(g.scopeLayerAddr, curLayer, sizeof(curLayer));
            return;
        }
    }
    g.scopeOk = true;
    g.scopeHidden = false;
}

void ResolveSmoke(const Memory::Process& proc) {
    const uintptr_t volumeHit = FindSig(proc, kSigSmokeVolume);
    if (volumeHit) {
        int32_t vol = 0;
        if (ReadChecked(proc, volumeHit + 12, vol) && vol > 0 && vol < 0x100000) {
            g.smokeVolume = static_cast<uintptr_t>(vol);
            g.sigSmokeVolume = true;
        }
    }

    const uintptr_t startHit = FindSig(proc, kSigSmokeStart);
    if (startHit) {
        uint8_t code[0x100]{};
        if (proc.Read(startHit, code, sizeof(code))) {
            bool foundStart = false;
            for (size_t i = 20; i + 5 <= sizeof(code); ++i) {
                if (code[i] == 0xF3 && code[i + 1] == 0x0F &&
                    code[i + 2] == 0x11 && code[i + 3] == 0x76) {
                    const uint8_t off = code[i + 4];
                    if (off) {
                        g.smokeVolumeStart = off;
                        foundStart = true;
                    }
                    break;
                }
            }
            int32_t renderObject = 0;
            int32_t renderStart = 0;
            std::memcpy(&renderObject, &code[3], sizeof(renderObject));
            std::memcpy(&renderStart, &code[16], sizeof(renderStart));
            if (renderObject > 0 && renderObject < 0x100000)
                g.smokeRenderObject = static_cast<uintptr_t>(renderObject);
            if (renderStart > 0 && renderStart < 0x100000)
                g.smokeRenderStart = static_cast<uintptr_t>(renderStart);
            if (foundStart) g.sigSmokeStart = true;
        }
    }

    g.smokeOk = g.sigSmokeVolume && g.sigSmokeStart &&
                g.smokeVolume != 0 && g.smokeVolumeStart != 0;
}

void ResolveSetRenderColor(const Memory::Process& proc) {
    const uintptr_t hit = FindSig(proc, kSigSetRenderColor);
    if (!hit || !InClientRange(hit) || hit == g.clientBase) return;
    g.fnSetRenderColor = hit - g.clientBase;
    g.setRenderColorOk = true;
    g.sigSetRenderColor = true;
}

void ResolveModelGlow(const Memory::Process& proc) {
    const uintptr_t attributesHit = FindSig(proc, kSigChamsAttributes);
    const uintptr_t nodeHit = FindSig(proc, kSigChamsSceneNode);
    const uintptr_t listHit = FindSig(proc, kSigChamsSceneList);
    const uintptr_t objectHit = FindSig(proc, kSigChamsSceneObject);
    const uintptr_t updaterHit = FindSig(proc, kSigChamsUpdater);

    g.sigChamsAttributes = attributesHit != 0;
    g.sigChamsSceneNode = nodeHit != 0;
    g.sigChamsSceneList = listHit != 0;
    g.sigChamsSceneObject = objectHit != 0;
    g.sigChamsUpdater = updaterHit != 0;
    if (!g.sigChamsAttributes || !g.sigChamsSceneNode || !g.sigChamsSceneList ||
        !g.sigChamsSceneObject || !g.sigChamsUpdater)
        return;

    int32_t sceneObjectAttributes = 0;
    int32_t sceneSystemDisp = 0;
    int32_t allocateAttributes = 0;
    int32_t setAttributeDisp = 0;
    int32_t sceneNode = 0;
    int32_t sceneUpdater = 0;
    uint8_t nodeCount = 0;
    uint8_t nodeList = 0;
    uint8_t handleObject = 0;

    constexpr size_t kCallAt = 55;
    const bool readOk =
        ReadChecked(proc, attributesHit + 3, sceneObjectAttributes) &&
        ReadChecked(proc, attributesHit + 13, sceneSystemDisp) &&
        ReadChecked(proc, attributesHit + 25, allocateAttributes) &&
        ReadChecked(proc, attributesHit + kCallAt + 1, setAttributeDisp) &&
        ReadChecked(proc, nodeHit + 13, sceneNode) &&
        ReadChecked(proc, listHit + 2, nodeCount) &&
        ReadChecked(proc, listHit + 11, nodeList) &&
        ReadChecked(proc, objectHit + 11, handleObject) &&
        ReadChecked(proc, updaterHit + 22, sceneUpdater);
    if (!readOk) return;

    const uintptr_t sceneSystemAddr = static_cast<uintptr_t>(
        static_cast<intptr_t>(attributesHit + 17) + static_cast<intptr_t>(sceneSystemDisp));
    const uintptr_t setAttributeAddr = static_cast<uintptr_t>(
        static_cast<intptr_t>(attributesHit + kCallAt + 5) + static_cast<intptr_t>(setAttributeDisp));

    if (sceneObjectAttributes <= 0 || sceneObjectAttributes >= 0x100000 ||
        allocateAttributes <= 0 || allocateAttributes >= 0x100000 ||
        sceneNode <= 0 || sceneNode >= 0x100000 ||
        sceneUpdater <= 0 || sceneUpdater >= 0x100000 ||
        nodeCount == 0 || nodeList == 0 || handleObject == 0 ||
        !InClientRange(sceneSystemAddr) || !InClientRange(setAttributeAddr) ||
        setAttributeAddr == g.clientBase)
        return;

    g.m_pSceneObjectUpdater = static_cast<uintptr_t>(sceneUpdater);
    g.m_pSceneNode = static_cast<uintptr_t>(sceneNode);
    g.sceneNodeCount = nodeCount;
    g.sceneNodeList = nodeList;
    g.sceneHandleObject = handleObject;
    g.sceneObjectAttributes = static_cast<uintptr_t>(sceneObjectAttributes);
    g.dwSceneSystem = sceneSystemAddr - g.clientBase;
    g.sceneSystemAllocateAttributes = static_cast<uintptr_t>(allocateAttributes);
    g.fnSetAttributeFloat4 = setAttributeAddr - g.clientBase;
    g.modelGlowOk = true;
}

void ClearTrackingState() {
    g.flashWritten = false;
    g.scopeHidden = false;
    g.scopeLineWidth = 1;
    g.scopeWidthConvar = 0;
    g.nextScopeWidth = Clock::time_point{};
    g.hiddenSmokes.clear();
    g.glowing.clear();
    g.tinted.clear();
    g.glowHooked.clear();
    g.glowTable.clear();
    g.glowPage = 0;
    g.tintPage = 0;
    g.tintBusy = false;
    g.tintBusySince = Clock::time_point{};
    g.chamsRetry = Clock::time_point{};
    g.nameKinds.clear();
    g.lastEntityList = 0;
    g.lastGlowTargets = 0;
    g.lastSmokeCandidates = 0;
    g.lastChamsTargets = 0;
    g.warnedUpdater = false;
    g.lastLocalPawnRva = bo::IsSet(bo::dwLocalPlayerPawn) ? bo::dwLocalPlayerPawn : 0;
}

void ClearResolvedState() {
    g.sigScopeCheck = g.sigScopeLayer = false;
    g.sigSmokeVolume = g.sigSmokeStart = false;
    g.sigSetRenderColor = false;
    g.sigChamsAttributes = g.sigChamsSceneNode = g.sigChamsSceneList = false;
    g.sigChamsSceneObject = g.sigChamsUpdater = false;
    g.scopeOk = false;
    g.scopeCheckAddr = g.scopeLayerAddr = 0;
    g.smokeOk = false;
    g.smokeVolume = g.smokeVolumeStart = 0;
    g.smokeRenderObject = g.smokeRenderStart = 0;
    g.setRenderColorOk = false;
    g.fnSetRenderColor = 0;
    g.modelGlowOk = false;
    g.m_pSceneObjectUpdater = g.m_pSceneNode = 0;
    g.sceneNodeCount = g.sceneNodeList = g.sceneHandleObject = 0;
    g.sceneObjectAttributes = 0;
    g.dwSceneSystem = g.sceneSystemAllocateAttributes = 0;
    g.fnSetAttributeFloat4 = 0;
}

// ---------------------------------------------------------------------------
// Entity scan (read-only)
// ---------------------------------------------------------------------------
struct ScanResult {
    std::vector<GlowTarget> glowTargets;
    std::vector<uintptr_t> smokeCandidates;
    std::vector<ChamsTarget> chamsTargets;
    std::unordered_set<uintptr_t> known;
};

void ScanPlayersForChams(const Memory::Process& proc, uintptr_t entityList,
                         uintptr_t localPawnRaw, const Config& cfg,
                         ScanResult& out) {
    if (!cfg.oldChams) return;

    int localTeam = 0;
    if (localPawnRaw) {
        uint8_t team = 0;
        if (ReadChecked(proc, localPawnRaw + bo::m_iTeamNum, team))
            localTeam = static_cast<int>(team);
    }
    if (localTeam == 0) {
        for (uint32_t idx = 1; idx <= 64; ++idx) {
            const uintptr_t ctrl = GameState::EntityByIndex(proc, entityList, idx);
            if (!ctrl) continue;
            uint8_t isLocal = 0;
            if (!ReadChecked(proc, ctrl + kM_bIsLocalPlayerController, isLocal) || !isLocal)
                continue;
            uint8_t team = 0;
            if (ReadChecked(proc, ctrl + bo::m_iTeamNum, team)) {
                localTeam = static_cast<int>(team);
                if (localTeam != 0) break;
            }
        }
    }

    std::unordered_set<uintptr_t> seen;
    for (uint32_t idx = 1; idx <= 64; ++idx) {
        const uintptr_t ctrl = GameState::EntityByIndex(proc, entityList, idx);
        if (!ctrl) continue;

        uintptr_t pawn = 0;
        uint32_t handle = 0;
        if (ReadChecked(proc, ctrl + bo::m_hPlayerPawn, handle))
            pawn = GameState::ResolveHandle(proc, entityList, handle);
        if (!GameState::PlausiblePtr(pawn) && ReadChecked(proc, ctrl + bo::m_hPawn, handle))
            pawn = GameState::ResolveHandle(proc, entityList, handle);
        if (!GameState::PlausiblePtr(pawn)) continue;
        if (pawn == localPawnRaw) continue;
        if (!seen.insert(pawn).second) continue;

        int health = 0;
        if (!ReadChecked(proc, pawn + bo::m_iHealth, health) || health <= 0) continue;
        uint8_t lifeState = 0;
        if (ReadChecked(proc, pawn + bo::m_lifeState, lifeState) && lifeState != 0) continue;

        uint8_t immune = 0;
        if (ReadChecked(proc, pawn + kM_bGunGameImmunity, immune) && immune != 0) continue;

        uint8_t teamByte = 0;
        if (!ReadChecked(proc, pawn + bo::m_iTeamNum, teamByte)) {
            if (!ReadChecked(proc, ctrl + bo::m_iTeamNum, teamByte)) continue;
        }
        const int team = static_cast<int>(teamByte);
        const bool enemy = localTeam == 0 || team != localTeam;
        if (enemy ? !cfg.oldChamsEnemies : !cfg.oldChamsTeam) continue;

        ChamsTarget target;
        target.pawn = pawn;
        for (int i = 0; i < 4; ++i) target.color[i] = cfg.oldChamsColor[i];
        target.tint = cfg.oldChamsTint;
        target.glow = cfg.oldChamsGlow;
        target.glowStrength = Clamp01(cfg.oldChamsGlowStrength);
        out.chamsTargets.push_back(target);
    }
}

bool ScanWorld(const Memory::Process& proc, uintptr_t clientBase, uintptr_t entityList,
               const Config& cfg, uintptr_t localPawnRaw, ScanResult& out) {
    if (!GameState::PlausiblePtr(entityList)) return false;
    if (g.lastEntityList != entityList) {
        g.lastEntityList = entityList;
        g.nameKinds.clear();
    }

    auto addGlow = [&](uintptr_t entity, const float color[4]) {
        if (!entity) return;
        out.glowTargets.push_back({ entity, PackColor4(color) });
    };

    std::vector<uint8_t> chunkBuf(kIdentitySize * static_cast<size_t>(kChunkSize));
    constexpr uintptr_t kIdentityClassInfo = 0x08;
    constexpr uintptr_t kIdentityDesignerName = 0x20;

    for (int chunk = 0; chunk < kChunkCount; ++chunk) {
        uintptr_t chunkAddress = 0;
        const uintptr_t chunkSlot = entityList + bo::entityList_listOffset +
                                    8u * static_cast<uintptr_t>(chunk);
        if (!ReadChecked(proc, chunkSlot, chunkAddress) ||
            !GameState::PlausiblePtr(chunkAddress))
            continue;
        if (!proc.Read(chunkAddress, chunkBuf.data(), chunkBuf.size())) continue;

        for (int i = 0; i < kChunkSize; ++i) {
            const uint8_t* identity = chunkBuf.data() + kIdentitySize * static_cast<size_t>(i);
            uintptr_t ent = 0;
            uintptr_t classInfo = 0;
            uintptr_t namePtr = 0;
            std::memcpy(&ent, identity + 0x00, sizeof(ent));
            std::memcpy(&classInfo, identity + kIdentityClassInfo, sizeof(classInfo));
            std::memcpy(&namePtr, identity + kIdentityDesignerName, sizeof(namePtr));

            if (!GameState::PlausiblePtr(ent)) continue;
            if (!classInfo && !namePtr) continue;

            const Kind kind = ClassifyEntity(proc, namePtr, classInfo);
            if (kind == kNone) continue;

            if (kind >= kSmoke && kind <= kDecoy) {
                out.known.insert(ent);

                uint8_t didSmoke = 0;
                uint8_t spawned = 0;
                const bool haveDid = ReadChecked(proc, ent + bo::m_bDidSmokeEffect, didSmoke);
                const bool haveSpawned = ReadChecked(proc, ent + kM_bSmokeEffectSpawned, spawned);

                bool detonated = false;
                if (kind == kSmoke) {
                    detonated = (haveDid && didSmoke != 0) || (haveSpawned && spawned != 0);
                    if (detonated) out.smokeCandidates.push_back(ent);
                } else {
                    uint8_t effectBegan = 0;
                    int32_t tickBegin = 0;
                    const bool haveBegan = ReadChecked(proc, ent + kM_bExplodeEffectBegan, effectBegan);
                    const bool haveTick = ReadChecked(proc, ent + kM_nExplodeEffectTickBegin, tickBegin);
                    detonated = (haveBegan && effectBegan != 0) || (haveTick && tickBegin > 0);
                }

                if (cfg.glowThrown && !detonated) {
                    const int slot = ThrownSlot(kind);
                    addGlow(ent, cfg.thrownColor[slot]);
                }
            } else if (kind == kFire) {
                out.known.insert(ent);
            } else if (kind == kWeapon || kind == kKit) {
                uint32_t owner = 0;
                if (!ReadChecked(proc, ent + kM_hOwnerEntity, owner) || owner != kInvalidHandle)
                    continue;

                if (kind == kKit) {
                    out.known.insert(ent);
                    if (cfg.glowItems) addGlow(ent, cfg.itemColor);
                } else {
                    uint16_t defIndex = 0;
                    const uintptr_t defAddr = ent + bo::C_EconEntity_m_AttributeManager +
                                              bo::C_AttributeContainer_m_Item +
                                              bo::C_EconItemView_m_iItemDefinitionIndex;
                    if (!ReadChecked(proc, defAddr, defIndex)) continue;
                    if (defIndex == 0 || defIndex > 5000) continue;
                    out.known.insert(ent);

                    if (defIndex == kDefIndexC4) {
                        if (cfg.glowDroppedBomb) addGlow(ent, cfg.droppedBombColor);
                    } else if (IsUtilityDefIndex(static_cast<int>(defIndex))) {
                        if (cfg.glowUtility) addGlow(ent, cfg.utilityColor);
                    } else {
                        if (cfg.glowItems) addGlow(ent, cfg.itemColor);
                    }
                }
            }
        }
    }

    uintptr_t planted = 0;
    if (bo::IsSet(bo::dwPlantedC4) &&
        ReadChecked(proc, clientBase + bo::dwPlantedC4, planted) &&
        GameState::PlausiblePtr(planted)) {
        out.known.insert(planted);
        if (cfg.glowBomb) addGlow(planted, cfg.bombColor);
    }

    ScanPlayersForChams(proc, entityList, localPawnRaw, cfg, out);
    return true;
}

// ---------------------------------------------------------------------------
// Flash / smoke / glow
// ---------------------------------------------------------------------------
void UpdateFlash(const Memory::Process& proc, uintptr_t localPawn, const Config& cfg) {
    if (!localPawn) return;

    const uintptr_t address = localPawn + kM_flFlashMaxAlpha;
    if (cfg.noFlash) {
        float wanted = cfg.flashMaxAlpha;
        if (!std::isfinite(wanted)) wanted = 0.f;
        wanted = std::max(0.f, std::min(kFlashFull, wanted));
        float current = 0.f;
        if (!proc.Read(address, &current, sizeof(current)) || current != wanted)
            proc.Write(address, &wanted, sizeof(wanted));
        g.flashWritten = true;
        return;
    }

    if (g.flashWritten) {
        const float full = kFlashFull;
        proc.Write(address, &full, sizeof(full));
        g.flashWritten = false;
    }
}

void RestoreSmokeEntity(const Memory::Process& proc, uintptr_t entity, const HiddenSmoke& hidden) {
    if (!IsLive(proc, entity)) return;
    const uintptr_t volume = entity + g.smokeVolume;
    proc.Write(volume + g.smokeVolumeStart, &hidden.volumeStart, sizeof(hidden.volumeStart));
    if (hidden.render && g.smokeRenderObject) {
        uintptr_t current = 0;
        if (ReadChecked(proc, volume + g.smokeRenderObject, current) && current == hidden.render)
            proc.Write(hidden.render + g.smokeRenderStart, &hidden.renderStart, sizeof(hidden.renderStart));
    }
}

void UpdateSmoke(const Memory::Process& proc, const Config& cfg,
                 const std::vector<uintptr_t>& smokeCandidates) {
    if (cfg.noSmoke && g.smokeOk) {
        for (uintptr_t entity : smokeCandidates) {
            if (!entity || g.hiddenSmokes.find(entity) != g.hiddenSmokes.end()) continue;
            if (!IsLive(proc, entity)) continue;

            const uintptr_t volume = entity + g.smokeVolume;
            float volumeStart = 0.f;
            if (!ReadChecked(proc, volume + g.smokeVolumeStart, volumeStart)) continue;

            HiddenSmoke hidden;
            hidden.volumeStart = volumeStart;
            if (g.smokeRenderObject && g.smokeRenderStart) {
                uintptr_t render = 0;
                if (ReadChecked(proc, volume + g.smokeRenderObject, render) &&
                    render && GameState::PlausiblePtr(render)) {
                    float renderStart = 0.f;
                    if (ReadChecked(proc, render + g.smokeRenderStart, renderStart)) {
                        hidden.render = render;
                        hidden.renderStart = renderStart;
                    }
                }
            }

            const float agedVolume = volumeStart - kSmokeAge;
            if (!proc.Write(volume + g.smokeVolumeStart, &agedVolume, sizeof(agedVolume)))
                continue;
            if (hidden.render) {
                const float agedRender = hidden.renderStart - kSmokeAge;
                proc.Write(hidden.render + g.smokeRenderStart, &agedRender, sizeof(agedRender));
            }
            g.hiddenSmokes.emplace(entity, hidden);
        }

        for (auto it = g.hiddenSmokes.begin(); it != g.hiddenSmokes.end();) {
            if (!IsLive(proc, it->first))
                it = g.hiddenSmokes.erase(it);
            else
                ++it;
        }
    } else {
        for (const auto& kv : g.hiddenSmokes)
            RestoreSmokeEntity(proc, kv.first, kv.second);
        g.hiddenSmokes.clear();
    }
}

void UpdateGlow(const Memory::Process& proc, const std::vector<GlowTarget>& targets) {
    std::unordered_map<uintptr_t, uint32_t> wanted;
    for (const auto& target : targets) {
        if (!IsLive(proc, target.entity)) continue;
        const uintptr_t glow = target.entity + bo::m_Glow;

        int type = 0;
        if (!ReadChecked(proc, glow + bo::glow_m_iGlowType, type) || type != kGlowThroughWalls)
            proc.Write(glow + bo::glow_m_iGlowType, static_cast<int>(kGlowThroughWalls));

        uint32_t overrideColor = 0;
        if (!ReadChecked(proc, glow + bo::glow_m_glowColorOverride, overrideColor) ||
            overrideColor != target.color)
            proc.Write(glow + bo::glow_m_glowColorOverride, target.color);

        bool active = false;
        if (!ReadChecked(proc, glow + bo::glow_m_bActive, active) || !active)
            proc.Write(glow + bo::glow_m_bActive, true);

        wanted.emplace(target.entity, target.color);
    }

    for (const auto& kv : g.glowing) {
        if (wanted.find(kv.first) != wanted.end()) continue;
        if (!IsLive(proc, kv.first)) continue;
        const uintptr_t glow = kv.first + bo::m_Glow;
        proc.Write(glow + bo::glow_m_bActive, false);
        proc.Write(glow + bo::glow_m_glowColorOverride, static_cast<uint32_t>(0));
    }
    g.glowing = std::move(wanted);
}

// ---------------------------------------------------------------------------
// Old chams: SetRenderColor tint (non-blocking remote call with a done flag)
// ---------------------------------------------------------------------------
bool BuildTintPage(const Memory::Process& proc, uintptr_t page,
                   const std::vector<std::pair<uintptr_t, uint32_t>>& colors,
                   size_t& callsWritten) {
    callsWritten = 0;
    if (!g.setRenderColorOk || !page || colors.empty()) return false;

    std::vector<uint8_t> code;
    code.reserve(2048);
    std::vector<uint32_t> data;
    data.reserve(kTintMaxCalls);
    const uintptr_t function = g.clientBase + g.fnSetRenderColor;

    Emit(code, { 0x48, 0x83, 0xEC, 0x28 }); // sub rsp, 0x28

    for (const auto& entry : colors) {
        if (data.size() >= kTintMaxCalls) break;
        const uintptr_t pawn = entry.first;
        const uint32_t color = entry.second;

        uintptr_t identity = 0;
        if (!ReadChecked(proc, pawn + kIdentityEntity, identity) || !identity) continue;
        uintptr_t back = 0;
        if (!ReadChecked(proc, identity, back) || back != pawn) continue;
        uint32_t handle = 0;
        if (!ReadChecked(proc, identity + kIdentityHandle, handle)) continue;

        Emit(code, { 0x48, 0xB8 }); Emit64(code, identity); // mov rax, identity
        Emit(code, { 0x48, 0xB9 }); Emit64(code, pawn);     // mov rcx, pawn
        Emit(code, { 0x48, 0x39, 0x08 });                   // cmp [rax], rcx
        Emit(code, { 0x0F, 0x85 }); Emit32(code, 0);        // jne next
        const size_t skipEntity = code.size() - 4;
        Emit(code, { 0x81, 0x78, static_cast<uint8_t>(kIdentityHandle) });
        Emit32(code, handle);                               // cmp dword ptr [rax + 0x10], handle
        Emit(code, { 0x0F, 0x85 }); Emit32(code, 0);        // jne next
        const size_t skipHandle = code.size() - 4;

        Emit(code, { 0x48, 0xBA });
        Emit64(code, page + kTintColors + data.size() * 4); // mov rdx, &color
        Emit(code, { 0x49, 0xBB }); Emit64(code, function); // mov r11, SetRenderColor
        Emit(code, { 0x41, 0xFF, 0xD3 });                   // call r11

        const uint32_t offEntity = static_cast<uint32_t>(code.size() - (skipEntity + 4));
        const uint32_t offHandle = static_cast<uint32_t>(code.size() - (skipHandle + 4));
        WriteRel32(code, skipEntity, offEntity);
        WriteRel32(code, skipHandle, offHandle);
        data.push_back(color);
    }

    if (data.empty() || kTintCode + code.size() > kTintColors) return false;

    // Signal completion so the next Update can reuse the page without blocking.
    Emit(code, { 0x48, 0xB8 }); Emit64(code, page + kTintDone);
    Emit(code, { 0xC7, 0x00, 0x01, 0x00, 0x00, 0x00 }); // mov dword ptr [rax], 1
    Emit(code, { 0x48, 0x83, 0xC4, 0x28 });             // add rsp, 0x28
    Emit(code, { 0x33, 0xC0 });                         // xor eax, eax
    Emit(code, { 0xC3 });                               // ret
    if (kTintCode + code.size() > kTintColors) return false;

    const uint32_t zero = 0;
    if (!proc.Write(page + kTintDone, &zero, sizeof(zero))) return false;
    if (!proc.Write(page + kTintColors, data.data(), data.size() * sizeof(uint32_t)))
        return false;
    if (!proc.Write(page + kTintCode, code.data(), code.size())) return false;
    FlushInstructionCache(proc.Handle(), reinterpret_cast<const void*>(page + kTintCode), code.size());
    callsWritten = data.size();
    return true;
}

bool SetRenderColorsAsync(const Memory::Process& proc,
                          const std::vector<std::pair<uintptr_t, uint32_t>>& colors) {
    if (!g.setRenderColorOk || colors.empty()) return false;
    const auto now = Clock::now();

    if (g.tintPage) {
        if (g.tintBusy) {
            uint32_t done = 0;
            if (ReadChecked(proc, g.tintPage + kTintDone, done) && done == 1) {
                g.tintBusy = false;
            } else if (now - g.tintBusySince > std::chrono::seconds(5)) {
                // Might still run later: abandon the page, never overwrite it.
                g.tintPage = 0;
                g.tintBusy = false;
            } else {
                return false;
            }
        }
    } else {
        g.tintPage = proc.AllocateRemote(kTintPageSize, PAGE_EXECUTE_READWRITE);
        if (!g.tintPage) return false;
    }

    size_t calls = 0;
    if (!BuildTintPage(proc, g.tintPage, colors, calls)) return false;
    if (!proc.StartRemote(g.tintPage + kTintCode)) return false;
    g.tintBusy = true;
    g.tintBusySince = now;
    return true;
}

bool SetRenderColorsSync(const Memory::Process& proc,
                         const std::vector<std::pair<uintptr_t, uint32_t>>& colors) {
    if (!g.setRenderColorOk || colors.empty()) return false;
    const uintptr_t page = proc.AllocateRemote(kTintPageSize, PAGE_EXECUTE_READWRITE);
    if (!page) return false;
    size_t calls = 0;
    if (!BuildTintPage(proc, page, colors, calls)) {
        proc.FreeRemote(page);
        return false;
    }
    const bool finished = proc.CallRemote(page + kTintCode, 0, 1000);
    if (finished) proc.FreeRemote(page);
    return finished;
}

// ---------------------------------------------------------------------------
// Old chams: spawn-protection scene-updater glow hook
// ---------------------------------------------------------------------------
bool EnsureGlowUpdater(const Memory::Process& proc) {
    if (g.glowPage) return true;
    if (!g.modelGlowOk) return false;

    const uintptr_t page = proc.AllocateRemote(kGlowPageSize, PAGE_EXECUTE_READWRITE);
    if (!page) return false;

    std::vector<uint8_t> code;
    code.reserve(1024);
    auto jump = [&](std::initializer_list<uint8_t> opcode) {
        Emit(code, opcode);
        Emit32(code, 0);
        return code.size() - 4;
    };
    auto bind = [&](size_t at, size_t target) {
        const uint32_t offset = static_cast<uint32_t>(
            static_cast<int32_t>(target) - static_cast<int32_t>(at + 4));
        WriteRel32(code, at, offset);
    };

    const uintptr_t setAttribute = g.clientBase + g.fnSetAttributeFloat4;

    Emit(code, { 0x53 });                                           // push rbx
    Emit(code, { 0x56 });                                           // push rsi
    Emit(code, { 0x57 });                                           // push rdi
    Emit(code, { 0x41, 0x54 });                                     // push r12
    Emit(code, { 0x41, 0x55 });                                     // push r13
    Emit(code, { 0x48, 0x83, 0xEC, 0x30 });                         // sub rsp, 0x30
    Emit(code, { 0x48, 0x8B, 0xD9 });                               // mov rbx, rcx
    Emit(code, { 0x48, 0xB8 }); Emit64(code, page + kGlowOriginal); // mov rax, &original
    Emit(code, { 0xFF, 0x10 });                                     // call [rax]
    Emit(code, { 0x48, 0x89, 0x44, 0x24, 0x28 });                   // mov [rsp+0x28], rax

    Emit(code, { 0x48, 0xBE }); Emit64(code, page + kGlowTable);    // mov rsi, table
    const size_t find = code.size();
    Emit(code, { 0x48, 0x8B, 0x06 });                               // mov rax, [rsi]
    Emit(code, { 0x48, 0x85, 0xC0 });                               // test rax, rax
    const size_t toDone1 = jump({ 0x0F, 0x84 });                    // jz done
    Emit(code, { 0x48, 0x3B, 0xC3 });                               // cmp rax, rbx
    const size_t toFound = jump({ 0x0F, 0x84 });                    // je found
    Emit(code, { 0x48, 0x83, 0xC6, static_cast<uint8_t>(kGlowEntry) });
    const size_t toFind = jump({ 0xE9 });                           // jmp find
    bind(toFind, find);

    bind(toFound, code.size());
    Emit(code, { 0x4C, 0x8B, 0xA3 });
    Emit32(code, static_cast<uint32_t>(g.m_pSceneNode));            // mov r12, [rbx+node]
    Emit(code, { 0x4D, 0x85, 0xE4 });                               // test r12, r12
    const size_t toDone2 = jump({ 0x0F, 0x84 });                    // jz done
    Emit(code, { 0x33, 0xFF });                                     // xor edi, edi
    const size_t object = code.size();
    Emit(code, { 0x41, 0x3B, 0xBC, 0x24 });
    Emit32(code, static_cast<uint32_t>(g.sceneNodeCount));          // cmp edi, [r12+count]
    const size_t toDone3 = jump({ 0x0F, 0x8D });                    // jge done
    Emit(code, { 0x49, 0x8B, 0x84, 0x24 });
    Emit32(code, static_cast<uint32_t>(g.sceneNodeList));           // mov rax, [r12+list]
    Emit(code, { 0x48, 0x63, 0xD7 });                               // movsxd rdx, edi
    Emit(code, { 0x48, 0x8B, 0x04, 0xD0 });                         // mov rax, [rax+rdx*8]
    Emit(code, { 0x48, 0x85, 0xC0 });                               // test rax, rax
    const size_t toNext1 = jump({ 0x0F, 0x84 });                    // jz next
    Emit(code, { 0x4C, 0x8B, 0xA8 });
    Emit32(code, static_cast<uint32_t>(g.sceneHandleObject));       // mov r13, [rax+object]
    Emit(code, { 0x4D, 0x85, 0xED });                               // test r13, r13
    const size_t toNext2 = jump({ 0x0F, 0x84 });                    // jz next

    Emit(code, { 0x49, 0x8B, 0x8D });
    Emit32(code, static_cast<uint32_t>(g.sceneObjectAttributes));   // mov rcx, [r13+attributes]
    Emit(code, { 0x48, 0x85, 0xC9 });                               // test rcx, rcx
    const size_t toHave = jump({ 0x0F, 0x85 });                     // jnz have
    Emit(code, { 0x48, 0xB8 }); Emit64(code, g.clientBase + g.dwSceneSystem);
    Emit(code, { 0x48, 0x8B, 0x08 });                               // mov rcx, [rax]
    Emit(code, { 0x48, 0x85, 0xC9 });                               // test rcx, rcx
    const size_t toNext3 = jump({ 0x0F, 0x84 });                    // jz next
    Emit(code, { 0x49, 0x8B, 0xD5 });                               // mov rdx, r13
    Emit(code, { 0x48, 0x8B, 0x01 });                               // mov rax, [rcx]
    Emit(code, { 0xFF, 0x90 });
    Emit32(code, static_cast<uint32_t>(g.sceneSystemAllocateAttributes));
    Emit(code, { 0x49, 0x8B, 0x8D });
    Emit32(code, static_cast<uint32_t>(g.sceneObjectAttributes));   // reload rcx
    Emit(code, { 0x48, 0x85, 0xC9 });                               // test rcx, rcx
    const size_t toNext4 = jump({ 0x0F, 0x84 });                    // jz next

    bind(toHave, code.size());
    Emit(code, { 0xBA }); Emit32(code, kSpawnInvulnerability);      // mov edx, hash
    Emit(code, { 0x4C, 0x8D, 0x46, 0x20 });                         // lea r8, [rsi+0x20]
    Emit(code, { 0x48, 0xB8 }); Emit64(code, setAttribute);
    Emit(code, { 0xFF, 0xD0 });                                     // call rax
    Emit(code, { 0x49, 0x8B, 0x8D });
    Emit32(code, static_cast<uint32_t>(g.sceneObjectAttributes));
    Emit(code, { 0xBA }); Emit32(code, kInvulnerabilityColor);      // mov edx, hash
    Emit(code, { 0x4C, 0x8D, 0x46, 0x10 });                         // lea r8, [rsi+0x10]
    Emit(code, { 0x48, 0xB8 }); Emit64(code, setAttribute);
    Emit(code, { 0xFF, 0xD0 });                                     // call rax

    const size_t next = code.size();
    bind(toNext1, next);
    bind(toNext2, next);
    bind(toNext3, next);
    bind(toNext4, next);
    Emit(code, { 0xFF, 0xC7 });                                     // inc edi
    const size_t toObject = jump({ 0xE9 });                         // jmp object
    bind(toObject, object);

    const size_t done = code.size();
    bind(toDone1, done);
    bind(toDone2, done);
    bind(toDone3, done);
    Emit(code, { 0x48, 0x8B, 0x44, 0x24, 0x28 });                   // mov rax, [rsp+0x28]
    Emit(code, { 0x48, 0x83, 0xC4, 0x30 });                         // add rsp, 0x30
    Emit(code, { 0x41, 0x5D });                                     // pop r13
    Emit(code, { 0x41, 0x5C });                                     // pop r12
    Emit(code, { 0x5F });                                           // pop rdi
    Emit(code, { 0x5E });                                           // pop rsi
    Emit(code, { 0x5B });                                           // pop rbx
    Emit(code, { 0xC3 });                                           // ret

    if (code.size() > kGlowPageSize - kGlowCode) {
        proc.FreeRemote(page);
        return false;
    }

    const uintptr_t zero = 0;
    if (!proc.Write(page + kGlowOriginal, &zero, sizeof(zero)) ||
        !proc.Write(page + kGlowMark, &kGlowMarkValue, sizeof(kGlowMarkValue)) ||
        !proc.Write(page + kGlowTable, &zero, sizeof(zero)) ||
        !proc.Write(page + kGlowCode, code.data(), code.size())) {
        proc.FreeRemote(page);
        return false;
    }
    FlushInstructionCache(proc.Handle(), reinterpret_cast<const void*>(page + kGlowCode), code.size());
    g.glowPage = page;
    return true;
}

void RestoreModelGlow(const Memory::Process& proc) {
    if (!g.glowPage) return;
    const uintptr_t stub = g.glowPage + kGlowCode;
    uintptr_t original = 0;
    ReadChecked(proc, g.glowPage + kGlowOriginal, original);

    for (const auto& kv : g.glowHooked) {
        if (!original || !IsLive(proc, kv.first)) continue;
        uintptr_t curHandle = 0;
        uintptr_t curFunction = 0;
        if (ReadChecked(proc, kv.first + g.m_pSceneObjectUpdater, curHandle) &&
            curHandle == kv.second &&
            ReadChecked(proc, kv.second + kUpdaterFunction, curFunction) &&
            curFunction == stub) {
            proc.Write(kv.second + kUpdaterFunction, &original, sizeof(original));
        }
    }

    const uintptr_t zero = 0;
    proc.Write(g.glowPage + kGlowTable, &zero, sizeof(zero));
    g.glowHooked.clear();
    g.glowTable.clear();
    g.glowPage = 0;
}

void UpdateModelGlow(const Memory::Process& proc, const std::vector<ChamsTarget>& targets) {
    struct Wanted {
        uintptr_t pawn = 0;
        float glow[4] = { 0.f, 0.f, 0.f, 0.f };
    };
    std::vector<Wanted> wanted;
    for (const auto& target : targets) {
        if (!target.glow) continue;
        if (wanted.size() >= kGlowMaxPawns) break;
        if (!IsLive(proc, target.pawn)) continue;
        Wanted w;
        w.pawn = target.pawn;
        w.glow[0] = Clamp01(target.color[0]);
        w.glow[1] = Clamp01(target.color[1]);
        w.glow[2] = Clamp01(target.color[2]);
        w.glow[3] = Clamp01(target.color[3] * Clamp01(target.glowStrength));
        wanted.push_back(w);
    }

    if (wanted.empty() && g.glowHooked.empty()) return;
    if (!EnsureGlowUpdater(proc)) return;

    const uintptr_t stub = g.glowPage + kGlowCode;
    uintptr_t original = 0;
    ReadChecked(proc, g.glowPage + kGlowOriginal, original);

    std::vector<uint8_t> table((wanted.size() + 1) * kGlowEntry, 0);
    for (size_t i = 0; i < wanted.size(); ++i) {
        uint8_t* entry = table.data() + i * kGlowEntry;
        const Wanted& w = wanted[i];
        const float values[8] = {
            w.glow[0], w.glow[1], w.glow[2], 0.f,
            w.glow[3], w.glow[3], w.glow[3], w.glow[3]
        };
        std::memcpy(entry, &w.pawn, sizeof(w.pawn));
        std::memcpy(entry + 0x10, values, sizeof(values));
    }

    if (table != g.glowTable) {
        if (proc.Write(g.glowPage + kGlowTable, table.data(), table.size()))
            g.glowTable = table;
    }

    std::unordered_map<uintptr_t, uintptr_t> hooked;
    for (const auto& w : wanted) {
        const uintptr_t pawn = w.pawn;
        uintptr_t handle = 0;
        if (!ReadChecked(proc, pawn + g.m_pSceneObjectUpdater, handle) || !handle)
            continue;

        uintptr_t function = 0;
        if (!ReadChecked(proc, handle + kUpdaterFunction, function)) continue;
        if (function != stub) {
            if (function && !InClientRange(function)) {
                const uintptr_t oldPage = function & ~(kAllocationGranularity - 1);
                uint64_t mark = 0;
                if (ReadChecked(proc, oldPage + kGlowMark, mark) && mark == kGlowMarkValue) {
                    uintptr_t pageOriginal = 0;
                    if (ReadChecked(proc, oldPage + kGlowOriginal, pageOriginal))
                        function = pageOriginal;
                }
            }
            if (!InClientRange(function)) {
                if (!g.warnedUpdater) g.warnedUpdater = true;
                continue;
            }
            if (!original) {
                original = function;
                proc.Write(g.glowPage + kGlowOriginal, &original, sizeof(original));
            } else if (function != original) {
                continue;
            }
            if (!proc.Write(handle + kUpdaterFunction, &stub, sizeof(stub)))
                continue;
        }
        hooked.emplace(pawn, handle);
    }

    for (const auto& kv : g.glowHooked) {
        if (hooked.find(kv.first) != hooked.end()) continue;
        if (!IsLive(proc, kv.first)) continue;
        uintptr_t curHandle = 0;
        if (!ReadChecked(proc, kv.first + g.m_pSceneObjectUpdater, curHandle) ||
            curHandle != kv.second)
            continue;
        uintptr_t curFunction = 0;
        if (!ReadChecked(proc, kv.second + kUpdaterFunction, curFunction) ||
            curFunction != stub)
            continue;
        if (original)
            proc.Write(kv.second + kUpdaterFunction, &original, sizeof(original));
    }

    g.glowHooked = std::move(hooked);
}

void UpdateChams(const Memory::Process& proc, const std::vector<ChamsTarget>& targets) {
    UpdateModelGlow(proc, targets);

    const auto now = Clock::now();
    if (now < g.chamsRetry) return;

    std::unordered_map<uintptr_t, TintState> wanted;
    std::vector<std::pair<uintptr_t, uint32_t>> calls;

    for (const auto& target : targets) {
        if (!target.tint) continue;
        if (!IsLive(proc, target.pawn)) continue;

        const uint32_t color = PackColor4(target.color) | 0xFF000000u;
        uint32_t current = 0;
        if (!ReadChecked(proc, target.pawn + kM_clrRender, current)) current = 0;
        auto it = g.tinted.find(target.pawn);

        TintState tint;
        tint.original = it != g.tinted.end() ? it->second.original : current;
        tint.applied = color;
        tint.done = true;

        if (it == g.tinted.end() || !it->second.done ||
            it->second.applied != color || current != color)
            calls.push_back({ target.pawn, color });

        wanted.emplace(target.pawn, tint);
    }

    for (const auto& kv : g.tinted) {
        if (wanted.find(kv.first) != wanted.end()) continue;
        if (!IsLive(proc, kv.first)) continue;
        calls.push_back({ kv.first, kv.second.original });
    }

    if (!calls.empty() && !SetRenderColorsAsync(proc, calls)) {
        g.chamsRetry = now + std::chrono::seconds(1);
        for (auto& kv : wanted) {
            for (const auto& call : calls) {
                if (call.first == kv.first) {
                    kv.second.done = false;
                    break;
                }
            }
        }
        for (const auto& kv : g.tinted) {
            if (wanted.find(kv.first) == wanted.end() && IsLive(proc, kv.first)) {
                wanted.emplace(kv.first, TintState{ kv.second.original, kv.second.original, true });
            }
        }
    }

    g.tinted = std::move(wanted);
}

void RestoreTintsSync(const Memory::Process& proc) {
    std::vector<std::pair<uintptr_t, uint32_t>> colors;
    for (const auto& kv : g.tinted) {
        if (kv.second.done && IsLive(proc, kv.first))
            colors.push_back({ kv.first, kv.second.original });
    }
    if (!colors.empty())
        SetRenderColorsSync(proc, colors);
    g.tinted.clear();
}

void RestoreAll(const Memory::Process& proc) {
    // Flash
    if (g.flashWritten) {
        const uintptr_t rva = g.lastLocalPawnRva
            ? g.lastLocalPawnRva
            : (bo::IsSet(bo::dwLocalPlayerPawn) ? bo::dwLocalPlayerPawn : 0);
        if (g.clientBase && rva) {
            uintptr_t localPawn = 0;
            if (ReadChecked(proc, g.clientBase + rva, localPawn) &&
                GameState::PlausiblePtr(localPawn)) {
                const float full = kFlashFull;
                proc.Write(localPawn + kM_flFlashMaxAlpha, &full, sizeof(full));
            }
        }
    }

    // Scope bytes
    if (g.scopeOk)
        SetScopeHidden(proc, false);

    // Smoke start times
    for (const auto& kv : g.hiddenSmokes)
        RestoreSmokeEntity(proc, kv.first, kv.second);
    g.hiddenSmokes.clear();

    // Outline glow
    for (const auto& kv : g.glowing) {
        if (!IsLive(proc, kv.first)) continue;
        const uintptr_t glow = kv.first + bo::m_Glow;
        proc.Write(glow + bo::glow_m_bActive, false);
        proc.Write(glow + bo::glow_m_glowColorOverride, static_cast<uint32_t>(0));
    }
    g.glowing.clear();

    // Tint colors through the game, like they were set
    RestoreTintsSync(proc);

    // Updater hook + table; leaves the page allocated
    RestoreModelGlow(proc);
}

} // namespace

bool Init(const Memory::Process& proc, uintptr_t clientBase) {
    if (!proc.IsAttached() || !clientBase || !GameState::PlausibleAddr(clientBase)) {
        g.active = false;
        return false;
    }
    if (g.initialized && g.active && g.clientBase == clientBase)
        return true;

    ClearTrackingState();
    ClearResolvedState();
    g.proc = &proc;
    g.clientBase = clientBase;
    g.clientSize = proc.ModuleSize(L"client.dll");

    ResolveScope(proc);
    ResolveSmoke(proc);
    ResolveSetRenderColor(proc);
    ResolveModelGlow(proc);

    g.initialized = true;
    g.active = true;
    return true;
}

void Update(const Memory::Process& proc, uintptr_t clientBase, uintptr_t entityList,
            const Offsets& offs, const Config& cfg) {
    if (!g.active || !g.initialized) return;
    if (!proc.IsAttached() || clientBase != g.clientBase) return;
    g.proc = &proc;

    const uintptr_t localRva = offs.dwLocalPlayerPawn
        ? offs.dwLocalPlayerPawn
        : (bo::IsSet(bo::dwLocalPlayerPawn) ? bo::dwLocalPlayerPawn : 0);
    if (localRva) g.lastLocalPawnRva = localRva;

    uintptr_t localPawnRaw = 0;
    bool localAlive = false;
    if (g.clientBase && localRva) {
        uintptr_t candidate = 0;
        if (ReadChecked(proc, g.clientBase + localRva, candidate) &&
            GameState::PlausiblePtr(candidate)) {
            localPawnRaw = candidate;
            int health = 0;
            if (ReadChecked(proc, candidate + bo::m_iHealth, health) && health > 0)
                localAlive = true;
        }
    }

    UpdateFlash(proc, localAlive ? localPawnRaw : 0, cfg);
    UpdateScope(proc, cfg);

    uintptr_t list = entityList;
    if (!GameState::PlausiblePtr(list)) {
        const uintptr_t rva = offs.dwEntityList
            ? offs.dwEntityList
            : (bo::IsSet(bo::dwEntityList) ? bo::dwEntityList : 0);
        list = GameState::ReadEntityList(proc, g.clientBase, rva);
    }

    ScanResult scan;
    const bool anyGlow = cfg.glowBomb || cfg.glowItems || cfg.glowUtility ||
                         cfg.glowDroppedBomb || cfg.glowThrown;
    const bool needScan = anyGlow || cfg.noSmoke || cfg.oldChams ||
                          !g.hiddenSmokes.empty() || !g.glowing.empty() ||
                          !g.tinted.empty() || !g.glowHooked.empty();
    const bool scanned = needScan && ScanWorld(proc, g.clientBase, list, cfg, localPawnRaw, scan);

    g.lastGlowTargets = scanned ? scan.glowTargets.size() : 0;
    g.lastSmokeCandidates = scanned ? scan.smokeCandidates.size() : 0;
    g.lastChamsTargets = scanned ? scan.chamsTargets.size() : 0;

    UpdateSmoke(proc, cfg, scan.smokeCandidates);
    UpdateGlow(proc, scan.glowTargets);
    UpdateChams(proc, scan.chamsTargets);
}

void Shutdown() {
    if (!g.initialized) return;
    const Memory::Process* p = g.proc;
    if (p && p->IsAttached())
        RestoreAll(*p);

    g.flashWritten = false;
    g.scopeHidden = false;
    g.scopeLineWidth = 1;
    g.scopeWidthConvar = 0;
    g.nextScopeWidth = Clock::time_point{};
    g.hiddenSmokes.clear();
    g.glowing.clear();
    g.tinted.clear();
    g.glowHooked.clear();
    g.glowTable.clear();
    g.glowPage = 0;
    g.tintBusy = false;
    g.tintBusySince = Clock::time_point{};
    g.chamsRetry = Clock::time_point{};
    g.nameKinds.clear();
    g.lastEntityList = 0;
    g.lastGlowTargets = 0;
    g.lastSmokeCandidates = 0;
    g.lastChamsTargets = 0;
    g.warnedUpdater = false;
    g.proc = nullptr;
    g.clientBase = 0;
    g.clientSize = 0;
    g.initialized = false;
    g.active = false;
}

bool Available() {
    return g.active && g.initialized;
}

bool ScopeHidden() {
    return g.scopeHidden;
}

int ScopeLineWidth() {
    return ClampLineWidth(g.scopeLineWidth);
}

std::string Status() {
    std::string s;
    auto add = [&](const char* name, bool ok) {
        if (!s.empty()) s += ", ";
        s += name;
        s += ok ? ":ok" : ":missing";
    };
    add("scope", g.scopeOk);
    add("smoke", g.smokeOk);
    add("tint", g.setRenderColorOk);
    add("glowchams", g.modelGlowOk);
    char counters[160]{};
    std::snprintf(counters, sizeof(counters),
                  " | glow %zu, smokes %zu, chams %zu, scope hidden %s",
                  g.lastGlowTargets, g.lastSmokeCandidates, g.lastChamsTargets,
                  g.scopeHidden ? "yes" : "no");
    s += counters;
    return s;
}

void DrawScopeOverlay(ImDrawList* dl, int W, int H, bool isScoped, const Config& cfg) {
    if (!dl || !isScoped || !g.scopeHidden || W <= 0 || H <= 0) return;

    const float width = static_cast<float>(W);
    const float height = static_cast<float>(H);
    const ImU32 black = IM_COL32(0, 0, 0, 255);

    // Black lens edge of the game's shader (legacy_sniper_scope): only when the
    // overlay is kept (no scope blur alone), not when the whole scope is removed.
    if (!cfg.noScopeOverlay) {
        constexpr int SEGMENTS = 128;
        constexpr float kPi = 3.14159265358979323846f;
        const float corners = std::sqrt(width * width + height * height) / height;
        const std::pair<float, float> rings[] = {
            { 0.395f, 0.f }, { 0.4025f, 0.156f }, { 0.41f, 0.5f },
            { 0.4175f, 0.844f }, { 0.425f, 1.f }, { corners, 1.f }
        };
        constexpr int RINGS = static_cast<int>(sizeof(rings) / sizeof(rings[0]));

        const ImVec2 middle(width * 0.5f, height * 0.5f);
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        dl->PrimReserve((RINGS - 1) * SEGMENTS * 6, RINGS * SEGMENTS);
        const ImDrawIdx first = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);

        for (int ring = 0; ring < RINGS; ++ring) {
            const float radius = rings[ring].first;
            const int alpha = static_cast<int>(
                std::max(0.f, std::min(1.f, rings[ring].second)) * 255.f + 0.5f);
            const ImU32 col = IM_COL32(0, 0, 0, alpha);
            for (int i = 0; i < SEGMENTS; ++i) {
                const float angle = static_cast<float>(i) * 2.f * kPi / SEGMENTS;
                const ImVec2 at(middle.x + std::cos(angle) * radius * height,
                                middle.y + std::sin(angle) * radius * height);
                dl->PrimWriteVtx(at, uv, col);
            }
        }

        for (int ring = 0; ring + 1 < RINGS; ++ring) {
            for (int i = 0; i < SEGMENTS; ++i) {
                const ImDrawIdx inner = static_cast<ImDrawIdx>(first + ring * SEGMENTS + i);
                const ImDrawIdx next = static_cast<ImDrawIdx>(first + ring * SEGMENTS + (i + 1) % SEGMENTS);
                dl->PrimWriteIdx(inner);
                dl->PrimWriteIdx(next);
                dl->PrimWriteIdx(static_cast<ImDrawIdx>(next + SEGMENTS));
                dl->PrimWriteIdx(inner);
                dl->PrimWriteIdx(static_cast<ImDrawIdx>(next + SEGMENTS));
                dl->PrimWriteIdx(static_cast<ImDrawIdx>(inner + SEGMENTS));
            }
        }
    }

    // Cross lines: the pixels whose middle lies within half the width of the line.
    const float half = std::max(static_cast<float>(ClampLineWidth(g.scopeLineWidth)) * 0.5f, 0.5f);
    auto span = [&](float line) {
        return std::pair<float, float>{
            std::ceil(line - half - 0.5f),
            std::floor(line + half - 0.5f) + 1.f
        };
    };
    const auto h = span(width * 0.5f + 0.25f);
    const auto v = span(height * 0.5f + 0.25f);
    dl->AddRectFilled(ImVec2(h.first, 0.f), ImVec2(h.second, height), black);
    dl->AddRectFilled(ImVec2(0.f, v.first), ImVec2(width, v.second), black);
}

} // namespace VisRuntime
} // namespace Silenzio
