// Silenzio - Gui/OverlayWidgets.cpp : velocity graph + overlay radar.
// Self-contained: only reads game memory through GameState helpers and draws
// with a raw ImDrawList (no ImGui windows, no shared-file dependencies).

#include "Silenzio/Gui/OverlayWidgets.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include <imgui.h>

#include "Silenzio/ESP/ESP.h"
#include "Silenzio/Misc/GameState.h"

namespace Silenzio {
namespace OverlayWidgets {
namespace {

constexpr int kDragNone     = -1;
constexpr int kDragVelocity = 0;
constexpr int kDragRadar    = 1;

// Neutral HUD card palette (matches the project's HUD cards).
constexpr ImU32 kCardBg     = IM_COL32(12, 16, 17, 214);
constexpr ImU32 kCardBorder = IM_COL32(237, 242, 241, 30);
constexpr ImU32 kCardShadow = IM_COL32(0, 0, 0, 48);
constexpr ImU32 kText       = IM_COL32(237, 242, 241, 245);
constexpr ImU32 kTextDim    = IM_COL32(160, 176, 173, 210);
constexpr ImU32 kGrid       = IM_COL32(237, 242, 241, 16);
constexpr ImU32 kAxis       = IM_COL32(237, 242, 241, 38);
constexpr ImU32 kHandle     = IM_COL32(240, 242, 246, 165);
constexpr ImU32 kDotRim     = IM_COL32(0, 0, 0, 175);

struct RadarDot {
    float dx = 0.f;   // world delta from the local player (X)
    float dy = 0.f;   // world delta from the local player (Y)
    bool  enemy = true;
    int   team = 0;
    int   health = 0;
};

struct State {
    // ---- velocity graph ----
    std::vector<float> vel;        // ring buffer, oldest sample at velHead
    size_t velHead    = 0;
    float  velAccum   = 0.f;
    float  speed      = 0.f;       // floored horizontal speed (units/s)
    int    cfgRate    = 0;
    float  cfgLength  = 0.f;
    uintptr_t lastPawn = 0;
    bool   localAlive = false;

