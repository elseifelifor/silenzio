#pragma once
#include <Windows.h>

namespace Triggerbot {
    inline bool g_enabled = false;
    inline bool g_ignoreSmoke = false;
    inline bool g_ignoreFlash = false;

    // Пустой Run, потому что твой UpdateTrigger в main.cpp уже делает всю работу.
    // Мы просто используем g_enabled как флаг для меню.
    inline void Run() {}
}