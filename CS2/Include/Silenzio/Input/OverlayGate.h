#pragma once
// Silenzio - Input/OverlayGate.h : pure gate deciding when the overlay may be
// visible/active (only while CS2 is the game under/around the overlay).

namespace Silenzio {
namespace OverlayGate {

struct Input {
    bool cs2Foreground = false;        // foreground root window belongs to CS2
    bool cs2Visible = false;           // IsWindowVisible
    bool cs2Minimized = false;         // IsIconic
    bool cs2Cloaked = false;           // DWM cloaked (other virtual desktop etc.)
    bool cs2ClientMatchesOverlay = false; // client rect matches overlay monitor rect
    bool overlayForeground = false;    // overlay owns foreground (menu active)
    bool menuOpen = false;
    bool menuInitiatedFromCs2 = false; // menu was opened while CS2 was foreground
};

struct Result {
    bool cs2Foreground = false;
    bool menuOverCs2 = false;
    bool gameActive = false;
    bool hideOverlay = true;
};

inline Result Resolve(const Input& in) {
    Result r{};
    const bool cs2Healthy = in.cs2Visible && !in.cs2Minimized && !in.cs2Cloaked &&
                            in.cs2ClientMatchesOverlay;
    r.cs2Foreground = in.cs2Foreground && cs2Healthy;
    r.menuOverCs2 = in.menuOpen && in.menuInitiatedFromCs2 && in.overlayForeground && cs2Healthy;
    r.gameActive = r.cs2Foreground || r.menuOverCs2;
    r.hideOverlay = !r.gameActive;
    return r;
}

} // namespace OverlayGate
} // namespace Silenzio
