#pragma once
// Silenzio - Combat/RecoilPreview.h : pure builder for the recoil-control preview.
//
// Uses the real per-profile CS2 spray points from RecoilPatterns.h and applies
// the same per-bullet compensation model as the runtime: bullets before
// startBullet are uncompensated, later bullets keep (1 - strength) of each
// incremental recoil delta. No synthetic pattern is generated here.

#include <algorithm>
#include <cmath>

#include "Silenzio/Combat/RecoilPatterns.h"

namespace Silenzio {
namespace RecoilPreview {

struct Point {
    float x = 0.f; // screen-right, degrees
    float y = 0.f; // up, degrees
};

struct Curve {
    Point p[RecoilPatterns::kMaxPoints]{};
    int count = 0;
};

struct BuildResult {
    Curve raw;      // without recoil control
    Curve control;  // with the configured compensation
    int count = 0;
};

inline BuildResult Build(int profileId, float strengthX, float strengthY, int startBullet) {
    BuildResult out;
    const RecoilPatterns::Pattern pat = RecoilPatterns::ForProfile(profileId);
    const int n = std::clamp(pat.count, 1, RecoilPatterns::kMaxPoints);
    out.count = n;
    out.raw.count = n;
    out.control.count = n;

    const float sx = std::clamp(std::isfinite(strengthX) ? strengthX : 0.f, 0.f, 1.f);
    const float sy = std::clamp(std::isfinite(strengthY) ? strengthY : 0.f, 0.f, 1.f);
    if (startBullet < 1) startBullet = 1;

    float prevX = 0.f, prevY = 0.f;
    float rawX = 0.f, rawY = 0.f;
    float ctX = 0.f, ctY = 0.f;
    for (int i = 0; i < n; ++i) {
        const float px = pat.points[i][0];
        const float py = pat.points[i][1];
        const float dx = px - prevX;
        const float dy = py - prevY;
        prevX = px;
        prevY = py;

        rawX += dx;
        rawY += dy;
        const bool compensated = (i + 1) >= startBullet;
        ctX += dx * (compensated ? (1.f - sx) : 1.f);
        ctY += dy * (compensated ? (1.f - sy) : 1.f);

        out.raw.p[i] = { rawX, rawY };
        out.control.p[i] = { ctX, ctY };
    }
    return out;
}

} // namespace RecoilPreview
} // namespace Silenzio
