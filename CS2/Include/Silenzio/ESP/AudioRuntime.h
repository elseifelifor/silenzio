#pragma once
// Silenzio - ESP/AudioRuntime.h : keeps CS2 audio audible while the menu is open.
//
// Opening the overlay menu takes foreground focus away from CS2, and the game's
// "snd_mute_losefocus" ConVar (resolved through tier0.dll VEngineCvar007) mutes
// game audio on focus loss. While the menu is open this module saves the
// player's setting, forces it to 0, and restores it once the menu closes (or
// the runtime shuts down / CS2 detaches). Missing interface or ConVar fail
// closed without touching anything.

#include <cstdint>
#include <string>

namespace Silenzio {

namespace Memory {
class Process;
}

namespace AudioRuntime {

void Init(const Memory::Process& proc, uintptr_t clientBase);
void Update(const Memory::Process& proc, bool menuOpen);
void Shutdown();

bool Available();
bool MenuPassthroughActive();
std::string Status();

} // namespace AudioRuntime
} // namespace Silenzio
