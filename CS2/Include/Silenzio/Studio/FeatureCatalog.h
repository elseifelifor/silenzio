#pragma once
// Silenzio - Studio/FeatureCatalog.h : static catalog of every feature shown in
// the feature studio ("Полигон"). The catalog is pure data: the studio list,
// scene dispatch, inspectors and reset helpers are all keyed by FeatureId.

namespace Silenzio {

struct OverlayConfig;

namespace Studio {

enum FeatureId {
    FeatureAim = 0,
    FeatureTrigger,
    FeatureRcs,
    FeatureEsp,
    FeatureChams,
    FeatureSoundEsp,
    FeatureGrenade,
    FeatureWorld,
    FeatureHud,
    FeatureMovement,
    FeatureKnife,
    FeatureZeus,
    FeatureRadar,
    FeatureSkins,
    FeatureIdCount
};

enum FeatureGroup {
    GroupCombat = 0, // Aimbot + Triggerbot
    GroupRecoil,     // Recoil control
    GroupVisual,     // ESP, chams, sound, grenade, world fx, HUD
    GroupMisc,       // movement, knife, zeus, radar
    GroupSkins,
    GroupCount
};

// Which actor the studio stage loads for the feature's page.
enum ActorKind {
    ActorObj = 0,       // Resources/cs2_standard.obj (static, detailed)
    ActorMannequinCT,   // procedural CT mannequin (rig anchors + poses)
    ActorMannequinT     // procedural T mannequin
};

struct FeatureInfo {
    FeatureId    id;
    FeatureGroup group;
    const char*  titleRU;
    const char*  titleEN;
    const char*  descRU;
    const char*  descEN;
    // Toggle that drives the "enabled" dot in the feature list; nullptr when
    // the feature has no single master switch.
    bool OverlayConfig::* enabled;
    ActorKind actor;
    // Default stage camera for the page (see p3d::Stage::setCamera).
    float camYaw;
    float camPitch;
    float camDist;
    float camTargetY;
    // Length of the demo loop in seconds.
    float loopSeconds;
};

const FeatureInfo* Features();
int FeatureCount();
const FeatureInfo& Feature(FeatureId id);
const FeatureInfo* FeatureAt(int index);
const char* GroupNameRU(FeatureGroup g);
const char* GroupNameEN(FeatureGroup g);

} // namespace Studio
} // namespace Silenzio