    // ---- radar ----
    std::vector<RadarDot> dots;
    float rightX = 1.f, rightY = 0.f; // view right vector in world XY
    float fwdX   = 0.f, fwdY   = 1.f; // view forward = (-rightY, rightX)
    int   localTeam = 0;
};

State& S() {
    static State s;
    return s;
}

ImU32 Col(const float c[4], float mul = 1.f) {
    auto ch = [](float v) -> int {
        if (!std::isfinite(v)) v = 0.f;
        return static_cast<int>(std::lround(std::clamp(v, 0.f, 1.f) * 255.f));
    };
    return IM_COL32(ch(c[0]), ch(c[1]), ch(c[2]), ch(c[3] * mul));
}

ImU32 WithAlpha(ImU32 col, float mul) {
    const float cur = static_cast<float>((col >> IM_COL32_A_SHIFT) & 0xFF);
    if (!std::isfinite(mul)) mul = 1.f;
    const int na = static_cast<int>(std::lround(std::clamp(cur * mul, 0.f, 255.f)));
    return (col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(na) << IM_COL32_A_SHIFT);
}

float Fin(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

// (Re)allocates the ring buffer when the sample settings changed.
void EnsureBuffer(const Config& cfg) {
    State& st = S();
    const int rate = std::clamp(cfg.velocitySampleRate, 5, 120);
    float len = Fin(cfg.velocitySampleLength, 5.f);
    len = std::clamp(len, 1.f, 30.f);
    if (rate == st.cfgRate && std::fabs(len - st.cfgLength) <= 1e-4f && !st.vel.empty())
        return;
    const long want = std::lround(static_cast<double>(rate) * static_cast<double>(len));
    const size_t n = static_cast<size_t>(std::clamp(want, 8L, 3600L));
    st.vel.assign(n, 0.f);
    st.velHead = 0;
    st.velAccum = 0.f;
    st.cfgRate = rate;
    st.cfgLength = len;
}

// ---------------------------------------------------------------------------
// Card chrome + dragging
// ---------------------------------------------------------------------------

void DrawCardBack(ImDrawList* dl, float x, float y, float w, float h,
                  bool menuOpen, bool hot, bool dragging, ImU32 accent) {
    const float rounding = 10.f;
    const ImVec2 mn(x, y), mx(x + w, y + h);
    dl->AddRectFilled(ImVec2(mn.x, mn.y + 2.f), ImVec2(mx.x, mx.y + 4.f), kCardShadow, rounding);
    dl->AddRectFilled(mn, mx, kCardBg, rounding);
    dl->AddRect(mn, mx, kCardBorder, rounding, 1.f);
    if (!menuOpen) return;
    const bool active = hot || dragging;
    const ImU32 frame = active ? accent : WithAlpha(accent, 0.45f);
    dl->AddRect(mn, mx, frame, rounding, active ? 1.8f : 1.1f);
    // Corner handles, same affordance as the draggable HUD cards.
    const float hr = 2.3f;
    dl->AddCircleFilled(ImVec2(mn.x, mn.y), hr, kHandle, 10);
    dl->AddCircleFilled(ImVec2(mx.x, mn.y), hr, kHandle, 10);
    dl->AddCircleFilled(ImVec2(mn.x, mx.y), hr, kHandle, 10);
    dl->AddCircleFilled(ImVec2(mx.x, mx.y), hr, kHandle, 10);
}

struct Pointer {
    ImVec2 pos = ImVec2(-FLT_MAX, -FLT_MAX);
    bool down = false;
    bool clicked = false;
    bool menuOpen = false;
    bool inMenu = false;
};

bool InRect(const ImVec2& p, float x, float y, float w, float h) {
    return p.x >= x && p.y >= y && p.x <= x + w && p.y <= y + h;
}

// Starts / continues / ends a drag for widget `id`. posX/posY are clamped
// screen coordinates; when dragged they are updated and `moved` is set.
// Returns true when the widget is hovered or currently dragged (for highlight).
bool HandleDrag(int id, float& posX, float& posY, float w, float h, int W, int H,
                const Pointer& ptr, DragState& drag, bool& moved) {
    moved = false;
    if (!ptr.menuOpen) {
        if (drag.active == id) drag.active = kDragNone;
        return false;
    }
    const bool hovered = !ptr.inMenu && InRect(ptr.pos, posX, posY, w, h);
    if (hovered && drag.active == kDragNone && ptr.clicked) {
        drag.active = id;
        drag.offX = ptr.pos.x - posX;
        drag.offY = ptr.pos.y - posY;
    }
    if (drag.active == id) {
        if (ptr.down) {
            const float maxX = std::max(0.f, static_cast<float>(W) - w);
            const float maxY = std::max(0.f, static_cast<float>(H) - h);
            const float nx = std::clamp(ptr.pos.x - drag.offX, 0.f, maxX);
            const float ny = std::clamp(ptr.pos.y - drag.offY, 0.f, maxY);
            if (nx != posX || ny != posY) {
                posX = nx;
                posY = ny;
                moved = true;
            }
        } else {
            drag.active = kDragNone;
        }
    }
    return hovered || drag.active == id;
}

// ---------------------------------------------------------------------------
// Velocity graph
// ---------------------------------------------------------------------------

void DrawVelocityCard(ImDrawList* dl, const Config& cfg, const State& st,
                      float x, float y, float w, float h,
                      bool menuOpen, bool hot, bool dragging) {
    DrawCardBack(dl, x, y, w, h, menuOpen, hot, dragging, Col(cfg.accentColor));

    const ImU32 lineCol = Col(cfg.velocityColor);
    const ImU32 fillCol = Col(cfg.velocityFillColor);
    const ImU32 textCol = Col(cfg.velocityTextColor);

    const float padX = 10.f;
    const float lineH = ImGui::GetTextLineHeight();
    const float headerY = y + 6.f;

    dl->AddText(ImVec2(x + padX, headerY), kTextDim, "Velocity");

    const int speedInt = static_cast<int>(std::lround(std::max(0.f, st.speed)));
    char valueBuf[48];
    std::snprintf(valueBuf, sizeof(valueBuf), "%d u/s", speedInt);
    const ImVec2 valueSize = ImGui::CalcTextSize(valueBuf);
    dl->AddText(ImVec2(x + w - padX - valueSize.x, headerY), textCol, valueBuf);

    const float left   = x + padX;
    const float right  = x + w - padX;
    const float top    = headerY + lineH + 5.f;
    const float lblY   = y + h - lineH - 3.f;
    const float bottom = lblY - 3.f;
    if (right - left < 12.f || bottom - top < 8.f) return;

    // Grid: 3 horizontal levels, 4 vertical time divisions.
    for (int g = 1; g <= 3; ++g) {
        const float gy = bottom - (bottom - top) * (static_cast<float>(g) / 3.f);
        dl->AddLine(ImVec2(left, gy), ImVec2(right, gy), kGrid, 1.f);
    }
    for (int g = 1; g <= 3; ++g) {
        const float gx = left + (right - left) * (static_cast<float>(g) / 4.f);
        dl->AddLine(ImVec2(gx, top), ImVec2(gx, bottom), kGrid, 1.f);
    }
    dl->AddLine(ImVec2(left, bottom), ImVec2(right, bottom), kAxis, 1.f);

    const size_t n = st.vel.size();
    if (n >= 2) {
        float maxV = 1.f;
        for (size_t i = 0; i < n; ++i)
            maxV = std::max(maxV, st.vel[i]);
        const float invMax = 1.f / maxV;

        static std::vector<ImVec2> pts;
        pts.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(n - 1);
            const float v = std::max(0.f, st.vel[(i + st.velHead) % n]);
            const float norm = std::clamp(v * invMax, 0.f, 1.f);
            pts[i] = ImVec2(left + t * (right - left), bottom - norm * (bottom - top));
        }

        // Area fill under the curve, one trapezoid per segment.
        for (size_t i = 0; i + 1 < n; ++i) {
            const ImVec2& a = pts[i];
            const ImVec2& b = pts[i + 1];
            if (a.y >= bottom - 0.01f && b.y >= bottom - 0.01f) continue;
            dl->AddQuadFilled(ImVec2(a.x, bottom), a, b, ImVec2(b.x, bottom), fillCol);
        }

        dl->AddPolyline(pts.data(), static_cast<int>(n), lineCol, 1.7f, ImDrawFlags_None);

        // Newest sample marker (right edge of the plot).
        const ImVec2 head = pts[n - 1];
        dl->AddCircleFilled(head, 5.5f, WithAlpha(lineCol, 0.22f), 16);
        dl->AddCircleFilled(head, 2.6f, lineCol, 12);
    }

    // Time labels: "-5.0s" bottom-left, "now" bottom-right.
    const float span = (st.cfgLength > 0.f) ? st.cfgLength : Fin(cfg.velocitySampleLength, 5.f);
    char spanBuf[32];
    std::snprintf(spanBuf, sizeof(spanBuf), "-%.1fs", std::clamp(span, 1.f, 30.f));
    dl->AddText(ImVec2(left, lblY), kTextDim, spanBuf);

    const char* nowLbl = "now";
    const ImVec2 nowSize = ImGui::CalcTextSize(nowLbl);
    dl->AddText(ImVec2(right - nowSize.x, lblY), kTextDim, nowLbl);
}

// ---------------------------------------------------------------------------
// Overlay radar
// ---------------------------------------------------------------------------

void DrawRadarCard(ImDrawList* dl, const Config& cfg, const State& st,
                   float x, float y, float w, float h,
                   bool menuOpen, bool hot, bool dragging) {
    DrawCardBack(dl, x, y, w, h, menuOpen, hot, dragging, Col(cfg.accentColor));

    const float padX = 10.f;
    const float lineH = ImGui::GetTextLineHeight();
    const float headerY = y + 6.f;

    dl->AddText(ImVec2(x + padX, headerY), kTextDim, "Radar");

    float range = Fin(cfg.radarRange, 2000.f);
    range = std::clamp(range, 100.f, 20000.f);
    char rangeBuf[32];
    if (range >= 1000.f)
        std::snprintf(rangeBuf, sizeof(rangeBuf), "%.1fk", range / 1000.f);
    else
        std::snprintf(rangeBuf, sizeof(rangeBuf), "%.0f", range);
    const ImVec2 rangeSize = ImGui::CalcTextSize(rangeBuf);
    dl->AddText(ImVec2(x + w - padX - rangeSize.x, headerY), kTextDim, rangeBuf);

    const float top = headerY + lineH + 4.f;
    const float areaH = (y + h - 4.f) - top;
    const float areaW = w - 2.f * padX;
    const float radius = std::min(areaW * 0.5f, areaH * 0.5f);
    if (radius < 8.f) return;
    const float cx = x + w * 0.5f;
    const float cy = top + areaH * 0.5f;
    const ImVec2 center(cx, cy);

    // Dial: soft plate, outer ring, range rings, crosshair.
    dl->AddCircleFilled(center, radius, IM_COL32(0, 0, 0, 28), 64);
    dl->AddCircle(center, radius, IM_COL32(237, 242, 241, 42), 64, 1.1f);
    dl->AddCircle(center, radius * 0.6667f, IM_COL32(237, 242, 241, 18), 48, 1.f);
    dl->AddCircle(center, radius * 0.3333f, IM_COL32(237, 242, 241, 18), 36, 1.f);
    dl->AddLine(ImVec2(cx - radius, cy), ImVec2(cx + radius, cy), IM_COL32(237, 242, 241, 18), 1.f);
    dl->AddLine(ImVec2(cx, cy - radius), ImVec2(cx, cy + radius), IM_COL32(237, 242, 241, 18), 1.f);

    const bool rotated = !cfg.radarNoRotate;
    const float usable = radius - 5.f; // keep dot edges inside the outer ring

    // Player dots.
    for (const RadarDot& d : st.dots) {
        if (!d.enemy && !cfg.radarShowTeam) continue;
        float dx = d.dx, dy = d.dy;
        float dist = std::sqrt(dx * dx + dy * dy);
        if (!std::isfinite(dist)) continue;

        bool clamped = false;
        if (dist > range) {
            const float k = range / dist;
            dx *= k;
            dy *= k;
            dist = range;
            clamped = true;
        }
        const float nx = dx / range;
        const float ny = dy / range;
        float rx = nx, ry = ny;
        if (rotated) {
            rx = nx * st.rightX + ny * st.rightY;
            ry = nx * st.fwdX + ny * st.fwdY;
        }
        ImVec2 pt(cx + rx * usable, cy - ry * usable);

        // Safety: keep the dot inside the dial even with a bad basis.
        const float ox = pt.x - cx, oy = pt.y - cy;
        const float od = std::sqrt(ox * ox + oy * oy);
        if (od > usable && od > 1e-3f) {
            pt.x = cx + ox * (usable / od);
            pt.y = cy + oy * (usable / od);
            clamped = true;
        }

        const ImU32 base = d.enemy ? Col(cfg.radarEnemyColor) : Col(cfg.radarTeamColor);
        const float r = d.enemy ? 4.f : 3.4f;
        if (clamped) {
            // Out of range: pinned to the rim, dimmed and drawn as a ringed dot.
            dl->AddCircleFilled(pt, r - 0.6f, WithAlpha(base, 0.55f), 14);
            dl->AddCircle(pt, r - 0.6f, WithAlpha(base, 0.85f), 14, 1.2f);
        } else {
            dl->AddCircleFilled(pt, r + 3.2f, WithAlpha(base, 0.13f), 16); // soft halo
            dl->AddCircleFilled(pt, r, base, 16);
            dl->AddCircle(pt, r, kDotRim, 16, 1.2f);
        }
    }

    // Self marker: blue arrow pointing where the camera looks + centre dot.
    if (st.localAlive) {
        const ImU32 selfCol = Col(cfg.radarSelfColor);
        float dirX = rotated ? 0.f : st.fwdX;
        float dirY = rotated ? -1.f : -st.fwdY;
        float dl2 = std::sqrt(dirX * dirX + dirY * dirY);
        if (!std::isfinite(dl2) || dl2 < 1e-4f) { dirX = 0.f; dirY = -1.f; dl2 = 1.f; }
        dirX /= dl2;
        dirY /= dl2;
        const float perpX = -dirY, perpY = dirX;

        const float tipLen = std::clamp(radius * 0.14f, 7.f, 12.f);
        const float back   = tipLen * 0.45f;
        const float halfW  = tipLen * 0.55f;

        const ImVec2 tip(cx + dirX * tipLen, cy + dirY * tipLen);
        const ImVec2 bl(cx - dirX * back + perpX * halfW, cy - dirY * back + perpY * halfW);
        const ImVec2 br(cx - dirX * back - perpX * halfW, cy - dirY * back - perpY * halfW);
        dl->AddTriangleFilled(tip, bl, br, selfCol);
        dl->AddTriangle(tip, bl, br, IM_COL32(0, 0, 0, 165), 1.2f);
        dl->AddCircleFilled(center, 2.4f, IM_COL32(255, 255, 255, 225), 10);
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

void Reset() {
    State& st = S();
    st.vel.clear();
    st.velHead = 0;
    st.velAccum = 0.f;
    st.speed = 0.f;
    st.cfgRate = 0;
    st.cfgLength = 0.f;
    st.lastPawn = 0;
    st.localAlive = false;

    st.dots.clear();
    st.rightX = 1.f; st.rightY = 0.f;
    st.fwdX = 0.f;   st.fwdY = 1.f;
    st.localTeam = 0;
}

void Update(float dt,
            const Memory::Process& proc,
            uintptr_t clientBase,
            uintptr_t entityList,
            uintptr_t localPawn,
            const Offsets& offs,
            const EspSystem& esp,
            const Config& cfg) {
    State& st = S();
    const bool attached = proc.IsAttached();
    if (!GameState::PlausiblePtr(localPawn)) localPawn = 0;

    // New pawn (respawn / reconnect): start the graph from a clean baseline.
    if (localPawn != st.lastPawn) {
        std::fill(st.vel.begin(), st.vel.end(), 0.f);
        st.velHead = 0;
        st.velAccum = 0.f;
        st.speed = 0.f;
        st.lastPawn = localPawn;
    }

    // ---- local alive ----
    bool alive = false;
    if (attached && localPawn) {
        int health = 0;
        if (GameState::ReadChecked(proc, localPawn + bo::m_iHealth, health) && health > 0)
            alive = true;
    }
    st.localAlive = alive;

    // ---- local horizontal speed ----
    float speed = 0.f;
    if (attached && localPawn && alive) {
        Vec3 v{};
        if (GameState::ReadChecked(proc, localPawn + bo::m_vecVelocity, v)) {
            const float m2 = v.x * v.x + v.y * v.y;
            if (std::isfinite(m2) && m2 < 5000.f * 5000.f)
                speed = std::floor(std::sqrt(m2));
        }
    }
    st.speed = speed;

    // ---- velocity ring buffer (fixed-rate resampling) ----
    if (cfg.velocityEnabled) {
        EnsureBuffer(cfg);
        if (alive && !st.vel.empty() && st.cfgRate > 0) {
            const float interval = 1.f / static_cast<float>(st.cfgRate);
            const float dtc = Fin(dt, 0.f);
            st.velAccum += std::clamp(dtc, 0.f, 0.25f);
            // Recovery after a long frame: never replay a huge backlog.
            if (st.velAccum > interval * 12.f) st.velAccum = interval;
            int guard = 0;
            while (st.velAccum >= interval && guard < 16) {
                st.velAccum -= interval;
                st.vel[st.velHead] = speed;
                st.velHead = (st.velHead + 1) % st.vel.size();
                ++guard;
            }
        } else {
            st.velAccum = 0.f;
        }
    }

    // ---- radar cache (all alive players, both teams) ----
    st.dots.clear();
    if (cfg.radarEnabled) {
        // View right vector in world XY. Forward is its 90-degree rotation, the
        // same convention the reference radar uses (matrix[0][0], matrix[0][1]).
        const Matrix4x4& vm = esp.ViewMatrix();
        float rightX = vm.m[0][0], rightY = vm.m[0][1];
        float rl = std::sqrt(rightX * rightX + rightY * rightY);
        if (!std::isfinite(rl) || rl < 0.001f) { rightX = 1.f; rightY = 0.f; rl = 1.f; }
        rightX /= rl;
        rightY /= rl;
        st.rightX = rightX;
        st.rightY = rightY;
        st.fwdX = -rightY;
        st.fwdY = rightX;

        if (attached && entityList == 0 && clientBase)
            entityList = GameState::ReadEntityList(proc, clientBase, offs.dwEntityList);

        if (alive && GameState::PlausiblePtr(entityList)) {
            int localTeam = esp.LocalTeam();
            if (localTeam != 2 && localTeam != 3) {
                uint8_t tb = 0;
                if (GameState::ReadChecked(proc, localPawn + bo::m_iTeamNum, tb) && tb >= 2 && tb <= 3)
                    localTeam = static_cast<int>(tb);
            }
            st.localTeam = localTeam;
            const bool teamKnown = (localTeam == 2 || localTeam == 3);

            Vec3 lo = esp.LocalOrigin();
            if (!(std::isfinite(lo.x) && std::isfinite(lo.y) &&
                  std::fabs(lo.x) < 16000.f && std::fabs(lo.y) < 16000.f))
                lo = {};

            for (int i = 1; i < 64; ++i) {
                const uintptr_t controller = GameState::EntityByIndex(proc, entityList, static_cast<uint32_t>(i));
                if (!controller) continue;

                uint32_t handle = 0;
                if (!proc.Read(controller + bo::m_hPlayerPawn, handle)) continue;
                if (!handle || handle == 0xFFFFFFFFu) continue;

                const uintptr_t pawn = GameState::ResolveHandle(proc, entityList, handle);
                if (!pawn || pawn == localPawn) continue;

                uint8_t life = 0xFF;
                if (!GameState::ReadChecked(proc, pawn + bo::m_lifeState, life) || life != 0) continue;

                int health = 0;
                if (!GameState::ReadChecked(proc, pawn + bo::m_iHealth, health) ||
                    health <= 0 || health > 100)
                    continue;

                uint8_t tb = 0;
                if (!GameState::ReadChecked(proc, pawn + bo::m_iTeamNum, tb) || tb < 2 || tb > 3) continue;

                Vec3 pos{};
                if (!GameState::ReadChecked(proc, pawn + bo::m_vOldOrigin, pos)) continue;
                if (!(std::isfinite(pos.x) && std::isfinite(pos.y) &&
                      std::fabs(pos.x) < 16000.f && std::fabs(pos.y) < 16000.f))
                    continue;

                RadarDot d;
                d.dx = pos.x - lo.x;
                d.dy = pos.y - lo.y;
                if (!std::isfinite(d.dx) || !std::isfinite(d.dy)) continue;
                if (std::fabs(d.dx) > 32768.f || std::fabs(d.dy) > 32768.f) continue;
                d.team = static_cast<int>(tb);
                d.health = health;
                // Unknown local team: fail toward the enemy colour (never hide an enemy).
                d.enemy = teamKnown ? (d.team != localTeam) : true;
                st.dots.push_back(d);
            }
        }
    } else {
        st.localTeam = 0;
    }
}

bool Draw(ImDrawList* dl,
          int W, int H,
          const EspSystem& esp,
          Config& cfg,
          bool menuOpen,
          DragState& drag,
          float menuX, float menuY,
          float menuW, float menuH) {
    (void)esp;
    if (!dl || W <= 0 || H <= 0) {
        if (!menuOpen) drag.active = kDragNone;
        return false;
    }
    State& st = S();
    const ImGuiIO& io = ImGui::GetIO();

    Pointer ptr;
    ptr.pos = io.MousePos;
    ptr.down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    ptr.clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    ptr.menuOpen = menuOpen;
    ptr.inMenu = menuW > 0.f && menuH > 0.f &&
                 ptr.pos.x >= menuX && ptr.pos.y >= menuY &&
                 ptr.pos.x <= menuX + menuW && ptr.pos.y <= menuY + menuH;

    if (!menuOpen) drag.active = kDragNone;

    bool changed = false;
    const float fw = static_cast<float>(W);
    const float fh = static_cast<float>(H);

    // ---- Velocity graph ----
    {
        const bool show = cfg.velocityEnabled && (menuOpen || st.localAlive);
        if (show) {
            const float w = std::min(std::clamp(Fin(cfg.velocitySizeW, 400.f), 160.f, 2400.f), fw);
            const float h = std::min(std::clamp(Fin(cfg.velocitySizeH, 100.f), 64.f, 900.f), fh);
            float x = std::clamp(Fin(cfg.velocityPosX, 40.f), 0.f, std::max(0.f, fw - w));
            float y = std::clamp(Fin(cfg.velocityPosY, 40.f), 0.f, std::max(0.f, fh - h));
            bool moved = false;
            const bool hot = HandleDrag(kDragVelocity, x, y, w, h, W, H, ptr, drag, moved);
            const bool dragging = (drag.active == kDragVelocity);
            if (moved) {
                cfg.velocityPosX = x;
                cfg.velocityPosY = y;
                changed = true;
            }
            if (menuOpen && hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            EnsureBuffer(cfg);
            DrawVelocityCard(dl, cfg, st, x, y, w, h, menuOpen, hot, dragging);
        } else if (drag.active == kDragVelocity) {
            drag.active = kDragNone;
        }
    }

    // ---- Overlay radar ----
    {
        const bool show = cfg.radarEnabled && (menuOpen || st.localAlive);
        if (show) {
            const float w = std::min(std::clamp(Fin(cfg.radarSizeW, 200.f), 120.f, 900.f), fw);
            const float h = std::min(std::clamp(Fin(cfg.radarSizeH, 200.f), 110.f, 900.f), fh);
            float x = std::clamp(Fin(cfg.radarPosX, 300.f), 0.f, std::max(0.f, fw - w));
            float y = std::clamp(Fin(cfg.radarPosY, 40.f), 0.f, std::max(0.f, fh - h));
            bool moved = false;
            const bool hot = HandleDrag(kDragRadar, x, y, w, h, W, H, ptr, drag, moved);
            const bool dragging = (drag.active == kDragRadar);
            if (moved) {
                cfg.radarPosX = x;
                cfg.radarPosY = y;
                changed = true;
            }
            if (menuOpen && hot) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            DrawRadarCard(dl, cfg, st, x, y, w, h, menuOpen, hot, dragging);
        } else if (drag.active == kDragRadar) {
            drag.active = kDragNone;
        }
    }

    return changed;
}

float CurrentSpeed() { return S().speed; }
bool  LocalAlive()   { return S().localAlive; }
int   RadarDotCount(){ return static_cast<int>(S().dots.size()); }

} // namespace OverlayWidgets
} // namespace Silenzio
