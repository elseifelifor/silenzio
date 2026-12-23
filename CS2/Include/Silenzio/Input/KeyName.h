#pragma once
// Silenzio - Input/KeyName.h : shared key display names for bind chips, bind
// context menus and the HUD bind list.

#include <Windows.h>
#include <cstdio>

namespace Silenzio {

inline const char* KeyName(int key, bool ru = false) {
    static char name[32];
    if (key == VK_XBUTTON1) return "Mouse 4";
    if (key == VK_XBUTTON2) return "Mouse 5";
    if (key == VK_LBUTTON)  return ru ? "ЛКМ" : "LMB";
    if (key == VK_RBUTTON)  return ru ? "ПКМ" : "RMB";
    if (key == VK_MBUTTON)  return ru ? "СКМ" : "MMB";
    if (key >= 'A' && key <= 'Z') { snprintf(name, sizeof(name), "%c", key); return name; }
    if (key >= '0' && key <= '9') { snprintf(name, sizeof(name), "%c", key); return name; }
    if (key >= VK_F1 && key <= VK_F24) { snprintf(name, sizeof(name), "F%d", key - VK_F1 + 1); return name; }
    if (key == VK_SPACE) return "Space";
    if (key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT) return "Shift";
    if (key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL) return "Ctrl";
    if (key == VK_MENU || key == VK_LMENU || key == VK_RMENU) return "Alt";
    if (key == VK_DELETE) return "DEL";
    if (key == VK_INSERT) return "INS";
    if (key == VK_HOME) return "HOME";
    if (key == VK_END) return "END";
    if (key == VK_PRIOR) return "PGUP";
    if (key == VK_NEXT) return "PGDN";
    if (key == VK_TAB) return "TAB";
    if (key == VK_BACK) return "BKSP";
    if (key == VK_RETURN) return "ENTER";
    if (key == VK_CAPITAL) return "CAPS";
    if (key == VK_OEM_3) return "`";
    if (key == VK_OEM_MINUS) return "-";
    if (key == VK_OEM_PLUS) return "=";
    if (key == VK_OEM_4) return "[";
    if (key == VK_OEM_6) return "]";
    if (key == VK_OEM_5) return "\\";
    if (key == VK_OEM_1) return ";";
    if (key == VK_OEM_7) return "'";
    if (key == VK_OEM_COMMA) return ",";
    if (key == VK_OEM_PERIOD) return ".";
    if (key == VK_OEM_2) return "/";
    if (key == VK_NUMPAD0) return "NUM0";
    if (key >= VK_NUMPAD1 && key <= VK_NUMPAD9) {
        snprintf(name, sizeof(name), "NUM%d", key - VK_NUMPAD0);
        return name;
    }
    return "Unbound";
}

} // namespace Silenzio
