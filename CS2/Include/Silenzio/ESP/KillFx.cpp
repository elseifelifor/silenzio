#define IMGUI_DEFINE_MATH_OPERATORS
#include "KillFx.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "Silenzio/Misc/GameState.h"

namespace Silenzio {
namespace KillFx {
namespace {

constexpr int kMaxBones = Player::kMaxBones; // 16
constexpr int kMaxSlots = 65;
constexpr int kMaxDrops = 48;
constexpr int kMaxDeaths = 16;
constexpr int kMaxPendingHits = 32;
constexpr int kMaxPendingKills = 32;
constexpr int kMaxHitMarks = 32;
constexpr int kMaxKills = 24;
constexpr int kMaxTrail = 32;

// Reference KillEffect / HitEffects knowledge (not in BuildOffsets.h). Every read is
// plausibility-checked; when a field does not resolve the module falls back to
// health-drop detection.
constexpr uintptr_t kOffBulletServices = 0x1570; // pawn + m_pBulletServices
constexpr uintptr_t kOffTotalHits      = 0x48;   // bullet services + m_totalHitsOnServer
constexpr uintptr_t kOffActionTracking = 0x828;  // controller + m_pActionTrackingServices
constexpr uintptr_t kOffNumRoundKills  = 0x128;  // action tracking + m_iNumRoundKills

constexpr double kMatchWindow        = 0.12; // hit counter & health drop apart at most this
constexpr double kDropLifetime       = 0.50;
constexpr double kKillWait           = 0.15; // wait for the kill counter after a lethal hit
constexpr double kDeathMatch         = 0.60; // a kill & a death this close are the same
constexpr double kFallbackKillWindow = 1.00; // recent hitmarker -> death counts as our kill in fallback
constexpr double kHitMarkKeep        = 2.50; // max clamped hitDuration + pending kill wait margin
constexpr double kKillRecordKeep     = 3.60; // max finisher duration + kill-match margin
constexpr int    kMaxHitsAtOnce      = 12;

constexpr float kFeetBelow = 36.f;

const char* const kEffectNames[] = {
    "Ashes", "Explosion", "Blood", "Electric", "Zeus", "Singularity", "Shatter",
    "Glitch", "Ascend", "Frost", "Slash", "Pixels", "Meteor", "Tornado", "TV Off",
    "Supernova", "No gravity"
};
const char* const kSelfNames[] = {
    "Electric", "Ashes", "Storm", "Void", "Halo", "Frost", "Rings", "Fireflies",
    "Sakura", "Blades", "Matrix", "Shield", "Trail"
};

// ---------------------------------------------------------------------------
// Small math helpers (Vec3 is Silenzio::Vec3, row-major view matrix)
// ---------------------------------------------------------------------------
inline Vec3 V3(float x, float y, float z) { Vec3 v{x, y, z}; return v; }
inline Vec3 operator+(const Vec3& a, const Vec3& b) { return V3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return V3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline Vec3 operator*(const Vec3& a, float s) { return V3(a.x * s, a.y * s, a.z * s); }
inline float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float LenSq(const Vec3& a) { return Dot(a, a); }
inline float Len(const Vec3& a) { return std::sqrt(LenSq(a)); }
inline Vec3 Normalize(const Vec3& a) {
    const float l = Len(a);
    return l > 0.0001f ? a * (1.f / l) : V3(0.f, 0.f, 1.f);
}
inline bool Finite3(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
inline bool Zero3(const Vec3& v) { return v.x == 0.f && v.y == 0.f && v.z == 0.f; }
inline bool PlausibleOrigin(const Vec3& v) {
    return Finite3(v) && std::fabs(v.x) < 16000.f && std::fabs(v.y) < 16000.f &&
           v.z > -2000.f && v.z < 10000.f;
}
inline int ClampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline ImU32 Shade(float r, float g, float b, float a, float dim) {
    auto byte = [](float v) { return static_cast<int>(std::clamp(v, 0.f, 255.f)); };
    return IM_COL32(byte(r), byte(g), byte(b), byte(255.f * std::clamp(a, 0.f, 1.f) * std::clamp(dim, 0.f, 1.f)));
}

inline ImU32 ConfigColor(const float c[4], float alpha) {
    return IM_COL32(static_cast<int>(std::clamp(c[0], 0.f, 1.f) * 255.f),
                    static_cast<int>(std::clamp(c[1], 0.f, 1.f) * 255.f),
                    static_cast<int>(std::clamp(c[2], 0.f, 1.f) * 255.f),
                    static_cast<int>(std::clamp(c[3] * alpha, 0.f, 1.f) * 255.f));
}

// Same deterministic random stream as the reference overlays.
struct Random {
    uint32_t state = 1u;
    float next() {
        if (!state) state = 1u;
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<float>(state & 0xFFFFFFu) / 16777215.f;
    }
    float signed_next() { return next() * 2.f - 1.f; }
};

int RandIndex(Random& random, int count) {
    if (count <= 0) return 0;
    const int i = static_cast<int>(random.next() * static_cast<float>(count));
    return ClampInt(i, 0, count - 1);
}

// World -> screen using Silenzio::Matrix4x4 (row-major, row 3 = W), identical to
// ProjectGrenadePoint in main.cpp / AimMath::ProjectPoint.
struct Projector {
    const Matrix4x4* vm = nullptr;
    int W = 0;
    int H = 0;

    bool operator()(const Vec3& p, ImVec2& out) const {
        if (!vm || W <= 0 || H <= 0) return false;
        const float cx = vm->m[0][0] * p.x + vm->m[0][1] * p.y + vm->m[0][2] * p.z + vm->m[0][3];
        const float cy = vm->m[1][0] * p.x + vm->m[1][1] * p.y + vm->m[1][2] * p.z + vm->m[1][3];
        const float cw = vm->m[3][0] * p.x + vm->m[3][1] * p.y + vm->m[3][2] * p.z + vm->m[3][3];
        if (!(cw > 0.05f)) return false;
        const float inv = 1.f / cw;
        out.x = static_cast<float>(W) * 0.5f + cx * inv * (static_cast<float>(W) * 0.5f);
        out.y = static_cast<float>(H) * 0.5f - cy * inv * (static_cast<float>(H) * 0.5f);
        return std::isfinite(out.x) && std::isfinite(out.y);
    }
};

// ---------------------------------------------------------------------------
// Tracked world state
// ---------------------------------------------------------------------------
struct WorldBody {
    Vec3 center{};
    Vec3 feet{};
    Vec3 bones[kMaxBones]{};
    int  boneCount = 0;
    bool visible = false;
    bool valid = false;
};

struct TrackedEnemy {
    bool  active = false;
    bool  seen = false;
    bool  deathRecorded = false;
    uintptr_t pawn = 0;
    int   health = 0;
    WorldBody body{};
    double lastSeen = -100.0;
    double lastDamageAt = -100.0;
    double lastOurHitAt = -100.0;
    int   lastDamage = 0;
};

struct Drop {
    int  slot = -1;
    int  damage = 0;
    int  left = 0;
    double at = 0.0;
    bool used = false;
    bool fallbackEmitted = false;
};

struct Death {
    int  slot = -1;
    uintptr_t pawn = 0;
    double at = 0.0;
    WorldBody body{};
    bool used = false;
    bool fallbackChecked = false;
    bool suppressFallback = false;
};

struct PendingHit {
    double at = 0.0;
    int count = 1;
};

struct PendingKill {
    double at = 0.0;
};

struct HitMark {
    int victim = -1;
    int damage = 0;
    int hits = 1;
    bool kill = false;
    double at = 0.0;
    bool hasBody = false;
    WorldBody body{};
};

struct KillRecord {
    double at = 0.0;
    int slot = -1;
    WorldBody body{};
    uint32_t seed = 1u;
    float dim = 1.f;
};

struct StrikeData {
    StrikeKind kind = StrikeKind::Zeus;
    Vec3 feet{};
    Vec3 center{};
    Vec3 bones[kMaxBones]{};
    int  boneCount = 0;
    uint32_t seed = 1u;
    float dim = 1.f;
};

struct State {
    double now = 0.0;
    bool   inRound = false;
    uint32_t rng = 0x9E3779B9u;

    TrackedEnemy enemies[kMaxSlots]{};
    Drop drops[kMaxDrops]{};
    int  dropCount = 0;
    Death deaths[kMaxDeaths]{};
    int  deathCount = 0;
    PendingHit pendingHits[kMaxPendingHits]{};
    int  pendingHitCount = 0;
    PendingKill pendingKills[kMaxPendingKills]{};
    int  pendingKillCount = 0;
    HitMark hitMarks[kMaxHitMarks]{};
    int  hitMarkCount = 0;
    KillRecord kills[kMaxKills]{};
    int  killCount = 0;

    uintptr_t lastPawn = 0;
    uintptr_t lastBullets = 0;
    uintptr_t lastController = 0;
    int  lastHits = -1;
    int  lastKills = -1;

    // Local player snapshot for the optional self aura (and Pixels eye).
    Vec3 localOrigin{};
    Vec3 localEye{};
    bool localOriginValid = false;
    WorldBody localBody{};
    bool localBodyValid = false;
    Vec3 trailPoints[kMaxTrail]{};
    double trailAt[kMaxTrail]{};
    int  trailCount = 0;
};

State& S() {
    static State s{};
    return s;
}

void ClearState(State& s) {
    s = State{};
    s.rng = 0x9E3779B9u;
}

uint32_t NextSeed(State& s) {
    s.rng = s.rng * 1664525u + 1013904223u;
    return s.rng ? s.rng : 1u;
}

void AddDrop(State& s, const Drop& d) {
    if (s.dropCount >= kMaxDrops) {
        for (int i = 1; i < kMaxDrops; ++i) s.drops[i - 1] = s.drops[i];
        s.dropCount = kMaxDrops - 1;
    }
    s.drops[s.dropCount++] = d;
}

void AddDeath(State& s, const Death& d) {
    if (s.deathCount >= kMaxDeaths) {
        for (int i = 1; i < kMaxDeaths; ++i) s.deaths[i - 1] = s.deaths[i];
        s.deathCount = kMaxDeaths - 1;
    }
    s.deaths[s.deathCount++] = d;
}

void AddPendingHit(State& s, const PendingHit& p) {
    if (s.pendingHitCount >= kMaxPendingHits) {
        for (int i = 1; i < kMaxPendingHits; ++i) s.pendingHits[i - 1] = s.pendingHits[i];
        s.pendingHitCount = kMaxPendingHits - 1;
    }
    s.pendingHits[s.pendingHitCount++] = p;
}

void PopPendingHit(State& s) {
    if (s.pendingHitCount <= 0) return;
    for (int i = 1; i < s.pendingHitCount; ++i) s.pendingHits[i - 1] = s.pendingHits[i];
    --s.pendingHitCount;
}

void AddPendingKill(State& s, const PendingKill& p) {
    if (s.pendingKillCount >= kMaxPendingKills) {
        for (int i = 1; i < kMaxPendingKills; ++i) s.pendingKills[i - 1] = s.pendingKills[i];
        s.pendingKillCount = kMaxPendingKills - 1;
    }
    s.pendingKills[s.pendingKillCount++] = p;
}

void PopPendingKill(State& s) {
    if (s.pendingKillCount <= 0) return;
    for (int i = 1; i < s.pendingKillCount; ++i) s.pendingKills[i - 1] = s.pendingKills[i];
    --s.pendingKillCount;
}

void AddHitMark(State& s, const HitMark& m) {
    if (s.hitMarkCount >= kMaxHitMarks) {
        for (int i = 1; i < kMaxHitMarks; ++i) s.hitMarks[i - 1] = s.hitMarks[i];
        s.hitMarkCount = kMaxHitMarks - 1;
    }
    s.hitMarks[s.hitMarkCount++] = m;
}

void AddKillRecord(State& s, const KillRecord& k) {
    if (s.killCount >= kMaxKills) {
        for (int i = 1; i < kMaxKills; ++i) s.kills[i - 1] = s.kills[i];
        s.killCount = kMaxKills - 1;
    }
    s.kills[s.killCount++] = k;
}

void ExpireState(State& s, double now) {
    int w = 0;
    for (int i = 0; i < s.dropCount; ++i)
        if (now - s.drops[i].at <= kDropLifetime) s.drops[w++] = s.drops[i];
    s.dropCount = w;

    w = 0;
    for (int i = 0; i < s.deathCount; ++i)
        if (now - s.deaths[i].at <= kDeathMatch * 2.0) s.deaths[w++] = s.deaths[i];
    s.deathCount = w;

    w = 0;
    for (int i = 0; i < s.hitMarkCount; ++i)
        if (now - s.hitMarks[i].at <= kHitMarkKeep) s.hitMarks[w++] = s.hitMarks[i];
    s.hitMarkCount = w;

    w = 0;
    for (int i = 0; i < s.killCount; ++i)
        if (now - s.kills[i].at <= kKillRecordKeep) s.kills[w++] = s.kills[i];
    s.killCount = w;
}

// ---------------------------------------------------------------------------
// Body capture
// ---------------------------------------------------------------------------
WorldBody SyntheticBody(const Vec3& feet, float centerHeight) {
    WorldBody b{};
    b.feet = feet;
    b.center = feet + V3(0.f, 0.f, centerHeight);
    auto add = [&](float x, float y, float z) {
        if (b.boneCount < kMaxBones) b.bones[b.boneCount++] = feet + V3(x, y, z);
    };
    add(0.f, 0.f, 66.f);
    add(0.f, 0.f, 56.f);
    add(0.f, 0.f, 44.f);
    add(0.f, 0.f, 34.f);
    add(0.f, 0.f, 24.f);
    add(-10.f, 0.f, 50.f);
    add(10.f, 0.f, 50.f);
    add(-16.f, 0.f, 28.f);
    add(16.f, 0.f, 28.f);
    add(-7.f, 0.f, 14.f);
    add(7.f, 0.f, 14.f);
    add(-7.f, 0.f, 2.f);
    add(7.f, 0.f, 2.f);
    b.valid = true;
    b.visible = true;
    return b;
}

WorldBody ExtractBody(const Player& p) {
    WorldBody b{};
    const bool originOk = PlausibleOrigin(p.origin);
    Vec3 sum{0.f, 0.f, 0.f};
    if (p.hasBones) {
        for (int i = 0; i < kMaxBones; ++i) {
            const Vec3& v = p.boneW[i];
            if (!Finite3(v) || Zero3(v)) continue;
            if (std::fabs(v.x) > 16000.f || std::fabs(v.y) > 16000.f || v.z < -1000.f || v.z > 10000.f)
                continue;
            b.bones[b.boneCount++] = v;
            sum = sum + v;
        }
    }
    if (b.boneCount > 0) {
        b.center = sum * (1.f / static_cast<float>(b.boneCount));
        b.feet = originOk ? p.origin : b.center - V3(0.f, 0.f, kFeetBelow);
        b.valid = Finite3(b.center) && Finite3(b.feet);
    } else if (originOk) {
        // No bones: last origin + 40z is the center (task contract).
        b = SyntheticBody(p.origin, 40.f);
    }
    b.visible = p.visibleDataOk ? p.visible : true;
    return b;
}

WorldBody ReadLocalBody(const Memory::Process& proc, uintptr_t localPawn, const Vec3& origin, bool originOk) {
    WorldBody b{};
    if (!originOk) return b;

    struct BoneEntry { float x, y, z; float pad[5]; };
    uintptr_t boneArray = 0;
    const uintptr_t scene = proc.Read<uintptr_t>(localPawn + bo::m_pGameSceneNode);
    if (GameState::PlausiblePtr(scene)) {
        const uintptr_t ba = proc.Read<uintptr_t>(scene + bo::m_modelState + bo::m_boneArray);
        if (GameState::PlausiblePtr(ba)) boneArray = ba;
    }

    Vec3 sum{0.f, 0.f, 0.f};
    if (boneArray) {
        for (int bi = 0; bi < kMaxBones; ++bi) {
            if (bi >= bo::boneSlotCount) break;
            BoneEntry be{};
            const int gameBone = bo::boneSlotToGame[bi];
            if (!proc.Read(boneArray + static_cast<uintptr_t>(gameBone) * sizeof(BoneEntry), be))
                continue;
            if (!std::isfinite(be.x) || !std::isfinite(be.y) || !std::isfinite(be.z)) continue;
            if (be.x < -16000.f || be.x > 16000.f || be.y < -16000.f || be.y > 16000.f ||
                be.z < -1000.f || be.z > 10000.f)
                continue;
            if (be.x == 0.f && be.y == 0.f && be.z == 0.f) continue;
            const Vec3 p = V3(be.x, be.y, be.z);
            b.bones[b.boneCount++] = p;
            sum = sum + p;
        }
    }
    if (b.boneCount >= 2) {
        b.center = sum * (1.f / static_cast<float>(b.boneCount));
        b.feet = origin;
        b.valid = true;
    } else {
        b = SyntheticBody(origin, 36.f);
    }
    b.visible = true;
    return b;
}

void UpdateTrail(State& s, double now) {
    if (!s.localBodyValid) {
        s.trailCount = 0;
        return;
    }
    const Vec3 point = s.localOriginValid ? (s.localOrigin + V3(0.f, 0.f, 38.f)) : s.localBody.center;
    if (s.trailCount == 0 || Len(s.trailPoints[s.trailCount - 1] - point) > 2.f) {
        if (s.trailCount >= kMaxTrail) {
            for (int i = 1; i < kMaxTrail; ++i) {
                s.trailPoints[i - 1] = s.trailPoints[i];
                s.trailAt[i - 1] = s.trailAt[i];
            }
            s.trailCount = kMaxTrail - 1;
        }
        s.trailPoints[s.trailCount] = point;
        s.trailAt[s.trailCount] = now;
        ++s.trailCount;
    }
    int drop = 0;
    while (drop < s.trailCount && now - s.trailAt[drop] > 0.6) ++drop;
    if (drop > 0) {
        for (int i = drop; i < s.trailCount; ++i) {
            s.trailPoints[i - drop] = s.trailPoints[i];
            s.trailAt[i - drop] = s.trailAt[i];
        }
        s.trailCount -= drop;
    }
}

// ---------------------------------------------------------------------------
// Victim lookup / event emission
// ---------------------------------------------------------------------------
bool ResolveVictimBody(State& s, int slot, double at, WorldBody& out, bool consume) {
    if (slot < 0) return false;
    int best = -1;
    double bestScore = 1e18;
    for (int i = 0; i < s.deathCount; ++i) {
        const Death& d = s.deaths[i];
        if (d.slot != slot) continue;
        const double diff = std::fabs(d.at - at);
        if (diff > kDeathMatch) continue;
        const double score = diff + (d.used ? 100.0 : 0.0);
        if (score < bestScore) {
            bestScore = score;
            best = i;
        }
    }
    if (best >= 0) {
        out = s.deaths[best].body;
        if (consume) s.deaths[best].used = true;
        return out.valid;
    }
    if (slot >= 1 && slot < kMaxSlots && s.enemies[slot].active && s.enemies[slot].body.valid) {
        out = s.enemies[slot].body;
        return true;
    }
    return false;
}

int RecentDamageForVictim(const State& s, int slot, double at, double window) {
    int damage = 0;
    double bestAt = -1e18;
    for (int i = 0; i < s.dropCount; ++i) {
        const Drop& d = s.drops[i];
        if (d.slot != slot) continue;
        if (std::fabs(d.at - at) > window) continue;
        if (d.at > bestAt) {
            bestAt = d.at;
            damage = d.damage;
        }
    }
    return damage;
}

void HandleKill(State& s, int victim, int damage, double at, bool hitMarkAlreadyKill) {
    const double now = s.now;
    WorldBody body{};
    bool haveBody = false;
    if (victim >= 0) haveBody = ResolveVictimBody(s, victim, at, body, true);

    if (!hitMarkAlreadyKill) {
        bool upgraded = false;
        if (victim >= 0) {
            // A lethal hit may have been reported a frame before its kill counter:
            // colour the existing hitmarker instead of spawning a second X.
            for (int i = s.hitMarkCount - 1; i >= 0; --i) {
                HitMark& m = s.hitMarks[i];
                if (m.victim != victim) continue;
                if (now - m.at > 0.35 || at + 0.05 < m.at) continue;
                m.kill = true;
                if (damage > m.damage) m.damage = damage;
                if (!m.hasBody && haveBody) {
                    m.body = body;
                    m.hasBody = true;
                }
                upgraded = true;
                break;
            }
        }
        if (!upgraded) {
            HitMark km{};
            km.victim = victim;
            km.damage = damage > 0 ? damage : 0;
            km.hits = 1;
            km.kill = true;
            km.at = at;
            km.hasBody = haveBody && victim >= 0;
            if (km.hasBody) km.body = body;
            AddHitMark(s, km);
        }
    }

    if (victim >= 0 && haveBody && body.valid) {
        KillRecord kr{};
        kr.at = at;
        kr.slot = victim;
        kr.body = body;
        kr.dim = body.visible ? 1.f : 0.55f;
        kr.seed = NextSeed(s);
        AddKillRecord(s, kr);
    }
}

uintptr_t FindLocalController(const Memory::Process& proc,
                              uintptr_t clientBase,
                              const Silenzio::Offsets* offs,
                              uintptr_t localPawn,
                              int localSlot) {
    if (!localPawn || !clientBase) return 0;
    const uintptr_t rva = (offs && offs->dwEntityList) ? offs->dwEntityList : bo::dwEntityList;
    if (!bo::IsSet(rva)) return 0;
    uintptr_t entityList = 0;
    if (!proc.Read(clientBase + rva, entityList) || !GameState::PlausiblePtr(entityList))
        return 0;

    auto resolve = [&](int index) -> uintptr_t {
        if (index <= 0 || index >= 64) return 0;
        const uintptr_t controller = GameState::EntityByIndex(proc, entityList, static_cast<uint32_t>(index));
        if (!controller) return 0;
        uint32_t handle = 0;
        if (!proc.Read(controller + bo::m_hPlayerPawn, handle)) return 0;
        const uintptr_t pawn = GameState::ResolveHandle(proc, entityList, handle);
        return pawn == localPawn ? controller : 0;
    };

    const int guess = localSlot + 1;
    if (const uintptr_t c = resolve(guess)) return c;
    for (int i = 1; i < 64; ++i) {
        if (i == guess) continue;
        if (const uintptr_t c = resolve(i)) return c;
    }
    return 0;
}

int SlotForPlayer(State& s, const Player& p) {
    if (p.slot >= 1 && p.slot < kMaxSlots) return p.slot;
    for (int i = 1; i < kMaxSlots; ++i)
        if (s.enemies[i].active && s.enemies[i].pawn == p.pawn) return i;
    for (int i = 1; i < kMaxSlots; ++i)
        if (!s.enemies[i].active) return i;
    return 0;
}

} // namespace

// ---------------------------------------------------------------------------
// Public metadata
// ---------------------------------------------------------------------------
const std::vector<const char*>& Names() {
    static const std::vector<const char*> names = [] {
        std::vector<const char*> v;
        for (int i = 0; i < kEffectCount; ++i) v.push_back(kEffectNames[i]);
        return v;
    }();
    return names;
}

const char* Name(int effectIndex) {
    return kEffectNames[ClampInt(effectIndex, 0, kEffectCount - 1)];
}

const std::vector<const char*>& SelfNames() {
    static const std::vector<const char*> names = [] {
        std::vector<const char*> v;
        for (int i = 0; i < kSelfEffectCount; ++i) v.push_back(kSelfNames[i]);
        return v;
    }();
    return names;
}

const char* SelfName(int selfEffectIndex) {
    return kSelfNames[ClampInt(selfEffectIndex, 0, kSelfEffectCount - 1)];
}

StrikeKind KindForEffect(int effectIndex) {
    switch (ClampInt(effectIndex, 0, kEffectCount - 1)) {
    case 0:  return StrikeKind::Ashes;
    case 1:  return StrikeKind::Explosion;
    case 2:  return StrikeKind::Blood;
    case 3:  return StrikeKind::Electric;
    case 4:  return StrikeKind::Zeus;
    case 5:  return StrikeKind::Singularity;
    case 6:  return StrikeKind::Shatter;
    case 7:  return StrikeKind::Glitch;
    case 8:  return StrikeKind::Ascend;
    case 9:  return StrikeKind::Frost;
    case 10: return StrikeKind::Slash;
    case 11: return StrikeKind::Pixels;
    case 12: return StrikeKind::Meteor;
    case 13: return StrikeKind::Tornado;
    case 14: return StrikeKind::TvOff;
    case 15: return StrikeKind::Supernova;
    case 16: return StrikeKind::NoGravity;
    default: return StrikeKind::Ashes;
    }
}

float Duration(StrikeKind kind) {
    switch (kind) {
    // Reference KillEffect::Duration values.
    case StrikeKind::Singularity: return 2.1f;
    case StrikeKind::Shatter:     return 1.9f;
    case StrikeKind::Glitch:      return 1.5f;
    case StrikeKind::Ascend:      return 2.4f;
    case StrikeKind::Frost:       return 2.3f;
    case StrikeKind::Slash:       return 1.4f;
    case StrikeKind::Pixels:      return 2.4f;
    case StrikeKind::Meteor:      return 2.3f;
    case StrikeKind::Tornado:     return 2.4f;
    case StrikeKind::TvOff:       return 1.2f;
    case StrikeKind::Supernova:   return 2.1f;
    // Overlay approximations for the four particle effects + No gravity.
    case StrikeKind::Ashes:       return 2.0f;
    case StrikeKind::Explosion:   return 1.8f;
    case StrikeKind::Blood:       return 1.5f;
    case StrikeKind::Electric:    return 1.7f;
    case StrikeKind::NoGravity:   return 2.6f;
    case StrikeKind::Zeus:
    default:                      return 1.6f;
    }
}

float DurationForEffect(int effectIndex) {
    return Duration(KindForEffect(effectIndex));
}

bool Floats(int effectIndex) {
    return ClampInt(effectIndex, 0, kEffectCount - 1) == static_cast<int>(Effect::NoGravity);
}

// ---------------------------------------------------------------------------
// Update
// ---------------------------------------------------------------------------
void Update(const EspSystem& esp,
            float dt,
            const Memory::Process* proc,
            uintptr_t clientBase,
            const Silenzio::Offsets* offs) {
    State& s = S();

    if (!(dt > 0.f) || !std::isfinite(dt)) dt = 0.f;
    if (dt > 0.25f) dt = 0.25f;
    s.now += static_cast<double>(dt);
    const double now = s.now;

    ExpireState(s, now);
    for (int i = 0; i < kMaxSlots; ++i) s.enemies[i].seen = false;

    const uintptr_t localPawn = esp.LocalPawn();
    if (!proc || !proc->IsAttached() || !clientBase || !localPawn) {
        s.inRound = false;
        s.lastPawn = 0;
        s.lastBullets = 0;
        s.lastController = 0;
        s.lastHits = -1;
        s.lastKills = -1;
        s.pendingHitCount = 0;
        s.pendingKillCount = 0;
        s.localOriginValid = false;
        s.localBodyValid = false;
        s.trailCount = 0;
        return;
    }
    s.inRound = true;

    int localHp = 0;
    const bool hpOk = proc->Read(localPawn + bo::m_iHealth, localHp);
    const bool localAlive = hpOk && localHp > 0 && localHp <= 100;

    const Vec3 localOrigin = esp.LocalOrigin();
    const bool originOk = PlausibleOrigin(localOrigin);
    s.localOriginValid = originOk;
    s.localOrigin = originOk ? localOrigin : V3(0.f, 0.f, 0.f);
    s.localEye = s.localOrigin + V3(0.f, 0.f, 64.f);
    if (originOk && localAlive) {
        s.localBody = ReadLocalBody(*proc, localPawn, s.localOrigin, true);
        s.localBodyValid = s.localBody.valid;
        UpdateTrail(s, now);
    } else {
        s.localBodyValid = false;
        s.trailCount = 0;
    }

    // ---- scan alive enemies (EspSystem lists only living enemies) ----
    int trackedBefore = 0;
    for (int i = 1; i < kMaxSlots; ++i)
        if (s.enemies[i].active && !s.enemies[i].deathRecorded) ++trackedBefore;

    const auto& players = esp.Players();
    int seenNow = 0;
    for (const Player& p : players) {
        if (!p.valid || p.pawn == 0 || p.health <= 0 || p.health > 100) continue;
        const int slot = SlotForPlayer(s, p);
        if (slot <= 0 || slot >= kMaxSlots) continue;

        TrackedEnemy& e = s.enemies[slot];
        if (e.active && e.deathRecorded) e = TrackedEnemy{};
        if (!e.active) {
            e = TrackedEnemy{};
            e.active = true;
            e.pawn = p.pawn;
            e.health = p.health;
            e.deathRecorded = false;
        } else if (e.pawn != p.pawn) {
            // Pawn replaced between frames (respawn / reconnect): start a fresh life.
            e = TrackedEnemy{};
            e.active = true;
            e.pawn = p.pawn;
            e.health = p.health;
            e.deathRecorded = false;
        } else {
            if (p.health < e.health && e.health > 0) {
                const int damage = e.health - p.health;
                if (damage > 0 && damage <= 500) {
                    Drop d{};
                    d.slot = slot;
                    d.damage = damage;
                    d.left = p.health;
                    d.at = now;
                    AddDrop(s, d);
                    e.lastDamageAt = now;
                    e.lastDamage = damage;
                }
            }
            e.health = p.health;
        }
        e.seen = true;
        e.lastSeen = now;
        WorldBody body = ExtractBody(p);
        if (body.valid) e.body = body;
        e.body.visible = p.visibleDataOk ? p.visible : true;
        ++seenNow;
    }

    // ---- deaths: a tracked living enemy disappeared from EspSystem ----
    const bool massVanish = (seenNow == 0 && trackedBefore >= 2);
    for (int slot = 1; slot < kMaxSlots; ++slot) {
        TrackedEnemy& e = s.enemies[slot];
        if (!e.active || e.deathRecorded || e.seen) continue;
        e.deathRecorded = true;

        // The dead pawn's final health may still be readable: a drop to 0 gives the
        // lethal shot its damage number and lets a pending hit counter pair with it.
        // Only done while the hit counter resolves, so a pure health-drop fallback
        // never mistakes somebody else's death for our hit.
        if (e.pawn) {
            uintptr_t bsvc = 0;
            int totalHits = -1;
            const bool hitReadable =
                proc->Read(localPawn + kOffBulletServices, bsvc) && GameState::PlausiblePtr(bsvc) &&
                proc->Read(bsvc + kOffTotalHits, totalHits) && totalHits >= 0 && totalHits <= 1000000;
            int hpNow = e.health;
            if (hitReadable && proc->Read(e.pawn + bo::m_iHealth, hpNow) && hpNow >= 0 && hpNow < e.health) {
                Drop ld{};
                ld.slot = slot;
                ld.damage = e.health - hpNow;
                ld.left = hpNow;
                ld.at = now;
                AddDrop(s, ld);
                e.lastDamageAt = now;
                e.lastDamage = ld.damage;
                e.health = hpNow;
            }
        }

        // A kill already reported while the victim was still listed (deferred death
        // frame): retire this death so it cannot be matched or fallback-killed twice.
        bool alreadyKilled = false;
        for (int k = 0; k < s.killCount; ++k) {
            if (s.kills[k].slot == slot && std::fabs(s.kills[k].at - now) <= kDeathMatch) {
                alreadyKilled = true;
                break;
            }
        }

        Death d{};
        d.slot = slot;
        d.pawn = e.pawn;
        d.at = now;
        d.body = e.body;
        d.used = alreadyKilled;
        d.fallbackChecked = alreadyKilled;
        d.suppressFallback = massVanish;
        AddDeath(s, d);
    }

    // ---- hit / kill counters of the local player ----
    uintptr_t bullets = 0;
    int hits = -1;
    if (proc->Read(localPawn + kOffBulletServices, bullets) && GameState::PlausiblePtr(bullets)) {
        int v = -1;
        if (proc->Read(bullets + kOffTotalHits, v) && v >= 0 && v <= 1000000) hits = v;
    } else {
        bullets = 0;
    }

    const uintptr_t controller = FindLocalController(*proc, clientBase, offs, localPawn, esp.LocalSlot());
    int kills = -1;
    if (controller) {
        uintptr_t tracking = 0;
        if (proc->Read(controller + kOffActionTracking, tracking) && GameState::PlausiblePtr(tracking)) {
            int v = -1;
            if (proc->Read(tracking + kOffNumRoundKills, v) && v >= 0 && v <= 500) kills = v;
        }
    }

    if (localPawn != s.lastPawn || bullets != s.lastBullets) {
        s.lastPawn = localPawn;
        s.lastBullets = bullets;
        s.lastHits = -1;
    }
    if (controller != s.lastController) {
        s.lastController = controller;
        s.lastKills = -1;
        s.pendingKillCount = 0;
    }

    if (hits >= 0) {
        const int added = s.lastHits >= 0 ? hits - s.lastHits : 0;
        if (localAlive && added > 0 && added <= kMaxHitsAtOnce) {
            PendingHit ph{};
            ph.at = now;
            ph.count = added;
            AddPendingHit(s, ph);
        }
        s.lastHits = hits;
    }
    if (kills >= 0) {
        if (s.lastKills >= 0 && kills > s.lastKills && kills - s.lastKills <= kMaxHitsAtOnce) {
            for (int i = s.lastKills; i < kills; ++i) {
                PendingKill pk{};
                pk.at = now;
                AddPendingKill(s, pk);
            }
        }
        s.lastKills = kills;
    }

    const bool hitCounterOk = hits >= 0;
    const bool killCounterOk = kills >= 0;

    // ---- hits: pair counter increases with health drops (reference HitEffects) ----
    while (s.pendingHitCount > 0) {
        const PendingHit ph = s.pendingHits[0];
        int bestDrop = -1;
        int bestDamage = -1;
        for (int i = 0; i < s.dropCount; ++i) {
            const Drop& dr = s.drops[i];
            if (dr.used) continue;
            if (dr.at + kMatchWindow < ph.at || dr.at > ph.at + kMatchWindow) continue;
            if (dr.damage > bestDamage) {
                bestDamage = dr.damage;
                bestDrop = i;
            }
        }

        int victim = -1;
        int damage = 0;
        int left = 1;
        if (bestDrop >= 0) {
            victim = s.drops[bestDrop].slot;
            damage = s.drops[bestDrop].damage;
            left = s.drops[bestDrop].left;
        }

        if (victim < 0) {
            if (now - ph.at < kMatchWindow) break;
            PopPendingHit(s);
            continue;
        }

        bool lethal = (left <= 0);
        if (!lethal) {
            for (int i = 0; i < s.deathCount; ++i) {
                const Death& d = s.deaths[i];
                if (d.slot == victim && std::fabs(d.at - ph.at) <= kDeathMatch) {
                    lethal = true;
                    break;
                }
            }
        }
        if (lethal && s.pendingKillCount == 0 && now - ph.at < kKillWait) break;

        for (int i = 0; i < s.dropCount; ++i) {
            Drop& dr = s.drops[i];
            if (dr.used || dr.slot != victim) continue;
            if (dr.at + kMatchWindow < ph.at || dr.at > ph.at + kMatchWindow) continue;
            dr.used = true;
        }

        bool kill = false;
        if (s.pendingKillCount > 0) {
            kill = true;
            PopPendingKill(s);
        }
        PopPendingHit(s);

        WorldBody body{};
        const bool haveBody = ResolveVictimBody(s, victim, ph.at, body, false);
        HitMark m{};
        m.victim = victim;
        m.damage = damage;
        m.hits = ClampInt(ph.count, 1, 16);
        m.kill = kill;
        m.at = ph.at;
        m.hasBody = haveBody;
        if (haveBody) m.body = body;
        AddHitMark(s, m);
        if (victim >= 1 && victim < kMaxSlots) s.enemies[victim].lastOurHitAt = now;

        if (kill) HandleKill(s, victim, damage, ph.at, true);
    }

    // ---- kills without a hit (knife, grenade): match counter increase to a death ----
    while (s.pendingKillCount > 0 && now - s.pendingKills[0].at >= kMatchWindow) {
        const PendingKill pk = s.pendingKills[0];
        PopPendingKill(s);

        int best = -1;
        double bestDiff = 1e9;
        for (int i = 0; i < s.deathCount; ++i) {
            const Death& d = s.deaths[i];
            if (d.used) continue;
            const double diff = std::fabs(d.at - pk.at);
            if (diff <= kDeathMatch && diff < bestDiff) {
                bestDiff = diff;
                best = i;
            }
        }
        const int victim = best >= 0 ? s.deaths[best].slot : -1;
        const int damage = victim >= 0 ? RecentDamageForVictim(s, victim, pk.at, 0.8) : 0;
        HandleKill(s, victim, damage, pk.at, false);
    }

    // ---- health-drop fallback for hitmarkers when the hit counter is unavailable ----
    for (int i = 0; i < s.dropCount; ++i) {
        Drop& dr = s.drops[i];
        if (dr.fallbackEmitted) continue;
        if (dr.used || hitCounterOk) {
            dr.fallbackEmitted = true;
            continue;
        }
        dr.fallbackEmitted = true;
        if (dr.slot <= 0 || dr.slot >= kMaxSlots || !localAlive) continue;

        WorldBody body{};
        const bool haveBody = ResolveVictimBody(s, dr.slot, dr.at, body, false);
        HitMark m{};
        m.victim = dr.slot;
        m.damage = dr.damage;
        m.hits = 1;
        m.kill = false;
        m.at = dr.at;
        m.hasBody = haveBody;
        if (haveBody) m.body = body;
        AddHitMark(s, m);
        s.enemies[dr.slot].lastOurHitAt = now;
    }

    // ---- health-drop fallback for kills when the kill counter is unavailable ----
    for (int i = 0; i < s.deathCount; ++i) {
        Death& d = s.deaths[i];
        if (d.fallbackChecked) continue;
        if (d.used) {
            d.fallbackChecked = true;
            continue;
        }
        if (killCounterOk) {
            d.fallbackChecked = true;
            continue;
        }
        // Let pending counter hits/kills settle first: a lethal hit may still turn
        // the recent hitmarker into a kill once the kill counter answers (or times out).
        if (s.pendingHitCount > 0 || s.pendingKillCount > 0) continue;
        d.fallbackChecked = true;
        if (!localAlive || d.suppressFallback) continue;
        TrackedEnemy& e = s.enemies[d.slot];
        if (!e.active) continue;
        const bool recentHit = (e.lastOurHitAt > -50.0 && now - e.lastOurHitAt <= kFallbackKillWindow);
        if (!recentHit) continue;
        HandleKill(s, d.slot, e.lastDamage > 0 ? e.lastDamage : 0, d.at, false);
    }
}

void Reset() {
    ClearState(S());
}

namespace {

// ---------------------------------------------------------------------------
// Drawing helpers
// ---------------------------------------------------------------------------
// A jagged line between two world points; returns the number of points written.
int Bolt(const Vec3& from, const Vec3& to, int pieces, float roughness, Random& random, Vec3* out, int cap) {
    if (cap < 2) return 0;
    if (pieces < 1) pieces = 1;
    int n = 0;
    out[n++] = from;
    for (int k = 1; k < pieces && n < cap - 1; ++k) {
        const float t = static_cast<float>(k) / static_cast<float>(pieces);
        const Vec3 at = from + (to - from) * t;
        const float aside = roughness * (0.4f + 0.6f * std::sin(t * 3.14159f));
        out[n++] = at + V3(random.signed_next() * aside, random.signed_next() * aside,
                           random.signed_next() * aside * 0.3f);
    }
    if (n < cap) out[n++] = to;
    return n;
}

bool CameraAxes(const Projector& project, Vec3& right, Vec3& up) {
    if (!project.vm) return false;
    right = V3(project.vm->m[0][0], project.vm->m[0][1], project.vm->m[0][2]);
    up = V3(project.vm->m[1][0], project.vm->m[1][1], project.vm->m[1][2]);
    const float r = Len(right);
    const float u = Len(up);
    if (r < 0.0001f || u < 0.0001f) return false;
    right = right * (1.f / r);
    up = up * (1.f / u);
    return true;
}

// Pixels of one world unit at a point (from a unit straight up there).
float PixelsPerUnit(const Projector& project, const Vec3& at) {
    ImVec2 a, b;
    if (!project(at, a) || !project(at + V3(0.f, 0.f, 10.f), b)) return 0.f;
    return std::fabs(a.y - b.y) / 10.f;
}

// A point of the body: a bone it had, a little around it.
Vec3 BodyPoint(const StrikeData& strike, Random& random, float spread) {
    if (strike.boneCount <= 0) {
        return strike.center + V3(random.signed_next() * spread, random.signed_next() * spread,
                                  random.signed_next() * spread);
    }
    const Vec3& bone = strike.bones[RandIndex(random, strike.boneCount)];
    return bone + V3(random.signed_next() * spread, random.signed_next() * spread,
                     random.signed_next() * spread);
}

// Lowest & highest a body reaches.
void BodyHeights(const StrikeData& strike, float& bottom, float& top) {
    bottom = strike.feet.z;
    top = strike.feet.z + 60.f;
    for (int i = 0; i < strike.boneCount; ++i)
        top = std::max(top, strike.bones[i].z + 5.f);
}

// A circle lying on the ground on the screen. False when part of it is behind the camera.
bool GroundCircle(const Projector& project, const Vec3& middle, float radius, ImVec2* out, int count = 32) {
    for (int k = 0; k < count; ++k) {
        const float angle = static_cast<float>(k) / static_cast<float>(count) * 6.2831853f;
        if (!project(middle + V3(std::cos(angle) * radius, std::sin(angle) * radius, 0.f), out[k]))
            return false;
    }
    return true;
}

void SynthBones(StrikeData& strike) {
    if (strike.boneCount > 0) return;
    const Vec3 f = strike.feet;
    auto add = [&](float x, float y, float z) {
        if (strike.boneCount < kMaxBones) strike.bones[strike.boneCount++] = f + V3(x, y, z);
    };
    add(0.f, 0.f, 66.f);
    add(0.f, 0.f, 56.f);
    add(0.f, 0.f, 44.f);
    add(0.f, 0.f, 34.f);
    add(0.f, 0.f, 24.f);
    add(-10.f, 0.f, 50.f);
    add(10.f, 0.f, 50.f);
    add(-16.f, 0.f, 28.f);
    add(16.f, 0.f, 28.f);
    add(-7.f, 0.f, 14.f);
    add(7.f, 0.f, 14.f);
    add(-7.f, 0.f, 2.f);
    add(7.f, 0.f, 2.f);
}

StrikeData MakeStrike(const WorldBody& body, StrikeKind kind, uint32_t seed, float dim) {
    StrikeData s{};
    s.kind = kind;
    s.feet = body.feet;
    s.center = body.center;
    s.seed = seed ? seed : 1u;
    s.dim = dim;
    s.boneCount = ClampInt(body.boneCount, 0, kMaxBones);
    for (int i = 0; i < s.boneCount; ++i) s.bones[i] = body.bones[i];
    SynthBones(s);
    return s;
}

StrikeData MakeStrike(const KillRecord& kr, StrikeKind kind) {
    return MakeStrike(kr.body, kind, kr.seed, kr.dim);
}

// ---------------------------------------------------------------------------
// Reference overlay finishers (Overlays.cpp DrawSingularity ... DrawSupernova)
// ---------------------------------------------------------------------------
void DrawSingularity(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    constexpr float OPEN = 0.25f;
    constexpr float PULL_FROM = 0.2f;
    constexpr float PULL_TIME = 0.95f;
    constexpr float COLLAPSE = 1.55f;
    constexpr float COLLAPSE_TIME = 0.2f;
    constexpr float BURST_TIME = 0.35f;
    constexpr float RADIUS = 26.f;
    constexpr int POINTS = 140;

    auto color = [&](int r, int g, int b, float a) {
        return IM_COL32(r, g, b, static_cast<int>(255.f * std::clamp(a * dim, 0.f, 1.f)));
    };

    ImVec2 center;
    if (!project(strike.center, center)) return;
    ImVec2 up;
    if (!project(strike.center + V3(0.f, 0.f, RADIUS), up)) return;
    const float unit_radius = std::max(2.f, std::fabs(center.y - up.y));

    float open = std::clamp(age / OPEN, 0.f, 1.f);
    open = 1.f - (1.f - open) * (1.f - open) * (1.f - open);
    const float closing = std::clamp((age - COLLAPSE) / COLLAPSE_TIME, 0.f, 1.f);
    const float size = open * (1.f - closing * closing) * (1.f + 0.06f * std::sin(age * 18.f));
    const float radius = unit_radius * size;
    const float spin = age * 5.f;

    Random random{strike.seed ? strike.seed : 1u};

    if (age < COLLAPSE + COLLAPSE_TIME) {
        const float strength = open * (1.f - closing);
        for (int line = 0; line < 16; ++line) {
            const float start_angle = random.next() * 6.2831853f;
            const float speed = 2.f + random.next() * 2.f;
            const float phase = std::fmod(age * speed + random.next(), 1.f);
            ImVec2 pts[11];
            for (int k = 0; k <= 10; ++k) {
                const float t = k / 10.f;
                const float r = unit_radius * (1.1f + (5.f - 1.1f) * (1.f - phase) * (1.f - t));
                const float a = start_angle + spin * 0.6f + t * 1.6f + phase * 2.f;
                pts[k] = center + ImVec2(std::cos(a) * r, std::sin(a) * r * 0.75f);
            }
            d->AddPolyline(pts, 11, color(170, 90, 255, 0.35f * strength * phase), 0, 1.5f);
        }
    }

    if (radius > 0.5f) {
        for (int ring = 6; ring >= 1; --ring)
            d->AddCircleFilled(center, radius * (1.f + ring * 0.35f), color(140, 40, 230, 0.07f), 48);

        for (int arc = 0; arc < 3; ++arc) {
            const float r = radius * (1.25f + arc * 0.22f);
            const float from = spin * (1.f + arc * 0.3f) + arc * 2.1f;
            d->PathClear();
            for (int k = 0; k <= 24; ++k) {
                const float a = from + k / 24.f * 4.2f;
                d->PathLineTo(center + ImVec2(std::cos(a) * r, std::sin(a) * r * 0.45f));
            }
            d->PathStroke(arc == 0 ? color(255, 120, 255, 0.85f) : color(170, 90, 255, 0.6f), 0,
                          std::max(1.5f, radius * 0.12f));
        }

        d->AddCircleFilled(center, radius, color(0, 0, 0, 1.f), 48);
        d->AddCircle(center, radius * 1.04f, color(255, 170, 255, 0.9f), 48, std::max(1.f, radius * 0.06f));
    }

    if (strike.boneCount > 0 && age < COLLAPSE) {
        for (int k = 0; k < POINTS; ++k) {
            const Vec3& bone = strike.bones[RandIndex(random, strike.boneCount)];
            const Vec3 start = bone + V3(random.signed_next() * 5.f, random.signed_next() * 5.f,
                                         random.signed_next() * 5.f);
            const float delay = random.next() * 0.45f;
            const float turn = (random.next() < 0.5f ? -1.f : 1.f) * (2.5f + random.next() * 2.f);

            auto place = [&](float progress) -> Vec3 {
                const float eased = progress * progress;
                const Vec3 offset = start - strike.center;
                const float angle = eased * turn;
                const float c = std::cos(angle), s = std::sin(angle);
                const Vec3 turned = V3(offset.x * c - offset.y * s, offset.x * s + offset.y * c, offset.z);
                return strike.center + turned * (1.f - eased);
            };

            const float progress = std::clamp((age - PULL_FROM - delay) / PULL_TIME, 0.f, 1.f);
            if (progress >= 1.f) continue;
            const float alpha = (1.f - progress) * std::min(1.f, age / 0.1f);

            ImVec2 head, tail;
            if (!project(place(progress), head) || !project(place(std::max(0.f, progress - 0.08f)), tail))
                continue;

            if (progress <= 0.f) {
                d->AddCircleFilled(head, 2.2f, color(230, 200, 255, 0.9f * alpha), 8);
            } else {
                d->AddLine(tail, head, color(200, 110, 255, 0.5f * alpha), 3.5f);
                d->AddLine(tail, head, color(250, 225, 255, alpha), 1.4f);
            }
        }
    }

    const float burst = (age - COLLAPSE - COLLAPSE_TIME) / BURST_TIME;
    if (burst >= 0.f && burst <= 1.f) {
        const float fade = 1.f - burst;
        d->AddCircleFilled(center, unit_radius * (0.4f + 0.8f * burst), color(255, 230, 255, 0.8f * fade * fade), 32);
        d->AddCircle(center, unit_radius * (0.5f + 3.5f * burst), color(220, 120, 255, fade), 48, 2.f + 4.f * fade);
        d->AddCircle(center, unit_radius * (0.3f + 2.2f * burst), color(255, 200, 255, 0.7f * fade), 48, 1.5f);
    }
}

void DrawShatter(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    constexpr float BREAK = 0.18f;
    constexpr float GRAVITY = 520.f;
    constexpr int SHARDS = 90;

    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.6f, 0.f, 1.f);
    const float floor_z = strike.feet.z + 1.f;
    Random random{strike.seed | 1u};

    for (int k = 0; k < SHARDS && strike.boneCount > 0; ++k) {
        const Vec3 base = BodyPoint(strike, random, 4.f);
        Vec3 corners[3];
        for (auto& corner : corners)
            corner = V3(random.signed_next() * 7.f, random.signed_next() * 7.f, random.signed_next() * 7.f);

        Vec3 out = base - strike.center;
        out.z = 0.f;
        const float length = Len(out);
        const Vec3 direction = length > 0.1f ? out * (1.f / length) : V3(random.signed_next(), random.signed_next(), 0.f);
        const float speed = 60.f + random.next() * 150.f;
        const float lift = 40.f + random.next() * 150.f;
        const float spin = random.signed_next() * 12.f;
        const float flip = 4.f + random.next() * 10.f;
        const float phase = random.next() * 6.2831853f;

        const float t = std::max(0.f, age - BREAK);
        Vec3 pos = base + direction * (speed * t) + V3(0.f, 0.f, lift * t - 0.5f * GRAVITY * t * t);
        pos.z = std::max(pos.z, floor_z);

        const float angle = spin * t, c = std::cos(angle), s = std::sin(angle), squash = std::cos(flip * t);
        ImVec2 screen[3];
        bool seen = true;
        for (int i = 0; i < 3; ++i) {
            const Vec3& o = corners[i];
            seen &= project(pos + V3(o.x * c - o.y * s, o.x * s + o.y * c, o.z * squash), screen[i]);
        }
        if (!seen) continue;

        const float glint = std::pow(std::max(0.f, std::sin(age * 9.f + phase)), 10.f);
        d->AddTriangleFilled(screen[0], screen[1], screen[2],
            Shade(150.f + 105.f * glint, 210.f + 45.f * glint, 255.f, (0.35f + 0.55f * glint) * fade, dim));
        d->AddTriangle(screen[0], screen[1], screen[2], Shade(225.f, 245.f, 255.f, 0.9f * fade, dim), 1.2f);
    }

    ImVec2 center;
    const float unit = PixelsPerUnit(project, strike.center);
    const float burst = (age - BREAK) / 0.4f;
    if (unit > 0.f && burst >= 0.f && burst <= 1.f && project(strike.center, center)) {
        const float f = 1.f - burst;
        d->AddCircleFilled(center, unit * (8.f + 30.f * burst), Shade(220.f, 240.f, 255.f, 0.5f * f * f, dim), 32);
        d->AddCircle(center, unit * (10.f + 90.f * burst), Shade(200.f, 235.f, 255.f, f, dim), 48, 1.5f + 3.f * f);
    }
}

void DrawGlitch(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    constexpr int PIXELS = 120;
    constexpr float STEP = 0.05f;
    constexpr float HOLD = 0.25f;

    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.5f, 0.f, 1.f);
    const float unit = PixelsPerUnit(project, strike.center);
    ImVec2 center;
    if (unit <= 0.f || !project(strike.center, center)) return;

    const uint32_t step = static_cast<uint32_t>(age / STEP);
    Random random{strike.seed | 1u};

    for (int k = 0; k < PIXELS && strike.boneCount > 0; ++k) {
        const Vec3 base = BodyPoint(strike, random, 5.f);
        const float delay = random.next() * 0.5f;
        const float rise = 60.f + random.next() * 120.f;

        const float t = std::max(0.f, age - HOLD - delay);
        const float life = 1.f - t / 0.9f;
        if (life <= 0.f) continue;

        Random jitter{(strike.seed ^ (static_cast<uint32_t>(k) * 7919u) ^ (step * 2654435761u)) | 1u};
        const Vec3 pos = base + V3(jitter.signed_next() * (1.5f + t * 25.f),
                                   jitter.signed_next() * (1.5f + t * 25.f),
                                   rise * t * t * 1.5f);
        ImVec2 at;
        if (!project(pos, at)) continue;

        const float half = std::max(1.5f, unit * 2.2f * life);
        const float split = unit * 1.2f + 1.5f;
        const float a = fade * std::min(1.f, life * 1.5f);
        d->AddRectFilled(at - ImVec2(half + split, half), at + ImVec2(half - split, half), Shade(255.f, 40.f, 120.f, 0.55f * a, dim));
        d->AddRectFilled(at - ImVec2(half - split, half), at + ImVec2(half + split, half), Shade(40.f, 230.f, 255.f, 0.55f * a, dim));
        d->AddRectFilled(at - ImVec2(half, half), at + ImVec2(half, half), Shade(240.f, 240.f, 255.f, 0.9f * a, dim));
    }

    if (age < 0.9f) {
        Random bars{(strike.seed ^ (step * 40503u)) | 1u};
        const float strength = 1.f - age / 0.9f;
        for (int i = 0; i < 8; ++i) {
            const float y = center.y + bars.signed_next() * unit * 45.f;
            const float w = unit * 40.f * (0.3f + bars.next() * 1.4f);
            const float x = center.x + bars.signed_next() * unit * 20.f - w * 0.5f;
            const float h = std::max(1.5f, unit * (0.8f + bars.next() * 3.f));
            const bool magenta = bars.next() < 0.5f;
            d->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h),
                magenta ? Shade(255.f, 50.f, 170.f, 0.5f * strength, dim) : Shade(50.f, 240.f, 255.f, 0.5f * strength, dim));
        }
    }
}

// A column of light standing in the world, fading out toward its top.
void DrawBeam(ImDrawList* d, const Projector& project, const Vec3& bottom, float height, float radius, float alpha, float dim) {
    constexpr int SEGMENTS = 32;
    struct Layer { float width, r, g, b, a; };
    constexpr Layer LAYERS[] = {
        { 2.4f, 255.f, 190.f, 70.f, 0.10f },
        { 1.5f, 255.f, 210.f, 110.f, 0.18f },
        { 0.8f, 255.f, 235.f, 170.f, 0.38f },
        { 0.3f, 255.f, 255.f, 240.f, 0.85f },
    };

    Vec3 right;
    Vec3 up;
    if (!CameraAxes(project, right, up)) return;

    ImVec2 points[SEGMENTS + 1];
    float half[SEGMENTS + 1];
    float fade[SEGMENTS + 1];
    bool seen[SEGMENTS + 1];
    for (int i = 0; i <= SEGMENTS; ++i) {
        float along = static_cast<float>(i) / SEGMENTS;
        along *= along;
        const Vec3 at = bottom + V3(0.f, 0.f, height * along);
        ImVec2 side;
        seen[i] = project(at, points[i]) && project(at + right * radius, side);
        half[i] = seen[i] ? std::sqrt((side.x - points[i].x) * (side.x - points[i].x) +
                                      (side.y - points[i].y) * (side.y - points[i].y)) : 0.f;
        fade[i] = std::pow(1.f - along, 0.8f);
    }

    for (const auto& layer : LAYERS) {
        for (int i = 0; i < SEGMENTS; ++i) {
            if (!seen[i] || !seen[i + 1]) continue;
            const ImVec2 a = points[i], b = points[i + 1];
            const float dx = b.x - a.x, dy = b.y - a.y;
            const float span = std::sqrt(dx * dx + dy * dy);
            const ImVec2 across = span > 0.01f ? ImVec2(-dy / span, dx / span) : ImVec2(1.f, 0.f);
            const float wa = std::max(0.6f, half[i] * layer.width);
            const float wb = std::max(0.6f, half[i + 1] * layer.width);
            const float a_alpha = layer.a * alpha * (fade[i] + fade[i + 1]) * 0.5f;
            if (span < std::min(wa, wb) * 0.5f) {
                d->AddCircleFilled(a, wa, Shade(layer.r, layer.g, layer.b, a_alpha * 0.5f, dim), 24);
                continue;
            }
            d->AddQuadFilled(a + across * wa, b + across * wb, b - across * wb, a - across * wa,
                Shade(layer.r, layer.g, layer.b, a_alpha, dim));
        }
    }
}

void DrawAscend(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    constexpr float MAX_HEIGHT = 2500.f;
    constexpr int MOTES = 110;
    constexpr int SPARKS = 24;

    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.7f, 0.f, 1.f);
    const float open = std::clamp(age / 0.3f, 0.f, 1.f);
    const float unit = PixelsPerUnit(project, strike.center);
    if (unit <= 0.f) return;

