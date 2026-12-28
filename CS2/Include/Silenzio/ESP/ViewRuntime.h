#pragma once
// Silenzio — ViewRuntime.h | self-contained runtime for FOV / third-person / viewmodel features.
//
// Ported from the reference project's View module (View.cpp / View.hpp, Dumper.cpp
// ResolveThirdPerson, Offsets.hpp signatures):
//   - FOV          : writes camera services m_iFOV through pawn + m_pCameraServices, restores 90
//   - Third person : resolves CCSGOInput + view angles / third-person / camera offset from the
//                    "thirdperson" command callback signature, patches the sv_cheats jne->jmp of
//                    the camera update while wanted and restores it afterwards
//   - Viewmodel    : resolves viewmodel_fov / viewmodel_offset_x/y/z ConVars through tier0.dll
//                    VEngineCvar007, widens their limits, saves/restores values and the limit
//                    immediates in client.dll (clamp scan)
//
// No dependency on the -insecure command line. Missing signatures/offsets simply keep the
// affected feature off; Status() reports what was resolved.

#include <cstdint>
#include <string>

namespace Silenzio {

namespace Memory {
class Process;
}

namespace ViewRuntime {

struct Config {
    bool  fovEnabled = false;
    int   fov = 90;                 // 60..140
    bool  thirdPerson = false;
    int   thirdPersonKey = 0;       // VK code, 0 = none
    int   thirdPersonMode = 0;      // 0 toggle, 1 hold, 2 always
    bool  thirdPersonScopedOff = true;
    bool  viewmodelEnabled = false;
    float viewmodelFov = 68.f;      // 40..120
    float viewmodelX = 0.f, viewmodelY = 0.f, viewmodelZ = 0.f; // -20..20, widened clamps
};

// Resolves the third-person signatures in client.dll (once; cheap to call again with the
// same process/base). Returns true when the runtime is active (process attached and
// client.dll base valid). Features whose signatures/offsets are missing stay off.
bool Init(const Memory::Process& proc, uintptr_t clientBase);

// Call once per overlay frame. `localPawn` is the local player pawn (0 when unavailable).
// Applies the enabled features, restores disabled ones, and resets per-pawn state.
void Update(const Memory::Process& proc, uintptr_t clientBase, uintptr_t localPawn, const Config& cfg);

// Restores everything this module changed in the game: third person off, sv_cheats check
// byte, FOV, viewmodel values/limits and clamp immediates. Safe to call when not initialized.
void Shutdown();

// True after a successful Init() while the runtime is active.
bool Available();

// Human readable state for diagnostics / UI: resolved signatures, offsets and live state.
std::string Status();

// True while the runtime has third person applied in the game.
bool ThirdPersonOn();

// Whether the local pawn is currently scoped (m_bIsScoped at pawn + 0x1EA0). Returns false
// when the pawn is 0 or the read is unavailable / implausible.
bool IsScoped(const Memory::Process& proc, uintptr_t pawn);

} // namespace ViewRuntime
} // namespace Silenzio
