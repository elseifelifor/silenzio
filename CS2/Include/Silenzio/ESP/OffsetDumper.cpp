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

// Возвращает смещение в buf или -1 если не найдено
ptrdiff_t FindPattern(const std::vector<uint8_t>& buf,
                       const std::vector<PatByte>& pat) {
    const size_t ps = pat.size();
    if (ps == 0 || buf.size() < ps) return -1;
    const size_t limit = buf.size() - ps;
    for (size_t i = 0; i <= limit; ++i) {
        bool ok = true;
        for (size_t j = 0; j < ps; ++j) {
            if (!pat[j].wild && buf[i + j] != pat[j].val) { ok = false; break; }
        }
        if (ok) return (ptrdiff_t)i;
    }
    return -1;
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

    bool ok = true;

    // -----------------------------------------------------------------------
    // dwEntityList
    // 48 8B 0D ? ? ? ? 48 89 7C 24  (mov rcx,[rip+?])
    // rel32 at +3
    // -----------------------------------------------------------------------
    {
        auto pat = ParsePattern("48 8B 0D ? ? ? ? 48 89 7C 24");
        ptrdiff_t found = FindPattern(buf, pat);
        if (found >= 0) {
            const uintptr_t addr = ResolveRel32(buf, clientBase, found, 3);
            if (addr) {
                out.dwEntityList = addr - clientBase;
                Log("dwEntityList = 0x%llX (abs 0x%llX)",
                    (unsigned long long)out.dwEntityList,
                    (unsigned long long)addr);
            } else { Log("dwEntityList: rel32 resolve failed"); ok = false; }
        } else {
            // второй вариант паттерна
            auto pat2 = ParsePattern("48 8B 0D ? ? ? ? 4C 8B F2");
            found = FindPattern(buf, pat2);
            if (found >= 0) {
                const uintptr_t addr = ResolveRel32(buf, clientBase, found, 3);
                if (addr) {
                    out.dwEntityList = addr - clientBase;
                    Log("dwEntityList(B) = 0x%llX", (unsigned long long)out.dwEntityList);
                } else { ok = false; }
            } else {
                Log("dwEntityList: pattern not found — using hardcode");
                // оставляем 0, caller подставит хардкод
            }
        }
    }

    // -----------------------------------------------------------------------
    // dwViewMatrix
    // 48 8D 05 ? ? ? ? 48 C1 E8 04  (lea rax,[rip+?])
    // rel32 at +3
    // -----------------------------------------------------------------------
    {
        auto pat = ParsePattern("48 8D 05 ? ? ? ? 48 C1 E8 04");
        const ptrdiff_t found = FindPattern(buf, pat);
        if (found >= 0) {
            const uintptr_t addr = ResolveRel32(buf, clientBase, found, 3);
            if (addr) {
                out.dwViewMatrix = addr - clientBase;
                Log("dwViewMatrix = 0x%llX", (unsigned long long)out.dwViewMatrix);
            } else { Log("dwViewMatrix: rel32 resolve failed"); ok = false; }
        } else {
            Log("dwViewMatrix: pattern not found — using hardcode");
        }
    }

    // -----------------------------------------------------------------------
    // dwLocalPlayerPawn
    // 48 8B 05 ? ? ? ? 48 85 C0 74 ? 48 8B 88
    // rel32 at +3
    // -----------------------------------------------------------------------
    {
        auto pat = ParsePattern("48 8B 05 ? ? ? ? 48 85 C0 74 ? 48 8B 88");
        const ptrdiff_t found = FindPattern(buf, pat);
        if (found >= 0) {
            const uintptr_t addr = ResolveRel32(buf, clientBase, found, 3);
            if (addr) {
                out.dwLocalPlayerPawn = addr - clientBase;
                Log("dwLocalPlayerPawn = 0x%llX", (unsigned long long)out.dwLocalPlayerPawn);
            } else { Log("dwLocalPlayerPawn: rel32 resolve failed"); ok = false; }
        } else {
            Log("dwLocalPlayerPawn: pattern not found — using hardcode");
        }
    }

    return ok;
}

} // namespace Silenzio