    // No map collision trace here: the column simply reaches up to MAX_HEIGHT.
    const float height = MAX_HEIGHT;

    DrawBeam(d, project, strike.feet, height, 13.f * open * (1.f + 0.05f * std::sin(age * 20.f)),
             fade * open, dim);

    {
        const float spread = std::clamp(age / 1.2f, 0.f, 1.f);
        const float radius = 20.f + 90.f * spread;
        ImVec2 ring[32];
        if (GroundCircle(project, strike.feet + V3(0.f, 0.f, 2.f), radius, ring)) {
            d->AddPolyline(ring, 32, Shade(255.f, 215.f, 120.f, (1.f - spread) * 0.9f * fade, dim),
                           ImDrawFlags_Closed, 2.f + 3.f * (1.f - spread));
        }
    }

    Random random{strike.seed | 1u};

    for (int k = 0; k < MOTES && strike.boneCount > 0; ++k) {
        const Vec3 base = BodyPoint(strike, random, 4.f);
        const float delay = random.next() * 0.6f;
        const float speed = 30.f + random.next() * 60.f;
        const float phase = random.next() * 6.2831853f;

        const float t = std::max(0.f, age - 0.15f - delay);
        const float life = 1.f - t / 1.6f;
        if (life <= 0.f) continue;
        const Vec3 pos = base + V3(std::sin(age * 3.f + phase) * 6.f * t,
                                   std::cos(age * 2.5f + phase) * 6.f * t,
                                   speed * t + 30.f * t * t);
        ImVec2 at;
        if (!project(pos, at)) continue;
        const float white = 1.f - life;
        const float a = fade * std::min(1.f, life * 2.f);
        d->AddCircleFilled(at, std::max(2.f, unit * 1.6f), Shade(255.f, 200.f, 90.f, 0.35f * a, dim), 10);
        d->AddCircleFilled(at, std::max(1.f, unit * 0.7f),
                           Shade(255.f, 225.f + 30.f * white, 150.f + 105.f * white, a, dim), 8);
    }

