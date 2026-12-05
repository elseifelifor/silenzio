#pragma once
#include "../Memory/Memory.h"

namespace Visibility {
    template<typename T>
    inline bool IsVisible(Silenzio::Memory::Process& proc, uintptr_t localPlayer, uintptr_t target) {
        // Адаптируй оффсеты под свой дамп. 
        // Для CS2 external часто используют m_bSpottedByMask или просто проверяют дистанцию.
        int spottedMask = proc.Read<int>(target + 0x13A0); 
        int localIndex = proc.Read<int>(localPlayer + 0x538);
        return (spottedMask & (1 << localIndex)) != 0;
    }

    inline bool IsInSmoke(uintptr_t localPlayer, uintptr_t target) {
        return false; // External smoke check requires particle dump
    }

    inline bool IsFlashed(Silenzio::Memory::Process& proc, uintptr_t localPlayer) {
        float flashDuration = proc.Read<float>(localPlayer + 0x1458); // m_flFlashDuration
        return flashDuration > 0.5f;
    }
}