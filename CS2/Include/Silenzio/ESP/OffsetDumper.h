#pragma once
// Silenzio — OffsetDumper.h | паттерн-сканирование оффсетов из client.dll

#include "Silenzio/Memory/Memory.h"
#include <cstdint>

namespace Silenzio {

struct Offsets {
    uintptr_t dwEntityList      = 0;
    uintptr_t dwViewMatrix      = 0;
    uintptr_t dwLocalPlayerPawn = 0;
};

// Сканирует client.dll в памяти cs2.exe на паттерны.
// Возвращает false если хотя бы один не найден.
// Если false — используются хардкоды из ESP.h::off.
bool DumpOffsets(const Memory::Process& proc,
                 uintptr_t clientBase,
                 size_t clientSize,
                 Offsets& out);

} // namespace Silenzio