    for (int k = 0; k < SPARKS; ++k) {
        const float offset = random.next() * height;
        const float speed = 300.f + random.next() * 300.f;
        const Vec3 pos = strike.feet + V3(random.signed_next() * 10.f, random.signed_next() * 10.f,
                                          std::fmod(offset + age * speed, height));
        ImVec2 at;
        if (!project(pos, at)) continue;
        const float size = std::max(2.f, unit * 2.f);
        const ImU32 color = Shade(255.f, 245.f, 200.f, 0.8f * fade * open, dim);
        d->AddLine(at - ImVec2(size, 0.f), at + ImVec2(size, 0.f), color, 1.2f);
        d->AddLine(at - ImVec2(0.f, size), at + ImVec2(0.f, size), color, 1.2f);
    }
}

void DrawFrost(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    constexpr int CRYSTALS = 140;
    constexpr float FREEZE = 0.35f;
    constexpr float BREAK = 0.95f;
    constexpr float GRAVITY = 480.f;

    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.6f, 0.f, 1.f);
    const float unit = PixelsPerUnit(project, strike.center);
    Vec3 right, up;
    if (unit <= 0.f || strike.boneCount <= 0 || !CameraAxes(project, right, up)) return;

    float bottom, top;
    BodyHeights(strike, bottom, top);
    const float frozen = (top - bottom + 6.f) * std::clamp(age / FREEZE, 0.f, 1.f);
    const float floor_z = strike.feet.z + 1.f;

    ImVec2 middle;
    if (project(strike.center, middle)) {
        for (int ring = 4; ring >= 1; --ring)
            d->AddCircleFilled(middle, unit * (14.f + ring * 8.f),
                               Shade(170.f, 215.f, 255.f, 0.05f * (age < BREAK ? 1.f : fade), dim), 24);
    }

    Random random{strike.seed | 1u};
    for (int k = 0; k < CRYSTALS; ++k) {
        const Vec3 base = BodyPoint(strike, random, 4.f);
        const float size = 2.f + random.next() * 3.f;
        const float spin = random.signed_next() * 8.f;
        const float phase = random.next() * 6.2831853f;
        const Vec3 drift = V3(random.signed_next() * 45.f, random.signed_next() * 45.f, random.next() * 70.f);
        const float late = random.next() * 0.15f;
        if (base.z - bottom > frozen) continue;

        const float t = std::max(0.f, age - BREAK - late);
        Vec3 pos = base + V3(drift.x * t, drift.y * t, drift.z * t - 0.5f * GRAVITY * t * t);
        pos.z = std::max(pos.z, floor_z);

        const float angle = spin * t + phase, c = std::cos(angle), s = std::sin(angle);
        const Vec3 a = right * c + up * s;
        const Vec3 b = up * c - right * s;
        ImVec2 q[4];
        if (!project(pos + b * (size * 1.5f), q[0]) || !project(pos + a * size, q[1]) ||
            !project(pos - b * (size * 1.5f), q[2]) || !project(pos - a * size, q[3]))
            continue;

        const float glint = std::pow(std::max(0.f, std::sin(age * 7.f + phase * 3.f)), 12.f);
        d->AddQuadFilled(q[0], q[1], q[2], q[3],
            Shade(160.f + 95.f * glint, 215.f + 40.f * glint, 255.f, (0.5f + 0.4f * glint) * fade, dim));
        d->AddQuad(q[0], q[1], q[2], q[3], Shade(235.f, 250.f, 255.f, 0.85f * fade, dim), 1.f);
    }

    if (age > BREAK - 0.2f && age < BREAK + 0.1f) {
        Random cracks{(strike.seed ^ 0x51ED27u) | 1u};
        const float a = 1.f - std::fabs(age - BREAK + 0.05f) / 0.15f;
        for (int i = 0; i < 7; ++i) {
            const Vec3 from = BodyPoint(strike, cracks, 2.f);
            const Vec3 to = BodyPoint(strike, cracks, 2.f);
            Vec3 pts[8];
            const int n = Bolt(from, to, 6, 3.f, cracks, pts, 8);
            ImVec2 screen[8];
            bool ok = true;
            for (int k = 0; k < n; ++k) ok &= project(pts[k], screen[k]);
            if (ok) d->AddPolyline(screen, n, Shade(255.f, 255.f, 255.f, a, dim), 0, 1.5f);
        }
    }
}

