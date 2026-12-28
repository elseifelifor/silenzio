#include "Silenzio/Studio/StudioShared.h"

namespace Silenzio {
namespace Studio {

void DrawScene(FeatureId id, SceneFrame& f) {
    switch (id) {
    case FeatureAim:      DrawAimScene(f);      break;
    case FeatureTrigger:  DrawTriggerScene(f);  break;
    case FeatureRcs:      DrawRcsScene(f);      break;
    case FeatureEsp:      DrawEspScene(f);      break;
    case FeatureChams:    DrawChamsScene(f);    break;
    case FeatureSoundEsp: DrawSoundScene(f);    break;
    case FeatureGrenade:  DrawGrenadeScene(f);  break;
    case FeatureWorld:    DrawWorldScene(f);    break;
    case FeatureHud:      DrawHudScene(f);      break;
    case FeatureMovement: DrawMovementScene(f); break;
    case FeatureKnife:    DrawKnifeScene(f);    break;
    case FeatureZeus:     DrawZeusScene(f);     break;
    case FeatureRadar:    DrawRadarScene(f);    break;
    case FeatureSkins:    DrawSkinsScene(f);    break;
    default: break;
    }
}

void DrawInspector(FeatureId id, Host& h) {
    switch (id) {
    case FeatureAim:      InspectAim(h);      break;
    case FeatureTrigger:  InspectTrigger(h);  break;
    case FeatureRcs:      InspectRcs(h);      break;
    case FeatureEsp:      InspectEsp(h);      break;
    case FeatureChams:    InspectChams(h);    break;
    case FeatureSoundEsp: InspectSound(h);    break;
    case FeatureGrenade:  InspectGrenade(h);  break;
    case FeatureWorld:    InspectWorld(h);    break;
    case FeatureHud:      InspectHud(h);      break;
    case FeatureMovement: InspectMovement(h); break;
    case FeatureKnife:    InspectKnife(h);    break;
    case FeatureZeus:     InspectZeus(h);     break;
    case FeatureRadar:    InspectRadar(h);    break;
    case FeatureSkins:    InspectSkins(h);    break;
    default: break;
    }
}

void ResetFeature(FeatureId id, OverlayConfig& cfg) {
    switch (id) {
    case FeatureAim:      ResetAim(cfg);      break;
    case FeatureTrigger:  ResetTrigger(cfg);  break;
    case FeatureRcs:      ResetRcs(cfg);      break;
    case FeatureEsp:      ResetEsp(cfg);      break;
    case FeatureChams:    ResetChams(cfg);    break;
    case FeatureSoundEsp: ResetSound(cfg);    break;
    case FeatureGrenade:  ResetGrenade(cfg);  break;
    case FeatureWorld:    ResetWorld(cfg);    break;
    case FeatureHud:      ResetHud(cfg);      break;
    case FeatureMovement: ResetMovement(cfg); break;
    case FeatureKnife:    ResetKnife(cfg);    break;
    case FeatureZeus:     ResetZeus(cfg);     break;
    case FeatureRadar:    ResetRadar(cfg);    break;
    case FeatureSkins:    ResetSkins(cfg);    break;
    default: break;
    }
}

} // namespace Studio
} // namespace Silenzio
