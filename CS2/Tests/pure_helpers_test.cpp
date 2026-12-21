#include <cmath>
#include <cstdio>
#include <cstring>
#include "Silenzio/ESP/GameViewport.h"
#include "Silenzio/Gui/ColorMath.h"
#include "Silenzio/Combat/TeamFilter.h"
#include "Silenzio/ESP/WeaponFilter.h"
#include "Silenzio/ESP/StepAccumulator.h"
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
 std::printf(failures?"pure_helpers_test: %d failures\n":"pure_helpers_test: all passed\n",failures);
 return failures?1:0;
}