void DrawSlash(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    constexpr float CUT = 0.12f;
    constexpr int POINTS = 160;
    constexpr float GRAVITY = 300.f;

    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.5f, 0.f, 1.f);
    const float unit = PixelsPerUnit(project, strike.center);
    Vec3 right, up;
    ImVec2 center;
    if (unit <= 0.f || strike.boneCount <= 0 || !CameraAxes(project, right, up) ||
        !project(strike.center, center))
        return;

    Random random{strike.seed | 1u};
    const float angle = -0.55f + random.signed_next() * 0.35f;
    const ImVec2 dir(std::cos(angle), std::sin(angle));
    const ImVec2 perp(-dir.y, dir.x);
    const float reach = unit * 85.f;
    const float after = std::max(0.f, age - CUT);

    const Vec3 along_world = right * dir.x - up * dir.y;
    const Vec3 across_world = right * perp.x - up * perp.y;
    const float floor_z = strike.feet.z + 1.f;
    for (int k = 0; k < POINTS; ++k) {
        const Vec3 base = BodyPoint(strike, random, 4.f);
        ImVec2 start;
        if (!project(base, start)) continue;
        const float side_distance = (start.x - center.x) * perp.x + (start.y - center.y) * perp.y;
        const float side = side_distance >= 0.f ? 1.f : -1.f;
        Vec3 pos = base + across_world * (side * 22.f * after) + along_world * (side * 18.f * after) +
                   V3(0.f, 0.f, -0.5f * GRAVITY * after * after * (side > 0.f ? 1.f : 0.6f));
        pos.z = std::max(pos.z, floor_z);
        ImVec2 at;
        if (!project(pos, at)) continue;
        float near_cut = std::clamp(1.f - std::fabs(side_distance) / (unit * 4.f), 0.f, 1.f);
        near_cut *= after > 0.f ? 1.f : 0.f;
        d->AddCircleFilled(at, std::max(1.5f, unit * 1.5f),
            Shade(205.f + 50.f * near_cut, 210.f - 150.f * near_cut, 220.f - 160.f * near_cut, 0.85f * fade, dim), 8);
    }

    const float wipe = std::clamp(age / CUT, 0.f, 1.f);
    const float line = age < CUT ? 1.f : std::max(0.f, 1.f - after / 0.35f);
    if (line > 0.f) {
        const ImVec2 a = center - dir * (reach * 1.3f);
        const ImVec2 b = a + dir * (reach * 2.6f * wipe);
        d->AddLine(center - dir * 3000.f, center + dir * 3000.f, Shade(255.f, 200.f, 200.f, 0.2f * line, dim), 1.f);
        d->AddLine(a, b, Shade(255.f, 50.f, 60.f, 0.3f * line, dim), std::max(4.f, unit * 6.f));
        d->AddLine(a, b, Shade(255.f, 150.f, 150.f, 0.6f * line, dim), std::max(2.5f, unit * 2.5f));
        d->AddLine(a, b, Shade(255.f, 255.f, 255.f, line, dim), std::max(1.5f, unit * 0.9f));
    }

    if (age >= CUT && age < CUT + 0.08f)
        d->AddRectFilled(ImVec2(0.f, 0.f), ImVec2(static_cast<float>(project.W), static_cast<float>(project.H)),
                         Shade(255.f, 255.f, 255.f, 0.25f * (1.f - (age - CUT) / 0.08f), dim));

    if (after > 0.f && after < 0.6f) {
        for (int i = 0; i < 22; ++i) {
            const ImVec2 from = center + dir * (random.signed_next() * reach * 0.6f);
            const float speed = 200.f + random.next() * 350.f;
            const ImVec2 velocity = perp * (random.signed_next() * speed) + dir * (random.signed_next() * speed * 0.4f);
            const ImVec2 head = from + velocity * after + ImVec2(0.f, 600.f * after * after);
            const float prev = std::max(0.f, after - 0.03f);
            const ImVec2 tail = from + velocity * prev + ImVec2(0.f, 600.f * prev * prev);
            const float a = 1.f - after / 0.6f;
            d->AddLine(tail, head, Shade(255.f, 180.f, 90.f, a, dim), 2.f);
        }
    }
}

void DrawPixels(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project, const Vec3& eye) {
    constexpr float BLOCK = 5.5f;
    constexpr float DROP = 0.12f;
    constexpr float GRAVITY = 600.f;
    constexpr float STEP = 1.f / 60.f;
    constexpr int MAX_BLOCKS = 90;
    static const float PALETTE[5][3] = {
        { 120.f, 85.f, 60.f }, { 95.f, 140.f, 60.f }, { 205.f, 175.f, 125.f }, { 70.f, 95.f, 150.f }, { 150.f, 150.f, 155.f },
    };

    if (strike.boneCount <= 0) return;
    const float total = Duration(strike.kind);
    const float shrink = std::clamp((total - age) / 0.5f, 0.f, 1.f);
    const float floor_z = strike.feet.z;

    Random random{strike.seed | 1u};
    Vec3 cells[MAX_BLOCKS];
    int cellCount = 0;
    for (int k = 0; k < 260 && cellCount < MAX_BLOCKS; ++k) {
        const Vec3 point = BodyPoint(strike, random, 4.f);
        const Vec3 cell = V3(std::round(point.x / BLOCK) * BLOCK,
                             std::round(point.y / BLOCK) * BLOCK,
                             std::round(point.z / BLOCK) * BLOCK);
        bool taken = false;
        for (int c = 0; c < cellCount; ++c)
            taken |= LenSq(cells[c] - cell) < 0.01f;
        if (!taken) cells[cellCount++] = cell;
    }

    struct Block { Vec3 pos; float angle; int color; float distance; };
    Block blocks[MAX_BLOCKS];
    int blockCount = 0;
    const float half = BLOCK * 0.5f * shrink;
    for (int c = 0; c < cellCount; ++c) {
        Vec3 velocity = V3(random.signed_next() * 70.f, random.signed_next() * 70.f, 60.f + random.next() * 130.f);
        const float spin = random.signed_next() * 5.f;
        const int color = ClampInt(static_cast<int>(random.next() * 5.f), 0, 4);
        const float late = random.next() * 0.1f;

        const float t = std::max(0.f, age - DROP - late);
        Vec3 pos = cells[c];
        const int steps = std::min(static_cast<int>(t / STEP), 160);
        for (int s = 0; s < steps; ++s) {
            velocity.z -= GRAVITY * STEP;
            pos = pos + velocity * STEP;
            if (pos.z - half < floor_z) {
                pos.z = floor_z + half;
                velocity.z = -velocity.z * 0.35f;
                velocity.x *= 0.7f;
                velocity.y *= 0.7f;
            }
        }
        blocks[blockCount].pos = pos;
        blocks[blockCount].angle = spin * t;
        blocks[blockCount].color = color;
        blocks[blockCount].distance = LenSq(pos - eye);
        ++blockCount;
    }

    std::sort(blocks, blocks + blockCount, [](const Block& a, const Block& b) { return a.distance > b.distance; });

    static const int FACES[6][4] = { { 1, 3, 7, 5 }, { 0, 4, 6, 2 }, { 2, 6, 7, 3 }, { 0, 1, 5, 4 }, { 4, 5, 7, 6 }, { 0, 2, 3, 1 } };
    static const float LIGHT[6] = { 0.8f, 0.65f, 0.75f, 0.6f, 1.f, 0.45f };
    for (int bi = 0; bi < blockCount; ++bi) {
        const Block& block = blocks[bi];
        const float c = std::cos(block.angle), s = std::sin(block.angle);
        ImVec2 corners[8];
        bool seen = true;
        for (int i = 0; i < 8; ++i) {
            const float x = (i & 1) ? half : -half;
            const float y = (i & 2) ? half : -half;
            const float z = (i & 4) ? half : -half;
            seen &= project(block.pos + V3(x * c - y * s, x * s + y * c, z), corners[i]);
        }
        if (!seen) continue;

        const Vec3 normals[6] = {
            V3(c, s, 0.f), V3(-c, -s, 0.f), V3(-s, c, 0.f), V3(s, -c, 0.f), V3(0.f, 0.f, 1.f), V3(0.f, 0.f, -1.f)
        };
        const Vec3 to_eye = eye - block.pos;
        const float* col = PALETTE[block.color];
        for (int f = 0; f < 6; ++f) {
            if (Dot(normals[f], to_eye) <= 0.f) continue;
            const int* q = FACES[f];
            d->AddQuadFilled(corners[q[0]], corners[q[1]], corners[q[2]], corners[q[3]],
                Shade(col[0] * LIGHT[f], col[1] * LIGHT[f], col[2] * LIGHT[f], 1.f, dim));
            d->AddQuad(corners[q[0]], corners[q[1]], corners[q[2]], corners[q[3]], Shade(0.f, 0.f, 0.f, 0.45f, dim), 1.f);
        }
    }
}

