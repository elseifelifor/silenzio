#pragma once
#include "Memory/Memory.h"
#include <map>

namespace RCS {
    inline bool g_enabled = false;
    
    enum WeaponID { WEAPON_AK47 = 7, WEAPON_M4A1 = 16, WEAPON_DEAGLE = 1 };
    inline std::map<int, float> g_multipliers = {
        { WEAPON_AK47, 1.0f },
        { WEAPON_M4A1, 0.9f },
        { WEAPON_DEAGLE, 1.2f }
    };

    inline float m_prevPitch = 0.0f;
    inline float m_prevYaw = 0.0f;

    inline void Run(Silenzio::Memory::Process& proc, uintptr_t localPlayer, int weaponId) {
        if (!g_enabled || !localPlayer) return;

        float mult = g_multipliers.count(weaponId) ? g_multipliers[weaponId] : 1.0f;

        // ЗАМЕНИ ОФФСЕТЫ НА СВОИ ИЗ OffsetDumper.h
        float punchX = proc.Read<float>(localPlayer + 0x1234); // m_aimPunchAngle.x
        float punchY = proc.Read<float>(localPlayer + 0x1238); // m_aimPunchAngle.y

        float deltaX = (punchX - m_prevPitch) * mult;
        float deltaY = (punchY - m_prevYaw) * mult;

        if (deltaX == 0.0f && deltaY == 0.0f) return;

        // В CS2 external viewangles пишутся через client.dll + offset
        // Найди dwViewAngles в своем дампе
        uintptr_t viewAnglesAddr = proc.Read<uintptr_t>(proc.ModuleBase(L"client.dll") + 0x1A2B3C); 
        float viewX = proc.Read<float>(viewAnglesAddr + 0x0);
        float viewY = proc.Read<float>(viewAnglesAddr + 0x4);

        viewX -= deltaX * 2.0f;
        viewY -= deltaY * 2.0f;

        proc.Write<float>(viewAnglesAddr + 0x0, viewX);
        proc.Write<float>(viewAnglesAddr + 0x4, viewY);

        m_prevPitch = punchX;
        m_prevYaw = punchY;
    }

    inline void Reset() {
        m_prevPitch = 0.0f;
        m_prevYaw = 0.0f;
    }
}