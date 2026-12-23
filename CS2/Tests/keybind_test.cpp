// Checks for Input/KeyBind.h: Hold/Toggle evaluation, edge detection, reset
// scopes, independent slots and capture suppression.  The runtime helpers call
// GetAsyncKeyState, so this test links user32; the deterministic cases use the
// pure bool-based evaluators.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <cstdio>

#include "Silenzio/Input/KeyBind.h"

using namespace Silenzio;

static int g_fail = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_fail; } } while (0)

int main() {
    // Unbound: always active, state reset to neutral.
    {
        KeyBind b; // vk = 0, Hold
        CHECK(!KeyBindValidVk(b.vk));
        KeyBindState st;
        st.prevDown = true;
        st.toggleOn = true;
        CHECK(KeyBindUpdate(b, st, false));
        CHECK(!st.prevDown && !st.toggleOn);
        CHECK(KeyBindUpdate(b, st, true));
        CHECK(!st.prevDown && !st.toggleOn);
        CHECK(!KeyBindPressed(b, st, true));
    }

    // Hold: active exactly while the key is down.
    {
        KeyBind b{ 'X', BindMode::Hold };
        CHECK(KeyBindValidVk(b.vk));
        KeyBindState st;
        CHECK(!KeyBindUpdate(b, st, false));
        CHECK(KeyBindUpdate(b, st, true));
        CHECK(KeyBindUpdate(b, st, true)); // held
        CHECK(!KeyBindUpdate(b, st, false));
        CHECK(st.prevDown == false && st.toggleOn == false);
    }

    // Toggle: flips on the press edge only; holding / auto-repeat does nothing.
    {
        KeyBind b{ 'X', BindMode::Toggle };
        KeyBindState st;
        CHECK(!KeyBindUpdate(b, st, false));
        CHECK(KeyBindUpdate(b, st, true));  // press -> on
        CHECK(KeyBindUpdate(b, st, true));  // held / auto-repeat
        CHECK(KeyBindUpdate(b, st, true));
        CHECK(st.toggleOn);
        CHECK(KeyBindUpdate(b, st, false)); // release stays on
        CHECK(KeyBindUpdate(b, st, false));
        CHECK(st.toggleOn);
        CHECK(!KeyBindUpdate(b, st, true)); // next press -> off
        CHECK(!KeyBindUpdate(b, st, true)); // held stays off
        CHECK(!st.toggleOn);
        CHECK(!KeyBindUpdate(b, st, false));
        CHECK(st.prevDown == false && st.toggleOn == false);

        // Reset clears an active toggle.
        KeyBindUpdate(b, st, false);
        CHECK(KeyBindUpdate(b, st, true));
        CHECK(st.toggleOn);
        ResetKeyBindState(st);
        CHECK(!st.prevDown && !st.toggleOn);
        CHECK(KeyBindUpdate(b, st, true)); // fresh press after reset -> on
        CHECK(st.toggleOn);
    }

    // Press edge helper for one-shot global actions.
    {
        KeyBind b{ 'M', BindMode::Hold };
        KeyBindState st;
        CHECK(!KeyBindPressed(b, st, false));
        CHECK(KeyBindPressed(b, st, true));
        CHECK(!KeyBindPressed(b, st, true)); // held: only one edge
        CHECK(!KeyBindPressed(b, st, false));
        CHECK(KeyBindPressed(b, st, true));
    }

    // Old int binds migrate to Hold (Clear resets mode too).
    {
        KeyBind b{ 'K', BindMode::Toggle };
        ClearKeyBind(b);
        CHECK(b.vk == 0 && b.mode == BindMode::Hold);
    }

    // Slots keep independent toggle state; feature reset keeps the menu tracker.
    {
        ResetBindStates();
        KeyBind toggle{ 'T', BindMode::Toggle };
        KeyBindUpdate(toggle, g_keyBindStates[static_cast<int>(BindSlot::Aimbot)], true);
        KeyBindUpdate(toggle, g_keyBindStates[static_cast<int>(BindSlot::Esp)], true);
        g_keyBindStates[static_cast<int>(BindSlot::Menu)].prevDown = true;
        g_keyBindStates[static_cast<int>(BindSlot::Menu)].toggleOn = true;
        CHECK(g_keyBindStates[static_cast<int>(BindSlot::Aimbot)].toggleOn);
        CHECK(g_keyBindStates[static_cast<int>(BindSlot::Esp)].toggleOn);

        ResetFeatureBindStates();
        CHECK(!g_keyBindStates[static_cast<int>(BindSlot::Aimbot)].toggleOn);
        CHECK(!g_keyBindStates[static_cast<int>(BindSlot::Aimbot)].prevDown);
        CHECK(!g_keyBindStates[static_cast<int>(BindSlot::Esp)].toggleOn);
        CHECK(g_keyBindStates[static_cast<int>(BindSlot::Menu)].prevDown);
        CHECK(g_keyBindStates[static_cast<int>(BindSlot::Menu)].toggleOn);

        ResetBindStates();
        CHECK(!g_keyBindStates[static_cast<int>(BindSlot::Menu)].prevDown);
        CHECK(!g_keyBindStates[static_cast<int>(BindSlot::Menu)].toggleOn);
    }

    // Capture suppresses global actions and keeps prevDown in sync.  Uses an
    // unbound bind so the result does not depend on real keyboard state.
    {
        ResetBindStates();
        KeyBind unbound;
        KeyBindState& st = g_keyBindStates[static_cast<int>(BindSlot::Bhop)];
        g_keyBindCapture = true;
        CHECK(!EvalKeyBind(BindSlot::Bhop, unbound));
        CHECK(!st.prevDown);
        CHECK(!EvalKeyBindPressed(BindSlot::Menu, unbound));

        // A captured toggle never flips while capture is armed.
        KeyBind toggle{ 'T', BindMode::Toggle };
        const bool before = st.toggleOn;
        CHECK(!EvalKeyBind(BindSlot::Bhop, toggle));
        CHECK(st.toggleOn == before);

        g_keyBindCapture = false;
        CHECK(EvalKeyBind(BindSlot::Bhop, unbound)); // back to normal rule
    }

    std::printf(g_fail ? "keybind_test: %d FAILED\n" : "keybind_test: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
