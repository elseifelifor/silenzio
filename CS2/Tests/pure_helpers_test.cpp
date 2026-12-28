#include <cmath>
#include <cstdio>
#include <cstring>
#include "Silenzio/ESP/GameViewport.h"
#include "Silenzio/Gui/ColorMath.h"
#include "Silenzio/Combat/TeamFilter.h"
#include "Silenzio/ESP/WeaponFilter.h"
#include "Silenzio/ESP/StepAccumulator.h"
#include "Silenzio/Combat/AimAssist.h"
static int failures=0;
#define CHECK(x) do { if(!(x)){std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x);++failures;} } while(0)
int main(){
 using namespace Silenzio;
 auto v=MakeGameViewport({100,50,800,600},{0,0,1024,768},true);
 CHECK(v.visible && ViewportLocalClip(v).x==100 && ViewportLocalClip(v).y==50);
 CHECK(ViewportCenterX(v)==500 && ViewportCenterY(v)==350);
 CHECK(!MakeGameViewport({0,0,10,10},{20,20,10,10},true).visible);
 CHECK(ColorToU32({1,0.5f,0,1})==0xff0080ffu);
 CHECK(ColorToU32({-1,2,NAN,0.5f})==0x8000ff00u);
 CHECK(IsEnemyTeam(2,3) && !IsEnemyTeam(0,3) && !IsEnemyTeam(2,2));
 CHECK(std::strcmp(WeaponNameForDefIndex(9),"AWP")==0);
 CHECK(WeaponNameForDefIndex(-1)[0]=='\0');
 CHECK(IsDroppedWeaponCandidate(9,true,false,false));
 CHECK(!IsDroppedWeaponCandidate(9,true,true,false) && !IsDroppedWeaponCandidate(9,true,false,true));
 StepAccumulator s;
 CHECK(!AccumulateStep(s,20,0,0,.01f));
 CHECK(!AccumulateStep(s,0,0,0,.01f));
 CHECK(AccumulateStep(s,40,0,0,.01f));
 const float held=s.distance;
 CHECK(!AccumulateStep(s,0,0,0,.05f) && s.distance==held);
 CHECK(!AccumulateStep(s,0,0,0,.10f) && s.distance==0);
 {
  using namespace Silenzio::AimAssist;
  Params p{};
  CHECK(InCone(1.0f, p) && !InCone(5.0f, p));
  float yx=0.f, py=0.f;
  // Assist produces a gentle step towards the target, never the full 1-frame snap.
  float step = Compute(1.0f, 0.0f, 4.0f, 0.016f, yx, py, p);
  CHECK(step > 0.f && yx > 0.f && std::fabs(py) < 1e-6f);
  CHECK(step <= p.maxDegPerSec * 0.016f + 1e-4f);
  // Dead zone: already on target -> no help.
  CHECK(Compute(0.1f, 0.05f, 4.0f, 0.016f, yx, py, p) == 0.f);
  // Outside the assist cone -> no help even if target is in the wider FOV.
  CHECK(Compute(10.0f, 0.0f, 4.0f, 0.016f, yx, py, p) == 0.f);
  // Direction matches target sign; finite inputs only.
  Compute(-0.8f, 0.4f, 6.0f, 0.016f, yx, py, p);
  CHECK(yx < 0.f && py > 0.f && std::isfinite(yx) && std::isfinite(py));
  CHECK(Compute(NAN, 0.0f, 4.0f, 0.016f, yx, py, p) == 0.f);
  // Speed cap holds even with large dt/fast smooth.
  Params fast{}; fast.maxDegPerSec = 5.f; fast.gain = 1.f; fast.minSmooth = 1.f;
  float mag = Compute(2.0f, 0.0f, 1.0f, 0.05f, yx, py, fast);
  CHECK(mag <= fast.maxDegPerSec * 0.05f + 1e-4f);
 }
 std::printf(failures?"pure_helpers_test: %d failures\n":"pure_helpers_test: all passed\n",failures);
 return failures?1:0;
}