void DrawMeteor(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    constexpr float FALL = 0.55f;
    constexpr float HIGH = 900.f;
    constexpr float FAR_SIDE = 450.f;
    constexpr float GRAVITY = 500.f;
    constexpr int ROCKS = 40;
    constexpr int POINTS = 120;

    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.6f, 0.f, 1.f);
    const float unit = PixelsPerUnit(project, strike.center);
    if (unit <= 0.f || strike.boneCount <= 0) return;

    Random random{strike.seed | 1u};
    const float heading = random.next() * 6.2831853f;
    const Vec3 impact = strike.feet + V3(0.f, 0.f, 6.f);
    const Vec3 sky = impact + V3(std::cos(heading) * FAR_SIDE, std::sin(heading) * FAR_SIDE, HIGH);
    auto at_time = [&](float time) {
        const float t = std::clamp(time / FALL, 0.f, 1.f);
        return sky + (impact - sky) * (t * t);
    };
    const float after = age - FALL;

    if (after < 0.f) {
        ImVec2 tail[15];
        int tailCount = 0;
        for (int k = 0; k <= 14; ++k) {
            ImVec2 at;
            if (!project(at_time(age - k * 0.025f), at)) break;
            tail[tailCount++] = at;
        }
        for (int k = 1; k < tailCount; ++k) {
            const float f = 1.f - static_cast<float>(k) / static_cast<float>(tailCount);
            d->AddLine(tail[k - 1], tail[k], Shade(255.f, 90.f + 120.f * f, 20.f, 0.5f * f, dim),
                       std::max(2.f, unit * 14.f * f));
        }
        ImVec2 head;
        const Vec3 head_world = at_time(age);
        const float head_unit = PixelsPerUnit(project, head_world);
        if (project(head_world, head) && head_unit > 0.f) {
            d->AddCircleFilled(head, head_unit * 22.f, Shade(255.f, 120.f, 30.f, 0.25f, dim), 24);
            d->AddCircleFilled(head, head_unit * 12.f, Shade(255.f, 190.f, 80.f, 0.7f, dim), 24);
            d->AddCircleFilled(head, head_unit * 6.f, Shade(255.f, 250.f, 220.f, 1.f, dim), 16);
        }
    }

    if (after >= 0.f && after < 0.3f)
        d->AddRectFilled(ImVec2(0.f, 0.f), ImVec2(static_cast<float>(project.W), static_cast<float>(project.H)),
                         Shade(255.f, 230.f, 190.f, 0.35f * (1.f - after / 0.3f), dim));

    ImVec2 ring[32];
    if (after >= 0.f) {
        if (GroundCircle(project, strike.feet + V3(0.f, 0.f, 1.f), 38.f, ring))
            d->AddConvexPolyFilled(ring, 32, Shade(20.f, 12.f, 8.f, 0.6f * fade, dim));
        const float wave = std::clamp(after / 0.5f, 0.f, 1.f);
        if (wave < 1.f && GroundCircle(project, strike.feet + V3(0.f, 0.f, 2.f), 15.f + 180.f * wave, ring)) {
            d->AddPolyline(ring, 32, Shade(255.f, 150.f, 60.f, 0.4f * (1.f - wave), dim), ImDrawFlags_Closed,
                           std::max(3.f, unit * 8.f * (1.f - wave)));
            d->AddPolyline(ring, 32, Shade(255.f, 240.f, 200.f, 1.f - wave, dim), ImDrawFlags_Closed, 2.f);
        }
    }

    const float floor_z = strike.feet.z + 1.f;
    for (int k = 0; k < POINTS; ++k) {
        const Vec3 base = BodyPoint(strike, random, 4.f);
        Vec3 out = base - strike.feet;
        out.z = 0.f;
        const float length = std::max(1.f, Len(out));
        const Vec3 velocity = out * ((120.f + random.next() * 200.f) / length) +
                              V3(0.f, 0.f, 80.f + random.next() * 200.f);
        const float t = std::max(0.f, after);
        Vec3 pos = base + velocity * t + V3(0.f, 0.f, -0.5f * GRAVITY * t * t);
        pos.z = std::max(pos.z, floor_z);
        ImVec2 at;
        if (!project(pos, at)) continue;
        const float hot = after >= 0.f ? std::max(0.f, 1.f - t / 1.2f) : 0.f;
        d->AddCircleFilled(at, std::max(1.4f, unit * 1.4f),
            Shade(120.f + 135.f * hot, 120.f + 60.f * hot, 120.f - 90.f * hot, (after < 0.f ? 0.5f : hot) * fade, dim), 8);
    }

    if (after >= 0.f) {
        for (int k = 0; k < ROCKS; ++k) {
            const float angle = random.next() * 6.2831853f;
            const float speed = 100.f + random.next() * 250.f;
            const float lift = 150.f + random.next() * 250.f;
            const float size = 2.f + random.next() * 3.f;
            Vec3 pos = impact + V3(std::cos(angle) * speed * after, std::sin(angle) * speed * after,
                                   lift * after - 0.5f * GRAVITY * after * after);
            pos.z = std::max(pos.z, floor_z);
            ImVec2 at;
            if (!project(pos, at)) continue;
            const float half = std::max(1.5f, PixelsPerUnit(project, pos) * size);
            d->AddRectFilled(at - ImVec2(half, half), at + ImVec2(half, half), Shade(90.f, 65.f, 45.f, fade, dim));
        }
    }
}

void DrawTornado(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    constexpr float TALL = 240.f;
    constexpr int STRANDS = 7;
    constexpr int POINTS = 130;

    const float total = Duration(strike.kind);
    const float grow = std::clamp(age / 0.35f, 0.f, 1.f);
    const float fade = std::clamp((total - age) / 0.6f, 0.f, 1.f);
    const float strength = grow * fade;
    const float unit = PixelsPerUnit(project, strike.center);
    if (unit <= 0.f) return;

    auto radius_at = [](float height) { return 6.f + height * 0.33f; };
    const Vec3 base = strike.feet;

    ImVec2 ring[32];
    for (int r = 3; r >= 1; --r) {
        if (GroundCircle(project, base + V3(0.f, 0.f, 2.f), 25.f * r * grow, ring))
            d->AddConvexPolyFilled(ring, 32, Shade(170.f, 150.f, 120.f, 0.07f * strength, dim));
    }

    Random random{strike.seed | 1u};
    for (int s = 0; s < STRANDS; ++s) {
        const float offset = s / static_cast<float>(STRANDS) * 6.2831853f + random.next();
        ImVec2 points[31];
        int count = 0;
        for (int k = 0; k <= 30; ++k) {
            const float height = TALL * grow * k / 30.f;
            const float angle = offset + height * 0.05f - age * 9.f;
            const float r = radius_at(height) * (1.f + 0.1f * std::sin(age * 7.f + s));
            ImVec2 at;
            if (!project(base + V3(std::cos(angle) * r, std::sin(angle) * r, height), at)) break;
            points[count++] = at;
        }
        if (count > 1) {
            d->AddPolyline(points, count, Shade(200.f, 205.f, 215.f, 0.18f * strength, dim), 0, std::max(3.f, unit * 5.f));
            d->AddPolyline(points, count, Shade(240.f, 245.f, 250.f, 0.45f * strength, dim), 0, std::max(1.f, unit * 1.2f));
        }
    }

    for (int k = 0; k < POINTS && strike.boneCount > 0; ++k) {
        const Vec3 point = BodyPoint(strike, random, 4.f);
        const float delay = random.next() * 0.5f;
        const float turn = 6.f + random.next() * 6.f;
        const float rise = 60.f + random.next() * 90.f;
        const float t = std::max(0.f, age - 0.15f - delay);
        const float height = std::max(0.f, point.z - base.z) + rise * t + 50.f * t * t;
        if (height > TALL * 1.2f) continue;
        const Vec3 offset = point - base;
        const float start_angle = std::atan2(offset.y, offset.x);
        const float start_radius = std::sqrt(offset.x * offset.x + offset.y * offset.y);
        const float pull = std::min(1.f, t * 2.f);
        const float r = start_radius + (radius_at(height) * 0.8f - start_radius) * pull;
        const float angle = start_angle + turn * t;
        ImVec2 at;
        if (!project(base + V3(std::cos(angle) * r, std::sin(angle) * r, height), at)) continue;
        const float a = fade * (1.f - std::max(0.f, height - TALL) / (TALL * 0.2f));
        d->AddCircleFilled(at, std::max(1.4f, unit * 1.4f), Shade(225.f, 225.f, 235.f, 0.85f * a, dim), 8);
    }
}

void DrawTvOff(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    constexpr int POINTS = 170;
    constexpr float SQUASH_FROM = 0.3f, SQUASH = 0.18f;
    constexpr float LINE_FROM = 0.5f, LINE = 0.18f;
    constexpr float DOT_FROM = 0.7f, DOT = 0.4f;

    const float unit = PixelsPerUnit(project, strike.center);
    ImVec2 center;
    if (unit <= 0.f || strike.boneCount <= 0 || !project(strike.center, center)) return;

    const float tall = std::clamp((age - SQUASH_FROM) / SQUASH, 0.f, 1.f);
    const float wide = std::clamp((age - LINE_FROM) / LINE, 0.f, 1.f);
    const float sy = 1.f - tall * tall * 0.985f;
    const float sx = 1.f - wide * wide;
    const float flicker = 0.75f + 0.25f * std::sin(age * 60.f);

    if (age < DOT_FROM) {
        Random random{strike.seed | 1u};
        float min_x = center.x, max_x = center.x;
        for (int k = 0; k < POINTS; ++k) {
            const Vec3 point = BodyPoint(strike, random, 3.f);
            ImVec2 at;
            if (!project(point, at)) continue;
            at = ImVec2(center.x + (at.x - center.x) * sx, center.y + (at.y - center.y) * sy);
            min_x = std::min(min_x, at.x);
            max_x = std::max(max_x, at.x);
            if (tall < 0.9f)
                d->AddCircleFilled(at, std::max(1.4f, unit * 1.4f), Shade(110.f, 230.f, 255.f, 0.8f * flicker, dim), 8);
        }

        if (tall <= 0.f) {
            const float half_h = unit * 40.f;
            for (float y = center.y - half_h; y < center.y + half_h; y += std::max(3.f, unit * 3.f))
                d->AddLine(ImVec2(min_x, y), ImVec2(max_x, y), Shade(150.f, 240.f, 255.f, 0.12f * flicker, dim), 1.f);
        }

        if (tall > 0.5f) {
            const float half_w = std::max(2.f, (max_x - min_x) * 0.5f + unit * 6.f) * sx;
            const float a = (tall - 0.5f) * 2.f;
            d->AddLine(center - ImVec2(half_w, 0.f), center + ImVec2(half_w, 0.f), Shade(150.f, 240.f, 255.f, 0.4f * a, dim), std::max(4.f, unit * 4.f));
            d->AddLine(center - ImVec2(half_w, 0.f), center + ImVec2(half_w, 0.f), Shade(255.f, 255.f, 255.f, a, dim), std::max(1.5f, unit * 1.2f));
        }
    }

    const float dot = (age - DOT_FROM) / DOT;
    if (dot >= -0.05f && dot <= 1.f) {
        const float a = 1.f - std::max(0.f, dot);
        d->AddCircleFilled(center, std::max(3.f, unit * 6.f) * a, Shade(150.f, 240.f, 255.f, 0.35f * a, dim), 16);
        d->AddCircleFilled(center, std::max(1.5f, unit * 2.f) * a, Shade(255.f, 255.f, 255.f, a, dim), 12);
    }
}

void DrawSupernova(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    constexpr float FORM = 0.65f;
    constexpr int POINTS = 140;
    constexpr int RAYS = 28;

    const float total = Duration(strike.kind);
    const float unit = PixelsPerUnit(project, strike.center);
    ImVec2 center;
    if (unit <= 0.f || !project(strike.center, center)) return;

    Random random{strike.seed | 1u};
    const float after = age - FORM;

    if (after < 0.f) {
        const float form = age / FORM;
        for (int k = 0; k < POINTS && strike.boneCount > 0; ++k) {
            const Vec3 point = BodyPoint(strike, random, 4.f);
            const float delay = random.next() * 0.3f;
            const float t = std::clamp((age - delay) / (FORM - delay), 0.f, 1.f);
            const Vec3 pos = point + (strike.center - point) * (t * t);
            ImVec2 at;
            if (project(pos, at))
                d->AddCircleFilled(at, std::max(1.3f, unit * 1.3f), Shade(255.f, 240.f, 200.f, 0.9f * (1.f - t * t), dim), 8);
        }

        const float pulse = 0.85f + 0.15f * std::sin(age * (10.f + 50.f * form));
        const float r = unit * (2.f + 9.f * form) * pulse;
        d->AddCircleFilled(center, r * 3.f, Shade(120.f, 160.f, 255.f, 0.12f * form, dim), 32);
        d->AddCircleFilled(center, r * 1.8f, Shade(200.f, 220.f, 255.f, 0.3f * form, dim), 32);
        d->AddCircleFilled(center, r, Shade(255.f, 255.f, 240.f, 0.95f, dim), 24);
        return;
    }

    const float rest = total - FORM;
    const float t = after / rest;
    const float fade = 1.f - t;

    if (after < 0.3f)
        d->AddRectFilled(ImVec2(0.f, 0.f), ImVec2(static_cast<float>(project.W), static_cast<float>(project.H)),
                         Shade(255.f, 250.f, 240.f, 0.55f * (1.f - after / 0.3f), dim));

    d->AddCircleFilled(center, unit * (30.f + 60.f * t), Shade(150.f, 90.f, 255.f, 0.10f * fade, dim), 40);
    d->AddCircleFilled(center, unit * (15.f + 30.f * t), Shade(255.f, 140.f, 90.f, 0.12f * fade, dim), 40);

    const float colors[3][3] = { { 255.f, 255.f, 255.f }, { 120.f, 180.f, 255.f }, { 255.f, 130.f, 220.f } };
    for (int shell = 0; shell < 3; ++shell) {
        const float s = std::clamp(after / (0.5f + shell * 0.2f), 0.f, 1.f);
        if (s >= 1.f) continue;
        const float r = unit * (8.f + (180.f + shell * 60.f) * (1.f - (1.f - s) * (1.f - s)));
        d->AddCircle(center, r, Shade(colors[shell][0], colors[shell][1], colors[shell][2], 1.f - s, dim), 64,
                     std::max(2.f, unit * 5.f * (1.f - s)));
    }

    const float ray = std::clamp(after / 0.6f, 0.f, 1.f);
    if (ray < 1.f) {
        for (int k = 0; k < RAYS; ++k) {
            const float angle = random.next() * 6.2831853f;
            const float length = unit * (60.f + random.next() * 160.f) * (0.3f + ray);
            const ImVec2 dir(std::cos(angle), std::sin(angle));
            d->AddLine(center + dir * (length * 0.3f), center + dir * length,
                       Shade(255.f, 245.f, 220.f, 0.8f * (1.f - ray), dim), std::max(1.5f, unit * 1.5f));
        }
    }
}

