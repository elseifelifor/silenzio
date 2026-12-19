// Silenzio — OffsetDumper.cpp | C++17 | Windows 11 | external CS2 overlay
//
// Паттерн-сканирование оффсетов из client.dll.
// Паттерны взяты из cs2-dumper сигнатур (ноябрь 2025).
//
// dwEntityList:
//   48 8B 0D ? ? ? ? 48 89 7C 24 ? 8B FA
//   rel32 at byte 3 → pointer to g_pEntitySystem
//
// dwViewMatrix:
//   48 8D 05 ? ? ? ? 48 C1 E8 04
//   rel32 at byte 3 → ViewMatrix float[16]
//
// dwLocalPlayerPawn:
//   48 8B 05 ? ? ? ? 48 85 C0 74 ? 48 8B 88 ? ? ? ? 48 85 C9 74 ? 8B 01
//   rel32 at byte 3 → ptr to CCSPlayerController::m_hPlayerPawn base

#include "OffsetDumper.h"
#include "Silenzio/Silenzio.h"

#include <vector>
#include <cstring>
#include <cmath>

namespace Silenzio {

namespace {

// Читаем весь модуль в буфер
std::vector<uint8_t> ReadModule(const Memory::Process& proc,
                                 uintptr_t base, size_t size) {
    std::vector<uint8_t> buf(size, 0);
    proc.Read(base, buf.data(), size);
    return buf;
}

// Паттерн: строка вида "48 8B 0D ? ? ? ? 48"
// '?' = wildcard byte
struct PatByte { uint8_t val; bool wild; };

std::vector<PatByte> ParsePattern(const char* pat) {
    std::vector<PatByte> out;
    while (*pat) {
        while (*pat == ' ') ++pat;
        if (!*pat) break;
        if (pat[0] == '?' && (pat[1] == '?' || pat[1] == ' ' || !pat[1])) {
            out.push_back({ 0, true });
            ++pat;
            if (*pat == '?') ++pat;
        } else {
            uint8_t v = 0;
            for (int i = 0; i < 2 && *pat && *pat != ' '; ++i, ++pat) {
                v <<= 4;
                char c = *pat;
                if      (c >= '0' && c <= '9') v |= c - '0';
                else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
                else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            }
            out.push_back({ v, false });
        }
    }
    return out;
}

// Декодирует RIP-relative rel32 из позиции (instrOffset + rel32Off):
// адрес = base + instrOffset + rel32Off + 4 + *(int32_t*)&buf[instrOffset + rel32Off]
uintptr_t ResolveRel32(const std::vector<uint8_t>& buf,
                        uintptr_t base,
                        ptrdiff_t instrOffset,
                        int rel32Off) {
    if (instrOffset < 0) return 0;
    const ptrdiff_t pos = instrOffset + rel32Off;
    if (pos + 4 > (ptrdiff_t)buf.size()) return 0;
    int32_t rel = 0;
    memcpy(&rel, buf.data() + pos, 4);
    // rip = base + instrOffset + rel32Off + 4
    return base + (uintptr_t)(instrOffset + rel32Off + 4 + rel);
}

// An entity list is only believable when walking it actually yields player
// controllers: several unrelated globals match the same byte shape, and picking one
// of those silently kills every feature that walks entities. Require at least two
// indices whose controller resolves to a live-looking pawn.
bool LooksLikeEntityList(const Memory::Process& proc,
                          uintptr_t clientBase,
                          size_t clientSize,
                          uintptr_t list) {
    if (!list || (list & 0x7)) return false;

    auto entityByIndex = [&](uint32_t index, uintptr_t& out) -> bool {
        uintptr_t chunk = 0;
        if (!proc.Read(list + 0x10 + 8 * (uintptr_t)(index >> 9), chunk)) return false;
        if (!chunk || (chunk & 0x7)) return false;
        uintptr_t entry = 0;
        if (!proc.Read(chunk + 0x70 * (uintptr_t)(index & 0x1FF), entry)) return false;
        if (!entry || (entry & 0x7)) return false;
        uintptr_t vtable = 0;
        if (!proc.Read(entry, vtable)) return false;
        if (vtable < clientBase || vtable >= clientBase + clientSize) return false;
        out = entry;
        return true;
    };

    int players = 0;
    for (uint32_t i = 1; i < 64 && players < 2; ++i) {
        uintptr_t controller = 0;
        if (!entityByIndex(i, controller)) continue;
        uint32_t handle = 0;
        if (!proc.Read(controller + 0x92C, handle)) continue;   // m_hPlayerPawn
        if (!handle || handle == 0xFFFFFFFFu) continue;
        uintptr_t pawn = 0;
        if (!entityByIndex(handle & 0x7FFF, pawn) || pawn == controller) continue;
        int health = 0;
        if (!proc.Read(pawn + 0x34C, health) || health < 0 || health > 100) continue;
        uint8_t team = 0;
        if (!proc.Read(pawn + 0x3E7, team) || team == 0 || team > 3) continue;
        ++players;
    }
    return players >= 2;
}

// Iterates every hit of a pattern and returns the first whose resolved pointer is
// accepted by `accept`.
template <typename Accept>
uintptr_t FindValidated(const std::vector<uint8_t>& buf,
                         const std::vector<PatByte>& pat,
                         uintptr_t base,
                         int rel32Off,
                         Accept accept) {
    const size_t ps = pat.size();
    if (ps == 0 || buf.size() < ps) return 0;
    for (size_t i = 0; i <= buf.size() - ps; ++i) {
        bool ok = true;
        for (size_t j = 0; j < ps; ++j) {
            if (!pat[j].wild && buf[i + j] != pat[j].val) { ok = false; break; }
        }
        if (!ok) continue;
        const uintptr_t addr = ResolveRel32(buf, base, (ptrdiff_t)i, rel32Off);
        if (addr && accept(addr)) return addr;
    }
    return 0;
}

} // namespace

bool DumpOffsets(const Memory::Process& proc,
                  uintptr_t clientBase,
                  size_t clientSize,
                  Offsets& out) {
    Log("DumpOffsets: reading %.1f MB from client.dll...",
        clientSize / 1024.f / 1024.f);

    // читаем по 4 МБ чанками чтобы не пережевать всю память за раз
    // но для простоты — читаем первые 32 МБ где лежат глобальные переменные
    const size_t scanSize = (clientSize < 32 * 1024 * 1024) ? clientSize : 32 * 1024 * 1024;
    const auto buf = ReadModule(proc, clientBase, scanSize);
    if (buf.empty()) {
        Log("DumpOffsets: read failed");
        return false;
    }

    // -----------------------------------------------------------------------
    // dwEntityList
    // 48 8B 0D ? ? ? ? 48 89 7C 24  (mov rcx,[rip+?])
    // rel32 at +3
    // Many unrelated globals share this shape, so every hit is validated by walking
    // list -> chunk -> entry -> vtable; the first hit is NOT trusted blindly.
    // -----------------------------------------------------------------------
    {
        // `abs` is the address of the global; the list pointer is the value stored there.
        auto accept = [&](uintptr_t abs) {
            uintptr_t list = 0;
            if (!proc.Read(abs, list)) return false;
            return LooksLikeEntityList(proc, clientBase, clientSize, list);
        };
        auto pat  = ParsePattern("48 8B 0D ? ? ? ? 48 89 7C 24");
        auto pat2 = ParsePattern("48 8B 0D ? ? ? ? 4C 8B F2");

        uintptr_t addr = FindValidated(buf, pat, clientBase, 3, accept);
        if (!addr) addr = FindValidated(buf, pat2, clientBase, 3, accept);
        if (addr) {
            out.dwEntityList = addr - clientBase;
            Log("dwEntityList = 0x%llX (abs 0x%llX)",
                (unsigned long long)out.dwEntityList,
                (unsigned long long)addr);
        } else {
            Log("dwEntityList: no validated hit — caller falls back to the hardcoded RVA");
        }
    }

    // -----------------------------------------------------------------------
    // dwViewMatrix
    // Current build has no "48 8D 05 ? ? ? ? 48 C1 E8 04"; the matrix is reached by
    //   48 8D 05/0D ? ? ? ? 48 C1 E1/E0 06 48 03 C8/C1
    // (index * 0x40 stride). Validate the resolved block really is a matrix.
    // -----------------------------------------------------------------------
    {
        auto accept = [&](uintptr_t abs) {
            float m[16]{};
            if (!proc.Read(abs, m, sizeof(m))) return false;
            int nonZero = 0;
            for (int i = 0; i < 16; ++i) {
                if (!std::isfinite(m[i])) return false;
                if (std::fabs(m[i]) > 1e7f) return false;
                if (m[i] != 0.f) ++nonZero;
            }
            return nonZero >= 8;
        };
        const char* viewPatterns[] = {
            "48 8D 05 ? ? ? ? 48 C1 E1 06 48 03 C8",
            "48 8D 0D ? ? ? ? 48 C1 E0 06 48 03 C1",
            "48 8D 05 ? ? ? ? 48 C1 E8 04",
        };
        uintptr_t addr = 0;
        for (const char* p : viewPatterns) {
            addr = FindValidated(buf, ParsePattern(p), clientBase, 3, accept);
            if (addr) break;
        }
        if (addr) {
            out.dwViewMatrix = addr - clientBase;
            Log("dwViewMatrix = 0x%llX", (unsigned long long)out.dwViewMatrix);
        } else {
            Log("dwViewMatrix: no validated hit — caller falls back to the hardcoded RVA");
        }
    }

    // -----------------------------------------------------------------------
    // dwLocalPlayerPawn
    // No RIP-relative reference to this global exists in the current build, so a byte
    // pattern cannot find it. Validate whatever the caller's RVA resolves to instead.
    // -----------------------------------------------------------------------
    Log("dwLocalPlayerPawn: pattern-scanned offsets are not available on this build");

    return out.dwEntityList != 0 || out.dwViewMatrix != 0;
}

} // namespace Silenzio
