#pragma once
namespace Silenzio {
struct StepAccumulator {
    float distance=0.f;
    float idleSeconds=0.f;
    float lastZ=0.f;
    bool initialized=false;
};
inline bool AccumulateStep(StepAccumulator& s, float dx, float dy, float dz, float dt,
                           float stepLength=58.f, float stopAfter=0.14f, float maxDelta=256.f, float maxHeightDelta=30.f) {
    if (!(dt>0.f) || !(stepLength>0.f)) return false;
    const float planar=dx*dx+dy*dy;
    if (planar>maxDelta*maxDelta || (s.initialized && (dz>maxHeightDelta || dz<-maxHeightDelta))) {
        s.distance=0.f; s.idleSeconds=0.f; s.lastZ=0.f; s.initialized=false; return false;
    }
    s.initialized=true;
    if (planar>0.f) { s.distance+=__builtin_sqrtf(planar); s.idleSeconds=0.f; }
    else s.idleSeconds+=dt;
    if (s.idleSeconds>=stopAfter) { s.distance=0.f; return false; }
    if (s.distance>=stepLength) { s.distance-=stepLength; return true; }
    return false;
}
}