void DrawZeus(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project, const Vec3& eye) {
    constexpr float MAX_HEIGHT = 4000.f;
    constexpr float WHITE_FLASH = 0.12f;
    constexpr float WHITE_ALPHA = 0.45f;
    constexpr float FLICKER = 0.06f;
    constexpr float FLASH_EVERY = 0.38f;

    const float total = Duration(strike.kind);
    const float life = 1.f - age / total;
    if (life <= 0.f) return;

    const Vec3 feet = strike.feet;
    const float height = MAX_HEIGHT;
    const Vec3 top = feet + V3(0.f, 0.f, height);

    // Wallbang approximation: KeepKill captured p.visible=false -> dim 0.55.
    const bool hidden = dim < 0.99f;

    const float since_flash = std::fmod(age, FLASH_EVERY) / FLASH_EVERY;
    const float flash = (1.f - since_flash) * (1.f - since_flash);
    const float alpha = std::clamp(life * 1.5f, 0.f, 1.f) * (0.7f + 0.3f * flash) * (hidden ? 0.55f : 1.f);

    const float distance = std::max(1.f, Len(feet - eye));
    const float scale = std::clamp(600.f / distance, 0.6f, 3.f);

    const float in_flash = std::fmod(age, FLASH_EVERY);
    if (!hidden && in_flash < WHITE_FLASH) {
        const float fade = 1.f - in_flash / WHITE_FLASH;
        const float strength = WHITE_ALPHA * fade * fade * (age < FLASH_EVERY ? 1.f : 0.55f) *
                               std::clamp(scale / 1.5f, 0.4f, 1.f);
        d->AddRectFilled(ImVec2(0.f, 0.f), ImVec2(static_cast<float>(project.W), static_cast<float>(project.H)),
                         IM_COL32(235, 242, 255, static_cast<int>(255 * strength * life)));
    }

    Random random{strike.seed ^ (static_cast<uint32_t>(age / FLICKER) * 2654435761u)};
    if (!random.state) random.state = 1u;

    auto draw = [&](const Vec3* points, int count, float width) {
        if (count <= 0 || count > 96) return;
        ImVec2 screen[96];
        for (int i = 0; i < count; ++i)
            if (!project(points[i], screen[i])) return;
        d->AddPolyline(screen, count, IM_COL32(70, 140, 255, static_cast<int>(55 * alpha)), 0, width * 16.f * scale);
        d->AddPolyline(screen, count, IM_COL32(100, 170, 255, static_cast<int>(110 * alpha)), 0, width * 9.f * scale);
        d->AddPolyline(screen, count, IM_COL32(150, 210, 255, static_cast<int>(200 * alpha)), 0, width * 4.5f * scale);
        d->AddPolyline(screen, count, IM_COL32(245, 250, 255, static_cast<int>(255 * alpha)), 0, width * 2.2f * scale);
    };

    ImVec2 ground;
    if (project(feet, ground)) {
        const float radius = 90.f * scale * (0.8f + 0.5f * flash);
        for (int ring = 5; ring >= 1; --ring)
            d->AddCircleFilled(ground, radius * ring / 5.f, IM_COL32(120, 190, 255, static_cast<int>(40 * alpha)), 32);
    }

    const int pieces = std::clamp(static_cast<int>(height / 30.f), 14, 80);
    Vec3 trunk[96];
    const int trunkCount = Bolt(top, feet, pieces, 34.f, random, trunk, 96);
    draw(trunk, trunkCount, 1.f);

    for (int side = 0; side < 2; ++side) {
        const Vec3 start = top + V3(random.signed_next() * 60.f, random.signed_next() * 60.f,
                                    -random.next() * height * 0.25f);
        const Vec3 end = feet + V3(random.signed_next() * 12.f, random.signed_next() * 12.f, 0.f);
        Vec3 tmp[96];
        const int n = Bolt(start, end, std::max(10, pieces * 3 / 4), 28.f, random, tmp, 96);
        draw(tmp, n, 0.5f);
    }

    for (int branch = 0; branch < 6; ++branch) {
        if (trunkCount < 4) break;
        const int idx = 1 + RandIndex(random, std::max(1, trunkCount - 3));
        const Vec3 from = trunk[std::min(idx, trunkCount - 1)];
        const Vec3 to = from + V3(random.signed_next() * 70.f, random.signed_next() * 70.f,
                                  -30.f - random.next() * 60.f);
        Vec3 tmp[8];
        const int n = Bolt(from, to, 5, 14.f, random, tmp, 8);
        draw(tmp, n, 0.45f);
    }

    for (int arc = 0; arc < 6; ++arc) {
        const float angle = random.next() * 6.2831853f;
        const float reach = 40.f + random.next() * 50.f;
        const Vec3 to = feet + V3(std::cos(angle) * reach, std::sin(angle) * reach, random.next() * 10.f);
        Vec3 tmp[8];
        const int n = Bolt(feet + V3(0.f, 0.f, 4.f), to, 5, 10.f, random, tmp, 8);
        draw(tmp, n, 0.4f);
    }
}

// ---------------------------------------------------------------------------
// Overlay approximations for the reference's four particle effects + No gravity
// ---------------------------------------------------------------------------
void DrawAshes(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.6f, 0.f, 1.f);
    const float unit = PixelsPerUnit(project, strike.center);
    ImVec2 center;
    if (unit <= 0.f || !project(strike.center, center)) return;

    Random random{strike.seed | 1u};

    const float spread = std::clamp(age / total, 0.f, 1.f);
    ImVec2 ring[32];
    if (GroundCircle(project, strike.feet + V3(0.f, 0.f, 2.f), 24.f + 60.f * spread, ring)) {
        d->AddPolyline(ring, 32, Shade(120.f, 115.f, 110.f, 0.35f * (1.f - spread) * fade, dim),
                       ImDrawFlags_Closed, std::max(2.f, unit * 3.f * (1.f - spread)));
    }

    for (int r = 3; r >= 1; --r)
        d->AddCircleFilled(center, unit * (18.f + r * 9.f), Shade(40.f, 36.f, 34.f, 0.10f * fade, dim), 24);

    const float floorZ = strike.feet.z + 1.f;
    for (int k = 0; k < 150; ++k) {
        const Vec3 base = BodyPoint(strike, random, 4.f);
        const float delay = random.next() * 0.45f;
        const float rise = 55.f + random.next() * 130.f;
        const Vec3 drift = V3(random.signed_next() * 26.f, random.signed_next() * 26.f, 0.f);
        const float swirl = random.next() * 6.2831853f;
        const bool ember = random.next() < 0.28f;
        const float size = 1.2f + random.next() * 2.6f;
        const float tint = 0.45f + random.next() * 0.55f;
        const float t = std::max(0.f, age - 0.08f - delay);
        const float life = 1.f - t / (total - 0.1f);
        if (life <= 0.f) continue;

        Vec3 pos = base + drift * t + V3(std::sin(age * 2.2f + swirl) * 8.f * t,
                                         std::cos(age * 1.8f + swirl) * 8.f * t,
                                         rise * t + 22.f * t * t);
        if (pos.z < floorZ) pos.z = floorZ;
        ImVec2 at;
        if (!project(pos, at)) continue;

        const float a = fade * std::min(1.f, life * 1.8f) * std::min(1.f, t * 8.f + 0.15f);
        const float px = std::max(1.2f, unit * size);
        if (ember) {
            const float flick = 0.6f + 0.4f * std::fabs(std::sin(age * 11.f + swirl));
            d->AddCircleFilled(at, px * 1.8f, Shade(255.f, 110.f, 30.f, 0.28f * a * flick, dim), 8);
            d->AddCircleFilled(at, px * 0.8f, Shade(255.f, 210.f, 110.f, 0.9f * a * flick, dim), 8);
        } else {
            const float g = 55.f + 85.f * tint;
            d->AddCircleFilled(at, px, Shade(g, g * 0.95f, g * 0.9f, 0.55f * a * tint, dim), 8);
        }
    }

    // Last glow of the body core.
    const float core = std::max(0.f, 1.f - age / 0.6f);
    if (core > 0.f) {
        d->AddCircleFilled(center, unit * 22.f, Shade(255.f, 120.f, 40.f, 0.12f * core, dim), 24);
        d->AddCircleFilled(center, unit * 10.f, Shade(255.f, 180.f, 90.f, 0.20f * core, dim), 20);
    }
}

void DrawExplosion(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.5f, 0.f, 1.f);
    const float unit = PixelsPerUnit(project, strike.center);
    ImVec2 center;
    if (unit <= 0.f || !project(strike.center, center)) return;

    const float t = std::clamp(age / 0.9f, 0.f, 1.f);
    const float ease = 1.f - (1.f - t) * (1.f - t);

    if (age < 0.12f) {
        d->AddRectFilled(ImVec2(0.f, 0.f), ImVec2(static_cast<float>(project.W), static_cast<float>(project.H)),
                         Shade(255.f, 225.f, 180.f, 0.22f * (1.f - age / 0.12f), dim));
    }

    ImVec2 ring[32];
    if (GroundCircle(project, strike.feet + V3(0.f, 0.f, 1.f), 12.f + 30.f * ease, ring))
        d->AddConvexPolyFilled(ring, 32, Shade(22.f, 16.f, 12.f, 0.40f * fade, dim));

    const float wave = std::clamp(age / 0.7f, 0.f, 1.f);
    if (wave < 1.f && GroundCircle(project, strike.feet + V3(0.f, 0.f, 2.f), 18.f + 170.f * wave, ring)) {
        d->AddPolyline(ring, 32, Shade(255.f, 140.f, 50.f, 0.45f * (1.f - wave), dim), ImDrawFlags_Closed,
                       std::max(3.f, unit * 8.f * (1.f - wave)));
        d->AddPolyline(ring, 32, Shade(255.f, 240.f, 200.f, 1.f - wave, dim), ImDrawFlags_Closed, 2.f);
    }

    Random random{strike.seed | 1u};

    // Rising smoke puffs behind the fireball.
    for (int k = 0; k < 34; ++k) {
        const Vec3 base = BodyPoint(strike, random, 6.f);
        const Vec3 drift = V3(random.signed_next() * 28.f, random.signed_next() * 28.f, 36.f + random.next() * 70.f);
        const float size = 6.f + random.next() * 9.f;
        const float delay = random.next() * 0.2f;
        const float tt = std::max(0.f, age - 0.12f - delay);
        const float life = 1.f - tt / (total - 0.1f);
        if (life <= 0.f) continue;
        Vec3 pos = base + drift * tt;
        pos.z += 24.f * tt * tt;
        ImVec2 at;
        if (!project(pos, at)) continue;
        const float grow = 1.f + tt * 1.3f;
        const float g = 48.f + 55.f * std::min(1.f, tt * 1.5f);
        d->AddCircleFilled(at, std::max(2.f, unit * size * grow), Shade(g, g * 0.95f, g * 0.9f, 0.30f * life * fade, dim), 14);
    }

    // Fireball.
    const float rise = 45.f * ease;
    ImVec2 fire;
    if (project(strike.center + V3(0.f, 0.f, rise), fire)) {
        const float alphaFire = (1.f - t) * (1.f - t);
        d->AddCircleFilled(fire, unit * (26.f + 55.f * ease), Shade(255.f, 90.f, 25.f, 0.20f * alphaFire, dim), 32);
        d->AddCircleFilled(fire, unit * (16.f + 32.f * ease), Shade(255.f, 160.f, 50.f, 0.55f * alphaFire, dim), 28);
        d->AddCircleFilled(fire, unit * (8.f + 14.f * ease), Shade(255.f, 235.f, 180.f, 0.9f * alphaFire, dim), 20);
    }

    // Sparks & debris thrown out, bouncing on the floor.
    const float floorZ = strike.feet.z + 1.f;
    const float st = std::clamp(age / 1.1f, 0.f, 1.f);
    for (int k = 0; k < 60; ++k) {
        const Vec3 base = BodyPoint(strike, random, 5.f);
        const float angle = random.next() * 6.2831853f;
        const float speed = 120.f + random.next() * 280.f;
        const float lift = 80.f + random.next() * 260.f;
        const float size = 1.3f + random.next() * 2.5f;
        Vec3 pos = base + V3(std::cos(angle) * speed * st, std::sin(angle) * speed * st,
                             lift * st - 0.5f * 520.f * st * st);
        pos.z = std::max(pos.z, floorZ);
        ImVec2 at;
        if (!project(pos, at)) continue;
        const float hot = std::max(0.f, 1.f - st);
        d->AddCircleFilled(at, std::max(1.4f, unit * size), Shade(255.f, 90.f + 150.f * hot, 30.f + 140.f * hot, 0.85f * hot * fade, dim), 8);
    }
}

void DrawBlood(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.45f, 0.f, 1.f);
    const float unit = PixelsPerUnit(project, strike.center);
    ImVec2 center;
    if (unit <= 0.f || !project(strike.center, center)) return;

    Random random{strike.seed | 1u};
    const float floorZ = strike.feet.z + 1.f;

    ImVec2 pool[32];
    const float grow = std::clamp(age / 0.8f, 0.f, 1.f);
    if (GroundCircle(project, strike.feet + V3(0.f, 0.f, 1.5f), 12.f + 38.f * grow, pool))
        d->AddConvexPolyFilled(pool, 32, Shade(90.f, 4.f, 10.f, 0.55f * fade, dim));

    const float mist = 1.f - std::clamp(age / 0.9f, 0.f, 1.f);
    const float early = std::clamp(age / 0.25f, 0.f, 1.f);
    for (int r = 3; r >= 1; --r)
        d->AddCircleFilled(center, unit * (14.f + r * 7.f), Shade(120.f, 10.f, 18.f, 0.08f * mist * early, dim), 24);

    for (int k = 0; k < 120; ++k) {
        const Vec3 base = BodyPoint(strike, random, 4.f);
        Vec3 out = base - strike.center;
        out.z = 0.f;
        const float len = Len(out);
        const Vec3 dir = len > 0.5f ? out * (1.f / len) : V3(random.signed_next(), random.signed_next(), 0.f);
        const float speed = 70.f + random.next() * 220.f;
        const float lift = 30.f + random.next() * 180.f;
        const float size = 1.2f + random.next() * 2.2f;
        const float delay = random.next() * 0.06f;
        const float tint = random.next();
        const float tt = std::max(0.f, age - 0.03f - delay);

        auto place = [&](float time) {
            Vec3 pos = base + dir * (speed * time) + V3(0.f, 0.f, lift * time - 0.5f * 600.f * time * time);
            pos.z = std::max(pos.z, floorZ);
            return pos;
        };
        const Vec3 pos = place(tt);
        ImVec2 at;
        if (!project(pos, at)) continue;
        const float a = fade * std::clamp(1.f - tt / 1.25f, 0.f, 1.f);
        if (a <= 0.f) continue;
        if (tt > 0.03f) {
            ImVec2 tail;
            if (project(place(tt - 0.03f), tail))
                d->AddLine(tail, at, Shade(150.f, 8.f, 16.f, 0.55f * a, dim), std::max(1.5f, unit * size * 0.7f));
        }
        if (tint < 0.3f)
            d->AddCircleFilled(at, std::max(1.2f, unit * size), Shade(205.f, 25.f, 35.f, 0.9f * a, dim), 8);
        else
            d->AddCircleFilled(at, std::max(1.2f, unit * size), Shade(130.f + 40.f * tint, 6.f, 14.f, 0.9f * a, dim), 8);
    }

    if (age < 0.2f) {
        const float a = 1.f - age / 0.2f;
        d->AddCircleFilled(center, unit * 18.f, Shade(190.f, 15.f, 25.f, 0.35f * a, dim), 24);
        d->AddCircleFilled(center, unit * 9.f, Shade(235.f, 50.f, 60.f, 0.55f * a, dim), 20);
    }
}

void DrawElectric(ImDrawList* d, const StrikeData& strike, float age, float dim, const Projector& project) {
    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.45f, 0.f, 1.f);
    const float start = std::clamp(age / 0.08f, 0.f, 1.f);
    const float strength = start * fade;
    const float unit = PixelsPerUnit(project, strike.center);
    ImVec2 center;
    if (unit <= 0.f || !project(strike.center, center)) return;

    const float flick = 0.7f + 0.3f * std::sin(age * 47.f);
    for (int ring = 3; ring >= 1; --ring)
        d->AddCircleFilled(center, unit * (14.f + ring * 8.f), Shade(80.f, 160.f, 255.f, 0.08f * strength * flick, dim), 24);

    const uint32_t step = static_cast<uint32_t>(age / 0.045f);
    Random random{(strike.seed ^ (step * 2654435761u)) | 1u};

    for (int i = 0; i < 8; ++i) {
        const Vec3 from = BodyPoint(strike, random, 2.f);
        Vec3 to;
        if (i < 3) {
            to = BodyPoint(strike, random, 2.f);
        } else if (i < 6) {
            to = from + V3(random.signed_next() * 26.f, random.signed_next() * 26.f,
                           random.signed_next() * 22.f - 8.f);
        } else {
            to = strike.feet + V3(random.signed_next() * 30.f, random.signed_next() * 30.f, 1.f);
        }
        Vec3 pts[10];
        const int n = Bolt(from, to, 6, 5.f, random, pts, 10);
        ImVec2 screen[10];
        bool ok = true;
        for (int k = 0; k < n; ++k) ok &= project(pts[k], screen[k]);
        if (!ok) continue;
        d->AddPolyline(screen, n, Shade(70.f, 140.f, 255.f, 0.35f * strength, dim), 0, std::max(3.f, unit * 3.2f));
        d->AddPolyline(screen, n, Shade(140.f, 205.f, 255.f, 0.7f * strength, dim), 0, std::max(1.6f, unit * 1.3f));
        d->AddPolyline(screen, n, Shade(245.f, 250.f, 255.f, 0.95f * strength, dim), 0, std::max(1.f, unit * 0.5f));
    }

    // Sparks cracking off the body.
    for (int i = 0; i < 26; ++i) {
        const Vec3 from = BodyPoint(strike, random, 3.f);
        const Vec3 dir = Normalize(V3(random.signed_next(), random.signed_next(), random.signed_next() * 0.6f + 0.2f));
        const float reach = 8.f + random.next() * 20.f;
        ImVec2 a, b;
        if (!project(from, a)) continue;
        if (!project(from + dir * reach, b)) continue;
        d->AddLine(a, b, Shade(180.f, 230.f, 255.f, 0.75f * strength, dim), std::max(1.f, unit * 0.7f));
    }
}

