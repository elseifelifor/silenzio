#pragma once
#include <Windows.h>
#include <atomic>
#include "../../imgui/imgui.h"
#include "../../imgui/imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
extern WNDPROC g_originalWndProc; // Объявляем, но определяем в main.cpp

namespace Input {
    inline std::atomic<bool> g_menuOpen{ false };

    inline LRESULT CALLBACK WndProcHook(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (msg == WM_KEYDOWN && wParam == VK_DELETE) {
            g_menuOpen = !g_menuOpen;
            
            if (g_menuOpen) {
                ImGui::GetIO().MouseDrawCursor = true;
                ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
            } else {
                ImGui::GetIO().MouseDrawCursor = false;
                ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
            }
            return 0;
        }

        if (g_menuOpen) {
            ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
            return 1; 
        }

        return CallWindowProc(g_originalWndProc, hwnd, msg, wParam, lParam);
    }
}