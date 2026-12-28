#pragma once
// Silenzio - Input/KeyBind.h : unified per-feature key bindings.
//
// A bind is either unbound (vk == 0, feature follows its normal "always while
// enabled" rule), Hold (active while the key is down) or Toggle (flipped on the
// key's press edge, ignoring auto-repeat).  The pure evaluator takes the key
// state as a bool so it can be unit-tested without Windows input.

#include <Windows.h>
#include <cstddef>

namespace Silenzio {

enum class BindMode : int {
    Hold   = 0,
    Toggle = 1
};

struct KeyBind {
    int      vk   = 0;             // 0 = unbound
    BindMode mode = BindMode::Hold;
};

struct KeyBindState {
    bool prevDown = false;
    bool toggleOn = false;
};

inline bool KeyBindValidVk(int vk) {
    return vk > 0 && vk < 256;
}

inline void ResetKeyBindState(KeyBindState& st) {
    st.prevDown = false;
    st.toggleOn = false;
}

inline void ClearKeyBind(KeyBind& bind) {
    bind.vk = 0;
    bind.mode = BindMode::Hold;
}

// Evaluates one bind against the current key state.  `down` is ignored for an
// unbound bind (returns true so the feature works while its enable is on).
inline bool KeyBindUpdate(const KeyBind& bind, KeyBindState& st, bool down) {
    if (!KeyBindValidVk(bind.vk)) {
        ResetKeyBindState(st);
        return true;
    }
    if (bind.mode == BindMode::Toggle) {
        if (down && !st.prevDown)
            st.toggleOn = !st.toggleOn;
        st.prevDown = down;
        return st.toggleOn;
    }
    st.toggleOn = false;
    st.prevDown = down;
    return down;
}

// Press-edge helper for one-shot global actions (e.g. the menu key).
inline bool KeyBindPressed(const KeyBind& bind, KeyBindState& st, bool down) {
    const bool valid = KeyBindValidVk(bind.vk);
    const bool edge = valid && down && !st.prevDown;
    st.prevDown = down;
    return edge;
}

// ---- runtime plumbing -------------------------------------------------------------
// Slots identify independent bind instances.  The state arrays live in the
// header (inline variables) so main.cpp, Gameplay, Aimbot and Triggerbot share
// the same toggle/edge state without extra translation units.
enum class BindSlot : int {
    Menu = 0,
    Aimbot,
    Triggerbot,
    Esp,
    EspOnlyVisible,
    Chams,
    SoundEsp,
    Bhop,
    Radar,
    NoFlash,
    GrenadeTraj,
    Count
};

inline KeyBindState g_keyBindStates[static_cast<int>(BindSlot::Count)]{};
// Set while a bind field is capturing a key: all global actions are suppressed.
inline bool g_keyBindCapture = false;

inline bool KeyBindIsDown(int vk) {
    return KeyBindValidVk(vk) && (GetAsyncKeyState(vk) & 0x8000) != 0;
}

inline KeyBindState& KeyBindStateFor(BindSlot slot) {
    const int i = static_cast<int>(slot);
    if (i < 0 || i >= static_cast<int>(BindSlot::Count)) return g_keyBindStates[0];
    return g_keyBindStates[i];
}

// Runtime evaluation.  While capture is active every bind reports inactive,
// so the key being assigned cannot trigger a feature or the menu.
inline bool EvalKeyBind(BindSlot slot, const KeyBind& bind) {
    KeyBindState& st = KeyBindStateFor(slot);
    if (g_keyBindCapture) {
        // Keep edge state in sync so releasing the capture key does not look
        // like a fresh press on the next frame.
        st.prevDown = KeyBindIsDown(bind.vk);
        return false;
    }
    return KeyBindUpdate(bind, st, KeyBindIsDown(bind.vk));
}

inline bool EvalKeyBindPressed(BindSlot slot, const KeyBind& bind) {
    KeyBindState& st = KeyBindStateFor(slot);
    const bool down = KeyBindIsDown(bind.vk);
    if (g_keyBindCapture) {
        st.prevDown = down;
        return false;
    }
    return KeyBindPressed(bind, st, down);
}

inline void ResetBindStates() {
    for (auto& st : g_keyBindStates) ResetKeyBindState(st);
}

// Focus loss / detach: feature toggles are dropped; the menu bind's edge tracker is
// kept so releasing it while unfocused cannot look like a fresh menu press.
inline void ResetFeatureBindStates() {
    for (int i = static_cast<int>(BindSlot::Aimbot); i < static_cast<int>(BindSlot::Count); ++i)
        ResetKeyBindState(g_keyBindStates[i]);
}

} // namespace Silenzio