void DrawNoGravity(ImDrawList* d, const StrikeData& strike, float age, float dim, float gravityCfg, const Projector& project) {
    const float total = Duration(strike.kind);
    const float fade = std::clamp((total - age) / 0.6f, 0.f, 1.f);
    const float open = std::clamp(age / 0.25f, 0.f, 1.f);
    const float unit = PixelsPerUnit(project, strike.center);
    if (unit <= 0.f) return;

    Random random{strike.seed | 1u};
    const float g = std::clamp(gravityCfg, -1.f, 1.f);
    const float liftSpeed = 18.f + 26.f * std::clamp(1.f - g, 0.f, 2.f); // cfg.gravity 0.25 -> ~37.5 u/s
    const float sway = 6.f;

    // Anti-gravity lifting field: rings drifting up from the ground.
    for (int r = 0; r < 3; ++r) {
        const float phase = std::fmod(age * (0.7f + r * 0.2f) + r * 0.33f, 1.f);
        ImVec2 ring[32];
        const float rad = 22.f + 34.f * phase;
        if (GroundCircle(project, strike.feet + V3(0.f, 0.f, 2.f + 16.f * phase), rad, ring)) {
            d->AddPolyline(ring, 32, Shade(120.f, 200.f, 255.f, 0.35f * (1.f - phase) * open * fade, dim),
                           ImDrawFlags_Closed, std::max(1.5f, unit * 2.f * (1.f - phase) + 1.f));
        }
    }

    ImVec2 base;
    if (project(strike.feet + V3(0.f, 0.f, 30.f), base)) {
        for (int r = 3; r >= 1; --r)
            d->AddCircleFilled(base, unit * (12.f + r * 10.f), Shade(120.f, 170.f, 255.f, 0.045f * open * fade, dim), 24);
    }

    for (int k = 0; k < 130 && strike.boneCount > 0; ++k) {
        const Vec3 bp = BodyPoint(strike, random, 4.f);
        const float speedMul = 0.65f + random.next() * 0.55f;
        const float phase = random.next() * 6.2831853f;
        const float delay = random.next() * 0.25f;
        const float t = std::max(0.f, age - delay);
        const bool bright = (k % 5) == 0;
        const Vec3 pos = bp + V3(std::sin(t * 1.4f + phase) * sway, std::cos(t * 1.1f + phase) * sway,
                                 liftSpeed * speedMul * t);
        ImVec2 at;
        if (!project(pos, at)) continue;
        const float a = open * fade * std::clamp(t / 0.15f, 0.f, 1.f);
        if (bright) {
            d->AddCircleFilled(at, std::max(2.f, unit * 2.6f), Shade(140.f, 190.f, 255.f, 0.30f * a, dim), 12);
            d->AddCircleFilled(at, std::max(1.2f, unit * 0.9f), Shade(235.f, 245.f, 255.f, 0.95f * a, dim), 8);
            ImVec2 tail;
            if (project(pos - V3(0.f, 0.f, 5.f + 10.f * std::clamp(age, 0.f, 1.f)), tail))
                d->AddLine(tail, at, Shade(140.f, 200.f, 255.f, 0.35f * a, dim), std::max(1.f, unit * 0.8f));
        } else {
            d->AddCircleFilled(at, std::max(1.2f, unit * 1.25f), Shade(165.f, 205.f, 255.f, 0.55f * a, dim), 8);
        }
    }

    // Sparkles rising off the ground.
    for (int k = 0; k < 22; ++k) {
        const float angle = random.next() * 6.2831853f;
        const float radius = 8.f + random.next() * 28.f;
        const float speed = 18.f + random.next() * 24.f;
        const float offset = random.next() * 80.f;
        const float z = std::fmod(offset + age * speed, 80.f);
        const Vec3 pos = strike.feet + V3(std::cos(angle) * radius, std::sin(angle) * radius, 2.f + z);
        ImVec2 at;
        if (!project(pos, at)) continue;
        const float a = open * fade * std::sin(z / 80.f * 3.14159f);
        d->AddCircleFilled(at, std::max(1.f, unit * 1.1f), Shade(200.f, 230.f, 255.f, 0.8f * a, dim), 6);
    }
}

// ---------------------------------------------------------------------------
// Self auras (Overlays.cpp RenderSelfAura / Draw* Aura)
// ---------------------------------------------------------------------------
void DrawStormAura(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    const float unit = PixelsPerUnit(project, body.center);
    ImVec2 center;
    if (unit <= 0.f || !project(body.center, center)) return;
    for (int ring = 3; ring >= 1; --ring)
        d->AddCircleFilled(center, unit * (14.f + ring * 8.f), Shade(90.f, 160.f, 255.f, 0.04f, 1.f), 24);

    Random random{(static_cast<uint32_t>(time / 0.07f) * 2654435761u) | 1u};
    for (int i = 0; i < 5; ++i) {
        const Vec3 from = BodyPoint(body, random, 2.f);
        const Vec3 to = random.next() < 0.5f ? BodyPoint(body, random, 2.f)
            : from + V3(random.signed_next() * 22.f, random.signed_next() * 22.f, random.signed_next() * 22.f);
        Vec3 pts[8];
        const int n = Bolt(from, to, 6, 4.f, random, pts, 8);
        ImVec2 screen[8];
        bool ok = true;
        for (int k = 0; k < n; ++k) ok &= project(pts[k], screen[k]);
        if (!ok) continue;
        d->AddPolyline(screen, n, Shade(80.f, 150.f, 255.f, 0.3f, 1.f), 0, std::max(3.f, unit * 3.f));
        d->AddPolyline(screen, n, Shade(150.f, 210.f, 255.f, 0.6f, 1.f), 0, std::max(1.5f, unit * 1.2f));
        d->AddPolyline(screen, n, Shade(245.f, 250.f, 255.f, 1.f, 1.f), 0, std::max(1.f, unit * 0.45f));
    }
}

void DrawVoidAura(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    const float unit = PixelsPerUnit(project, body.center);
    if (unit <= 0.f) return;

    auto orb_at = [&](int i, float t) {
        const float angle = t * 2.2f + i * 2.0943951f;
        return body.center + V3(std::cos(angle) * 24.f, std::sin(angle) * 24.f, std::sin(t * 1.5f + i) * 12.f);
    };

    Random random{0x5EEDu};
    for (int k = 0; k < 40; ++k) {
        const float start = random.next() * 6.2831853f;
        const float speed = 1.2f + random.next() * 1.5f;
        const float radius = 12.f + random.next() * 20.f;
        const float height = body.feet.z + 8.f + random.next() * 60.f;
        const float angle = start + time * speed;
        ImVec2 at;
        if (project(V3(body.center.x + std::cos(angle) * radius, body.center.y + std::sin(angle) * radius, height), at))
            d->AddCircleFilled(at, std::max(1.f, unit * 0.8f),
                Shade(200.f, 110.f, 255.f, 0.35f + 0.3f * std::sin(time * 4.f + start), 1.f), 6);
    }

    for (int i = 0; i < 3; ++i) {
        for (int k = 10; k >= 1; --k) {
            ImVec2 at;
            if (project(orb_at(i, time - k * 0.035f), at)) {
                const float f = 1.f - k / 11.f;
                d->AddCircleFilled(at, std::max(1.f, unit * 2.6f * f), Shade(170.f, 70.f, 255.f, 0.25f * f, 1.f), 10);
            }
        }
        ImVec2 at;
        if (!project(orb_at(i, time), at)) continue;
        const float r = std::max(2.f, unit * 3.5f);
        d->AddCircleFilled(at, r * 2.2f, Shade(150.f, 50.f, 240.f, 0.15f, 1.f), 16);
        d->AddCircleFilled(at, r, Shade(0.f, 0.f, 0.f, 1.f, 1.f), 16);
        d->AddCircle(at, r * 1.08f, Shade(255.f, 150.f, 255.f, 0.9f, 1.f), 16, std::max(1.f, r * 0.15f));
    }
}

void DrawHaloAura(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    const float unit = PixelsPerUnit(project, body.center);
    if (unit <= 0.f || body.boneCount <= 0) return;
    Vec3 head = body.bones[0];
    for (int i = 1; i < body.boneCount; ++i)
        if (body.bones[i].z > head.z) head = body.bones[i];

    ImVec2 center;
    if (project(body.center, center)) {
        for (int ring = 3; ring >= 1; --ring)
            d->AddCircleFilled(center, unit * (12.f + ring * 9.f), Shade(255.f, 210.f, 110.f, 0.035f, 1.f), 24);
    }

    ImVec2 ring[32];
    if (GroundCircle(project, head + V3(0.f, 0.f, 9.f + std::sin(time * 2.f) * 1.2f), 7.f, ring)) {
        d->AddPolyline(ring, 32, Shade(255.f, 200.f, 80.f, 0.3f, 1.f), ImDrawFlags_Closed, std::max(3.f, unit * 2.6f));
        d->AddPolyline(ring, 32, Shade(255.f, 245.f, 200.f, 1.f, 1.f), ImDrawFlags_Closed, std::max(1.2f, unit * 0.8f));
    }

    Random random{0xA1A1u};
    for (int k = 0; k < 16; ++k) {
        const float angle = random.next() * 6.2831853f;
        const float radius = 10.f + random.next() * 18.f;
        const float t = std::fmod(time * (0.35f + random.next() * 0.3f) + random.next(), 1.f);
        const Vec3 pos = V3(body.center.x + std::cos(angle) * radius, body.center.y + std::sin(angle) * radius,
                            body.feet.z + 90.f * t);
        ImVec2 at;
        if (!project(pos, at)) continue;
        const float a = std::sin(t * 3.14159f);
        const float size = std::max(2.f, unit * 1.8f);
        const ImU32 color = Shade(255.f, 235.f, 160.f, a, 1.f);
        d->AddLine(at - ImVec2(size, 0.f), at + ImVec2(size, 0.f), color, 1.2f);
        d->AddLine(at - ImVec2(0.f, size), at + ImVec2(0.f, size), color, 1.2f);
    }
}

void DrawFrostAura(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    const float unit = PixelsPerUnit(project, body.center);
    Vec3 right, up;
    if (unit <= 0.f || !CameraAxes(project, right, up)) return;
    float bottom, top;
    BodyHeights(body, bottom, top);

    ImVec2 ring[32];
    for (int r = 2; r >= 1; --r) {
        if (GroundCircle(project, body.feet + V3(0.f, 0.f, 2.f), 16.f * r, ring))
            d->AddConvexPolyFilled(ring, 32, Shade(180.f, 220.f, 255.f, 0.08f, 1.f));
    }

    Random random{0xF205u};
    for (int k = 0; k < 14; ++k) {
        const float angle = random.next() * 6.2831853f + time * 0.8f;
        const float radius = 20.f + random.next() * 8.f;
        const float height = bottom + 10.f + random.next() * std::max(0.f, top - bottom - 10.f);
        const float size = 2.f + random.next() * 1.5f;
        const float spin = time * (1.f + random.next() * 2.f);
        const Vec3 pos = V3(body.center.x + std::cos(angle) * radius, body.center.y + std::sin(angle) * radius,
                            height + std::sin(time * 2.f + k) * 3.f);
        const float c = std::cos(spin), s = std::sin(spin);
        const Vec3 a = right * c + up * s;
        const Vec3 b = up * c - right * s;
        ImVec2 q[4];
        if (!project(pos + b * (size * 1.5f), q[0]) || !project(pos + a * size, q[1]) ||
            !project(pos - b * (size * 1.5f), q[2]) || !project(pos - a * size, q[3]))
            continue;
        d->AddQuadFilled(q[0], q[1], q[2], q[3], Shade(170.f, 220.f, 255.f, 0.6f, 1.f));
        d->AddQuad(q[0], q[1], q[2], q[3], Shade(240.f, 250.f, 255.f, 0.9f, 1.f), 1.f);
    }

    for (int k = 0; k < 22; ++k) {
        const float angle = random.next() * 6.2831853f;
        const float radius = random.next() * 32.f;
        const float fall = std::fmod(time * (18.f + random.next() * 12.f) + random.next() * 100.f, 100.f);
        const Vec3 pos = V3(body.center.x + std::cos(angle) * radius + std::sin(time + k) * 3.f,
                            body.center.y + std::sin(angle) * radius, top + 25.f - fall);
        ImVec2 at;
        if (project(pos, at))
            d->AddCircleFilled(at, std::max(1.f, unit * 0.7f),
                Shade(255.f, 255.f, 255.f, 0.8f * std::min(1.f, (100.f - fall) / 20.f), 1.f), 6);
    }
}

void DrawRingsAura(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    const float unit = PixelsPerUnit(project, body.center);
    if (unit <= 0.f) return;
    const float colors[2][3] = { { 80.f, 230.f, 255.f }, { 255.f, 90.f, 220.f } };
    for (int i = 0; i < 2; ++i) {
        const float tilt = 0.5f + i * 0.35f;
        const float spin = time * (0.9f + i * 0.6f) + i * 1.7f;
        const Vec3 normal = V3(std::sin(tilt) * std::cos(spin), std::sin(tilt) * std::sin(spin), std::cos(tilt));
        Vec3 u = V3(normal.y, -normal.x, 0.f);
        const float length = Len(u);
        u = length > 0.001f ? u * (1.f / length) : V3(1.f, 0.f, 0.f);
        const Vec3 w = V3(normal.y * u.z - normal.z * u.y, normal.z * u.x - normal.x * u.z,
                          normal.x * u.y - normal.y * u.x);

        ImVec2 points[48];
        bool ok = true;
        for (int k = 0; k < 48; ++k) {
            const float a = k / 48.f * 6.2831853f;
            if (!project(body.center + (u * std::cos(a) + w * std::sin(a)) * 30.f, points[k])) {
                ok = false;
                break;
            }
        }
        if (!ok) continue;
        d->AddPolyline(points, 48, Shade(colors[i][0], colors[i][1], colors[i][2], 0.25f, 1.f), ImDrawFlags_Closed, std::max(3.f, unit * 3.f));
        d->AddPolyline(points, 48, Shade(colors[i][0] * 0.5f + 127.f, colors[i][1] * 0.5f + 127.f, colors[i][2] * 0.5f + 127.f, 0.95f, 1.f),
                       ImDrawFlags_Closed, std::max(1.f, unit * 0.8f));

        const float a = time * 3.f + i * 3.14159f;
        ImVec2 bead;
        if (project(body.center + (u * std::cos(a) + w * std::sin(a)) * 30.f, bead))
            d->AddCircleFilled(bead, std::max(2.f, unit * 1.6f), Shade(255.f, 255.f, 255.f, 1.f, 1.f), 10);
    }
}

void DrawFirefliesAura(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    constexpr int FLIES = 18;
    const float unit = PixelsPerUnit(project, body.center);
    if (unit <= 0.f) return;

    Random random{0xF1F1u};
    for (int k = 0; k < FLIES; ++k) {
        const float ax = 0.6f + random.next() * 0.8f, ay = 0.5f + random.next() * 0.8f, az = 0.7f + random.next() * 0.9f;
        const float px = random.next() * 6.28f, py = random.next() * 6.28f, pz = random.next() * 6.28f;
        const float radius = 20.f + random.next() * 18.f;
        const float blink = random.next() * 6.28f;
        auto at_time = [&](float t) {
            return V3(body.center.x + std::sin(t * ax + px) * radius,
                      body.center.y + std::cos(t * ay + py) * radius,
                      body.center.z + std::sin(t * az + pz) * 30.f);
        };
        const float glow = 0.35f + 0.65f * std::pow(0.5f + 0.5f * std::sin(time * 2.5f + blink), 2.f);

        for (int trail = 6; trail >= 1; --trail) {
            ImVec2 at;
            if (project(at_time(time - trail * 0.05f), at))
                d->AddCircleFilled(at, std::max(1.f, unit * 0.6f),
                    Shade(200.f, 255.f, 120.f, 0.15f * glow * (1.f - trail / 7.f), 1.f), 6);
        }
        ImVec2 at;
        if (!project(at_time(time), at)) continue;
        d->AddCircleFilled(at, std::max(3.f, unit * 3.5f), Shade(190.f, 255.f, 90.f, 0.15f * glow, 1.f), 12);
        d->AddCircleFilled(at, std::max(1.2f, unit * 1.1f), Shade(240.f, 255.f, 180.f, glow, 1.f), 8);
    }
}

void DrawSakuraAura(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    constexpr int PETALS = 26;
    constexpr float FALL = 110.f;
    const float unit = PixelsPerUnit(project, body.center);
    Vec3 right, up;
    if (unit <= 0.f || !CameraAxes(project, right, up)) return;
    float bottom, top;
    BodyHeights(body, bottom, top);

    Random random{0x5A4Bu};
    for (int k = 0; k < PETALS; ++k) {
        const float start = random.next() * 6.2831853f;
        const float radius = 16.f + random.next() * 20.f;
        const float speed = 12.f + random.next() * 10.f;
        const float offset = random.next() * FALL;
        const float tumble = 2.f + random.next() * 3.f;
        const float fall = std::fmod(time * speed + offset, FALL);
        const float angle = start + time * 0.7f + fall * 0.02f;
        const Vec3 pos = V3(body.center.x + std::cos(angle) * radius, body.center.y + std::sin(angle) * radius,
                            top + 20.f - fall);
        if (pos.z < bottom) continue;

        const float spin = time * tumble + start;
        const float c = std::cos(spin), s = std::sin(spin);
        const Vec3 a = (right * c + up * s) * 2.6f;
        const Vec3 b = (up * c - right * s) * (1.4f * std::fabs(std::cos(time * tumble * 0.7f + k)) + 0.3f);
        ImVec2 q[4];
        if (!project(pos + a, q[0]) || !project(pos + b, q[1]) || !project(pos - a, q[2]) || !project(pos - b, q[3]))
            continue;
        const float a_fade = std::min(1.f, (FALL - fall) / 15.f) * std::min(1.f, fall / 10.f);
        d->AddQuadFilled(q[0], q[1], q[2], q[3], Shade(255.f, 170.f, 200.f, 0.85f * a_fade, 1.f));
        d->AddQuad(q[0], q[1], q[2], q[3], Shade(255.f, 225.f, 235.f, 0.7f * a_fade, 1.f), 1.f);
    }
}

void DrawBladesAura(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    constexpr int BLADES = 6;
    constexpr float RADIUS = 28.f;
    const float unit = PixelsPerUnit(project, body.center);
    if (unit <= 0.f) return;
    const Vec3 up = V3(0.f, 0.f, 1.f);
    for (int i = 0; i < BLADES; ++i) {
        for (int ghost = 3; ghost >= 0; --ghost) {
            const float angle = (time - ghost * 0.04f) * 1.8f + i * 6.2831853f / BLADES;
            const Vec3 out = V3(std::cos(angle), std::sin(angle), 0.f);
            const Vec3 along = V3(-std::sin(angle), std::cos(angle), 0.f);
            const Vec3 pos = body.center + out * RADIUS + up * (std::sin(time * 2.f + i) * 6.f);
            ImVec2 tip, tail, left, right;
            if (!project(pos + along * 10.f, tip) || !project(pos - along * 7.f, tail) ||
                !project(pos + up * 1.8f, left) || !project(pos - up * 1.8f, right))
                continue;
            const float a = ghost == 0 ? 1.f : 0.25f / ghost;
            d->AddQuadFilled(tip, left, tail, right, Shade(120.f, 220.f, 255.f, 0.45f * a, 1.f));
            if (ghost == 0) {
                d->AddQuad(tip, left, tail, right, Shade(235.f, 250.f, 255.f, 1.f, 1.f), std::max(1.f, unit * 0.5f));
                d->AddLine(tail, tip, Shade(255.f, 255.f, 255.f, 0.9f, 1.f), std::max(1.f, unit * 0.4f));
            }
        }
    }
}

void DrawMatrixAura(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    constexpr int COLUMNS = 16;
    constexpr int LENGTH = 9;
    constexpr float GAP = 7.f;
    constexpr float FALL = 130.f;
    static const char GLYPHS[] = "0123456789ABCDEFGHJKLMNPQRSTUVWXYZ@#$%&*+=<>";
    const float unit = PixelsPerUnit(project, body.center);
    if (unit <= 0.f) return;
    ImFont* font = ImGui::GetFont();
    if (!font) return;
    float bottom, top;
    BodyHeights(body, bottom, top);
    const float size = std::clamp(unit * 6.f, 8.f, 40.f);
    const uint32_t change = static_cast<uint32_t>(time / 0.1f);
    const int glyphCount = static_cast<int>(sizeof(GLYPHS) - 1);

    Random random{0xC0DEu};
    for (int c = 0; c < COLUMNS; ++c) {
        const float angle = random.next() * 6.2831853f;
        const float radius = 20.f + random.next() * 12.f;
        const float speed = 30.f + random.next() * 30.f;
        const float offset = random.next() * FALL;
        const float head_z = top + 30.f - std::fmod(time * speed + offset, FALL);
        for (int k = 0; k < LENGTH; ++k) {
            const float z = head_z + k * GAP;
            if (z < bottom || z > top + 30.f) continue;
            ImVec2 at;
            if (!project(V3(body.center.x + std::cos(angle) * radius, body.center.y + std::sin(angle) * radius, z), at))
                continue;
            Random glyph{((static_cast<uint32_t>(c) * 131u + static_cast<uint32_t>(k) * 7u) ^
                          ((change + static_cast<uint32_t>(c) * 3u) * 2654435761u)) | 1u};
            const int gi = ClampInt(static_cast<int>(glyph.next() * static_cast<float>(glyphCount)), 0, glyphCount - 1);
            char text[2] = { GLYPHS[gi], 0 };
            const float a = 1.f - k / static_cast<float>(LENGTH);
            const ImU32 color = k == 0 ? Shade(220.f, 255.f, 220.f, 1.f, 1.f) : Shade(40.f, 230.f, 90.f, 0.85f * a, 1.f);
            const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
            d->AddText(nullptr, size, at - extent * 0.5f, color, text);
        }
    }
}

void DrawShieldAura(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    constexpr float RADIUS = 42.f;
    constexpr int RINGS = 7, MERIDIANS = 10, STEPS = 36;
    const float unit = PixelsPerUnit(project, body.center);
    if (unit <= 0.f) return;
    const Vec3 middle = V3(body.feet.x, body.feet.y, body.feet.z + 30.f);
    const float wave = std::fmod(time * 0.6f, 1.f) * 2.f - 1.f;
    const float width = std::max(1.f, unit * 0.5f);

    for (int r = 0; r < RINGS; ++r) {
        float level = -0.6f + 1.55f * r / (RINGS - 1);
        level = std::min(level, 0.95f);
        const float ring = std::sqrt(std::max(0.f, 1.f - level * level)) * RADIUS;
        ImVec2 points[STEPS + 1];
        bool ok = true;
        for (int k = 0; k <= STEPS; ++k) {
            const float a = k / static_cast<float>(STEPS) * 6.2831853f;
            if (!project(middle + V3(std::cos(a) * ring, std::sin(a) * ring, level * RADIUS), points[k])) {
                ok = false;
                break;
            }
        }
        if (!ok) continue;
        const float near_wave = std::max(0.f, 1.f - std::fabs(level - wave) * 4.f);
        d->AddPolyline(points, STEPS + 1, Shade(90.f, 200.f, 255.f, 0.18f + 0.6f * near_wave, 1.f), 0, width * (1.f + near_wave));
    }

    for (int m = 0; m < MERIDIANS; ++m) {
        const float around = m * 3.14159265f / MERIDIANS + time * 0.25f;
        ImVec2 points[STEPS + 1];
        int count = 0;
        for (int k = 0; k <= STEPS; ++k) {
            const float a = -0.6435f + (3.14159265f + 2.f * 0.6435f) * k / STEPS;
            const float level = std::sin(a > 1.5708f ? 3.14159265f - a : a);
            const float flat = std::cos(a);
            ImVec2 at;
            if (!project(middle + V3(std::cos(around) * flat * RADIUS, std::sin(around) * flat * RADIUS, level * RADIUS), at))
                break;
            points[count++] = at;
        }
        if (count > 1)
            d->AddPolyline(points, count, Shade(90.f, 200.f, 255.f, 0.15f, 1.f), 0, width);
    }
}

void DrawTrailAura(ImDrawList* d, const State& s, double now, const Projector& project) {
    if (s.trailCount < 2) return;
    ImVec2 last{};
    bool haveLast = false;
    for (int k = 0; k < s.trailCount; ++k) {
        ImVec2 at;
        if (!project(s.trailPoints[k], at)) {
            haveLast = false;
            continue;
        }
        const double age = now - s.trailAt[k];
        const float life = std::clamp(1.f - static_cast<float>(age) / 0.6f, 0.f, 1.f);
        const float unit = PixelsPerUnit(project, s.trailPoints[k]);
        if (haveLast && life > 0.f) {
            const float hue = std::fmod(static_cast<float>(now) * 0.3f + k * 0.02f, 1.f);
            const float r = 127.f + 127.f * std::sin(6.2831853f * hue);
            const float g = 127.f + 127.f * std::sin(6.2831853f * (hue + 0.33f));
            const float b = 127.f + 127.f * std::sin(6.2831853f * (hue + 0.67f));
            d->AddLine(last, at, Shade(r, g, b, 0.3f * life, 1.f), std::max(2.f, unit * 10.f * life));
            d->AddLine(last, at, Shade(r * 0.4f + 153.f, g * 0.4f + 153.f, b * 0.4f + 153.f, 0.9f * life, 1.f),
                       std::max(1.f, unit * 3.f * life));
        }
        last = at;
        haveLast = true;
    }
}

// Approximations for the reference's two particle-only self effects.
void DrawElectricAuraSelf(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    const float unit = PixelsPerUnit(project, body.center);
    ImVec2 center;
    if (unit <= 0.f || !project(body.center, center)) return;
    for (int ring = 2; ring >= 1; --ring)
        d->AddCircleFilled(center, unit * (13.f + ring * 8.f), Shade(110.f, 190.f, 255.f, 0.045f, 1.f), 24);
    const uint32_t step = static_cast<uint32_t>(time / 0.06f);
    Random random{(0xE1ECu ^ (step * 2654435761u)) | 1u};
    for (int i = 0; i < 4; ++i) {
        const Vec3 from = BodyPoint(body, random, 2.f);
        const Vec3 to = (i % 2 == 0) ? BodyPoint(body, random, 2.f)
            : from + V3(random.signed_next() * 20.f, random.signed_next() * 20.f, random.signed_next() * 18.f);
        Vec3 pts[8];
        const int n = Bolt(from, to, 6, 3.5f, random, pts, 8);
        ImVec2 screen[8];
        bool ok = true;
        for (int k = 0; k < n; ++k) ok &= project(pts[k], screen[k]);
        if (!ok) continue;
        d->AddPolyline(screen, n, Shade(80.f, 160.f, 255.f, 0.28f, 1.f), 0, std::max(3.f, unit * 2.8f));
        d->AddPolyline(screen, n, Shade(160.f, 220.f, 255.f, 0.65f, 1.f), 0, std::max(1.5f, unit * 1.1f));
        d->AddPolyline(screen, n, Shade(245.f, 252.f, 255.f, 0.95f, 1.f), 0, std::max(1.f, unit * 0.45f));
    }
}

void DrawAshesAuraSelf(ImDrawList* d, const StrikeData& body, float time, const Projector& project) {
    const float unit = PixelsPerUnit(project, body.center);
    if (unit <= 0.f) return;
    float bottom, top;
    BodyHeights(body, bottom, top);
    Random random{0xA5E5u};
    for (int k = 0; k < 36; ++k) {
        const float angle = random.next() * 6.2831853f;
        const float radius = 10.f + random.next() * 18.f;
        const float speed = 0.35f + random.next() * 0.4f;
        const float offset = random.next();
        const float size = 1.f + random.next() * 1.8f;
        const float t = std::fmod(time * speed + offset, 1.f);
        const Vec3 pos = V3(body.center.x + std::cos(angle + time * 0.3f) * radius,
                            body.center.y + std::sin(angle + time * 0.3f) * radius,
                            bottom + 4.f + (top - bottom + 20.f) * t);
        ImVec2 at;
        if (!project(pos, at)) continue;
        const float a = std::sin(t * 3.14159f);
        const float px = std::max(1.2f, unit * size);
        if ((k % 3) == 0) {
            d->AddCircleFilled(at, px * 1.9f, Shade(255.f, 120.f, 40.f, 0.22f * a, 1.f), 8);
            d->AddCircleFilled(at, px * 0.8f, Shade(255.f, 215.f, 130.f, 0.85f * a, 1.f), 8);
        } else {
            d->AddCircleFilled(at, px, Shade(150.f, 142.f, 132.f, 0.55f * a, 1.f), 8);
        }
    }
}

// ---------------------------------------------------------------------------
// Hitmarkers (Overlays.cpp DrawHitmarker / RenderHitmarkers)
// ---------------------------------------------------------------------------
void DrawHitmarker(ImDrawList* d, const ImVec2& center, float gap, float length, ImU32 color, float alpha) {
    const ImVec2 dirs[] = { { -1.f, -1.f }, { 1.f, -1.f }, { -1.f, 1.f }, { 1.f, 1.f } };
    const float k = 0.7071f;
    for (const auto& dir : dirs) {
        const ImVec2 from(center.x + dir.x * gap * k, center.y + dir.y * gap * k);
        const ImVec2 to(center.x + dir.x * (gap + length) * k, center.y + dir.y * (gap + length) * k);
        d->AddLine(from, to, IM_COL32(0, 0, 0, static_cast<int>(150 * alpha)), 3.5f);
    }
    for (const auto& dir : dirs) {
        const ImVec2 from(center.x + dir.x * gap * k, center.y + dir.y * gap * k);
        const ImVec2 to(center.x + dir.x * (gap + length) * k, center.y + dir.y * (gap + length) * k);
        d->AddLine(from, to, color, 1.6f);
    }
}

void DrawHitMarks(ImDrawList* dl, const State& s, const Projector& project, const Config& cfg, int W, int H) {
    if (!cfg.hitCrosshair && !cfg.hitWorld) return;
    const float duration = std::clamp(cfg.hitDuration, 0.1f, 2.0f);
    const float size = std::clamp(cfg.hitSize, 1.f, 80.f);
    const ImVec2 screenCenter(static_cast<float>(W) * 0.5f, static_cast<float>(H) * 0.5f);
    bool crosshairDrawn = false;

    // Newest first; the crosshair X is drawn only for the newest live mark.
    for (int i = s.hitMarkCount - 1; i >= 0; --i) {
        const HitMark& mark = s.hitMarks[i];
        const float age = static_cast<float>(s.now - mark.at);
        if (age < 0.f || age > duration) continue;
        const float t = std::clamp(age / duration, 0.f, 1.f);
        const float alpha = 1.f - t * t;
        const float* base = mark.kill ? cfg.killColor : cfg.hitColor;
        const ImU32 color = ConfigColor(base, alpha);
        const float pop = 1.f + 0.35f * std::max(0.f, 1.f - t * 6.f);
        const float length = size * pop * (mark.kill ? 1.25f : 1.f);

        if (cfg.hitCrosshair && !crosshairDrawn) {
            crosshairDrawn = true;
            DrawHitmarker(dl, screenCenter, 4.f, length, color, alpha);
        }

        if (cfg.hitWorld && mark.hasBody) {
            bool placed = false;
            ImVec2 at{};
            float best = FLT_MAX;
            for (int b = 0; b < mark.body.boneCount; ++b) {
                ImVec2 sc;
                if (!project(mark.body.bones[b], sc)) continue;
                const float dx = sc.x - screenCenter.x;
                const float dy = sc.y - screenCenter.y;
                const float d2 = dx * dx + dy * dy;
                if (d2 < best) {
                    best = d2;
                    at = sc;
                    placed = true;
                }
            }
            if (!placed) placed = project(mark.body.center, at);
            if (!placed) continue;

            DrawHitmarker(dl, at, 2.f, length * 0.8f, color, alpha);

            if (cfg.hitDamage && mark.damage > 0) {
                const std::string text = std::to_string(mark.damage);
                const ImVec2 ts = ImGui::CalcTextSize(text.c_str());
                const ImVec2 pos(at.x - ts.x * 0.5f, at.y - length - ts.y - 4.f - t * 18.f);
                dl->AddText(ImVec2(pos.x + 1.f, pos.y + 1.f), IM_COL32(0, 0, 0, static_cast<int>(200 * alpha)), text.c_str());
                dl->AddText(pos, color, text.c_str());
            }
        }
    }
}

void DrawSelfAura(ImDrawList* d, State& s, const Projector& project, const Config& cfg) {
    if (!s.localBodyValid) return;
    const int idx = ClampInt(cfg.selfEffectIndex, 0, kSelfEffectCount - 1);
    const float time = static_cast<float>(std::fmod(s.now, 3600.0));
    StrikeData body = MakeStrike(s.localBody, StrikeKind::Ashes, 0x5EEDu, 1.f);
    switch (idx) {
    case static_cast<int>(SelfEffect::Electric):  DrawElectricAuraSelf(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Ashes):     DrawAshesAuraSelf(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Storm):     DrawStormAura(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Void):      DrawVoidAura(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Halo):      DrawHaloAura(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Frost):     DrawFrostAura(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Rings):     DrawRingsAura(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Fireflies): DrawFirefliesAura(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Sakura):    DrawSakuraAura(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Blades):    DrawBladesAura(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Matrix):    DrawMatrixAura(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Shield):    DrawShieldAura(d, body, time, project); break;
    case static_cast<int>(SelfEffect::Trail):     DrawTrailAura(d, s, s.now, project); break;
    default: break;
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Draw
// ---------------------------------------------------------------------------
void Draw(ImDrawList* dl, int W, int H, const Matrix4x4& view, const Config& cfg) {
    if (!dl || W <= 0 || H <= 0) return;
    State& s = S();
    const Projector project{&view, W, H};

    if (cfg.selfEffectEnabled) DrawSelfAura(dl, s, project, cfg);

    if (cfg.killEffectsEnabled) {
        const StrikeKind kind = KindForEffect(ClampInt(cfg.killEffectIndex, 0, kEffectCount - 1));
        const float duration = Duration(kind);
        for (int i = 0; i < s.killCount; ++i) {
            const KillRecord& kr = s.kills[i];
            const float age = static_cast<float>(s.now - kr.at);
            if (age < 0.f || age > duration) continue;
            StrikeData strike = MakeStrike(kr, kind);
            switch (kind) {
            case StrikeKind::Ashes:       DrawAshes(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Explosion:   DrawExplosion(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Blood:       DrawBlood(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Electric:    DrawElectric(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Zeus:        DrawZeus(dl, strike, age, strike.dim, project, s.localEye); break;
            case StrikeKind::Singularity: DrawSingularity(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Shatter:     DrawShatter(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Glitch:      DrawGlitch(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Ascend:      DrawAscend(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Frost:       DrawFrost(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Slash:       DrawSlash(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Pixels:      DrawPixels(dl, strike, age, strike.dim, project, s.localEye); break;
            case StrikeKind::Meteor:      DrawMeteor(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Tornado:     DrawTornado(dl, strike, age, strike.dim, project); break;
            case StrikeKind::TvOff:       DrawTvOff(dl, strike, age, strike.dim, project); break;
            case StrikeKind::Supernova:   DrawSupernova(dl, strike, age, strike.dim, project); break;
            case StrikeKind::NoGravity:   DrawNoGravity(dl, strike, age, strike.dim, cfg.gravity, project); break;
            default: break;
            }
        }
    }

    DrawHitMarks(dl, s, project, cfg, W, H);
}

} // namespace KillFx
} // namespace Silenzio
